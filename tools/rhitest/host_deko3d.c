/* A frontend's side of libretro's deko3d interface over a stand-in for
 * deko3d (deko3d/model.c), enough to run the renderer off the console and
 * read its picture back.
 *
 *   host_deko3d OUT.rgba [frames] [plain CORE.so GAME.pak]
 *
 * Draws the scene for @frames steps and writes the last picture; with a
 * core and its content, runs the core itself for @frames frames instead,
 * as a frontend would, and expects a picture. The GPU is always behind: a
 * frame has not run when the next begins. Fails on any rule of deko3d's,
 * or of the interface's, that is broken. */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dlfcn.h>

#include <libretro_deko3d.h>

#include "../../ref_gl/rhi/rhi.h"
#include "../../ref_gl/rhi/shaders/q2_dksh.inc"
#include "deko3d/model.h"
#include "scene.h"

/* (RetroArch's: a frame fewer than the images it swaps, three of them) */
#define SYNC_COUNT 2

static DkDevice device;
static unsigned sync_index;
static DkImage last_image, shown[SYNC_COUNT];
static bool have_image, have_shown[SYNC_COUNT];
static unsigned image_width, image_height, withdrawn, fails;

/* RHITEST_SKIP=n: the frontend fast-forwarding shows one frame in n + 1,
 * its sync index stays put over the rest and nothing submitted meanwhile
 * runs until it is waited for. RHITEST_STALL=from:to: over those runs the
 * GPU does nothing at all, and a core that waits for it has stopped. */
static unsigned skip_frames, skip_count, stall_from, stall_to, stall_waits, waits_before;
static unsigned core_runs;
static int stalled(void) { return stall_to && core_runs >= stall_from && core_runs < stall_to; }

static void wrong(const char *what)
{
   fprintf(stderr, "host_deko3d: %s\n", what);
   fails++;
}

static void set_image(void *handle, const struct retro_deko3d_image *image, const DkFence *acquire)
{
   (void)handle;
   if (!image)
   {
      have_image = false;
      withdrawn++;
      model_holds(NULL);
      return;
   }
   if (!acquire || !model_fence_flushed(acquire))
      wrong("a picture handed over with no fence, or one of commands not on their way");
   if (image->x || image->y || image->width != image->image_width || image->height != image->image_height)
      wrong("a picture that is not the whole of its image");
   last_image = *image->image;
   image_width = image->width;
   image_height = image->height;
   have_image = true;
   model_holds(&last_image);
}
static uint32_t get_sync_index(void *handle) { (void)handle; return sync_index; }
static uint32_t get_sync_index_mask(void *handle) { (void)handle; return (1u << SYNC_COUNT) - 1; }
/* (nothing, as in RetroArch: the index was waited for before retro_run) */
static void wait_sync_index(void *handle) { (void)handle; }

static struct retro_hw_render_interface_deko3d iface;

static void RETRO_CALLCONV logger(enum retro_log_level level, const char *fmt, ...)
{
   va_list ap;
   if (level < RETRO_LOG_WARN && !getenv("RHITEST_VERBOSE"))
      return;
   va_start(ap, fmt);
   vfprintf(stderr, fmt, ap);
   va_end(ap);
}

/* A frame is shown: the frontend's queue reads the picture until its sync
 * index comes round again */
static void next_index(void)
{
   if (have_image)
   {
      shown[sync_index] = last_image;
      have_shown[sync_index] = true;
      model_reads(&last_image, true);
   }
   sync_index = (sync_index + 1) % SYNC_COUNT;
   if (have_shown[sync_index])
      model_reads(&shown[sync_index], false);
   have_shown[sync_index] = false;
}

static void frame_shown(void)
{
   if (skip_frames && ++skip_count % (skip_frames + 1))
      return;
   if (!stalled())
      next_index();
}

#define CORE_CONTEXT RETRO_HW_CONTEXT_DEKO3D
#define core_log logger
#define core_frame_shown frame_shown
static void run_done(void);
#define core_run_done run_done
#include "core_host.h"

static void run_done(void)
{
   if (stalled())
   {
      stall_waits += model_waits - waits_before;
      waits_before = model_waits;
      return;
   }
   waits_before = model_waits;
   if (skip_frames && core_runs % (skip_frames + 1))
      return;
   model_run(1);
}

static void queue_idle(void)
{
   unsigned i;
   model_run(0);
   for (i = 0; i < SYNC_COUNT; i++)
      if (have_shown[i])
      {
         model_reads(&shown[i], false);
         have_shown[i] = false;
      }
}

static bool environment(unsigned cmd, void *data)
{
   if (cmd == RETRO_ENVIRONMENT_GET_HW_RENDER_INTERFACE)
   {
      *(const struct retro_hw_render_interface_deko3d **)data = &iface;
      return true;
   }
   return core_environment(cmd, data);
}

/* The picture handed over last, its top row first */
static unsigned char *read_back(void)
{
   unsigned char *picture = (unsigned char *)malloc((size_t)image_width * image_height * 4);
   model_read_back(&last_image, picture);
   return picture;
}

static int core_main(int frames, char **argv)
{
   const char *limit;
   if (core_run("host_deko3d", argv[4], argv[5], frames, environment, queue_idle))
      return 1;
   if (!have_image)
   {
      wrong("the core handed over nothing");
      return 1;
   }
   if (core_hw.bottom_left_origin)
      wrong("the picture's top row is its first, and the core says otherwise");
   if (core_picture_check("host_deko3d", argv[1], read_back()))
      fails++;
   printf("core: %u memory blocks, %lu copies, %lu draws, %u waits for the GPU\n", model_blocks, model_copies, model_draws, model_waits);
   if ((limit = getenv("RHITEST_MEMORY")) && model_blocks > (unsigned)atoi(limit))
      wrong("the core allocated memory by the texture");
   if ((limit = getenv("RHITEST_UPLOADS")) && model_copies > strtoul(limit, NULL, 10))
      wrong("the core uploaded more than a level's textures once");
   if (stall_waits)
      wrong("the core waited for the GPU in a frame of play");
   if (!skip_frames && model_waits)
      wrong("the core waited for a GPU one frame behind");
   /* the context goes, and leaves nothing on the frontend's device */
   queue_idle();
   core_hw.context_destroy();
   dkDeviceDestroy(device);
   return fails || model_faults ? 1 : 0;
}

/* One frame of the scene, at @width x @height; the last picture stays the
 * scene's own */
static void scene_frame(int step, unsigned width, unsigned height, bool load)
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
   if (!rhi_frame_end(&w, &h) || w != width || h != height || image_width != width || image_height != height)
      wrong("a frame handed over nothing, or another size");
}

int main(int argc, char **argv)
{
   DkDeviceMaker maker;
   int frames = argc > 2 ? atoi(argv[2]) : 1, step;
   unsigned char *picture;
   FILE *f;
   if (argc < 2)
      return 2;
   model_shader(NULL, "ref_gl/rhi/shaders/deko3d/q2_fsh.glsl");
   model_shader(q2_vsh_dksh, "ref_gl/rhi/shaders/deko3d/q2_vsh.glsl");
   model_shader(q2_warp_vsh_dksh, "ref_gl/rhi/shaders/deko3d/q2_warp_vsh.glsl");
   model_shader(q2_model_vsh_dksh, "ref_gl/rhi/shaders/deko3d/q2_model_vsh.glsl");
   model_shader(q2_particle_vsh_dksh, "ref_gl/rhi/shaders/deko3d/q2_particle_vsh.glsl");
   dkDeviceMakerDefaults(&maker);
   maker.flags = DkDeviceFlags_DepthZeroToOne | DkDeviceFlags_OriginUpperLeft;
   device = dkDeviceCreate(&maker);
   if (!device)
      return 77;
   iface.interface_type = RETRO_HW_RENDER_INTERFACE_DEKO3D;
   iface.interface_version = RETRO_HW_RENDER_INTERFACE_DEKO3D_VERSION;
   iface.handle = &iface;
   iface.device = device;
   iface.set_image = set_image;
   iface.get_sync_index = get_sync_index;
   iface.get_sync_index_mask = get_sync_index_mask;
   iface.wait_sync_index = wait_sync_index;
   skip_frames = getenv("RHITEST_SKIP") ? (unsigned)atoi(getenv("RHITEST_SKIP")) : 0;
   if (getenv("RHITEST_STALL"))
      sscanf(getenv("RHITEST_STALL"), "%u:%u", &stall_from, &stall_to);

   if (argc > 5)
   {
      snprintf(core_dir, sizeof(core_dir), "%s.dir", argv[1]);
      return core_main(frames, argv);
   }
   rhi_install(&rhi_backend_deko3d);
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
            scene_frame(0, i < SYNC_COUNT ? 200 : SCENE_WIDTH, i < SYNC_COUNT ? 150 : SCENE_HEIGHT, false);
            next_index();
            model_run(1);
         }
         /* (and frames the frontend skips: one index for them all, and the
          * GPU runs nothing it is not waited for) */
         for (i = 0; i < 12; i++)
            scene_frame(0, i % 3 ? SCENE_WIDTH : 200, i % 3 ? SCENE_HEIGHT : 150, false);
      }
      scene_frame(step, SCENE_WIDTH, SCENE_HEIGHT, step == 0);
      next_index();
      model_run(1);
   }
   /* frames of uploads alone, over every sync index: none is a picture,
    * and the one handed over stands */
   for (step = 0; step < SYNC_COUNT; step++)
   {
      unsigned w, h;
      rhi_frame_begin(SCENE_WIDTH, SCENE_HEIGHT, 1000.0f / 60.0f);
      scene_touch();
      if (rhi_frame_end(&w, &h))
         wrong("a frame of uploads alone was handed over as a picture");
      next_index();
      model_run(1);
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
   if (!withdrawn)
      wrong("the context went, and the frontend still has its picture");
   dkDeviceDestroy(device);
   printf("scene: %lu draws, %lu copies, %u waits for the GPU\n", model_draws, model_copies, model_waits);
   return fails || model_faults ? 1 : 0;
}
