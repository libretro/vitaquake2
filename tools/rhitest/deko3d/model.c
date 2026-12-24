/*
 * A stand-in for deko3d's library, enough of it for the renderer's test
 * off the console. It draws - with the shaders' GLSL, by Mesa's OpenGL
 * off screen, whose conventions are those of a device whose origin is
 * the upper left - and it holds its caller to the rules of the real one
 * (github.com/devkitPro/deko3d): alignments, the flags of memory, what
 * fits the command memory, and that nothing the GPU has yet to read is
 * written, reused or freed. A command is run when the host lets the GPU
 * run (model_run) or a fence is waited for, and reads vertices, indices,
 * uniforms, descriptors and texels where they lie, then.
 *
 * What the real library does that is easily taken for granted is done
 * here as well: dkCmdBufClear goes back to the start of the last memory
 * added, not of the first; a clear is within the scissor; the factor of
 * the target's alpha is its colour's; the memory of a list of commands
 * in more than 1 KB of pieces is lost.
 */
#define GL_GLEXT_PROTOTYPES
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <GL/gl.h>
#include <GL/glext.h>
#include <GL/osmesa.h>
#include "model.h"

unsigned model_faults, model_waits, model_blocks, model_blocks_live;
unsigned long model_copies, model_draws;

#define MAX_IMAGES 16384
#define MAGIC_IMAGE 0x31474d49u
#define MAGIC_SAMPLER 0x504d4153u
#define MAGIC_FENCE 0x434e4546u

static void fault(const char *fmt, ...)
{
   va_list ap;
   if (model_faults++ > 20)
      return;
   va_start(ap, fmt);
   fprintf(stderr, "deko3d: ");
   vfprintf(stderr, fmt, ap);
   fprintf(stderr, "\n");
   va_end(ap);
}
#define CHECK(ok, ...) do { if (!(ok)) fault(__VA_ARGS__); } while (0)

/* What libOSMesa has only by name */
#define GL_BY_NAME(X) \
   X(PFNGLCLIPCONTROLPROC, ClipControl) X(PFNGLCREATETEXTURESPROC, CreateTextures) \
   X(PFNGLTEXTURESTORAGE2DPROC, TextureStorage2D) X(PFNGLTEXTURESUBIMAGE2DPROC, TextureSubImage2D) \
   X(PFNGLGETTEXTUREIMAGEPROC, GetTextureImage) X(PFNGLBINDTEXTUREUNITPROC, BindTextureUnit) \
   X(PFNGLCREATESAMPLERSPROC, CreateSamplers) X(PFNGLNAMEDFRAMEBUFFERTEXTUREPROC, NamedFramebufferTexture) \
   X(PFNGLVERTEXATTRIBDIVISORPROC, VertexAttribDivisor) X(PFNGLDRAWARRAYSINSTANCEDPROC, DrawArraysInstanced)
#define X(type, name) static type gl_##name;
GL_BY_NAME(X)
#undef X

/* --- objects --- */

struct tag_DkDevice { uint32_t flags; };
static struct tag_DkDevice the_device;
static bool device_live;

struct tag_DkMemBlock
{
   unsigned char *cpu;
   bool owned;
   uint32_t size, flags;
   DkGpuAddr gpu;
   uint64_t last_use;
   struct tag_DkMemBlock *next;
};
static DkMemBlock blocks;
static DkGpuAddr next_gpu = 0x500000000ull;

typedef struct layout_t
{
   uint32_t magic, flags, width, height, levels, size, align;
   DkImageFormat format;
} layout_t;

typedef struct image_t
{
   layout_t l; /* first, as dkImageGetLayout has it */
   DkMemBlock block;
   uint32_t offset, id;
} image_t;

/* What the GPU knows of an image */
static struct
{
   bool live;
   image_t image;
   GLuint texture;
   uint64_t last_use;    /* the submission that uses it last */
   unsigned drawn;       /* the barrier count it was last sampled at, + 1 */
   unsigned copied;      /* the invalidation count it was copied into at, + 1 */
   bool read, held;      /* by the frontend */
} images[MAX_IMAGES];
static unsigned image_top = 1;

typedef struct descriptor_t { uint32_t magic, image; } descriptor_t;
typedef struct sampler_t { uint32_t magic; uint8_t min, mag, mip, wrap[3]; } sampler_t;
typedef struct fence_t { uint32_t magic, pad; uint64_t serial; } fence_t;
typedef struct shader_t { uint32_t magic; DkStage stage; unsigned which; } shader_t;

/* The types above in deko3d's opaque ones */
typedef char layout_fits[sizeof(layout_t) <= sizeof(DkImageLayout) ? 1 : -1];
typedef char image_fits[sizeof(image_t) <= sizeof(DkImage) ? 1 : -1];
typedef char descriptor_fits[sizeof(descriptor_t) <= sizeof(DkImageDescriptor) ? 1 : -1];
typedef char sampler_fits[sizeof(sampler_t) <= sizeof(DkSamplerDescriptor) ? 1 : -1];
typedef char fence_fits[sizeof(fence_t) <= sizeof(DkFence) ? 1 : -1];
typedef char shader_fits[sizeof(shader_t) <= sizeof(DkShader) ? 1 : -1];

/* --- commands --- */

typedef enum op_type
{
   OP_NONE, OP_TARGETS, OP_VIEWPORT, OP_SCISSOR, OP_CLEAR_COLOR, OP_CLEAR_DEPTH, OP_SHADERS, OP_ATTRIBS, OP_STRIDE,
   OP_VERTICES, OP_INDICES, OP_UNIFORM, OP_IMAGES, OP_SAMPLERS, OP_TEXTURE, OP_RASTER, OP_COLOR, OP_WRITES,
   OP_BLEND, OP_DEPTH, OP_STENCIL, OP_PUSH, OP_COPY, OP_BARRIER, OP_DRAW
} op_type;

#define MAX_BUFFERS 3
typedef struct op_t
{
   op_type type;
   union
   {
      struct { image_t color, depth; bool has_depth; } targets;
      DkViewport viewport;
      DkScissor scissor;
      struct { uint32_t mask; float value[4]; } color;
      struct { bool depth; float value; uint8_t mask, stencil; } depth;
      struct { DkVtxAttribState a[8]; unsigned n; } attribs;
      struct { DkVtxBufferState b[MAX_BUFFERS]; unsigned n; } stride;
      struct { DkBufExtents b[MAX_BUFFERS]; unsigned n; } vertices;
      unsigned shader;
      struct { DkGpuAddr addr; uint32_t size, id; DkStage stage; } range;
      struct { DkResHandle handle; uint32_t id; DkStage stage; } texture;
      DkRasterizerState raster;
      DkColorState color_state;
      uint32_t writes;
      DkBlendState blend;
      DkDepthStencilState ds;
      struct { uint8_t mask, ref, func; } stencil;
      struct { DkGpuAddr addr; uint32_t size; unsigned char data[1280]; } push;
      struct { DkGpuAddr from; image_t to; uint32_t level, x, y, w, h; uint32_t sum; } copy;
      struct { DkBarrier mode; uint32_t flags; } barrier;
      struct { uint32_t count, first, sum, instances; bool indexed; } draw;
   } u;
} op_t;

#define MAX_PIECES 64
typedef struct piece_t { DkMemBlock block; uint32_t from, to; } piece_t;

/* A finished list, kept until its commands have run */
typedef struct list_t
{
   op_t *ops;
   unsigned count, room;
   piece_t pieces[MAX_PIECES];
   unsigned piece_count;
   unsigned entries;
   uint64_t serial;      /* 0: not submitted yet */
   struct list_t *next;
} list_t;

struct tag_DkCmdBuf
{
   DkMemBlock block;
   uint32_t start, at, end;
   list_t *list;
   DkCmdBufAddMemFunc more;
   void *user;
};

struct tag_DkQueue { int unused; };
static struct tag_DkQueue the_queue;
static bool queue_live;
static list_t *queued, **queued_end = &queued;
/* submissions: signalled by a fence, flushed, run */
static uint64_t serial_signalled, serial_flushed, serial_run;

/* What a list has bound: walked when it is submitted, and when it runs */
typedef struct bound_t
{
   op_t targets, viewport, scissor, attribs, vertices, indices, images, samplers, texture;
   op_t raster, color, writes, blend, ds, stencil, uniforms[2];
   op_t stride;
   unsigned shader;
   bool has_stride;
   bool has_targets, has_viewport, has_scissor, has_shaders, has_attribs, has_vertices, has_indices;
   bool has_images, has_samplers, has_texture, has_raster, has_color, has_writes, has_blend, has_ds, has_stencil;
   bool has_uniform[2];
} bound_t;
/* (a queue keeps its state from list to list) */
static bound_t submitted, running;

#define MAX_SHADERS 8
static GLuint programs[MAX_SHADERS], framebuffer, uniform_buffers[2];
static unsigned barriers, invalidations;
/* copies recorded since the last full barrier */
static bool copies_open;
/* the vertex shaders, by what their DKSH is */
static struct { const uint32_t *dksh; char *text; } vertex_shaders[MAX_SHADERS];
static unsigned vertex_shader_count;
static char *fragment_text;

static void fault_gl(const char *when)
{
   GLenum e = glGetError();
   CHECK(e == GL_NO_ERROR, "(the test's own OpenGL: error %x at %s)", e, when);
}

/* --- device and memory --- */

DkDevice dkDeviceCreate(DkDeviceMaker const *maker)
{
   static const int attribs[] =
   {
      OSMESA_FORMAT, OSMESA_RGBA, OSMESA_PROFILE, OSMESA_COMPAT_PROFILE,
      OSMESA_CONTEXT_MAJOR_VERSION, 4, OSMESA_CONTEXT_MINOR_VERSION, 5, 0
   };
   static unsigned char window[16 * 16 * 4];
   OSMesaContext ctx = OSMesaCreateContextAttribs(attribs, NULL);
   if (!ctx || !OSMesaMakeCurrent(ctx, window, GL_UNSIGNED_BYTE, 16, 16))
   {
      fprintf(stderr, "deko3d: no OpenGL 4.5 off screen (libOSMesa)\n");
      return NULL;
   }
   CHECK(!(maker->flags & (DkDeviceFlags_OriginLowerLeft | DkDeviceFlags_YAxisPointsDown | DkDeviceFlags_DepthMinusOneToOne)), "a device this stand-in has not");
#define X(type, name) \
   gl_##name = (type)OSMesaGetProcAddress("gl" #name); \
   if (!gl_##name) { fprintf(stderr, "deko3d: no gl" #name "\n"); return NULL; }
   GL_BY_NAME(X)
#undef X
   gl_ClipControl(GL_UPPER_LEFT, GL_ZERO_TO_ONE);
   glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
   glPixelStorei(GL_PACK_ALIGNMENT, 1);
   glGenFramebuffers(1, &framebuffer);
   glGenBuffers(2, uniform_buffers);
   the_device.flags = maker->flags;
   device_live = true;
   return &the_device;
}

static DkMemBlock block_at(DkGpuAddr addr, uint64_t size)
{
   DkMemBlock b;
   for (b = blocks; b; b = b->next)
      if (addr >= b->gpu && addr + size <= b->gpu + b->size)
         return b;
   return NULL;
}

/* What the GPU reads at @addr; marks the block as used by @serial */
static void *gpu_read(DkGpuAddr addr, uint64_t size, uint64_t serial, const char *what)
{
   DkMemBlock b = block_at(addr, size);
   if (!b)
   {
      fault("%s: %lu bytes at %lx are no memory of the GPU's", what, (unsigned long)size, (unsigned long)addr);
      return NULL;
   }
   if (serial > b->last_use)
      b->last_use = serial;
   return b->cpu + (addr - b->gpu);
}

DkMemBlock dkMemBlockCreate(DkMemBlockMaker const *maker)
{
   DkMemBlock b = (DkMemBlock)calloc(1, sizeof(*b));
   uint32_t cpu = maker->flags & DkMemBlockFlags_CpuAccessMask;
   uint32_t gpu = maker->flags & DkMemBlockFlags_GpuAccessMask;
   CHECK(maker->device == &the_device && device_live, "memory of no device");
   CHECK(maker->size && !(maker->size % DK_MEMBLOCK_ALIGNMENT), "memory of %u bytes", maker->size);
   CHECK(!((uintptr_t)maker->storage % DK_MEMBLOCK_ALIGNMENT), "memory at %p", maker->storage);
   CHECK(gpu, "memory the GPU has no access to");
   CHECK(!(maker->flags & DkMemBlockFlags_Code) || cpu, "code memory the CPU has no access to");
   b->size = maker->size;
   b->flags = maker->flags;
   b->cpu = (unsigned char *)maker->storage;
   if (!b->cpu)
   {
      b->owned = true;
      b->cpu = (unsigned char *)aligned_alloc(DK_MEMBLOCK_ALIGNMENT, maker->size);
   }
   b->gpu = next_gpu;
   next_gpu += maker->size + 0x100000;
   b->next = blocks;
   blocks = b;
   model_blocks++;
   model_blocks_live++;
   return b;
}

static void image_forget(unsigned id)
{
   CHECK(images[id].last_use <= serial_run, "the memory of an image goes with the GPU yet to use it");
   CHECK(!images[id].read, "the memory of an image goes with the frontend reading it");
   CHECK(!images[id].held, "the memory of the picture goes with the frontend to show it again");
   if (images[id].texture)
      glDeleteTextures(1, &images[id].texture);
   memset(&images[id], 0, sizeof(images[id]));
}

void dkMemBlockDestroy(DkMemBlock obj)
{
   DkMemBlock *b;
   unsigned i;
   CHECK(obj->last_use <= serial_run, "memory of %u bytes goes with the GPU yet to read it", obj->size);
   for (i = 1; i < image_top; i++)
      if (images[i].live && images[i].image.block == obj)
         image_forget(i);
   for (b = &blocks; *b && *b != obj; b = &(*b)->next) ;
   if (!*b)
   {
      fault("memory freed twice");
      return;
   }
   *b = obj->next;
   if (obj->owned)
      free(obj->cpu);
   free(obj);
   model_blocks_live--;
}

void *dkMemBlockGetCpuAddr(DkMemBlock obj)
{
   CHECK(obj->flags & DkMemBlockFlags_CpuAccessMask, "the address for the CPU of memory it has no access to");
   return obj->cpu;
}
DkGpuAddr dkMemBlockGetGpuAddr(DkMemBlock obj) { return obj->gpu; }
uint32_t dkMemBlockGetSize(DkMemBlock obj) { return obj->size; }

void dkDeviceDestroy(DkDevice obj)
{
   CHECK(obj == &the_device && device_live, "no such device");
   CHECK(!queue_live, "the device goes before its queue");
   CHECK(!model_blocks_live, "the device goes before %u of its memory blocks", model_blocks_live);
   device_live = false;
}

/* --- images --- */

void dkImageLayoutInitialize(DkImageLayout *obj, DkImageLayoutMaker const *maker)
{
   layout_t l;
   unsigned i, w = maker->dimensions[0], h = maker->dimensions[1];
   memset(&l, 0, sizeof(l));
   CHECK(maker->format == DkImageFormat_RGBA8_Unorm || maker->format == DkImageFormat_Z24S8, "a format this stand-in has not");
   CHECK(maker->type == DkImageType_2D && w && h && maker->mipLevels, "an image of nothing");
   CHECK(!(maker->flags & DkImageFlags_PitchLinear), "a kind of image this stand-in has not");
   CHECK(maker->format != DkImageFormat_Z24S8 || !(maker->flags & DkImageFlags_Usage2DEngine), "a depth image for the 2D engine");
   l.magic = MAGIC_IMAGE;
   l.flags = maker->flags;
   l.format = maker->format;
   l.width = w;
   l.height = h;
   l.levels = maker->mipLevels;
   l.align = (maker->flags & DkImageFlags_HwCompression) ? 0x10000 : 512;
   for (i = 0; i < l.levels; i++)
   {
      l.size += (w * h * 4 + 511) & ~511u;
      w = w > 1 ? w / 2 : 1;
      h = h > 1 ? h / 2 : 1;
   }
   l.size = (l.size + l.align - 1) & ~(l.align - 1);
   memset(obj, 0, sizeof(*obj));
   memcpy(obj, &l, sizeof(l));
}
uint64_t dkImageLayoutGetSize(DkImageLayout const *obj) { return ((const layout_t *)obj)->size; }
uint32_t dkImageLayoutGetAlignment(DkImageLayout const *obj) { return ((const layout_t *)obj)->align; }

static image_t image_of(const DkImage *obj)
{
   image_t im;
   memcpy(&im, obj, sizeof(im));
   return im;
}

/* The image @im is in the GPU's table, or 0: its memory went, or became
 * another's */
static unsigned image_id(const image_t *im, const char *what)
{
   if (im->l.magic == MAGIC_IMAGE && im->id && im->id < image_top && images[im->id].live
         && !memcmp(&images[im->id].image, im, sizeof(*im)))
      return im->id;
   fault("%s: an image whose memory is no longer its own", what);
   return 0;
}

void dkImageInitialize(DkImage *obj, DkImageLayout const *layout, DkMemBlock mem, uint32_t offset)
{
   image_t im;
   unsigned i, id = 0;
   memset(&im, 0, sizeof(im));
   memcpy(&im.l, layout, sizeof(im.l));
   CHECK(im.l.magic == MAGIC_IMAGE, "an image of no layout");
   CHECK(!(offset % im.l.align), "an image at %u, not at a multiple of %u", offset, im.l.align);
   CHECK(mem->flags & DkMemBlockFlags_Image, "an image in memory not made for them");
   CHECK(offset + im.l.size <= mem->size, "an image past the end of its memory");
   for (i = 1; i < image_top; i++)
   {
      if (images[i].live && images[i].image.block == mem && offset < images[i].image.offset + images[i].image.l.size
            && images[i].image.offset < offset + im.l.size)
         image_forget(i);
      if (!images[i].live && !id)
         id = i;
   }
   if (!id)
      id = image_top++;
   if (id >= MAX_IMAGES)
   {
      fprintf(stderr, "deko3d: more images than the test has room for\n");
      exit(2);
   }
   im.block = mem;
   im.offset = offset;
   im.id = id;
   images[id].live = true;
   images[id].image = im;
   gl_CreateTextures(GL_TEXTURE_2D, 1, &images[id].texture);
   gl_TextureStorage2D(images[id].texture, (GLsizei)im.l.levels, im.l.format == DkImageFormat_Z24S8
         ? GL_DEPTH24_STENCIL8 : GL_RGBA8, (GLsizei)im.l.width, (GLsizei)im.l.height);
   fault_gl("an image");
   memset(obj, 0, sizeof(*obj));
   memcpy(obj, &im, sizeof(im));
}

DkGpuAddr dkImageGetGpuAddr(DkImage const *obj)
{
   image_t im = image_of(obj);
   return im.block->gpu + im.offset;
}

static void descriptor_write(void *obj, const void *data, size_t size, size_t whole)
{
   DkMemBlock b;
   for (b = blocks; b; b = b->next)
      if ((unsigned char *)obj >= b->cpu && (unsigned char *)obj + whole <= b->cpu + b->size)
         break;
   CHECK(b, "a descriptor in no memory of the GPU's");
   CHECK(!((uintptr_t)obj % DK_IMAGE_DESCRIPTOR_ALIGNMENT), "a descriptor at %p", obj);
   memset(obj, 0, whole);
   memcpy(obj, data, size);
}

/* The submission that uses each descriptor last, by where it lies */
static struct { DkGpuAddr addr; uint64_t serial; } descriptor_use[16384];
#define DESCRIPTOR_USE(a) descriptor_use[((a) / sizeof(DkImageDescriptor)) % 16384]

void dkImageDescriptorInitialize(DkImageDescriptor *obj, DkImageView const *view, bool load_store, bool decay)
{
   descriptor_t d;
   DkMemBlock b;
   image_t im = image_of(view->pImage);
   (void)load_store; (void)decay;
   for (b = blocks; b; b = b->next)
      if ((unsigned char *)obj >= b->cpu && (unsigned char *)obj < b->cpu + b->size)
      {
         DkGpuAddr at = b->gpu + (DkGpuAddr)((unsigned char *)obj - b->cpu);
         CHECK(DESCRIPTOR_USE(at).addr != at || DESCRIPTOR_USE(at).serial <= serial_run,
               "a descriptor written with the GPU yet to read it");
      }
   d.magic = MAGIC_IMAGE;
   d.image = image_id(&im, "a descriptor");
   descriptor_write(obj, &d, sizeof(d), sizeof(*obj));
}

void dkSamplerDescriptorInitialize(DkSamplerDescriptor *obj, DkSampler const *s)
{
   sampler_t d;
   memset(&d, 0, sizeof(d));
   d.magic = MAGIC_SAMPLER;
   d.min = (uint8_t)s->minFilter;
   d.mag = (uint8_t)s->magFilter;
   d.mip = (uint8_t)s->mipFilter;
   d.wrap[0] = (uint8_t)s->wrapMode[0];
   d.wrap[1] = (uint8_t)s->wrapMode[1];
   CHECK(s->lodClampMin == 0.0f && s->lodClampMax >= 15.0f && s->lodBias == 0.0f && s->maxAnisotropy == 1.0f
         && !s->compareEnable, "a sampler this stand-in has not");
   descriptor_write(obj, &d, sizeof(d), sizeof(*obj));
}

/* --- shaders --- */

static char *text_read(const char *path)
{
   char *text = (char *)calloc(1, 16384);
   FILE *f = fopen(path, "rb");
   if (f)
   {
      if (!fread(text, 1, 16383, f))
         text[0] = 0;
      fclose(f);
   }
   return text;
}

void model_shader(const uint32_t *dksh, const char *glsl)
{
   if (!dksh)
      fragment_text = text_read(glsl);
   else if (vertex_shader_count < MAX_SHADERS)
   {
      vertex_shaders[vertex_shader_count].dksh = dksh;
      vertex_shaders[vertex_shader_count++].text = text_read(glsl);
   }
}

void dkShaderInitialize(DkShader *obj, DkShaderMaker const *maker)
{
   shader_t s;
   const uint32_t *h = (const uint32_t *)maker->control;
   memset(obj, 0, sizeof(*obj));
   CHECK(maker->codeMem->flags & DkMemBlockFlags_Code, "a shader in memory not made for code");
   CHECK(!(maker->codeOffset % DK_SHADER_CODE_ALIGNMENT), "a shader at %u", maker->codeOffset);
   if (!h || h[0] != 0x48534b44 || h[5] != 1 || h[2] % DK_SHADER_CODE_ALIGNMENT || h[3] % DK_SHADER_CODE_ALIGNMENT)
   {
      fault("no DKSH shader");
      return;
   }
   CHECK(maker->codeOffset + h[3] + DK_SHADER_CODE_UNUSABLE_SIZE <= maker->codeMem->size,
         "a shader in the end of its memory, which none may use");
   CHECK(!memcmp(maker->codeMem->cpu + maker->codeOffset, h + h[2] / 4, h[3]), "a shader whose code is not where it was said to be");
   s.magic = h[0];
   s.stage = h[h[4] / 4] == 0 ? DkStage_Vertex : DkStage_Fragment;
   for (s.which = 0; s.which < vertex_shader_count && s.stage == DkStage_Vertex; s.which++)
      if (!memcmp(h, vertex_shaders[s.which].dksh, h[2] + h[3]))
         break;
   CHECK(s.stage != DkStage_Vertex || s.which < vertex_shader_count, "a vertex shader whose GLSL is not known");
   memcpy(obj, &s, sizeof(s));
}
bool dkShaderIsValid(DkShader const *obj) { return ((const shader_t *)obj)->magic == 0x48534b44; }

static GLuint program_make(unsigned which)
{
   GLuint p = glCreateProgram();
   GLint ok = 0;
   char log[2048] = "";
   int i;
   for (i = 0; i < 2; i++)
   {
      GLuint s = glCreateShader(i ? GL_FRAGMENT_SHADER : GL_VERTEX_SHADER);
      const GLchar *text = i ? fragment_text : which < vertex_shader_count ? vertex_shaders[which].text : "";
      glShaderSource(s, 1, &text, NULL);
      glCompileShader(s);
      glGetShaderInfoLog(s, sizeof(log), NULL, log);
      if (log[0])
         fprintf(stderr, "deko3d: %s\n", log);
      glAttachShader(p, s);
      glDeleteShader(s);
   }
   glLinkProgram(p);
   glGetProgramiv(p, GL_LINK_STATUS, &ok);
   CHECK(ok, "the shaders' GLSL does not link");
   return p;
}

/* --- command buffers --- */

DkCmdBuf dkCmdBufCreate(DkCmdBufMaker const *maker)
{
   DkCmdBuf c = (DkCmdBuf)calloc(1, sizeof(*c));
   c->more = maker->cbAddMem;
   c->user = maker->userData;
   return c;
}

static void list_free(list_t *l)
{
   if (l)
      free(l->ops);
   free(l);
}

void dkCmdBufDestroy(DkCmdBuf obj)
{
   list_free(obj->list);
   free(obj);
}

void dkCmdBufAddMemory(DkCmdBuf obj, DkMemBlock mem, uint32_t offset, uint32_t size)
{
   CHECK((mem->flags & DkMemBlockFlags_CpuAccessMask) == DkMemBlockFlags_CpuUncached, "command memory the CPU caches");
   CHECK(!(offset % DK_CMDMEM_ALIGNMENT) && size && !(size % DK_CMDMEM_ALIGNMENT) && offset + size <= mem->size,
         "command memory of %u bytes at %u", size, offset);
   obj->block = mem;
   obj->start = obj->at = offset;
   obj->end = offset + size;
   if (obj->list && obj->list->piece_count < MAX_PIECES)
   {
      piece_t *p = &obj->list->pieces[obj->list->piece_count++];
      p->block = mem;
      p->from = p->to = offset;
      obj->list->entries++;
   }
}

void dkCmdBufClear(DkCmdBuf obj)
{
   list_free(obj->list);
   obj->list = NULL;
   obj->at = obj->start;
}

/* A command of at most @words words of command memory */
static op_t *record(DkCmdBuf c, op_type type, unsigned words)
{
   list_t *l = c->list, *q;
   op_t *op;
   unsigned i;
   if (!l)
   {
      l = c->list = (list_t *)calloc(1, sizeof(*l));
      l->pieces[0].block = c->block;
      l->pieces[0].from = l->pieces[0].to = c->at;
      l->piece_count = l->entries = 1;
   }
   if (c->at + words * 4 >= c->end)
   {
      fault("a command finds no room in the command memory: the real one ends the process");
      exit(3);
   }
   for (q = queued; q; q = q->next)
      for (i = 0; i < q->piece_count; i++)
         if (q->pieces[i].block == c->block && c->at < q->pieces[i].to && c->at + words * 4 > q->pieces[i].from)
            fault("commands recorded over some the GPU has yet to run");
   c->at += words * 4;
   l->pieces[l->piece_count - 1].to = c->at;
   if (l->count == l->room)
   {
      l->room = l->room ? l->room * 2 : 256;
      l->ops = (op_t *)realloc(l->ops, l->room * sizeof(op_t));
   }
   op = &l->ops[l->count++];
   memset(op, 0, sizeof(*op));
   op->type = type;
   return op;
}

DkCmdList dkCmdBufFinishList(DkCmdBuf obj)
{
   list_t *l = obj->list;
   obj->list = NULL;
   /* (entries of 16 bytes, in pieces of 1 KB less their own 16 and the
    * 24 of a jump) */
   CHECK(!l || l->entries * 16 + 16 <= 1024 - 40, "a list in %u pieces: the real one loses the memory of what is past 1 KB", l->entries);
   return (DkCmdList)l;
}

void dkCmdBufBindRenderTargets(DkCmdBuf obj, DkImageView const *const colors[], uint32_t count, DkImageView const *depth)
{
   op_t *op = record(obj, OP_TARGETS, 2 + 9 + 7 + 26 + 4);
   CHECK(count == 1 && depth, "targets this stand-in has not");
   op->u.targets.color = image_of(colors[0]->pImage);
   op->u.targets.depth = image_of(depth->pImage);
   op->u.targets.has_depth = true;
   CHECK((op->u.targets.color.l.flags & DkImageFlags_UsageRender) && (op->u.targets.depth.l.flags & DkImageFlags_UsageRender),
         "a target not made to be one");
   CHECK(op->u.targets.color.l.format == DkImageFormat_RGBA8_Unorm && op->u.targets.depth.l.format == DkImageFormat_Z24S8,
         "a target of the other kind");
}

void dkCmdBufSetViewports(DkCmdBuf obj, uint32_t first, DkViewport const v[], uint32_t count)
{
   CHECK(first == 0 && count == 1, "viewports this stand-in has not");
   record(obj, OP_VIEWPORT, 12)->u.viewport = v[0];
}
void dkCmdBufSetScissors(DkCmdBuf obj, uint32_t first, DkScissor const s[], uint32_t count)
{
   CHECK(first == 0 && count == 1, "scissors this stand-in has not");
   CHECK(s[0].x + s[0].width <= 0xffff && s[0].y + s[0].height <= 0xffff && s[0].x <= 0xffff && s[0].y <= 0xffff,
         "a scissor of %ux%u at %u, %u", s[0].width, s[0].height, s[0].x, s[0].y);
   record(obj, OP_SCISSOR, 3)->u.scissor = s[0];
}
void dkCmdBufClearColor(DkCmdBuf obj, uint32_t target, uint32_t mask, const void *data)
{
   op_t *op = record(obj, OP_CLEAR_COLOR, 12);
   CHECK(target == 0, "a target this stand-in has not");
   op->u.color.mask = mask;
   memcpy(op->u.color.value, data, sizeof(op->u.color.value));
}
void dkCmdBufClearDepthStencil(DkCmdBuf obj, bool clear, float value, uint8_t mask, uint8_t stencil)
{
   op_t *op = record(obj, OP_CLEAR_DEPTH, 13);
   op->u.depth.depth = clear;
   op->u.depth.value = value;
   op->u.depth.mask = mask;
   op->u.depth.stencil = stencil;
}
void dkCmdBufBindShaders(DkCmdBuf obj, uint32_t mask, DkShader const *const shaders[], uint32_t count)
{
   op_t *op = record(obj, OP_SHADERS, 12 + 21 + 4);
   CHECK((mask & DkStageFlag_GraphicsMask) == DkStageFlag_GraphicsMask && count == 2
         && ((const shader_t *)shaders[0])->stage == DkStage_Vertex && ((const shader_t *)shaders[1])->stage == DkStage_Fragment
         && dkShaderIsValid(shaders[0]) && dkShaderIsValid(shaders[1]), "shaders this stand-in has not");
   op->u.shader = ((const shader_t *)shaders[0])->which;
}
void dkCmdBufBindVtxAttribState(DkCmdBuf obj, DkVtxAttribState const a[], uint32_t count)
{
   op_t *op = record(obj, OP_ATTRIBS, 33);
   CHECK(count <= 8, "more attributes than the test has room for");
   memcpy(op->u.attribs.a, a, count * sizeof(*a));
   op->u.attribs.n = count;
}
void dkCmdBufBindVtxBufferState(DkCmdBuf obj, DkVtxBufferState const b[], uint32_t count)
{
   op_t *op = record(obj, OP_STRIDE, 4 * count + 16 - count);
   CHECK(count && count <= MAX_BUFFERS, "vertex buffers this stand-in has not");
   memcpy(op->u.stride.b, b, count * sizeof(*b));
   op->u.stride.n = count;
}
static op_t *record_range(DkCmdBuf obj, op_type type, unsigned words, DkGpuAddr addr, uint32_t size)
{
   op_t *op = record(obj, type, words);
   op->u.range.addr = addr;
   op->u.range.size = size;
   return op;
}
void dkCmdBufBindVtxBuffers(DkCmdBuf obj, uint32_t first, DkBufExtents const b[], uint32_t count)
{
   op_t *op = record(obj, OP_VERTICES, 5 * count);
   CHECK(first == 0 && count && count <= MAX_BUFFERS, "vertex buffers this stand-in has not");
   memcpy(op->u.vertices.b, b, count * sizeof(*b));
   op->u.vertices.n = count;
}
void dkCmdBufBindIdxBuffer(DkCmdBuf obj, DkIdxFormat format, DkGpuAddr addr)
{
   CHECK(format == DkIdxFormat_Uint32 && !(addr % 4), "indices this stand-in has not");
   record_range(obj, OP_INDICES, 4, addr, 0);
}
void dkCmdBufBindUniformBuffers(DkCmdBuf obj, DkStage stage, uint32_t first, DkBufExtents const b[], uint32_t count)
{
   op_t *op;
   CHECK(count == 1 && first < 2, "uniforms this stand-in has not");
   /* (each stage has numbers of its own on the console, and OpenGL one
    * set of them: the shaders keep them apart) */
   CHECK(stage == (first ? DkStage_Fragment : DkStage_Vertex), "uniforms at the number of another stage's");
   CHECK(!(b[0].addr % DK_UNIFORM_BUF_ALIGNMENT) && b[0].size && b[0].size <= DK_UNIFORM_BUF_MAX_SIZE, "uniforms at %lx",
         (unsigned long)b[0].addr);
   op = record_range(obj, OP_UNIFORM, 5, b[0].addr, b[0].size);
   op->u.range.id = first & 1;
   op->u.range.stage = stage;
}
void dkCmdBufBindImageDescriptorSet(DkCmdBuf obj, DkGpuAddr addr, uint32_t count)
{
   CHECK(!(addr % DK_IMAGE_DESCRIPTOR_ALIGNMENT) && count, "image descriptors at %lx", (unsigned long)addr);
   record_range(obj, OP_IMAGES, 8, addr, count);
}
void dkCmdBufBindSamplerDescriptorSet(DkCmdBuf obj, DkGpuAddr addr, uint32_t count)
{
   CHECK(!(addr % DK_SAMPLER_DESCRIPTOR_ALIGNMENT) && count, "sampler descriptors at %lx", (unsigned long)addr);
   record_range(obj, OP_SAMPLERS, 8, addr, count);
}
void dkCmdBufBindTextures(DkCmdBuf obj, DkStage stage, uint32_t first, DkResHandle const h[], uint32_t count)
{
   CHECK(stage == DkStage_Fragment && first == 0 && count == 1, "textures this stand-in has not");
   record(obj, OP_TEXTURE, 4)->u.texture.handle = h[0];
}
void dkCmdBufBindRasterizerState(DkCmdBuf obj, DkRasterizerState const *s) { record(obj, OP_RASTER, 15)->u.raster = *s; }
void dkCmdBufBindColorState(DkCmdBuf obj, DkColorState const *s) { record(obj, OP_COLOR, 5)->u.color_state = *s; }
void dkCmdBufBindColorWriteState(DkCmdBuf obj, DkColorWriteState const *s) { record(obj, OP_WRITES, 2)->u.writes = s->masks; }
void dkCmdBufBindBlendStates(DkCmdBuf obj, uint32_t first, DkBlendState const s[], uint32_t count)
{
   CHECK(first == 0 && count == 1, "blending this stand-in has not");
   record(obj, OP_BLEND, 7)->u.blend = s[0];
}
void dkCmdBufBindDepthStencilState(DkCmdBuf obj, DkDepthStencilState const *s) { record(obj, OP_DEPTH, 3)->u.ds = *s; }
void dkCmdBufSetStencil(DkCmdBuf obj, DkFace face, uint8_t mask, uint8_t ref, uint8_t func)
{
   op_t *op = record(obj, OP_STENCIL, 6);
   CHECK(face == DkFace_FrontAndBack, "a stencil this stand-in has not");
   op->u.stencil.mask = mask;
   op->u.stencil.ref = ref;
   op->u.stencil.func = func;
}
void dkCmdBufPushConstants(DkCmdBuf obj, DkGpuAddr addr, uint32_t whole, uint32_t offset, uint32_t size, const void *data)
{
   op_t *op = record(obj, OP_PUSH, 7 + size / 4);
   CHECK(!(addr % DK_UNIFORM_BUF_ALIGNMENT) && !(whole % DK_UNIFORM_BUF_ALIGNMENT) && whole <= DK_UNIFORM_BUF_MAX_SIZE,
         "constants for %u bytes at %lx", whole, (unsigned long)addr);
   CHECK(!(offset % 4) && !(size % 4) && offset + size <= whole && size <= sizeof(op->u.push.data), "%u bytes of constants at %u", size, offset);
   op->u.push.addr = addr + offset;
   op->u.push.size = size;
   memcpy(op->u.push.data, data, size);
}
void dkCmdBufCopyBufferToImage(DkCmdBuf obj, DkCopyBuf const *src, DkImageView const *view, DkImageRect const *r, uint32_t flags)
{
   op_t *op = record(obj, OP_COPY, 28);
   image_t im = image_of(view->pImage);
   uint32_t w = im.l.width >> view->mipLevelOffset, h = im.l.height >> view->mipLevelOffset;
   w = w ? w : 1;
   h = h ? h : 1;
   CHECK(!flags && !src->rowLength && !src->imageHeight, "a copy this stand-in has not");
   CHECK(view->mipLevelOffset < im.l.levels, "a copy into a level there is not");
   CHECK(r->width && r->height && r->depth == 1 && !r->z && r->x + r->width <= w && r->y + r->height <= h,
         "a copy of %ux%u at %u, %u of an image of %ux%u", r->width, r->height, r->x, r->y, w, h);
   op->u.copy.from = src->addr;
   op->u.copy.to = im;
   op->u.copy.level = view->mipLevelOffset;
   op->u.copy.x = r->x;
   op->u.copy.y = r->y;
   op->u.copy.w = r->width;
   op->u.copy.h = r->height;
   model_copies++;
   copies_open = true;
}
void dkCmdBufBarrier(DkCmdBuf obj, DkBarrier mode, uint32_t flags)
{
   op_t *op = record(obj, OP_BARRIER, 12);
   op->u.barrier.mode = mode;
   op->u.barrier.flags = flags;
   if (mode == DkBarrier_Full)
   {
      obj->list->entries += 2;
      copies_open = false;
   }
}
void dkCmdBufDrawIndexed(DkCmdBuf obj, DkPrimitive prim, uint32_t count, uint32_t instances, uint32_t first, int32_t base, uint32_t instance)
{
   op_t *op = record(obj, OP_DRAW, 8);
   CHECK(prim == DkPrimitive_Triangles && instances == 1 && !base && !instance, "a draw this stand-in has not");
   op->u.draw.count = count;
   op->u.draw.first = first;
   op->u.draw.instances = 1;
   op->u.draw.indexed = true;
}
void dkCmdBufDraw(DkCmdBuf obj, DkPrimitive prim, uint32_t count, uint32_t instances, uint32_t first, uint32_t instance)
{
   op_t *op = record(obj, OP_DRAW, 7);
   CHECK(prim == DkPrimitive_Triangles && instances && !first && !instance, "a draw this stand-in has not");
   op->u.draw.count = count;
   op->u.draw.instances = instances;
}

/* --- the queue --- */

static uint32_t sum(uint32_t s, const void *data, size_t size)
{
   const uint32_t *w = (const uint32_t *)data;
   size_t i;
   for (i = 0; i < size / 4; i++)
      s = (s ^ w[i]) * 16777619u;
   return s;
}

/* The vertices @op draws, lowest to highest, and a sum of them and of its
 * indices: what they are when they are submitted they are to be when they
 * are drawn */
static uint32_t draw_sum(const bound_t *b, const op_t *op, uint64_t serial, const uint32_t **indices)
{
   const uint32_t *idx = NULL;
   uint32_t low = ~0u, high = 0, i, s = 2166136261u;
   if (!op->u.draw.count)
      return 0;
   if (op->u.draw.indexed)
   {
      idx = (const uint32_t *)gpu_read(b->indices.u.range.addr + (DkGpuAddr)op->u.draw.first * 4,
            (uint64_t)op->u.draw.count * 4, serial, "indices");
      if (!idx)
         return 0;
      s = sum(s, idx, op->u.draw.count * 4);
   }
   else
   {
      low = 0;
      high = op->u.draw.count - 1;
   }
   if (indices)
      *indices = idx;
   for (i = 0; idx && i < op->u.draw.count; i++)
   {
      if (idx[i] < low) low = idx[i];
      if (idx[i] > high) high = idx[i];
   }
   for (i = 0; i < b->stride.u.stride.n; i++)
   {
      const DkVtxBufferState *state = &b->stride.u.stride.b[i];
      const DkBufExtents *from = &b->vertices.u.vertices.b[i];
      uint32_t least = state->divisor ? 0 : low, most = state->divisor ? op->u.draw.instances - 1 : high;
      const unsigned char *v;
      CHECK(state->divisor <= 1, "a divisor this stand-in has not");
      CHECK((uint64_t)(most + 1) * state->stride <= from->size, "a vertex past the end of the buffer");
      v = (const unsigned char *)gpu_read(from->addr + (DkGpuAddr)least * state->stride,
            (uint64_t)(most - least + 1) * state->stride, serial, "vertices");
      if (!v)
         return 0;
      s = sum(s, v, (size_t)(most - least + 1) * state->stride);
   }
   return s;
}

/* What @op leaves bound; false when it is something to do instead */
static bool bind(bound_t *b, const op_t *op)
{
   switch (op->type)
   {
#define BIND(type, field, flag) case type: b->field = *op; b->flag = true; return true;
      BIND(OP_TARGETS, targets, has_targets)
      BIND(OP_VIEWPORT, viewport, has_viewport)
      BIND(OP_SCISSOR, scissor, has_scissor)
      BIND(OP_ATTRIBS, attribs, has_attribs)
      BIND(OP_VERTICES, vertices, has_vertices)
      BIND(OP_INDICES, indices, has_indices)
      BIND(OP_IMAGES, images, has_images)
      BIND(OP_SAMPLERS, samplers, has_samplers)
      BIND(OP_TEXTURE, texture, has_texture)
      BIND(OP_RASTER, raster, has_raster)
      BIND(OP_COLOR, color, has_color)
      BIND(OP_WRITES, writes, has_writes)
      BIND(OP_BLEND, blend, has_blend)
      BIND(OP_DEPTH, ds, has_ds)
      BIND(OP_STENCIL, stencil, has_stencil)
      BIND(OP_STRIDE, stride, has_stride)
#undef BIND
      case OP_SHADERS: b->shader = op->u.shader; b->has_shaders = true; return true;
      case OP_UNIFORM: b->uniforms[op->u.range.id] = *op; b->has_uniform[op->u.range.id] = true; return true;
      default: break;
   }
   return false;
}

static bool bound_all(const bound_t *b)
{
   return b->has_targets && b->has_viewport && b->has_scissor && b->has_shaders && b->has_attribs && b->has_stride
      && b->has_vertices && b->vertices.u.vertices.n >= b->stride.u.stride.n && b->has_images && b->has_samplers && b->has_texture && b->has_raster
      && b->has_color && b->has_writes && b->has_blend && b->has_ds && b->has_stencil && b->has_uniform[0] && b->has_uniform[1];
}

/* The image and sampler a draw samples with */
static bool texture_of(const bound_t *b, uint64_t serial, descriptor_t *d, sampler_t *s)
{
   uint32_t image = b->texture.u.texture.handle & 0xfffff, sampler = b->texture.u.texture.handle >> 20;
   DkGpuAddr at = b->images.u.range.addr + image * sizeof(DkImageDescriptor);
   const void *p, *q;
   if (image >= b->images.u.range.size || sampler >= b->samplers.u.range.size)
   {
      fault("descriptor %u with sampler %u: past the end of a set", image, sampler);
      return false;
   }
   p = gpu_read(at, sizeof(DkImageDescriptor), serial, "a descriptor");
   q = gpu_read(b->samplers.u.range.addr + sampler * sizeof(DkSamplerDescriptor), sizeof(DkSamplerDescriptor), serial, "a sampler");
   if (!p || !q)
      return false;
   memcpy(d, p, sizeof(*d));
   memcpy(s, q, sizeof(*s));
   if (serial)
   {
      DESCRIPTOR_USE(at).addr = at;
      DESCRIPTOR_USE(at).serial = serial;
   }
   if (d->magic != MAGIC_IMAGE || !d->image || !images[d->image].live || s->magic != MAGIC_SAMPLER)
   {
      fault("a draw with a descriptor of nothing");
      return false;
   }
   return true;
}

DkQueue dkQueueCreate(DkQueueMaker const *maker)
{
   CHECK(maker->device == &the_device && device_live && !queue_live, "a queue this stand-in has not");
   CHECK(maker->flags & DkQueueFlags_Graphics, "a queue that does not draw");
   queue_live = true;
   memset(&submitted, 0, sizeof(submitted));
   memset(&running, 0, sizeof(running));
   return &the_queue;
}
bool dkQueueIsInErrorState(DkQueue obj) { (void)obj; return false; }

void dkQueueSubmitCommands(DkQueue obj, DkCmdList cmds)
{
   list_t *l = (list_t *)cmds;
   uint64_t serial = serial_signalled + 1;
   unsigned i;
   CHECK(obj == &the_queue && queue_live, "no such queue");
   if (!l)
      return;
   l->serial = serial;
   for (i = 0; i < l->piece_count; i++)
      if (serial > l->pieces[i].block->last_use)
         l->pieces[i].block->last_use = serial;
   for (i = 0; i < l->count; i++)
   {
      op_t *op = &l->ops[i];
      descriptor_t d;
      sampler_t s;
      unsigned id;
      if (op->type == OP_TARGETS)
      {
         if ((id = image_id(&op->u.targets.color, "a target")) != 0)
         {
            CHECK(!images[id].read, "a picture drawn into with the frontend reading it");
            images[id].last_use = serial;
         }
         if ((id = image_id(&op->u.targets.depth, "a target")) != 0)
            images[id].last_use = serial;
      }
      if (bind(&submitted, op))
         continue;
      if (op->type == OP_COPY)
      {
         const void *from = gpu_read(op->u.copy.from, (uint64_t)op->u.copy.w * op->u.copy.h * 4, serial, "a copy");
         if (from)
            op->u.copy.sum = sum(0, from, (size_t)op->u.copy.w * op->u.copy.h * 4);
         if ((id = image_id(&op->u.copy.to, "a copy")) != 0)
            images[id].last_use = serial;
      }
      else if (op->type == OP_PUSH)
         gpu_read(op->u.push.addr, op->u.push.size, serial, "constants");
      else if (op->type == OP_DRAW)
      {
         if (!bound_all(&submitted) || (op->u.draw.indexed && !submitted.has_indices))
         {
            fault("a draw with something not bound");
            continue;
         }
         gpu_read(submitted.uniforms[0].u.range.addr, submitted.uniforms[0].u.range.size, serial, "uniforms");
         gpu_read(submitted.uniforms[1].u.range.addr, submitted.uniforms[1].u.range.size, serial, "uniforms");
         op->u.draw.sum = draw_sum(&submitted, op, serial, NULL);
         if (texture_of(&submitted, serial, &d, &s))
            images[d.image].last_use = serial;
      }
   }
   l->next = NULL;
   *queued_end = l;
   queued_end = &l->next;
}

void dkQueueSignalFence(DkQueue obj, DkFence *fence, bool flush)
{
   fence_t f;
   (void)obj; (void)flush;
   CHECK(!copies_open, "a fence behind copies with no full barrier: it is the 3D engine's, which does not wait for them");
   memset(&f, 0, sizeof(f));
   f.magic = MAGIC_FENCE;
   f.serial = ++serial_signalled;
   memset(fence, 0, sizeof(*fence));
   memcpy(fence, &f, sizeof(f));
}
void dkQueueFlush(DkQueue obj) { (void)obj; serial_flushed = serial_signalled; }

bool model_fence_flushed(const DkFence *fence)
{
   const fence_t *f = (const fence_t *)fence;
   return f->magic == MAGIC_FENCE && f->serial <= serial_flushed;
}

DkResult dkFenceWait(DkFence *obj, int64_t timeout)
{
   const fence_t *f = (const fence_t *)obj;
   if (f->magic != MAGIC_FENCE || f->serial <= serial_run)
      return DkResult_Success;
   if (!timeout)
      return DkResult_Timeout;
   model_waits++;
   if (f->serial > serial_flushed)
   {
      fault("a wait for commands the queue was not flushed of: it never ends");
      return DkResult_Fail;
   }
   model_run((unsigned)(serial_flushed - f->serial));
   return DkResult_Success;
}

void dkQueueWaitIdle(DkQueue obj)
{
   DkFence f;
   dkQueueSignalFence(obj, &f, true);
   dkQueueFlush(obj);
   model_run(0);
}

void dkQueueDestroy(DkQueue obj)
{
   dkQueueWaitIdle(obj);
   queue_live = false;
}

/* --- the GPU --- */

static GLenum gl_blend(DkBlendFactor f)
{
   switch (f)
   {
      case DkBlendFactor_Zero:        return GL_ZERO;
      case DkBlendFactor_One:         return GL_ONE;
      case DkBlendFactor_SrcColor:    return GL_SRC_COLOR;
      case DkBlendFactor_SrcAlpha:    return GL_SRC_ALPHA;
      case DkBlendFactor_InvSrcAlpha: return GL_ONE_MINUS_SRC_ALPHA;
      default: break;
   }
   fault("a blend factor this stand-in has not");
   return GL_ONE;
}
/* (deko3d's comparisons are Direct3D's, 1 to 8, in OpenGL's order) */
static GLenum gl_compare(DkCompareOp op) { return GL_NEVER + (GLenum)op - DkCompareOp_Never; }
static GLenum gl_stencil(DkStencilOp op)
{
   static const GLenum ops[9] = { 0, GL_KEEP, GL_ZERO, GL_REPLACE, GL_INCR, GL_DECR, GL_INVERT, GL_INCR_WRAP, GL_DECR_WRAP };
   CHECK(op >= DkStencilOp_Keep && op <= DkStencilOp_DecrWrap, "a stencil operation there is not");
   return ops[op];
}

static void target_bind(const bound_t *b)
{
   const image_t *c = &b->targets.u.targets.color, *d = &b->targets.u.targets.depth;
   glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
   gl_NamedFramebufferTexture(framebuffer, GL_COLOR_ATTACHMENT0, images[c->id].texture, 0);
   gl_NamedFramebufferTexture(framebuffer, GL_DEPTH_STENCIL_ATTACHMENT, images[d->id].texture, 0);
   glEnable(GL_SCISSOR_TEST);
   glScissor((GLint)b->scissor.u.scissor.x, (GLint)b->scissor.u.scissor.y, (GLsizei)b->scissor.u.scissor.width,
         (GLsizei)b->scissor.u.scissor.height);
}

static void run_draw(const bound_t *b, const op_t *op)
{
   const DkDepthStencilState *ds = &b->ds.u.ds;
   const DkBlendState *blend = &b->blend.u.blend;
   const DkViewport *vp = &b->viewport.u.viewport;
   static GLuint sampler;
   const uint32_t *indices;
   descriptor_t d;
   sampler_t s;
   unsigned i;
   if (!bound_all(b) || (op->u.draw.indexed && !b->has_indices) || !texture_of(b, 0, &d, &s))
      return;
   CHECK(draw_sum(b, op, 0, &indices) == op->u.draw.sum, "vertices or indices written over with the GPU yet to draw them");
   CHECK(images[d.image].copied != invalidations + 1, "a texture sampled with no full barrier after the copy into it");
   images[d.image].drawn = barriers + 1;
   if (b->shader >= MAX_SHADERS)
      return;
   if (!programs[b->shader])
      programs[b->shader] = program_make(b->shader);
   target_bind(b);
   glUseProgram(programs[b->shader]);
   glViewport((GLint)vp->x, (GLint)vp->y, (GLsizei)vp->width, (GLsizei)vp->height);
   glViewportIndexedf(0, vp->x, vp->y, vp->width, vp->height);
   glDepthRange(vp->near, vp->far);
   for (i = 0; i < 2; i++)
   {
      const void *u = gpu_read(b->uniforms[i].u.range.addr, b->uniforms[i].u.range.size, 0, "uniforms");
      glBindBufferBase(GL_UNIFORM_BUFFER, i, uniform_buffers[i]);
      glBufferData(GL_UNIFORM_BUFFER, (GLsizeiptr)b->uniforms[i].u.range.size, u, GL_STREAM_DRAW);
   }
   gl_BindTextureUnit(0, images[d.image].texture);
   if (!sampler)
      gl_CreateSamplers(1, &sampler);
   {
      GLenum linear = s.min == DkFilter_Linear;
      CHECK(!s.wrap[0] && !s.wrap[1], "a sampler this stand-in has not");
      glSamplerParameteri(sampler, GL_TEXTURE_MIN_FILTER, s.mip == DkMipFilter_None ? (linear ? GL_LINEAR : GL_NEAREST)
            : s.mip == DkMipFilter_Nearest ? (linear ? GL_LINEAR_MIPMAP_NEAREST : GL_NEAREST_MIPMAP_NEAREST)
            : (linear ? GL_LINEAR_MIPMAP_LINEAR : GL_NEAREST_MIPMAP_LINEAR));
      glSamplerParameteri(sampler, GL_TEXTURE_MAG_FILTER, s.mag == DkFilter_Linear ? GL_LINEAR : GL_NEAREST);
      glBindSampler(0, sampler);
   }
   glBindBuffer(GL_ARRAY_BUFFER, 0);
   glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
   for (i = b->attribs.u.attribs.n; i < 8; i++)
      glDisableVertexAttribArray(i);
   for (i = 0; i < b->attribs.u.attribs.n; i++)
   {
      const DkVtxAttribState *a = &b->attribs.u.attribs.a[i];
      unsigned buffer = a->bufferId < b->stride.u.stride.n ? a->bufferId : 0;
      const DkBufExtents *from = &b->vertices.u.vertices.b[buffer];
      const unsigned char *base = (const unsigned char *)gpu_read(from->addr, from->size, 0, "vertices");
      GLint n = a->size == DkVtxAttribSize_3x32 ? 3 : a->size == DkVtxAttribSize_2x32 ? 2 : 4;
      CHECK(!a->isFixed && !a->isBgra && a->bufferId < b->stride.u.stride.n && (a->size == DkVtxAttribSize_4x8) == (a->type == DkVtxAttribType_Unorm)
            && (a->type == DkVtxAttribType_Unorm || a->type == DkVtxAttribType_Float), "an attribute this stand-in has not");
      glEnableVertexAttribArray(i);
      glVertexAttribPointer(i, n, a->type == DkVtxAttribType_Float ? GL_FLOAT : GL_UNSIGNED_BYTE,
            a->type == DkVtxAttribType_Unorm, (GLsizei)b->stride.u.stride.b[buffer].stride, base + a->offset);
      gl_VertexAttribDivisor(i, b->stride.u.stride.b[buffer].divisor);
   }
   if (b->raster.u.raster.cullMode == DkFace_None)
      glDisable(GL_CULL_FACE);
   else
   {
      glEnable(GL_CULL_FACE);
      glCullFace(b->raster.u.raster.cullMode == DkFace_Front ? GL_FRONT : b->raster.u.raster.cullMode == DkFace_Back
            ? GL_BACK : GL_FRONT_AND_BACK);
   }
   glFrontFace(b->raster.u.raster.frontFace == DkFrontFace_CCW ? GL_CCW : GL_CW);
   if (b->color.u.color_state.blendEnableMask & 1)
      glEnable(GL_BLEND);
   else
      glDisable(GL_BLEND);
   CHECK(blend->colorBlendOp == DkBlendOp_Add && blend->alphaBlendOp == DkBlendOp_Add
         && b->color.u.color_state.logicOp == DkLogicOp_Copy && b->color.u.color_state.alphaCompareOp == DkCompareOp_Always,
         "blending this stand-in has not");
   glBlendFuncSeparate(gl_blend(blend->srcColorBlendFactor), gl_blend(blend->dstColorBlendFactor),
         gl_blend(blend->srcAlphaBlendFactor), gl_blend(blend->dstColorBlendFactor));
   glColorMask(b->writes.u.writes & 1, (b->writes.u.writes >> 1) & 1, (b->writes.u.writes >> 2) & 1, (b->writes.u.writes >> 3) & 1);
   if (ds->depthTestEnable)
      glEnable(GL_DEPTH_TEST);
   else
      glDisable(GL_DEPTH_TEST);
   glDepthMask(ds->depthWriteEnable);
   glDepthFunc(gl_compare(ds->depthCompareOp));
   if (ds->stencilTestEnable)
      glEnable(GL_STENCIL_TEST);
   else
      glDisable(GL_STENCIL_TEST);
   glStencilMask(b->stencil.u.stencil.mask);
   glStencilFuncSeparate(GL_FRONT, gl_compare(ds->stencilFrontCompareOp), b->stencil.u.stencil.ref, b->stencil.u.stencil.func);
   glStencilFuncSeparate(GL_BACK, gl_compare(ds->stencilBackCompareOp), b->stencil.u.stencil.ref, b->stencil.u.stencil.func);
   glStencilOpSeparate(GL_FRONT, gl_stencil(ds->stencilFrontFailOp), gl_stencil(ds->stencilFrontDepthFailOp),
         gl_stencil(ds->stencilFrontPassOp));
   glStencilOpSeparate(GL_BACK, gl_stencil(ds->stencilBackFailOp), gl_stencil(ds->stencilBackDepthFailOp),
         gl_stencil(ds->stencilBackPassOp));
   if (op->u.draw.indexed)
      glDrawElements(GL_TRIANGLES, (GLsizei)op->u.draw.count, GL_UNSIGNED_INT, indices);
   else
      gl_DrawArraysInstanced(GL_TRIANGLES, 0, (GLsizei)op->u.draw.count, (GLsizei)op->u.draw.instances);
   fault_gl("a draw");
   model_draws++;
}

static void run_op(bound_t *b, const op_t *op)
{
   unsigned id;
   if (bind(b, op))
      return;
   switch (op->type)
   {
      case OP_CLEAR_COLOR:
         if (!b->has_targets || !b->has_scissor)
            break;
         target_bind(b);
         glColorMask(op->u.color.mask & 1, (op->u.color.mask >> 1) & 1, (op->u.color.mask >> 2) & 1, (op->u.color.mask >> 3) & 1);
         glClearColor(op->u.color.value[0], op->u.color.value[1], op->u.color.value[2], op->u.color.value[3]);
         glClear(GL_COLOR_BUFFER_BIT);
         break;
      case OP_CLEAR_DEPTH:
         if (!b->has_targets || !b->has_scissor)
            break;
         target_bind(b);
         glDepthMask(GL_TRUE);
         glStencilMask(op->u.depth.mask);
         glClearDepth(op->u.depth.value);
         glClearStencil(op->u.depth.stencil);
         glClear((op->u.depth.depth ? GL_DEPTH_BUFFER_BIT : 0) | (op->u.depth.mask ? GL_STENCIL_BUFFER_BIT : 0));
         break;
      case OP_PUSH:
      {
         void *to = gpu_read(op->u.push.addr, op->u.push.size, 0, "constants");
         if (to)
            memcpy(to, op->u.push.data, op->u.push.size);
         break;
      }
      case OP_BARRIER:
         /* (the copy engine and the 3D engine wait for each other at a
          * full one alone) */
         if (op->u.barrier.mode == DkBarrier_Full)
         {
            barriers++;
            if (op->u.barrier.flags & DkInvalidateFlags_Image)
               invalidations++;
         }
         break;
      case OP_COPY:
      {
         const void *from = gpu_read(op->u.copy.from, (uint64_t)op->u.copy.w * op->u.copy.h * 4, 0, "a copy");
         id = image_id(&op->u.copy.to, "a copy");
         if (!from || !id)
            break;
         CHECK(sum(0, from, (size_t)op->u.copy.w * op->u.copy.h * 4) == op->u.copy.sum, "texels written over with the GPU yet to copy them");
         CHECK(images[id].drawn != barriers + 1, "a texture copied into with no full barrier after the draws with it");
         images[id].copied = invalidations + 1;
         glBindBuffer(GL_PIXEL_UNPACK_BUFFER, 0);
         gl_TextureSubImage2D(images[id].texture, (GLint)op->u.copy.level, (GLint)op->u.copy.x, (GLint)op->u.copy.y,
               (GLsizei)op->u.copy.w, (GLsizei)op->u.copy.h, GL_RGBA, GL_UNSIGNED_BYTE, from);
         fault_gl("a copy");
         break;
      }
      case OP_DRAW:
         run_draw(b, op);
         break;
      default:
         break;
   }
}

void model_run(unsigned behind)
{
   uint64_t to = serial_flushed > behind ? serial_flushed - behind : 0;
   while (queued && queued->serial <= to)
   {
      list_t *l = queued;
      unsigned i;
      for (i = 0; i < l->count; i++)
         run_op(&running, &l->ops[i]);
      queued = l->next;
      if (!queued)
         queued_end = &queued;
      list_free(l);
   }
   if (to > serial_run)
      serial_run = to;
}

/* --- the frontend's part --- */

void model_reads(const DkImage *image, bool on)
{
   image_t im = image_of(image);
   if (im.id && im.id < image_top && images[im.id].live)
      images[im.id].read = on;
}

void model_holds(const DkImage *image)
{
   unsigned i, id = 0;
   for (i = 1; i < image_top; i++)
      images[i].held = false;
   if (image)
   {
      image_t im = image_of(image);
      id = image_id(&im, "the picture");
      CHECK(im.l.flags & DkImageFlags_Usage2DEngine, "a picture not made for the 2D engine, which the frontend copies it with");
      images[id].held = id != 0;
   }
}

void model_read_back(const DkImage *image, void *rgba)
{
   image_t im = image_of(image);
   unsigned id = image_id(&im, "the picture");
   glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
   if (id)
      gl_GetTextureImage(images[id].texture, 0, GL_RGBA, GL_UNSIGNED_BYTE, (GLsizei)(im.l.width * im.l.height * 4), rgba);
   fault_gl("the picture");
}
