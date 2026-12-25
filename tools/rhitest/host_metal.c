/* A frontend's side of libretro's Metal interface, enough to run the
 * renderer off screen and read its picture back: on a stand-in for Metal
 * (metal/mtlsim.h, HOST_MTLSIM) where there is no Mac, and on Metal
 * itself where there is one.
 *
 *   host_metal OUT.rgba [frames] [plain CORE GAME.pak]
 *
 * Draws the scene for @frames steps and writes the last picture; with a
 * core and its content, runs the core itself for @frames frames instead,
 * as a frontend would, and expects a picture.
 *
 * The core's picture is read on the queue the core draws on, as a frontend
 * draws from it there, and twice: when it is handed over, and at the last
 * moment the interface lets a frontend read it - when the sync index has
 * come round to where it was. The two have to be the same picture: the
 * core may have drawn since, but not into that.
 *
 * On the stand-in the GPU is always behind (RHITEST_LAG frames, 2), the
 * core is held to Metal's rules, it may not wait for the GPU at all, and
 * only the last RHITEST_DRAWN frames (8) are drawn, the rest checked.
 * RHITEST_SKIP=n: the frontend fast-forwarding shows one frame in n + 1,
 * its sync index stays put over the rest and the GPU gets to nothing in
 * between. RHITEST_STALL=from:to: over those runs the GPU does nothing at
 * all. RHITEST_RESTART=n: after that run the frontend restarts its video,
 * as for fullscreen - the device and the queue stay, the interface is
 * another, its picture and its sync index are gone - and the core, which
 * asked to keep its context, is not told. MTLSIM_TILED=0: the GPU is not
 * one of Apple's. */
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <objc/message.h>
#include <objc/runtime.h>

#include <libretro_metal.h>

#include "../../ref_gl/rhi/rhi.h"
#include "scene.h"
#ifdef HOST_MTLSIM
#include "metal/mtlsim.h"
#else
extern id MTLCreateSystemDefaultDevice(void);
#endif

#define SYNC_COUNT 3
#define MAX_READS 64

typedef unsigned long nsuint;
typedef struct { nsuint width, height, depth; } mtl_size_t;
typedef struct { nsuint x, y, z; } mtl_origin_t;

static void (*msg)(void) = (void (*)(void))objc_msgSend;
#define SEL_(name) sel_registerName(name)
static id send(id o, const char *name) { return ((id (*)(id, SEL))msg)(o, SEL_(name)); }
static void release(id *o) { if (*o) send(*o, "release"); *o = NULL; }
static id pool_new(void) { return send((id)objc_getClass("NSAutoreleasePool"), "new"); }

static id device, queue, texture;
/* the interface, and the one it is after the frontend restarted its video */
static struct retro_hw_render_interface_metal ifaces[2];
static unsigned iface_now;
#define iface ifaces[iface_now]
static unsigned restart_at;
static unsigned sync_index, withdrawn, fails, shown_count, held_count;
static unsigned image_width, image_height;
static bool fresh;
/* what the frontend made of the stand-in's: not the core's doing */
static unsigned long host_made;
static unsigned host_waits;

/* A picture read: into a buffer, by a copy on the queue */
typedef struct read_t
{
   id buffer, commands;
   unsigned width, height;
} read_t;
/* the pictures a frontend has still to draw from, by the index they came
 * under, with what each was when it was handed over */
static struct { id tex; read_t early; unsigned width, height; } waiting[SYNC_COUNT];
/* pairs to compare, when the GPU has got to both */
static struct { read_t early, late; } pairs[MAX_READS];
static unsigned pair_count;

static unsigned skip_frames, skip_count, stall_from, stall_to, lag_frames = 2, drawn_frames = 8, total_frames;
static unsigned core_runs;
#ifdef HOST_MTLSIM
static unsigned pending_at[8];
#endif
static int stalled(void) { return stall_to && core_runs >= stall_from && core_runs < stall_to; }

static void wrong(const char *what)
{
   fprintf(stderr, "host_metal: %s\n", what);
   fails++;
}

static void read_begin(read_t *r, id tex, unsigned width, unsigned height)
{
   id pool = pool_new(), blit;
   mtl_origin_t zero;
   mtl_size_t size;
   memset(&zero, 0, sizeof(zero));
   size.width = width;
   size.height = height;
   size.depth = 1;
   r->width = width;
   r->height = height;
   r->buffer = ((id (*)(id, SEL, nsuint, nsuint))msg)(device, SEL_("newBufferWithLength:options:"), (nsuint)width * height * 4, 0);
   host_made++;
   r->commands = send(send(queue, "commandBuffer"), "retain");
   blit = send(r->commands, "blitCommandEncoder");
   ((void (*)(id, SEL, id, nsuint, nsuint, mtl_origin_t, mtl_size_t, id, nsuint, nsuint, nsuint))msg)(blit,
         SEL_("copyFromTexture:sourceSlice:sourceLevel:sourceOrigin:sourceSize:"
            "toBuffer:destinationOffset:destinationBytesPerRow:destinationBytesPerImage:"),
         tex, 0, 0, zero, size, r->buffer, 0, (nsuint)width * 4, (nsuint)width * height * 4);
   send(blit, "endEncoding");
   send(r->commands, "commit");
   send(pool, "drain");
}

static bool read_done(const read_t *r)
{
   return ((nsuint (*)(id, SEL))msg)(r->commands, SEL_("status")) >= 4;
}

static void read_end(read_t *r)
{
   release(&r->buffer);
   release(&r->commands);
}

/* the pairs the GPU has got to, held to each other */
static void pairs_look(void)
{
   unsigned i, kept = 0;
   for (i = 0; i < pair_count; i++)
   {
      if (!read_done(&pairs[i].early) || !read_done(&pairs[i].late))
      {
         pairs[kept++] = pairs[i];
         continue;
      }
      held_count++;
      if (memcmp(send(pairs[i].early.buffer, "contents"), send(pairs[i].late.buffer, "contents"),
               (size_t)pairs[i].early.width * pairs[i].early.height * 4))
         wrong("a picture drawn from late is not the picture that was handed over");
      read_end(&pairs[i].early);
      read_end(&pairs[i].late);
   }
   pair_count = kept;
}

static void set_texture(void *handle, void *tex)
{
   if (handle != iface.handle)
      wrong("the core called through an interface the frontend no longer has");
   if (tex)
      send((id)tex, "retain");
   else
      withdrawn++;
   release(&texture);
   texture = (id)tex;
   fresh = tex != NULL;
}
static unsigned get_sync_index(void *handle)
{
   if (handle != iface.handle)
      wrong("the core asked an interface the frontend no longer has for its sync index");
   return sync_index;
}
static unsigned get_sync_index_mask(void *handle) { (void)handle; return (1u << SYNC_COUNT) - 1; }
/* (a frame is committed when video_refresh returns) */
static void wait_sync_index(void *handle) { (void)handle; }

static void RETRO_CALLCONV logger(enum retro_log_level level, const char *fmt, ...)
{
   va_list ap;
   if (level < RETRO_LOG_WARN && !getenv("RHITEST_VERBOSE"))
      return;
   va_start(ap, fmt);
   vfprintf(stderr, fmt, ap);
   va_end(ap);
}

/* A frame is shown: the frontend draws from the picture now, and may go
 * on doing so until its sync index comes round again */
static void next_index(unsigned width, unsigned height)
{
   if (texture && fresh)
   {
      nsuint tw = ((nsuint (*)(id, SEL))msg)(texture, SEL_("width"));
      nsuint th = ((nsuint (*)(id, SEL))msg)(texture, SEL_("height"));
      nsuint format = ((nsuint (*)(id, SEL))msg)(texture, SEL_("pixelFormat"));
      /* (RGBA8Unorm, BGRA8Unorm: what is shown as it is) */
      if (width > tw || height > th || (format != 70 && format != 80))
         wrong("the core's texture is smaller than its frame, or of a format that is not a frame's");
      else
      {
         send(texture, "retain");
         waiting[sync_index].tex = texture;
         waiting[sync_index].width = width;
         waiting[sync_index].height = height;
         read_begin(&waiting[sync_index].early, texture, width, height);
      }
      image_width = width;
      image_height = height;
      fresh = false;
      shown_count++;
   }
   sync_index = (sync_index + 1) % SYNC_COUNT;
   if (waiting[sync_index].tex)
   {
      if (pair_count == MAX_READS)
         wrong("more pictures waiting to be compared than a GPU so far behind allows");
      else
      {
         pairs[pair_count].early = waiting[sync_index].early;
         read_begin(&pairs[pair_count].late, waiting[sync_index].tex, waiting[sync_index].width, waiting[sync_index].height);
         pair_count++;
      }
      release(&waiting[sync_index].tex);
   }
   pairs_look();
}

/* the GPU gets to all but the last @frames frames' work */
static void gpu_advance(unsigned frames)
{
#ifdef HOST_MTLSIM
   unsigned now = mtlsim_pending(queue), i;
   for (i = 7; i > 0; i--)
      pending_at[i] = pending_at[i - 1];
   pending_at[0] = now;
   if (frames > 7)
      frames = 7;
   /* (what was committed since that many frames ago stays) */
   mtlsim_advance(queue, frames ? (now > pending_at[frames] ? now - pending_at[frames] : 0) : 0);
   if (!frames)
      memset(pending_at, 0, sizeof(pending_at));
#else
   /* (a real GPU goes as fast as it goes, and this host has no display to
    * keep it to a frame's time: the host waits where a display would, or
    * the core, which never does, would leave frames undrawn) */
   id pool = pool_new();
   id commands = send(queue, "commandBuffer");
   (void)frames;
   send(commands, "commit");
   send(commands, "waitUntilCompleted");
   send(pool, "drain");
#endif
   pairs_look();
}

static void frame_shown(void);
#define CORE_CONTEXT RETRO_HW_CONTEXT_METAL
#define core_log logger
#define core_frame_shown frame_shown
static void run_done(void);
#define core_run_done run_done
#include "core_host.h"

static void frame_shown(void)
{
   if (skip_frames && ++skip_count % (skip_frames + 1))
      return;
   if (!stalled())
      next_index(core_width, core_height);
}

#ifdef HOST_MTLSIM
static unsigned long made_before;
#endif

static void run_done(void)
{
#ifdef HOST_MTLSIM
   /* (only the last frames are drawn: the rest are checked) */
   mtlsim_draw = total_frames - core_runs <= drawn_frames;
   if (total_frames >= 8 && core_runs == total_frames - total_frames / 4)
      made_before = mtlsim_made - host_made;
#endif
   if (restart_at && core_runs == restart_at)
   {
      /* (the video driver that was is gone, with what it held; the GPU
       * goes on with what was committed) */
      unsigned i;
      release(&texture);
      fresh = false;
      for (i = 0; i < SYNC_COUNT; i++)
         if (waiting[i].tex)
         {
            release(&waiting[i].tex);
            read_end(&waiting[i].early);
         }
      ifaces[!iface_now] = iface;
      iface_now = !iface_now;
      iface.handle = &iface;
      sync_index = 0;
   }
   if (stalled())
      return;
   if (skip_frames && core_runs % (skip_frames + 1))
      return;
   gpu_advance(lag_frames);
}

/* everything committed has run */
static void queue_idle(void)
{
   unsigned i;
   gpu_advance(0);
   /* (the pictures not yet drawn from late: the frontend lets go of them) */
   for (i = 0; i < SYNC_COUNT; i++)
      if (waiting[i].tex)
      {
         release(&waiting[i].tex);
         read_end(&waiting[i].early);
      }
   pairs_look();
}

static bool environment(unsigned cmd, void *data)
{
   if (cmd == RETRO_ENVIRONMENT_GET_HW_RENDER_INTERFACE)
   {
      *(const struct retro_hw_render_interface_metal **)data = &iface;
      return true;
   }
   return core_environment(cmd, data);
}

/* The picture handed over last, its top row first */
static unsigned char *read_back(void)
{
   unsigned char *picture = (unsigned char *)calloc((size_t)image_width * image_height, 4);
   read_t r;
   if (!texture || !picture)
      return picture;
   read_begin(&r, texture, image_width, image_height);
   host_waits++;
   send(r.commands, "waitUntilCompleted");
   memcpy(picture, send(r.buffer, "contents"), (size_t)image_width * image_height * 4);
   if (((nsuint (*)(id, SEL))msg)(texture, SEL_("pixelFormat")) == 80)
   {
      size_t i;
      for (i = 0; i < (size_t)image_width * image_height; i++)
      {
         unsigned char b = picture[i * 4];
         picture[i * 4] = picture[i * 4 + 2];
         picture[i * 4 + 2] = b;
      }
   }
   read_end(&r);
   return picture;
}

/* What is left when the core's context has gone: nothing of the core's */
static int leave(void)
{
   release(&texture);
#ifdef HOST_MTLSIM
   mtlsim_advance(queue, 0);
   printf("metal: %u pictures shown, %u held to what they were, %u triangles, %lu draws, %lu copies into textures, "
         "%u waits for the GPU\n", shown_count, held_count, mtlsim_triangles, mtlsim_draws, mtlsim_copies,
         mtlsim_waits - host_waits);
   if (mtlsim_waits != host_waits)
      wrong("the core waited for the GPU");
   /* (the device and the queue are the frontend's) */
   if (mtlsim_alive() != 2)
   {
      fprintf(stderr, "host_metal: %u objects were never let go of\n", mtlsim_alive() - 2);
      fails++;
   }
   if (mtlsim_errors)
      fails++;
#else
   printf("metal: %u pictures shown, %u held to what they were\n", shown_count, held_count);
#endif
   release(&queue);
   release(&device);
   return fails ? 1 : 0;
}

static int core_main(int frames, char **argv)
{
   const char *limit;
   unsigned char *picture;
   if (core_run("host_metal", argv[4], argv[5], frames, environment, queue_idle))
      return 1;
   if (!texture)
   {
      wrong("the core handed over nothing");
      return 1;
   }
   if (core_hw.bottom_left_origin)
      wrong("the picture's top row is its first, and the core says otherwise");
   if (restart_at && !core_hw.cache_context)
      wrong("the core did not ask to keep its context over the frontend's restart");
   picture = read_back();
   if (core_picture_check("host_metal", argv[1], picture))
      fails++;
   free(picture);
#ifdef HOST_MTLSIM
   printf("core: %lu objects made on the GPU in the last %d frames\n", mtlsim_made - host_made - made_before, frames / 4);
   if (getenv("RHITEST_STEADY") && mtlsim_made - host_made != made_before)
      wrong("the core made buffers or textures in a frame of play");
   if ((limit = getenv("RHITEST_UPLOADS")) && mtlsim_copies > strtoul(limit, NULL, 10))
      wrong("the core uploaded more than a level's textures once");
#else
   (void)limit;
#endif
   /* the context goes, and leaves nothing on the frontend's device */
   queue_idle();
   core_hw.context_destroy();
   if (texture)
      wrong("the context went, and the frontend still has its picture");
   return leave();
}

/* One frame of the scene, at @width x @height; the last picture stays the
 * scene's own */
static void scene_frame(int step, unsigned width, unsigned height, bool load, bool shown)
{
   unsigned w, h, turn;
   rhi_frame_begin(width, height, 1000.0f / 60.0f);
   if (load)
      scene_load();
   scene_draw(step);
   /* (uploads and draws by turns, as many lights over many walls make
    * them, in a frame of a size that is thrown away) */
   for (turn = 0; width != SCENE_WIDTH && turn < 40; turn++)
   {
      scene_touch();
      scene_draw(step);
   }
   if (!rhi_frame_end(&w, &h) || w != width || h != height || !fresh)
      wrong("a frame handed over nothing, or another size");
   if (shown)
      next_index(width, height);
}

int main(int argc, char **argv)
{
   int frames = argc > 2 ? atoi(argv[2]) : 1, step;
   unsigned char *picture;
   FILE *f;
   if (argc < 2)
      return 2;
   if (!(device = MTLCreateSystemDefaultDevice()))
   {
      fprintf(stderr, "host_metal: no Metal device here\n");
      return 77;
   }
   if (!(queue = send(device, "newCommandQueue")))
      return 1;
   iface.interface_type = RETRO_HW_RENDER_INTERFACE_METAL;
   iface.interface_version = RETRO_HW_RENDER_INTERFACE_METAL_VERSION;
   iface.handle = &iface;
   iface.device = device;
   iface.command_queue = queue;
   iface.set_texture = set_texture;
   iface.get_sync_index = get_sync_index;
   iface.get_sync_index_mask = get_sync_index_mask;
   iface.wait_sync_index = wait_sync_index;
   skip_frames = getenv("RHITEST_SKIP") ? (unsigned)atoi(getenv("RHITEST_SKIP")) : 0;
   if (getenv("RHITEST_STALL"))
      sscanf(getenv("RHITEST_STALL"), "%u:%u", &stall_from, &stall_to);
   if (getenv("RHITEST_RESTART"))
      restart_at = (unsigned)atoi(getenv("RHITEST_RESTART"));
   if (getenv("RHITEST_LAG"))
      lag_frames = (unsigned)atoi(getenv("RHITEST_LAG"));
   if (getenv("RHITEST_DRAWN"))
      drawn_frames = (unsigned)atoi(getenv("RHITEST_DRAWN"));
   total_frames = (unsigned)frames;

   if (argc > 5)
   {
      snprintf(core_dir, sizeof(core_dir), "%s.dir", argv[1]);
#ifdef HOST_MTLSIM
      mtlsim_draw = total_frames <= drawn_frames;
#endif
      return core_main(frames, argv);
   }
   rhi_install(&rhi_backend_metal);
   if (!rhi_context_reset(environment, logger))
   {
      wrong("the renderer did not start");
      return 1;
   }
   for (step = 0; step < frames; step++)
   {
      if (frames > 1 && step == frames - 1)
      {
         int i;
         /* (another size and back, every index, the GPU behind) */
         for (i = 0; i < 2 * SYNC_COUNT; i++)
         {
            scene_frame(0, i < SYNC_COUNT ? 200 : SCENE_WIDTH, i < SYNC_COUNT ? 150 : SCENE_HEIGHT, false, true);
            gpu_advance(1);
         }
         /* (a texture changed between things drawn with it: each is drawn
          * with what the texture was then, in the one pass the frame is) */
         {
            unsigned w, h;
            rhi_frame_begin(SCENE_WIDTH, SCENE_HEIGHT, 1000.0f / 60.0f);
            scene_draw(0);
            scene_order();
            if (!rhi_frame_end(&w, &h) || !fresh)
               wrong("a frame handed over nothing");
            next_index(SCENE_WIDTH, SCENE_HEIGHT);
            gpu_advance(1);
            picture = read_back();
            for (i = 0; i < SCENE_ORDER; i++)
            {
               const unsigned char *first = picture + ((size_t)(180 + 8) * image_width + 8 + 40 * i + 8) * 4;
               const unsigned char *rest = picture + ((size_t)(180 + 24) * image_width + 8 + 40 * i + 24) * 4;
               if (memcmp(first, scene_order_colors[i], 3) || rest[0] != 255 || rest[1] != 255 || rest[2] != 255)
                  wrong("a texture changed between two draws was not, for each, what it was then");
            }
            free(picture);
         }
         /* (and frames the frontend skips: one index for them all, and the
          * GPU gets to nothing meanwhile: the frames the GPU has no room
          * for are not drawn, and nothing waits) */
         for (i = 0; i < 12; i++)
         {
            unsigned w, h;
            rhi_frame_begin(SCENE_WIDTH, SCENE_HEIGHT, 1000.0f / 60.0f);
            scene_draw(0);
            rhi_frame_end(&w, &h);
         }
         gpu_advance(0);
      }
      scene_frame(step, SCENE_WIDTH, SCENE_HEIGHT, step == 0, true);
      gpu_advance(1);
   }
   /* frames of uploads alone, over every sync index: none is a picture,
    * and the one handed over stands */
   for (step = 0; step < SYNC_COUNT; step++)
   {
      unsigned w, h;
      rhi_frame_begin(SCENE_WIDTH, SCENE_HEIGHT, 1000.0f / 60.0f);
      scene_touch();
      if (rhi_frame_end(&w, &h) || fresh)
         wrong("a frame of uploads alone was handed over as a picture");
      next_index(SCENE_WIDTH, SCENE_HEIGHT);
      gpu_advance(1);
   }
   queue_idle();
   picture = read_back();
   f = fopen(argv[1], "wb");
   if (!f)
      return 2;
   fwrite(picture, 1, (size_t)image_width * image_height * 4, f);
   fclose(f);
   free(picture);
   rhi_context_destroy();
   if (!withdrawn || texture)
      wrong("the context went, and the frontend still has its picture");
   return leave();
}
