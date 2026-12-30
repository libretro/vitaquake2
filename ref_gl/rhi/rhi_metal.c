/*
 * ref_gl's batches on Metal, for macOS, iOS and tvOS, through libretro's
 * Metal interface: on the frontend's device and command queue.
 *
 * Metal has no C interface. This sends its objects their messages through
 * the Objective-C runtime (objc_msgSend, called as each method's own
 * prototype; no message here returns a structure) and links to that alone.
 * The shaders are AIR (shaders/q2_air.inc, a library each, written by
 * tools/shadergen): there is no Metal shading language and nothing is
 * compiled. Every pipeline, depth and sampler state is made at context
 * reset.
 *
 * Nothing waits for the GPU, ever. What the CPU writes for a frame -
 * vertices, indices, constants - is a slot's, and a slot is written again
 * only when the command buffer of its last frame says it has completed,
 * which is asked (-status) and never waited for: with none free the frame
 * is run and not drawn, its textures going up all the same. The picture is
 * one of a ring of textures: the frontend draws from it on the queue the
 * frame was drawn on, where work runs in the order it was committed, so
 * there is no fence - a picture is drawn into again when the frontend's
 * sync index says its frames with it are committed (target_pick). It is
 * handed over as it is, with no copy.
 *
 * A frame is one render pass, so that a tile GPU loads and stores its
 * colour once and keeps the depth and stencil in tile memory alone
 * (memoryless, where the GPU has that): what ref_gl clears in the middle
 * is a triangle drawn over it, and the textures a frame changes go up in
 * a command buffer of their own, committed before the frame's. A texture
 * changed after the frame has drawn with it is not changed where it is -
 * the pass would have to end for that: the frame goes on with one that is
 * a copy of it (texture_fresh), and what it was is used again when the
 * GPU is done with it.
 *
 * Command buffers keep what they use, so what is retired is released at
 * once.
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 */
#ifdef HAVE_METAL

#include <stdlib.h>
#include <string.h>

#include <TargetConditionals.h>
#include <objc/message.h>
#include <objc/runtime.h>

#include "rhi.h"

#include <libretro_metal.h>

#include "shaders/q2_air.inc"

/* dispatch_data_create, of libdispatch.  Its header has this only where
 * the compiler has blocks, and with types of its own, and others of the
 * system's may include it: here it has another name.  Without a
 * destructor the data is copied. */
#define RHI_MTL_STR2(s) #s
#define RHI_MTL_STR(s)  RHI_MTL_STR2(s)
extern id rhi_mtl_data_create(const void *buffer, size_t size, void *queue,
      void *destructor)
      __asm__(RHI_MTL_STR(__USER_LABEL_PREFIX__) "dispatch_data_create");

typedef unsigned long mtl_uint; /* NSUInteger */

/* From Metal's headers */
#define MTL_FORMAT_RGBA8          70
#define MTL_FORMAT_DEPTH_STENCIL  260 /* Depth32Float_Stencil8 */
#define MTL_STORAGE_SHARED        0
#define MTL_STORAGE_PRIVATE       2
#define MTL_STORAGE_MEMORYLESS    3
#define MTL_RESOURCE_STORAGE(m)   ((mtl_uint)(m) << 4)
#define MTL_USAGE_SHADER_READ     1
#define MTL_USAGE_RENDER_TARGET   4
#define MTL_VERTEX_UCHAR4_NORM    9
#define MTL_VERTEX_FLOAT2         29
#define MTL_VERTEX_FLOAT3         30
#define MTL_STEP_PER_INSTANCE     2
#define MTL_BLEND_ZERO            0
#define MTL_BLEND_ONE             1
#define MTL_BLEND_SRC_COLOR       2
#define MTL_BLEND_SRC_ALPHA       4
#define MTL_BLEND_INV_SRC_ALPHA   5
#define MTL_COMPARE_EQUAL         2
#define MTL_COMPARE_LESS_EQUAL    3
#define MTL_COMPARE_ALWAYS        7
#define MTL_STENCIL_KEEP          0
#define MTL_STENCIL_REPLACE       2
#define MTL_STENCIL_INCR_CLAMP    3
#define MTL_FILTER_LINEAR         1
#define MTL_MIP_NEAREST           1
#define MTL_MIP_LINEAR            2
#define MTL_ADDRESS_REPEAT        2
#define MTL_PRIMITIVE_TRIANGLE    3
#define MTL_INDEX_UINT32          1
#define MTL_WINDING_COUNTER       1
#define MTL_LOAD_CLEAR            2
#define MTL_STORE_DONT_CARE       0
#define MTL_STORE                 1
#define MTL_STATUS_COMPLETED      4
#define MTL_GPU_FAMILY_APPLE1     1001

typedef struct { mtl_uint width, height, depth; } mtl_size_t;
typedef struct { mtl_uint x, y, z; } mtl_origin_t;
typedef struct { double red, green, blue, alpha; } mtl_color_t;
typedef struct { double x, y, width, height, znear, zfar; } mtl_viewport_t;
typedef struct { mtl_uint x, y, width, height; } mtl_scissor_t;

/* Where the shaders have their arguments (tools/shadergen/air_gen.c): a
 * vertex function's streams from 0, its constants after the five a model
 * has; the fragment function's constants, texture and sampler at 0. Of a
 * model's five the function reads three: the last two are the poses of
 * the frame before, which only motion vectors want. */
#define MTL_VERTEX_CONSTANTS 5
#define MTL_MODEL_STREAMS    3

#define MTL_SLOTS        8
#define MTL_TARGETS      8
#define MTL_CHUNKS       256
#define MTL_SPARES       64
#define CONSTANT_STRIDE  256
/* the rows a vertex shader reads: five strides at most */
#define CONSTANT_RANGE   ((RHI_CONSTANT_FLOATS + RHI_MORE_ROWS * 4) * sizeof(float))
#define STAGING_CHUNK    (4u << 20)
#define DEPTH_TEST_WRITE (RHI_KEY_DEPTH_TEST | RHI_KEY_DEPTH_WRITE)

typedef struct mtl_texture
{
   id texture;
   unsigned width, height, levels;
   unsigned drawn; /* the frame that last drew with it */
   bool warmed;    /* part of it was changed once: there are spares of its size */
} mtl_texture;

/* A texture a frame left for a copy of it, to be the copy the next time:
 * free when the frame that drew with it is off the GPU */
typedef struct mtl_spare
{
   id texture, flown;
   unsigned width, height, levels;
} mtl_spare;

/* Memory textures' pixels are written into on their way up: free when the
 * command buffer that read it has completed */
typedef struct mtl_chunk
{
   id buffer, flown;
   unsigned char *mapped;
   mtl_uint capacity, used;
   bool filling;
} mtl_chunk;

/* What one frame is recorded with */
typedef struct mtl_slot
{
   id vertices, indices, constants;
   void *vertex_map, *index_map;
   unsigned char *constant_map;
   id flown; /* the command buffer of its last frame, kept */
} mtl_slot;

/* A picture: given is the turn it was handed over in, taken the one in
 * which another took its place */
typedef struct mtl_target
{
   id color;
   unsigned width, height;
   unsigned given, taken, order;
   bool lent;
} mtl_target;

static struct
{
   const struct retro_hw_render_interface_metal *iface;
   retro_environment_t env;
   retro_log_printf_t log;
   id device, queue;
   bool tiled; /* an Apple GPU: memory is the CPU's too, and tiles have their own */
   /* [shader][blend], and the two a clear is drawn with: with and without
    * the colour */
   id pipelines[RHI_SHADER_COUNT][4], clear_pipelines[2];
   /* [depth test | depth write | stencil], and a clear's: [depth | stencil] */
   id depth_states[8], clear_states[4];
   id samplers[RHI_SAMPLER_COUNT];
   mtl_texture textures[RHI_MAX_TEXTURES];
   mtl_spare spares[MTL_SPARES];
   mtl_chunk chunks[MTL_CHUNKS];
   unsigned chunk_count;
   mtl_slot slots[MTL_SLOTS];
   mtl_target targets[MTL_TARGETS];
   unsigned slot_count, target_count, next;
   unsigned indices, index, turn, order;
   int shown; /* the target handed over last */
   id depth;
   unsigned depth_width, depth_height;
   /* where a frame with no slot writes what will not be drawn */
   void *scratch;
   /* the level's geometry: its vertices, then its indices */
   id fixed, fixed_staging;
   mtl_uint fixed_vertex_bytes, fixed_index_bytes;
   /* the frame */
   id uploads, blit, commands, pass;
   mtl_slot *cur;
   int target;
   bool open, drawing;
   unsigned frame, width, height, draws;
   id bound_pipeline, bound_state, bound_texture, bound_sampler;
   unsigned bound_cull;
   mtl_viewport_t bound_viewport;
   mtl_scissor_t bound_scissor;
   bool bound_area; /* whether the pass has been given the two at all */
   int bound_vertices;
   /* what every draw sends */
   SEL set_pipeline, set_state, set_viewport, set_scissor, set_cull, set_vertex_buffer, set_vertex_offset,
       set_fragment_offset, set_fragment_texture, set_fragment_sampler, draw_indexed, draw_instanced, status;
   /* how much went on: said when the context goes (RHITEST_VERBOSE) */
   unsigned long copies, fresh, made, undrawn;
} mtl;

/* --- messages, by what they take and return --- */

/* objc_msgSend() goes on to the method with the arguments as they are: it
 * has to be called as what the method is, never as what it is declared. */
static void (*mtl_message)(void) = (void (*)(void))objc_msgSend;

#define MTL_SEL(name) sel_registerName(name)

static id mtl_send(id object, const char *name)
{
   return ((id (*)(id, SEL))mtl_message)(object, MTL_SEL(name));
}

static id mtl_send_uint(id object, const char *name, mtl_uint value)
{
   return ((id (*)(id, SEL, mtl_uint))mtl_message)(object, MTL_SEL(name), value);
}

static id mtl_send_id(id object, const char *name, id value)
{
   return ((id (*)(id, SEL, id))mtl_message)(object, MTL_SEL(name), value);
}

static void mtl_set(id object, const char *name, mtl_uint value)
{
   ((void (*)(id, SEL, mtl_uint))mtl_message)(object, MTL_SEL(name), value);
}

static void mtl_set_u32(id object, const char *name, uint32_t value)
{
   ((void (*)(id, SEL, uint32_t))mtl_message)(object, MTL_SEL(name), value);
}

static void mtl_set_bool(id object, const char *name, bool value)
{
   ((void (*)(id, SEL, BOOL))mtl_message)(object, MTL_SEL(name), value ? 1 : 0);
}

static void mtl_set_id(id object, const char *name, id value)
{
   ((void (*)(id, SEL, id))mtl_message)(object, MTL_SEL(name), value);
}

static void mtl_buffer_at(id object, SEL sel, id buffer, mtl_uint offset, mtl_uint index)
{
   ((void (*)(id, SEL, id, mtl_uint, mtl_uint))mtl_message)(object, sel, buffer, offset, index);
}

static void mtl_offset_at(id object, SEL sel, mtl_uint offset, mtl_uint index)
{
   ((void (*)(id, SEL, mtl_uint, mtl_uint))mtl_message)(object, sel, offset, index);
}

static void mtl_id_at(id object, SEL sel, id value, mtl_uint index)
{
   ((void (*)(id, SEL, id, mtl_uint))mtl_message)(object, sel, value, index);
}

/* the caller's to release */
static id mtl_new(const char *name)
{
   return mtl_send((id)objc_getClass(name), "new");
}

static id mtl_retain(id object)
{
   return object ? mtl_send(object, "retain") : NULL;
}

static void mtl_release(id *object)
{
   if (*object)
      mtl_send(*object, "release");
   *object = NULL;
}

/* What the calls hand out without a reference goes with this. Every call
 * here that makes an object has one of its own, drained before it returns:
 * none is left standing for the frontend's own to be drained around. So
 * what a frame keeps from call to call - its command buffers and their
 * encoders - it retains. Setting state, drawing and copying make nothing. */
static id mtl_pool_new(void)
{
   return mtl_new("NSAutoreleasePool");
}

static void mtl_pool_drain(id pool)
{
   mtl_send(pool, "drain");
}

/* Whether the GPU is done with command buffer @flown, which is let go of
 * then. Asked, never waited for. */
static bool mtl_done(id *flown)
{
   if (!*flown)
      return true;
   if (((mtl_uint (*)(id, SEL))mtl_message)(*flown, mtl.status) < MTL_STATUS_COMPLETED)
      return false;
   mtl_release(flown);
   return true;
}

static void mtl_log_error(const char *what, id error)
{
   id text = error ? mtl_send(error, "localizedDescription") : NULL;
   if (mtl.log)
      mtl.log(RETRO_LOG_ERROR, "[metal] %s: %s\n", what,
            text ? (const char *)mtl_send(text, "UTF8String") : "no reason given");
}

/* --- buffers and textures --- */

static id buffer_make(mtl_uint size, mtl_uint storage)
{
   id pool = mtl_pool_new();
   id buffer = ((id (*)(id, SEL, mtl_uint, mtl_uint))mtl_message)(mtl.device,
         MTL_SEL("newBufferWithLength:options:"), size, MTL_RESOURCE_STORAGE(storage));
   mtl_pool_drain(pool);
   return buffer;
}

static id texture_make(mtl_uint format, unsigned width, unsigned height, unsigned levels, mtl_uint storage, mtl_uint usage)
{
   id texture, pool = mtl_pool_new();
   id desc = mtl_new("MTLTextureDescriptor");
   mtl_set(desc, "setPixelFormat:", format);
   mtl_set(desc, "setWidth:", width);
   mtl_set(desc, "setHeight:", height);
   mtl_set(desc, "setMipmapLevelCount:", levels);
   mtl_set(desc, "setStorageMode:", storage);
   mtl_set(desc, "setUsage:", usage);
   texture = mtl_send_id(mtl.device, "newTextureWithDescriptor:", desc);
   mtl_release(&desc);
   mtl_pool_drain(pool);
   mtl.made++;
   return texture;
}

/* --- pipeline states: all of them, at context reset --- */

static id function_make(const unsigned char *air, size_t size, const char *name)
{
   id error = NULL, function = NULL;
   /* (the library is read from where the core has it) */
   id data = rhi_mtl_data_create(air, size, NULL, NULL);
   id lib = ((id (*)(id, SEL, id, id *))mtl_message)(mtl.device, MTL_SEL("newLibraryWithData:error:"), data, &error);
   mtl_release(&data);
   if (!lib)
   {
      mtl_log_error(name, error);
      return NULL;
   }
   function = mtl_send_id(lib, "newFunctionWithName:",
         ((id (*)(id, SEL, const char *))mtl_message)((id)objc_getClass("NSString"), MTL_SEL("stringWithUTF8String:"), name));
   mtl_release(&lib);
   if (!function && mtl.log)
      mtl.log(RETRO_LOG_ERROR, "[metal] no function %s in its library\n", name);
   return function;
}

static void attribute_set(id desc, unsigned location, mtl_uint format, mtl_uint offset, mtl_uint buffer)
{
   id a = mtl_send_uint(mtl_send(desc, "attributes"), "objectAtIndexedSubscript:", location);
   mtl_set(a, "setFormat:", format);
   mtl_set(a, "setOffset:", offset);
   mtl_set(a, "setBufferIndex:", buffer);
}

static void layout_set(id desc, unsigned buffer, mtl_uint stride, bool instances)
{
   id l = mtl_send_uint(mtl_send(desc, "layouts"), "objectAtIndexedSubscript:", buffer);
   mtl_set(l, "setStride:", stride);
   if (instances)
      mtl_set(l, "setStepFunction:", MTL_STEP_PER_INSTANCE);
}

/* What each vertex function's attributes are and where: the order its
 * inputs have in tools/shadergen (vertex_ir.c; a frame's own vertices:
 * position, colour, texture coordinate) */
static id layout_make(unsigned shader)
{
   id desc = mtl_send((id)objc_getClass("MTLVertexDescriptor"), "vertexDescriptor");
   unsigned i;
   switch (shader)
   {
      case RHI_SHADER_BASE:
         attribute_set(desc, 0, MTL_VERTEX_FLOAT3, offsetof(rhi_vertex_t, x), 0);
         attribute_set(desc, 1, MTL_VERTEX_UCHAR4_NORM, offsetof(rhi_vertex_t, color), 0);
         attribute_set(desc, 2, MTL_VERTEX_FLOAT2, offsetof(rhi_vertex_t, u), 0);
         layout_set(desc, 0, sizeof(rhi_vertex_t), false);
         break;
      case RHI_SHADER_WARP:
         attribute_set(desc, 0, MTL_VERTEX_FLOAT3, offsetof(rhi_vertex_t, x), 0);
         attribute_set(desc, 1, MTL_VERTEX_FLOAT2, offsetof(rhi_vertex_t, u), 0);
         layout_set(desc, 0, sizeof(rhi_vertex_t), false);
         break;
      case RHI_SHADER_MODEL:
         attribute_set(desc, 0, MTL_VERTEX_FLOAT2, 0, 0);
         layout_set(desc, 0, 8, false);
         for (i = 1; i < MTL_MODEL_STREAMS; i++)
         {
            attribute_set(desc, i, MTL_VERTEX_UCHAR4_NORM, 0, i);
            layout_set(desc, i, 4, false);
         }
         break;
      default:
         attribute_set(desc, 0, MTL_VERTEX_FLOAT2, 0, 0);
         layout_set(desc, 0, 8, false);
         attribute_set(desc, 1, MTL_VERTEX_FLOAT3, offsetof(rhi_particle_t, x), 1);
         attribute_set(desc, 2, MTL_VERTEX_UCHAR4_NORM, offsetof(rhi_particle_t, color), 1);
         layout_set(desc, 1, sizeof(rhi_particle_t), true);
         break;
   }
   return desc;
}

/* @blend: RHI_BLEND_; @write: whether the colour is written */
static id pipeline_make(id vs, id fs, id layout, unsigned blend, bool write)
{
   id error = NULL, color, pipeline;
   id desc = mtl_new("MTLRenderPipelineDescriptor");
   mtl_set_id(desc, "setVertexFunction:", vs);
   mtl_set_id(desc, "setFragmentFunction:", fs);
   mtl_set_id(desc, "setVertexDescriptor:", layout);
   mtl_set(desc, "setDepthAttachmentPixelFormat:", MTL_FORMAT_DEPTH_STENCIL);
   mtl_set(desc, "setStencilAttachmentPixelFormat:", MTL_FORMAT_DEPTH_STENCIL);
   color = mtl_send_uint(mtl_send(desc, "colorAttachments"), "objectAtIndexedSubscript:", 0);
   mtl_set(color, "setPixelFormat:", MTL_FORMAT_RGBA8);
   if (!write)
      mtl_set(color, "setWriteMask:", 0);
   if (blend != RHI_BLEND_NONE)
   {
      mtl_uint src = blend == RHI_BLEND_ALPHA ? MTL_BLEND_SRC_ALPHA : blend == RHI_BLEND_ADD ? MTL_BLEND_ONE : MTL_BLEND_ZERO;
      mtl_uint dst = blend == RHI_BLEND_ALPHA ? MTL_BLEND_INV_SRC_ALPHA : blend == RHI_BLEND_ADD ? MTL_BLEND_ONE
         : MTL_BLEND_SRC_COLOR;
      mtl_set_bool(color, "setBlendingEnabled:", true);
      mtl_set(color, "setSourceRGBBlendFactor:", src);
      mtl_set(color, "setSourceAlphaBlendFactor:", src);
      mtl_set(color, "setDestinationRGBBlendFactor:", dst);
      mtl_set(color, "setDestinationAlphaBlendFactor:", blend == RHI_BLEND_MODULATE ? MTL_BLEND_SRC_ALPHA : dst);
   }
   pipeline = ((id (*)(id, SEL, id, id *))mtl_message)(mtl.device,
         MTL_SEL("newRenderPipelineStateWithDescriptor:error:"), desc, &error);
   mtl_release(&desc);
   if (!pipeline)
      mtl_log_error("a pipeline state", error);
   return pipeline;
}

/* (the blends each shader is drawn with: RHI_SHADER_KEY_VALID) */
static bool pipelines_make(void)
{
   static const struct { const unsigned char *air; size_t size; const char *name; } code[RHI_SHADER_COUNT] =
   {
      { q2_vs_air, sizeof(q2_vs_air), "q2_vs" }, { q2_vs_warp_air, sizeof(q2_vs_warp_air), "q2_vs_warp" },
      { q2_vs_model_air, sizeof(q2_vs_model_air), "q2_vs_model" },
      { q2_vs_particle_air, sizeof(q2_vs_particle_air), "q2_vs_particle" }
   };
   id fs = function_make(q2_fs_air, sizeof(q2_fs_air), "q2_fs");
   unsigned shader, blend;
   bool ok = fs != NULL;
   for (shader = 0; ok && shader < RHI_SHADER_COUNT; shader++)
   {
      id vs = function_make(code[shader].air, code[shader].size, code[shader].name);
      id layout = layout_make(shader);
      ok = vs != NULL;
      for (blend = 0; ok && blend < 4; blend++)
      {
         unsigned key = blend | RHI_KEY_DEPTH_TEST;
         if (RHI_SHADER_KEY_VALID(shader, key) || RHI_SHADER_KEY_VALID(shader, key | RHI_KEY_DEPTH_WRITE))
            ok = (mtl.pipelines[shader][blend] = pipeline_make(vs, fs, layout, blend, true)) != NULL;
      }
      if (ok && shader == RHI_SHADER_BASE)
         ok = (mtl.clear_pipelines[0] = pipeline_make(vs, fs, layout, RHI_BLEND_NONE, false)) != NULL
            && (mtl.clear_pipelines[1] = mtl_retain(mtl.pipelines[RHI_SHADER_BASE][RHI_BLEND_NONE])) != NULL;
      mtl_release(&vs);
   }
   mtl_release(&fs);
   return ok;
}

/* Depth is tested LEQUAL. @stencil: 1 the shadows' (EQUAL 1 of what mask
 * 2 leaves, INCR on pass), 2 a clear's (the reference, always) */
static id depth_state_make(bool test, bool write, unsigned stencil)
{
   id state, desc = mtl_new("MTLDepthStencilDescriptor");
   mtl_set(desc, "setDepthCompareFunction:", test ? MTL_COMPARE_LESS_EQUAL : MTL_COMPARE_ALWAYS);
   mtl_set_bool(desc, "setDepthWriteEnabled:", write);
   if (stencil)
   {
      id face = mtl_new("MTLStencilDescriptor");
      mtl_set(face, "setStencilCompareFunction:", stencil == 1 ? MTL_COMPARE_EQUAL : MTL_COMPARE_ALWAYS);
      mtl_set(face, "setStencilFailureOperation:", MTL_STENCIL_KEEP);
      mtl_set(face, "setDepthFailureOperation:", MTL_STENCIL_KEEP);
      mtl_set(face, "setDepthStencilPassOperation:", stencil == 1 ? MTL_STENCIL_INCR_CLAMP : MTL_STENCIL_REPLACE);
      mtl_set_u32(face, "setReadMask:", stencil == 1 ? 2 : 0xff);
      mtl_set_u32(face, "setWriteMask:", 0xff);
      mtl_set_id(desc, "setFrontFaceStencil:", face);
      mtl_set_id(desc, "setBackFaceStencil:", face);
      mtl_release(&face);
   }
   state = mtl_send_id(mtl.device, "newDepthStencilStateWithDescriptor:", desc);
   mtl_release(&desc);
   return state;
}

static bool states_make(void)
{
   unsigned i;
   for (i = 0; i < 8; i++)
   {
      /* (written only where it is tested) */
      if ((i & 3) == 2)
         continue;
      if (!(mtl.depth_states[i] = depth_state_make((i & 1) != 0, (i & 2) != 0, (i & 4) ? 1 : 0)))
         return false;
   }
   /* a clear's: the depth always passes, and is written where it is cleared */
   for (i = 0; i < 4; i++)
      if (!(mtl.clear_states[i] = depth_state_make(false, (i & 1) != 0, (i & 2) ? 2 : 0)))
         return false;
   for (i = 0; i < RHI_SAMPLER_COUNT; i++)
   {
      id desc = mtl_new("MTLSamplerDescriptor");
      unsigned min = RHI_SAMPLER_MIN(i);
      if (min & 1)
         mtl_set(desc, "setMinFilter:", MTL_FILTER_LINEAR);
      if (RHI_SAMPLER_MAG_LINEAR(i))
         mtl_set(desc, "setMagFilter:", MTL_FILTER_LINEAR);
      if (min >= 2)
         mtl_set(desc, "setMipFilter:", min >= 4 ? MTL_MIP_LINEAR : MTL_MIP_NEAREST);
      mtl_set(desc, "setSAddressMode:", MTL_ADDRESS_REPEAT);
      mtl_set(desc, "setTAddressMode:", MTL_ADDRESS_REPEAT);
      mtl.samplers[i] = mtl_send_id(mtl.device, "newSamplerStateWithDescriptor:", desc);
      mtl_release(&desc);
      if (!mtl.samplers[i])
         return false;
   }
   return true;
}

/* --- what a frame is recorded with --- */

static bool slot_make(mtl_slot *s)
{
   if (     !(s->vertices = buffer_make((mtl_uint)RHI_MAX_VERTICES * sizeof(rhi_vertex_t), MTL_STORAGE_SHARED))
         || !(s->indices = buffer_make((mtl_uint)RHI_MAX_INDICES * sizeof(uint32_t), MTL_STORAGE_SHARED))
         || !(s->constants = buffer_make((mtl_uint)RHI_MAX_BATCHES * CONSTANT_STRIDE + CONSTANT_RANGE, MTL_STORAGE_SHARED)))
      return false;
   s->vertex_map = (void *)mtl_send(s->vertices, "contents");
   s->index_map = (void *)mtl_send(s->indices, "contents");
   s->constant_map = (unsigned char *)mtl_send(s->constants, "contents");
   return s->vertex_map && s->index_map && s->constant_map;
}

/* One the GPU is done with, in turn; NULL with every one still on it */
static mtl_slot *slot_take(void)
{
   unsigned i;
   for (i = 0; i < mtl.slot_count; i++)
   {
      mtl_slot *s = &mtl.slots[(mtl.next + i) % mtl.slot_count];
      if (mtl_done(&s->flown))
      {
         mtl.next = (unsigned)(s - mtl.slots) + 1;
         return s;
      }
   }
   return NULL;
}

/* --- the frontend --- */

/* The frontend's interface, asked for again before every frame: the
 * context is kept when the frontend restarts its video (cache_context),
 * which the core is not told, and what it then calls through is another.
 * The device and the queue are the ones the context was made on - with
 * others it would have been destroyed and reset. False: there is none to
 * hand a frame to. */
static bool frontend_look(void)
{
   const struct retro_hw_render_interface_metal *iface = NULL;
   if (!mtl.env(RETRO_ENVIRONMENT_GET_HW_RENDER_INTERFACE, (void *)&iface) || !iface
         || iface->interface_type != RETRO_HW_RENDER_INTERFACE_METAL
         || iface->interface_version < RETRO_HW_RENDER_INTERFACE_METAL_VERSION
         || !iface->device || !iface->command_queue)
      return false;
   if (mtl.device && (mtl.device != (id)iface->device || mtl.queue != (id)iface->command_queue))
      return false;
   mtl.iface = iface;
   mtl.device = (id)iface->device;
   mtl.queue = (id)iface->command_queue;
   return true;
}

/* --- the pictures --- */

/* How far the frontend's sync index has gone round since it was last
 * looked at: no less than this. It stands still while the frontend skips
 * frames. */
static void turn_look(void)
{
   unsigned now = mtl.iface->get_sync_index(mtl.iface->handle);
   if (now >= mtl.indices)
      return;
   mtl.turn += (now + mtl.indices - mtl.index) % mtl.indices;
   mtl.index = now;
}

/* A target no frame of the frontend's still to be committed reads, -1
 * with none. When its index comes to a value, the frontend has committed
 * what it drew from the picture handed over under it, and it draws from a
 * picture until the next takes its place: so one is free once the index
 * has gone all the way round since that. One replaced in the very turn it
 * was given in was never drawn from at all. The one handed over last is
 * the frontend's. */
static int target_pick(void)
{
   unsigned i;
   int sure = -1, skipped = -1;
#define MTL_OLDER(t, than) ((than) < 0 || (int)((t)->order - mtl.targets[than].order) < 0)
   for (i = 0; i < mtl.target_count; i++)
   {
      mtl_target *t = &mtl.targets[i];
      if ((int)i == mtl.shown)
         continue;
      if (!t->lent || mtl.turn - t->taken >= mtl.indices)
      {
         t->lent = false;
         if (MTL_OLDER(t, sure))
            sure = (int)i;
      }
      else if (t->given == t->taken && MTL_OLDER(t, skipped))
         skipped = (int)i;
   }
#undef MTL_OLDER
   return sure >= 0 ? sure : skipped;
}

/* The picture and the depth at the frame's size: made when that changes.
 * What a frame on the GPU still draws into, its command buffer keeps. */
static bool target_size(mtl_target *t, unsigned width, unsigned height)
{
   if (t->width != width || t->height != height)
   {
      mtl_release(&t->color);
      t->width = t->height = 0;
      if (!(t->color = texture_make(MTL_FORMAT_RGBA8, width, height, 1, MTL_STORAGE_PRIVATE,
                  MTL_USAGE_RENDER_TARGET | MTL_USAGE_SHADER_READ)))
         return false;
      t->width = width;
      t->height = height;
   }
   if (mtl.depth_width != width || mtl.depth_height != height)
   {
      /* depth and stencil are of no use after the pass: they need no
       * memory but the tiles' own where the GPU has those */
      mtl_release(&mtl.depth);
      mtl.depth_width = mtl.depth_height = 0;
      if (!(mtl.depth = texture_make(MTL_FORMAT_DEPTH_STENCIL, width, height, 1,
                  mtl.tiled ? MTL_STORAGE_MEMORYLESS : MTL_STORAGE_PRIVATE, MTL_USAGE_RENDER_TARGET)))
         return false;
      mtl.depth_width = width;
      mtl.depth_height = height;
   }
   return true;
}

/* --- the frame --- */

static bool metal_frame_ready(void)
{
   unsigned i;
   if (!mtl.device)
      return true;
   if (!frontend_look())
      return false;
   turn_look();
   if (target_pick() < 0)
      return false;
   for (i = 0; i < mtl.slot_count; i++)
      if (mtl_done(&mtl.slots[i].flown))
         return true;
   return false;
}

static bool metal_frame_begin(rhi_frame_t *frame)
{
   if (!mtl.device || mtl.open)
      return false;
   mtl.open = true;
   mtl.frame++;
   mtl.width = frame->width;
   mtl.height = frame->height;
   mtl.draws = 0;
   /* The frame is written into a slot the GPU is done with and drawn into
    * a picture the frontend is done with. With none of either, or no
    * frontend to hand it to, it is not drawn: its textures go up, what it
    * draws is written where nothing reads it, and nothing is waited for. */
   mtl.cur = NULL;
   mtl.target = -1;
   if (frontend_look())
   {
      turn_look();
      mtl.cur = slot_take();
      mtl.target = target_pick();
   }
   mtl.drawing = mtl.cur && mtl.target >= 0;
   if (!mtl.drawing)
      mtl.undrawn++;
   frame->vertices = (rhi_vertex_t *)(mtl.drawing ? mtl.cur->vertex_map : mtl.scratch);
   frame->indices = (uint32_t *)(void *)(mtl.drawing ? (unsigned char *)mtl.cur->index_map
         : (unsigned char *)mtl.scratch + (size_t)RHI_MAX_VERTICES * sizeof(rhi_vertex_t));
   return true;
}

/* The command buffer a frame's textures go up in, and its encoder: made
 * when the first one does */
static id blit_ensure(void)
{
   if (!mtl.blit)
   {
      id pool = mtl_pool_new();
      mtl_release(&mtl.uploads);
      mtl.uploads = mtl_retain(mtl_send(mtl.queue, "commandBuffer"));
      mtl.blit = mtl.uploads ? mtl_retain(mtl_send(mtl.uploads, "blitCommandEncoder")) : NULL;
      mtl_pool_drain(pool);
   }
   return mtl.blit;
}

/* The viewport and the scissor rectangle, where the last draw's are not
 * the same: most of a view's draws have one of each */
static void area_set(const mtl_viewport_t *viewport, const mtl_scissor_t *scissor)
{
   if (!mtl.bound_area || memcmp(viewport, &mtl.bound_viewport, sizeof(*viewport)))
   {
      ((void (*)(id, SEL, mtl_viewport_t))mtl_message)(mtl.pass, mtl.set_viewport, *viewport);
      mtl.bound_viewport = *viewport;
   }
   if (!mtl.bound_area || memcmp(scissor, &mtl.bound_scissor, sizeof(*scissor)))
   {
      ((void (*)(id, SEL, mtl_scissor_t))mtl_message)(mtl.pass, mtl.set_scissor, *scissor);
      mtl.bound_scissor = *scissor;
   }
   mtl.bound_area = true;
}

/* The frame's one pass, begun at the first thing drawn: a frame that
 * draws nothing leaves its target, which the frontend may still be
 * showing, as it was. @color: what the colour is cleared to. */
static bool pass_ensure(const float *color)
{
   mtl_target *t;
   mtl_color_t clear;
   id desc, a, pool;
   if (mtl.pass)
      return true;
   if (!mtl.drawing)
      return false;
   t = &mtl.targets[mtl.target];
   pool = mtl_pool_new();
   if (!target_size(t, mtl.width, mtl.height) || !(mtl.commands = mtl_retain(mtl_send(mtl.queue, "commandBuffer"))))
   {
      mtl_pool_drain(pool);
      mtl.drawing = false;
      return false;
   }
   desc = mtl_send((id)objc_getClass("MTLRenderPassDescriptor"), "renderPassDescriptor");
   clear.red = color ? color[0] : 0.0;
   clear.green = color ? color[1] : 0.0;
   clear.blue = color ? color[2] : 0.0;
   clear.alpha = color ? color[3] : 0.0;
   a = mtl_send_uint(mtl_send(desc, "colorAttachments"), "objectAtIndexedSubscript:", 0);
   mtl_set_id(a, "setTexture:", t->color);
   mtl_set(a, "setLoadAction:", MTL_LOAD_CLEAR);
   mtl_set(a, "setStoreAction:", MTL_STORE);
   ((void (*)(id, SEL, mtl_color_t))mtl_message)(a, MTL_SEL("setClearColor:"), clear);
   a = mtl_send(desc, "depthAttachment");
   mtl_set_id(a, "setTexture:", mtl.depth);
   mtl_set(a, "setLoadAction:", MTL_LOAD_CLEAR);
   mtl_set(a, "setStoreAction:", MTL_STORE_DONT_CARE);
   ((void (*)(id, SEL, double))mtl_message)(a, MTL_SEL("setClearDepth:"), 1.0);
   a = mtl_send(desc, "stencilAttachment");
   mtl_set_id(a, "setTexture:", mtl.depth);
   mtl_set(a, "setLoadAction:", MTL_LOAD_CLEAR);
   mtl_set(a, "setStoreAction:", MTL_STORE_DONT_CARE);
   mtl_set_u32(a, "setClearStencil:", 1);
   mtl.pass = mtl_retain(mtl_send_id(mtl.commands, "renderCommandEncoderWithDescriptor:", desc));
   mtl_pool_drain(pool);
   if (!mtl.pass)
   {
      mtl_release(&mtl.commands);
      mtl.drawing = false;
      return false;
   }
   mtl_set(mtl.pass, "setFrontFacingWinding:", MTL_WINDING_COUNTER);
   mtl_set_u32(mtl.pass, "setStencilReferenceValue:", 1);
   mtl_buffer_at(mtl.pass, mtl.set_vertex_buffer, mtl.cur->constants, 0, MTL_VERTEX_CONSTANTS);
   mtl_buffer_at(mtl.pass, MTL_SEL("setFragmentBuffer:offset:atIndex:"), mtl.cur->constants, 0, 0);
   mtl.bound_pipeline = mtl.bound_state = mtl.bound_texture = mtl.bound_sampler = NULL;
   mtl.bound_cull = 0;
   mtl.bound_vertices = -1;
   mtl.bound_area = false;
   return true;
}

/* What the frame's uploads were written into is the GPU's until their
 * command buffer has completed. And of what a level's load made beyond
 * what play needs (twice what was made at reset), what the GPU is done
 * with is let go of. */
static void chunks_fly(void)
{
   unsigned i;
   for (i = 0; i < mtl.chunk_count; i++)
      if (mtl.chunks[i].filling)
      {
         mtl.chunks[i].filling = false;
         mtl.chunks[i].flown = mtl_retain(mtl.uploads);
      }
   for (i = mtl.chunk_count; i-- > mtl.slot_count * 2;)
      if (mtl_done(&mtl.chunks[i].flown))
      {
         mtl_release(&mtl.chunks[i].buffer);
         mtl.chunks[i] = mtl.chunks[--mtl.chunk_count];
      }
}

/* The picture is the frontend's to show, and the last one is not */
static void hand_over(void)
{
   mtl_target *t = &mtl.targets[mtl.target];
   mtl.iface->set_texture(mtl.iface->handle, t->color);
   if (mtl.shown >= 0)
   {
      mtl.targets[mtl.shown].taken = mtl.turn;
      mtl.targets[mtl.shown].order = ++mtl.order;
   }
   t->lent = true;
   t->given = t->taken = mtl.turn;
   mtl.shown = mtl.target;
}

static void metal_frame_end(struct retro_hw_upscaler_inputs *inputs, bool picture)
{
   id pool;
   (void)inputs;
   if (!mtl.open)
      return;
   /* (a frame with no picture never began its pass: its target is as it
    * was) */
   if (picture)
      pass_ensure(NULL);
   pool = mtl_pool_new();
   /* what the frame's textures are, before what it draws with them; and
    * both before video_refresh: the frontend's work on the queue comes
    * after */
   if (mtl.blit)
   {
      mtl_send(mtl.blit, "endEncoding");
      mtl_send(mtl.uploads, "commit");
   }
   chunks_fly();
   mtl_release(&mtl.blit);
   mtl_release(&mtl.uploads);
   if (mtl.pass)
   {
      mtl_send(mtl.pass, "endEncoding");
      mtl_send(mtl.commands, "commit");
      mtl_release(&mtl.pass);
      /* (the slot's until the GPU is done with it) */
      mtl.cur->flown = mtl.commands;
      mtl.commands = NULL;
      if (picture)
         hand_over();
   }
   mtl.open = false;
   mtl.cur = NULL;
   mtl_pool_drain(pool);
}

/* --- textures --- */

static mtl_chunk *chunk_make(mtl_uint capacity)
{
   mtl_chunk *c;
   if (mtl.chunk_count == MTL_CHUNKS)
      return NULL;
   c = &mtl.chunks[mtl.chunk_count];
   memset(c, 0, sizeof(*c));
   if (!(c->buffer = buffer_make(capacity, MTL_STORAGE_SHARED)))
      return NULL;
   c->mapped = (unsigned char *)mtl_send(c->buffer, "contents");
   if (!c->mapped)
   {
      mtl_release(&c->buffer);
      return NULL;
   }
   c->capacity = capacity;
   mtl.chunk_count++;
   return c;
}

/* Room for @size bytes the frame's uploads read: in a chunk the frame is
 * filling, else one the GPU is done with, else a new one. A level's load
 * of textures needs more chunks than a frame of play ever does (the
 * lightmaps a frame's lights change fit the ones made at reset): made
 * here, and kept. */
static unsigned char *staging_take(mtl_uint size, id *buffer, mtl_uint *offset)
{
   mtl_chunk *c = NULL;
   unsigned i;
   size = (size + 15u) & ~(mtl_uint)15u;
   for (i = 0; i < mtl.chunk_count && !c; i++)
      if (mtl.chunks[i].filling && mtl.chunks[i].capacity - mtl.chunks[i].used >= size)
         c = &mtl.chunks[i];
   for (i = 0; i < mtl.chunk_count && !c; i++)
      if (!mtl.chunks[i].filling && mtl.chunks[i].capacity >= size && mtl_done(&mtl.chunks[i].flown))
      {
         c = &mtl.chunks[i];
         c->used = 0;
      }
   if (!c && !(c = chunk_make(size > STAGING_CHUNK ? size : STAGING_CHUNK)))
      return NULL;
   c->filling = true;
   *buffer = c->buffer;
   *offset = c->used;
   c->used += size;
   return c->mapped + *offset;
}

static void texture_copy(id texture, unsigned level, unsigned x, unsigned y, unsigned width, unsigned height,
      const uint32_t *pixels)
{
   mtl_origin_t at;
   mtl_size_t size;
   mtl_uint offset = 0;
   id buffer = NULL, blit;
   unsigned char *dst = staging_take((mtl_uint)width * height * 4, &buffer, &offset);
   if (!dst || !(blit = blit_ensure()))
      return;
   memcpy(dst, pixels, (size_t)width * height * 4);
   at.x = x;
   at.y = y;
   at.z = 0;
   size.width = width;
   size.height = height;
   size.depth = 1;
   ((void (*)(id, SEL, id, mtl_uint, mtl_uint, mtl_uint, mtl_size_t, id, mtl_uint, mtl_uint, mtl_origin_t))mtl_message)(blit,
         MTL_SEL("copyFromBuffer:sourceOffset:sourceBytesPerRow:sourceBytesPerImage:sourceSize:"
            "toTexture:destinationSlice:destinationLevel:destinationOrigin:"),
         buffer, offset, (mtl_uint)width * 4, (mtl_uint)width * 4 * height, size, texture, 0, level, at);
   mtl.copies++;
}

/* A texture of @t's size that no frame draws with, in @t's place: what
 * the frame has drawn with stays as it was drawn with, and is a spare
 * when the GPU is done with the frame. With @keep the new one starts as a
 * copy of it. */
static bool texture_fresh(mtl_texture *t, bool keep)
{
   mtl_spare *into = NULL;
   id fresh = NULL, blit;
   unsigned i, level;
   for (i = 0; i < MTL_SPARES; i++)
   {
      mtl_spare *s = &mtl.spares[i];
      if (!s->texture)
      {
         if (!into)
            into = s;
         continue;
      }
      if (fresh || s->width != t->width || s->height != t->height || s->levels != t->levels || !mtl_done(&s->flown))
         continue;
      fresh = s->texture;
      s->texture = NULL;
      if (!into)
         into = s;
   }
   if (!fresh && !(fresh = texture_make(MTL_FORMAT_RGBA8, t->width, t->height, t->levels, MTL_STORAGE_PRIVATE,
               MTL_USAGE_SHADER_READ)))
      return false;
   if (keep && (blit = blit_ensure()))
   {
      mtl_origin_t zero;
      mtl_size_t size;
      memset(&zero, 0, sizeof(zero));
      size.width = t->width;
      size.height = t->height;
      size.depth = 1;
      for (level = 0; level < t->levels; level++)
      {
         ((void (*)(id, SEL, id, mtl_uint, mtl_uint, mtl_origin_t, mtl_size_t, id, mtl_uint, mtl_uint,
               mtl_origin_t))mtl_message)(blit,
               MTL_SEL("copyFromTexture:sourceSlice:sourceLevel:sourceOrigin:sourceSize:"
                  "toTexture:destinationSlice:destinationLevel:destinationOrigin:"),
               t->texture, 0, level, zero, size, fresh, 0, level, zero);
         size.width = size.width > 1 ? size.width / 2 : 1;
         size.height = size.height > 1 ? size.height / 2 : 1;
      }
   }
   if (into)
   {
      into->texture = t->texture;
      into->flown = mtl_retain(mtl.commands);
      into->width = t->width;
      into->height = t->height;
      into->levels = t->levels;
   }
   else
      mtl_release(&t->texture);
   t->texture = fresh;
   t->drawn = 0;
   mtl.fresh++;
   return true;
}

/* The first time part of a texture is changed - a lightmap, in the first
 * frame of a level with a light that flickers - there are spares of its
 * size made, as many as there are slots: what a light a frame then asks
 * of texture_fresh, while the frames before are on the GPU, is there. */
static void spares_warm(mtl_texture *t)
{
   unsigned i, have = 0;
   t->warmed = true;
   for (i = 0; i < MTL_SPARES; i++)
      if (mtl.spares[i].texture && mtl.spares[i].width == t->width && mtl.spares[i].height == t->height
            && mtl.spares[i].levels == t->levels)
         have++;
   for (i = 0; have < mtl.slot_count && i < MTL_SPARES; i++)
   {
      mtl_spare *s = &mtl.spares[i];
      if (s->texture)
         continue;
      if (!(s->texture = texture_make(MTL_FORMAT_RGBA8, t->width, t->height, t->levels, MTL_STORAGE_PRIVATE,
                  MTL_USAGE_SHADER_READ)))
         return;
      s->flown = NULL;
      s->width = t->width;
      s->height = t->height;
      s->levels = t->levels;
      have++;
   }
}

static void metal_texture_image(unsigned slot, unsigned width, unsigned height, unsigned levels, const uint32_t *pixels)
{
   mtl_texture *t = &mtl.textures[slot];
   unsigned level;
   if (!mtl.open)
      return;
   if (t->width != width || t->height != height || t->levels != levels)
   {
      mtl_release(&t->texture);
      memset(t, 0, sizeof(*t));
      if (!(t->texture = texture_make(MTL_FORMAT_RGBA8, width, height, levels, MTL_STORAGE_PRIVATE, MTL_USAGE_SHADER_READ)))
         return;
      t->width = width;
      t->height = height;
      t->levels = levels;
   }
   else if (t->drawn == mtl.frame && !texture_fresh(t, false))
      return;
   for (level = 0; level < levels; level++)
   {
      texture_copy(t->texture, level, 0, 0, width, height, pixels);
      pixels += (size_t)width * height;
      width = width > 1 ? width / 2 : 1;
      height = height > 1 ? height / 2 : 1;
   }
}

static void metal_texture_sub(unsigned slot, unsigned x, unsigned y, unsigned width, unsigned height, const uint32_t *pixels)
{
   mtl_texture *t = &mtl.textures[slot];
   if (!mtl.open || !t->texture)
      return;
   if (!t->warmed)
      spares_warm(t);
   if (t->drawn == mtl.frame && !texture_fresh(t, true))
      return;
   texture_copy(t->texture, 0, x, y, width, height, pixels);
}

static void metal_texture_free(unsigned slot)
{
   mtl_texture *t = &mtl.textures[slot];
   mtl_release(&t->texture);
   memset(t, 0, sizeof(*t));
}

/* --- drawing --- */

static void state_set(id pipeline, id state, unsigned cull)
{
   if (pipeline != mtl.bound_pipeline)
   {
      ((void (*)(id, SEL, id))mtl_message)(mtl.pass, mtl.set_pipeline, pipeline);
      mtl.bound_pipeline = pipeline;
   }
   if (state != mtl.bound_state)
   {
      ((void (*)(id, SEL, id))mtl_message)(mtl.pass, mtl.set_state, state);
      mtl.bound_state = state;
   }
   if (cull != mtl.bound_cull)
   {
      /* (RHI_CULL_'s numbers are Metal's) */
      ((void (*)(id, SEL, mtl_uint))mtl_message)(mtl.pass, mtl.set_cull, cull);
      mtl.bound_cull = cull;
   }
}

static void texture_set(mtl_texture *t, unsigned sampler)
{
   if (t->texture != mtl.bound_texture)
   {
      mtl_id_at(mtl.pass, mtl.set_fragment_texture, t->texture, 0);
      mtl.bound_texture = t->texture;
   }
   if (mtl.samplers[sampler] != mtl.bound_sampler)
   {
      mtl_id_at(mtl.pass, mtl.set_fragment_sampler, mtl.samplers[sampler], 0);
      mtl.bound_sampler = mtl.samplers[sampler];
   }
   t->drawn = mtl.frame;
}

/* What ref_gl clears. The pass is not ended for it: the first thing of a
 * frame is the pass's own clear, and after that a triangle over the
 * rectangle that passes every test and writes what is cleared - the
 * colour, the depth at its far end, the stencil's reference. Its three
 * corners lie behind its constants, in the same stride. */
static void metal_clear(unsigned mask, const float *color, const int *rect)
{
   static const float corners[3][2] = { { -1.0f, -1.0f }, { 3.0f, -1.0f }, { -1.0f, 3.0f } };
   mtl_texture *white = &mtl.textures[RHI_TEX_WHITE];
   mtl_viewport_t viewport;
   mtl_scissor_t scissor;
   mtl_uint at;
   float *rows;
   rhi_vertex_t *v;
   unsigned i;
   if (!mtl.open || !mask)
      return;
   if (!mtl.pass)
   {
      /* (the pass clears depth and stencil whatever is asked) */
      bool whole = !rect || (rect[0] <= 0 && rect[1] <= 0 && rect[0] + rect[2] >= (int)mtl.width
            && rect[1] + rect[3] >= (int)mtl.height);
      if (!pass_ensure(whole && (mask & RHI_CLEAR_COLOR) ? color : NULL) || whole || !(mask & RHI_CLEAR_COLOR))
         return;
      mask = RHI_CLEAR_COLOR;
   }
   if (mtl.draws >= RHI_MAX_BATCHES || !white->texture)
      return;
   if (rect)
   {
      int x0 = rect[0] > 0 ? rect[0] : 0, y0 = rect[1] > 0 ? rect[1] : 0;
      int x1 = rect[0] + rect[2], y1 = rect[1] + rect[3];
      if (x1 > (int)mtl.width)
         x1 = (int)mtl.width;
      if (y1 > (int)mtl.height)
         y1 = (int)mtl.height;
      if (x1 <= x0 || y1 <= y0)
         return;
      scissor.x = (mtl_uint)x0;
      scissor.y = (mtl_uint)y0;
      scissor.width = (mtl_uint)(x1 - x0);
      scissor.height = (mtl_uint)(y1 - y0);
   }
   else
   {
      scissor.x = scissor.y = 0;
      scissor.width = mtl.width;
      scissor.height = mtl.height;
   }
   viewport.x = viewport.y = 0.0;
   viewport.width = mtl.width;
   viewport.height = mtl.height;
   viewport.znear = 0.0;
   viewport.zfar = 1.0;
   area_set(&viewport, &scissor);
   at = (mtl_uint)mtl.draws * CONSTANT_STRIDE;
   rows = (float *)(void *)(mtl.cur->constant_map + at);
   memset(rows, 0, RHI_CONSTANT_FLOATS * sizeof(float));
   /* clip is the position; every alpha passes */
   rows[0] = rows[5] = rows[10] = rows[15] = 1.0f;
   rows[34] = -1.0f;
   v = (rhi_vertex_t *)(void *)(rows + RHI_CONSTANT_FLOATS);
   for (i = 0; i < 3; i++)
   {
      v[i].x = corners[i][0];
      v[i].y = corners[i][1];
      v[i].z = 1.0f;
      v[i].color = rhi_color(color);
      v[i].u = v[i].v = 0.0f;
   }
   state_set(mtl.clear_pipelines[(mask & RHI_CLEAR_COLOR) ? 1 : 0],
         mtl.clear_states[((mask & RHI_CLEAR_DEPTH) ? 1 : 0) | ((mask & RHI_CLEAR_STENCIL) ? 2 : 0)], RHI_CULL_NONE);
   texture_set(white, 0);
   mtl_offset_at(mtl.pass, mtl.set_vertex_offset, at, MTL_VERTEX_CONSTANTS);
   mtl_offset_at(mtl.pass, mtl.set_fragment_offset, at, 0);
   mtl_buffer_at(mtl.pass, mtl.set_vertex_buffer, mtl.cur->constants, at + RHI_CONSTANT_FLOATS * sizeof(float), 0);
   mtl.bound_vertices = -1;
   ((void (*)(id, SEL, mtl_uint, mtl_uint, mtl_uint))mtl_message)(mtl.pass,
         MTL_SEL("drawPrimitives:vertexStart:vertexCount:"), MTL_PRIMITIVE_TRIANGLE, 0, 3);
   mtl.draws++;
}

/* --- what stays: a level's geometry --- */

static unsigned metal_shaders(void)
{
   return (1u << RHI_SHADER_WARP) | (1u << RHI_SHADER_MODEL) | (1u << RHI_SHADER_PARTICLE);
}

/* Written once, into memory the CPU and the GPU share. An Apple GPU draws
 * from that very memory; any other has it copied into its own, in the
 * command buffer the frame's textures go up in. */
static bool metal_fixed_begin(size_t vertex_bytes, size_t indices, void **vertices, uint32_t **index)
{
   unsigned char *mapped;
   if (!mtl.open)
      return false;
   mtl_release(&mtl.fixed);
   mtl_release(&mtl.fixed_staging);
   mtl.fixed_vertex_bytes = ((mtl_uint)vertex_bytes + 3) & ~(mtl_uint)3;
   mtl.fixed_index_bytes = (mtl_uint)indices * sizeof(uint32_t);
   mtl.bound_vertices = -1;
   if (!(mtl.fixed_staging = buffer_make(mtl.fixed_vertex_bytes + mtl.fixed_index_bytes, MTL_STORAGE_SHARED)))
      return false;
   mapped = (unsigned char *)mtl_send(mtl.fixed_staging, "contents");
   if (!mapped)
   {
      mtl_release(&mtl.fixed_staging);
      return false;
   }
   *vertices = mapped;
   *index = (uint32_t *)(void *)(mapped + mtl.fixed_vertex_bytes);
   return true;
}

static bool metal_fixed_end(void)
{
   id blit;
   if (!mtl.open || !mtl.fixed_staging)
      return false;
   if (mtl.tiled)
   {
      mtl.fixed = mtl.fixed_staging;
      mtl.fixed_staging = NULL;
      return true;
   }
   mtl.fixed = buffer_make(mtl.fixed_vertex_bytes + mtl.fixed_index_bytes, MTL_STORAGE_PRIVATE);
   if (mtl.fixed && (blit = blit_ensure()))
      ((void (*)(id, SEL, id, mtl_uint, id, mtl_uint, mtl_uint))mtl_message)(blit,
            MTL_SEL("copyFromBuffer:sourceOffset:toBuffer:destinationOffset:size:"),
            mtl.fixed_staging, 0, mtl.fixed, 0, mtl.fixed_vertex_bytes + mtl.fixed_index_bytes);
   else
      mtl_release(&mtl.fixed);
   /* (the command buffer keeps it until it is copied) */
   mtl_release(&mtl.fixed_staging);
   return mtl.fixed != NULL;
}

/* The vertices and indices @d is drawn with, where the last one's are not
 * the same */
static void streams_bind(const rhi_draw_t *d)
{
   mtl_slot *s = mtl.cur;
   unsigned i;
   if (d->shader == RHI_SHADER_MODEL || d->shader == RHI_SHADER_PARTICLE)
   {
      const unsigned count = d->shader == RHI_SHADER_MODEL ? MTL_MODEL_STREAMS : 2;
      for (i = 0; i < count; i++)
         mtl_buffer_at(mtl.pass, mtl.set_vertex_buffer, i && d->shader == RHI_SHADER_PARTICLE ? s->vertices : mtl.fixed,
               d->streams[i], i);
      mtl.bound_vertices = -1;
   }
   else if (mtl.bound_vertices != d->fixed)
   {
      mtl_buffer_at(mtl.pass, mtl.set_vertex_buffer, d->fixed ? mtl.fixed : s->vertices, 0, 0);
      mtl.bound_vertices = d->fixed;
   }
}

static void metal_draw(const rhi_draw_t *d)
{
   mtl_slot *s = mtl.cur;
   mtl_texture *t;
   mtl_viewport_t viewport;
   mtl_scissor_t scissor;
   mtl_uint at;
   id pipeline, state;
   int x0, y0, x1, y1;
   unsigned cost = (unsigned)((sizeof(d->constants) + d->more_rows * 4 * sizeof(float) + CONSTANT_STRIDE - 1) / CONSTANT_STRIDE);
   if (!mtl.open || mtl.draws + cost > RHI_MAX_BATCHES)
      return;
   t = &mtl.textures[d->texture];
   if (!t->texture)
      t = &mtl.textures[RHI_TEX_WHITE];
   pipeline = mtl.pipelines[d->shader][d->key & RHI_KEY_BLEND_MASK];
   state = mtl.depth_states[((d->key & DEPTH_TEST_WRITE) >> 2) | ((d->key & RHI_KEY_STENCIL) ? 4 : 0)];
   if (!t->texture || !pipeline || !state || ((d->fixed || d->shader != RHI_SHADER_BASE) && !mtl.fixed))
      return;
   /* (Metal takes no rectangle that leaves the target) */
   x0 = d->scissor[0] > 0 ? d->scissor[0] : 0;
   y0 = d->scissor[1] > 0 ? d->scissor[1] : 0;
   x1 = d->scissor[0] + d->scissor[2];
   y1 = d->scissor[1] + d->scissor[3];
   if (x1 > (int)mtl.width)
      x1 = (int)mtl.width;
   if (y1 > (int)mtl.height)
      y1 = (int)mtl.height;
   if (x1 <= x0 || y1 <= y0 || !pass_ensure(NULL))
      return;
   state_set(pipeline, state, (d->key & RHI_KEY_CULL_MASK) >> RHI_KEY_CULL_SHIFT);
   viewport.x = d->viewport[0];
   viewport.y = d->viewport[1];
   viewport.width = d->viewport[2];
   viewport.height = d->viewport[3];
   viewport.znear = d->depth_min;
   viewport.zfar = d->depth_max;
   scissor.x = (mtl_uint)x0;
   scissor.y = (mtl_uint)y0;
   scissor.width = (mtl_uint)(x1 - x0);
   scissor.height = (mtl_uint)(y1 - y0);
   area_set(&viewport, &scissor);

   at = (mtl_uint)mtl.draws * CONSTANT_STRIDE;
   memcpy(s->constant_map + at, d->constants, sizeof(d->constants));
   if (d->more_rows)
      memcpy(s->constant_map + at + sizeof(d->constants), d->more, d->more_rows * 4 * sizeof(float));
   mtl_offset_at(mtl.pass, mtl.set_vertex_offset, at, MTL_VERTEX_CONSTANTS);
   mtl_offset_at(mtl.pass, mtl.set_fragment_offset, at, 0);
   texture_set(t, d->sampler);
   streams_bind(d);
   if (d->shader == RHI_SHADER_PARTICLE)
      ((void (*)(id, SEL, mtl_uint, mtl_uint, mtl_uint, mtl_uint))mtl_message)(mtl.pass, mtl.draw_instanced,
            MTL_PRIMITIVE_TRIANGLE, 0, d->vertex_count, d->instances);
   else if (d->shader == RHI_SHADER_MODEL)
      ((void (*)(id, SEL, mtl_uint, mtl_uint, mtl_uint, id, mtl_uint))mtl_message)(mtl.pass, mtl.draw_indexed,
            MTL_PRIMITIVE_TRIANGLE, d->index_count, MTL_INDEX_UINT32, mtl.fixed,
            mtl.fixed_vertex_bytes + (mtl_uint)d->first_index * sizeof(uint32_t));
   else
      ((void (*)(id, SEL, mtl_uint, mtl_uint, mtl_uint, id, mtl_uint))mtl_message)(mtl.pass, mtl.draw_indexed,
            MTL_PRIMITIVE_TRIANGLE, d->index_count, MTL_INDEX_UINT32, s->indices, (mtl_uint)d->first_index * sizeof(uint32_t));
   mtl.draws += cost;
}

/* --- the context --- */

/* Nothing is waited for: the command buffers on the GPU keep what they
 * use until they are done. */
static void metal_destroy(void)
{
   unsigned i, k;
   id pool;
   if (!mtl.device)
      return;
   pool = mtl_pool_new();
   /* (a frame the context goes in the middle of is not committed) */
   if (mtl.pass)
      mtl_send(mtl.pass, "endEncoding");
   if (mtl.blit)
      mtl_send(mtl.blit, "endEncoding");
   mtl_release(&mtl.pass);
   mtl_release(&mtl.blit);
   mtl_release(&mtl.commands);
   mtl_release(&mtl.uploads);
   if (mtl.log)
      mtl.log(RETRO_LOG_DEBUG, "[metal] %lu textures made, %lu copies into them, %lu times a copy of one drawn with; "
            "%lu frames not drawn for the GPU\n", mtl.made, mtl.copies, mtl.fresh, mtl.undrawn);
   /* (through the interface the frontend has now) */
   if (mtl.env && frontend_look())
      mtl.iface->set_texture(mtl.iface->handle, NULL);
   for (i = 0; i < RHI_MAX_TEXTURES; i++)
      mtl_release(&mtl.textures[i].texture);
   for (i = 0; i < MTL_SPARES; i++)
   {
      mtl_release(&mtl.spares[i].texture);
      mtl_release(&mtl.spares[i].flown);
   }
   for (i = 0; i < mtl.chunk_count; i++)
   {
      mtl_release(&mtl.chunks[i].buffer);
      mtl_release(&mtl.chunks[i].flown);
   }
   for (i = 0; i < MTL_SLOTS; i++)
   {
      mtl_slot *s = &mtl.slots[i];
      mtl_release(&s->vertices);
      mtl_release(&s->indices);
      mtl_release(&s->constants);
      mtl_release(&s->flown);
   }
   for (i = 0; i < MTL_TARGETS; i++)
      mtl_release(&mtl.targets[i].color);
   mtl_release(&mtl.depth);
   mtl_release(&mtl.fixed);
   mtl_release(&mtl.fixed_staging);
   for (k = 0; k < RHI_SHADER_COUNT; k++)
      for (i = 0; i < 4; i++)
         mtl_release(&mtl.pipelines[k][i]);
   for (i = 0; i < 2; i++)
      mtl_release(&mtl.clear_pipelines[i]);
   for (i = 0; i < 8; i++)
      mtl_release(&mtl.depth_states[i]);
   for (i = 0; i < 4; i++)
      mtl_release(&mtl.clear_states[i]);
   for (i = 0; i < RHI_SAMPLER_COUNT; i++)
      mtl_release(&mtl.samplers[i]);
   free(mtl.scratch);
   mtl_pool_drain(pool);
   memset(&mtl, 0, sizeof(mtl));
}

/* what the device can do */
static void device_look(void)
{
#if defined(TARGET_OS_SIMULATOR) && TARGET_OS_SIMULATOR
   /* (a simulator's GPU is the machine's it runs on, whatever it is) */
   mtl.tiled = false;
#elif TARGET_OS_IPHONE
   /* of iOS 10, like textures in tile memory alone */
   mtl.tiled = objc_getClass("MTLHeapDescriptor") != NULL;
#else
   SEL family = MTL_SEL("supportsFamily:");
   mtl.tiled = ((BOOL (*)(id, SEL, SEL))mtl_message)(mtl.device, MTL_SEL("respondsToSelector:"), family)
      && ((BOOL (*)(id, SEL, long))mtl_message)(mtl.device, family, MTL_GPU_FAMILY_APPLE1);
#endif
}

static bool metal_make(void)
{
   unsigned i, mask;
   mtl.set_pipeline         = MTL_SEL("setRenderPipelineState:");
   mtl.set_state            = MTL_SEL("setDepthStencilState:");
   mtl.set_viewport         = MTL_SEL("setViewport:");
   mtl.set_scissor          = MTL_SEL("setScissorRect:");
   mtl.set_cull             = MTL_SEL("setCullMode:");
   mtl.set_vertex_buffer    = MTL_SEL("setVertexBuffer:offset:atIndex:");
   mtl.set_vertex_offset    = MTL_SEL("setVertexBufferOffset:atIndex:");
   mtl.set_fragment_offset  = MTL_SEL("setFragmentBufferOffset:atIndex:");
   mtl.set_fragment_texture = MTL_SEL("setFragmentTexture:atIndex:");
   mtl.set_fragment_sampler = MTL_SEL("setFragmentSamplerState:atIndex:");
   mtl.draw_indexed         = MTL_SEL("drawIndexedPrimitives:indexCount:indexType:indexBuffer:indexBufferOffset:");
   mtl.draw_instanced       = MTL_SEL("drawPrimitives:vertexStart:vertexCount:instanceCount:");
   mtl.status               = MTL_SEL("status");
   device_look();
   if (!pipelines_make() || !states_make())
      return false;
   mask = mtl.iface->get_sync_index_mask(mtl.iface->handle);
   for (i = 0; i < 32; i++)
      if (mask & (1u << i))
         mtl.indices = i + 1;
   if (!mtl.indices)
      mtl.indices = 1;
   /* what frames are recorded with: one more than the frontend has
    * frames on their way; and two more pictures, the one it holds and
    * one for the turn round */
   if (mtl.indices > MTL_TARGETS - 2)
      mtl.indices = MTL_TARGETS - 2;
   mtl.slot_count = mtl.indices + 1;
   mtl.target_count = mtl.indices + 2;
   for (i = 0; i < mtl.slot_count; i++)
      if (!slot_make(&mtl.slots[i]) || !chunk_make(STAGING_CHUNK))
         return false;
   mtl.scratch = malloc((size_t)RHI_MAX_VERTICES * sizeof(rhi_vertex_t) + (size_t)RHI_MAX_INDICES * sizeof(uint32_t));
   if (!mtl.scratch)
      return false;
   mtl.index = mtl.iface->get_sync_index(mtl.iface->handle);
   if (mtl.index >= mtl.indices)
      mtl.index = 0;
   mtl.shown = -1;
   return true;
}

static bool metal_reset(retro_environment_t env, retro_log_printf_t log)
{
   id pool;
   bool ok;
   memset(&mtl, 0, sizeof(mtl));
   mtl.env = env;
   mtl.log = log;
   if (!frontend_look())
   {
      if (log)
         log(RETRO_LOG_ERROR, "[metal] no usable render interface from the frontend\n");
      memset(&mtl, 0, sizeof(mtl));
      return false;
   }
   pool = mtl_pool_new();
   ok = metal_make();
   mtl_pool_drain(pool);
   if (!ok)
   {
      if (log)
         log(RETRO_LOG_ERROR, "[metal] could not make the renderer's objects\n");
      metal_destroy();
      return false;
   }
   if (log)
      log(RETRO_LOG_INFO, "[metal] the shaders as AIR, %u frame slots, %u pictures%s\n", mtl.slot_count, mtl.target_count,
            mtl.tiled ? ", depth in tile memory" : "");
   return true;
}

static void metal_setup(struct retro_hw_render_callback *cb, retro_environment_t env)
{
   (void)env;
   cb->context_type = RETRO_HW_CONTEXT_METAL;
   cb->version_major = 0;
   cb->version_minor = 0;
   /* everything stays as it is when the frontend restarts its video, for
    * fullscreen say: it keeps the device and the queue (frontend_look) */
   cb->cache_context = true;
}

const rhi_backend_t rhi_backend_metal =
{
   "metal",
   RETRO_HW_CONTEXT_METAL,
   0,
   metal_setup,
   metal_reset,
   metal_destroy,
   metal_frame_begin,
   metal_frame_ready,
   metal_frame_end,
   metal_texture_image,
   metal_texture_sub,
   metal_texture_free,
   metal_clear,
   metal_draw,
   NULL,
   metal_shaders,
   metal_fixed_begin,
   metal_fixed_end
};

#endif
