/* Running the core itself, as a frontend does: what the hosts share. The
 * host defines CORE_CONTEXT (the RETRO_HW_CONTEXT_ it gives), core_log
 * (its retro_log_printf_t) and core_frame_shown() (called for every
 * frame handed over), then includes this. */
#ifndef RHITEST_CORE_HOST_H
#define RHITEST_CORE_HOST_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <libretro.h>

#ifdef _WIN32
#include <windows.h>
#define CORE_OPEN(path) ((void *)LoadLibraryA(path))
#define CORE_SYM(lib, name) ((void *)GetProcAddress((HMODULE)(lib), name))
#else
#include <dlfcn.h>
#define CORE_OPEN(path) dlopen(path, RTLD_NOW | RTLD_LOCAL)
#define CORE_SYM(lib, name) dlsym(lib, name)
#endif

static struct retro_hw_render_callback core_hw;
static unsigned core_frames, core_runs;
static unsigned core_width, core_height;
static bool core_is_before;          /* the game of RHITEST_BEFORE plays */
static unsigned core_soft_frames;    /* drawn in software, and all of them: */
static unsigned long core_soft_hash = 2166136261u;
static char core_dir[1024];

/* Save states (qcommon/savestate.c) on a renderer. RHITEST_STATE=n: past the
 * middle a state is saved, n frames are played that nobody hears, and the
 * state is loaded: the last picture is what it is without. RHITEST_AHEAD=n:
 * from the start on a frame nobody sees or hears, a state, n more of which the
 * last is shown, and the state again: the last picture is that of n frames
 * later. */
static bool core_unseen, core_unheard;
static enum retro_execution_phase core_phase;
static int core_context;

/* what a core asks beside the render interface */
/* (whether the core has the option of its drawing resolution hidden: it
 * is, while the frontend's upscaler says what size to draw at) */
static bool core_resolution_hidden;

static bool core_environment(unsigned cmd, void *data)
{
   switch (cmd)
   {
      case RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY:
      {
         const struct retro_core_option_display *display = (const struct retro_core_option_display *)data;
         if (display && display->key && !strcmp(display->key, "vitaquakeii_resolution"))
            core_resolution_hidden = !display->visible;
         return true;
      }
      case RETRO_ENVIRONMENT_GET_LOG_INTERFACE:
         ((struct retro_log_callback *)data)->log = core_log;
         return true;
      case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT:
      case RETRO_ENVIRONMENT_SET_INPUT_DESCRIPTORS:
         return true;
      case RETRO_ENVIRONMENT_GET_CAN_DUPE:
         *(bool *)data = true;
         return true;
      case RETRO_ENVIRONMENT_GET_AUDIO_VIDEO_ENABLE:
      {
         /* (RHITEST_HINT with RHITEST_SKIP=n: the core is told which
          * frames are skipped, as RetroArch tells it - all but one in
          * n + 1) */
         unsigned skip = getenv("RHITEST_SKIP") ? (unsigned)atoi(getenv("RHITEST_SKIP")) : 0;
         if (getenv("RHITEST_AHEAD"))
         {
            *(int *)data = (core_unseen ? 0 : RETRO_AV_ENABLE_VIDEO) | (core_unheard ? 0 : RETRO_AV_ENABLE_AUDIO);
            return true;
         }
         if (!getenv("RHITEST_HINT"))
            return false;
         *(int *)data = RETRO_AV_ENABLE_AUDIO | ((core_runs + 1) % (skip + 1) ? 0 : RETRO_AV_ENABLE_VIDEO);
         return true;
      }
      case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY:
      case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY:
         *(const char **)data = core_dir;
         return true;
      case RETRO_ENVIRONMENT_GET_PREFERRED_HW_RENDER:
         *(unsigned *)data = CORE_CONTEXT;
         return true;
      case RETRO_ENVIRONMENT_SET_HW_RENDER:
      {
         struct retro_hw_render_callback *cb = (struct retro_hw_render_callback *)data;
         /* (RHITEST_BEFORE_CONTEXT: the game before is given a context of
          * any kind, which never comes up) */
         if (cb->context_type != CORE_CONTEXT && !(core_is_before && getenv("RHITEST_BEFORE_CONTEXT")))
            return false;
         core_hw = *cb;
         return true;
      }
      case RETRO_ENVIRONMENT_GET_VARIABLE:
      {
         struct retro_variable *var = (struct retro_variable *)data;
         var->value = NULL;
         /* (RHITEST_RENDERER: the renderer option, "auto" without it) */
         if (!strcmp(var->key, "vitaquakeii_renderer"))
            var->value = getenv("RHITEST_RENDERER") ? getenv("RHITEST_RENDERER") : "auto";
         /* (...and another one for the game that is played before) */
         if (core_is_before && !strcmp(var->key, "vitaquakeii_renderer") && getenv("RHITEST_BEFORE_RENDERER"))
            var->value = getenv("RHITEST_BEFORE_RENDERER");
         return var->value != NULL;
      }
      case RETRO_ENVIRONMENT_GET_SAVESTATE_CONTEXT:
         if (data)
            *(int *)data = core_context;
         return true;
      case RETRO_ENVIRONMENT_GET_EXECUTION_PHASE:
         *(enum retro_execution_phase *)data = core_phase;
         return true;
      default:
         break;
   }
   return false;
}

static void RETRO_CALLCONV core_video(const void *data, unsigned width, unsigned height, size_t pitch)
{
   core_runs++;
   if (data == RETRO_HW_FRAME_BUFFER_VALID)
   {
      core_frames++;
      core_width = width;
      core_height = height;
      core_frame_shown();
   }
   else if (data)
   {
      unsigned x, y;
      core_soft_frames++;
      for (y = 0; y < height; y++)
         for (x = 0; x < width * 2; x++)
            core_soft_hash = ((core_soft_hash ^ ((const unsigned char *)data)[y * pitch + x]) * 16777619u) & 0xffffffffu;
   }
}
#include "audio_check.h"

static void RETRO_CALLCONV core_audio(int16_t l, int16_t r) { (void)l; (void)r; }
static size_t RETRO_CALLCONV core_audio_batch(const int16_t *d, size_t frames) { if (!core_unheard) audio_take(d, frames); return frames; }
static void RETRO_CALLCONV core_poll(void) { }
/* RHITEST_PAD="run:button:runs", as host_soft has it, but one only */
static int16_t RETRO_CALLCONV core_input(unsigned port, unsigned device, unsigned index, unsigned id)
{
   const char *script = getenv("RHITEST_PAD");
   unsigned at, button, held;

   (void)index;
   if (!script || port || device != RETRO_DEVICE_JOYPAD || sscanf(script, "%u:%u:%u", &at, &button, &held) != 3
         || core_runs < at || core_runs >= at + held || button >= 15)
      return 0;
   return id == RETRO_DEVICE_ID_JOYPAD_MASK ? (int16_t)(1 << button) : id == button;
}

/* What RHITEST_STATE and RHITEST_AHEAD ask for, after the frame @i of @frames */
static int core_states(void *lib, const char *who, int i, int frames, void (RETRO_CALLCONV *run)(void))
{
   static void *mine;
   int ahead = getenv("RHITEST_AHEAD") ? atoi(getenv("RHITEST_AHEAD")) : 0;
   int again = getenv("RHITEST_STATE") ? atoi(getenv("RHITEST_STATE")) : 0;
   size_t (RETRO_CALLCONV *size_of)(void);
   bool (RETRO_CALLCONV *save)(void *, size_t);
   bool (RETRO_CALLCONV *restore)(const void *, size_t);
   unsigned was = core_runs;
   int k, n = ahead ? ahead : again;
   size_t size;

   if (!n || (!ahead && i != frames * 5 / 8))
      return 0;
   *(void **)&size_of = CORE_SYM(lib, "retro_serialize_size");
   *(void **)&save    = CORE_SYM(lib, "retro_serialize");
   *(void **)&restore = CORE_SYM(lib, "retro_unserialize");
   core_context = ahead ? RETRO_SAVESTATE_CONTEXT_RUNAHEAD_SAME_INSTANCE : RETRO_SAVESTATE_CONTEXT_NORMAL;
   size = size_of();
   if (!mine)
      mine = malloc(size);
   if (!size || !mine || !save(mine, size))
   {
      fprintf(stderr, "%s: no state is saved after frame %d\n", who, i);
      return 1;
   }
   core_unheard = true;
   for (k = 0; k < n; k++)
   {
      if (ahead)
      {
         core_phase  = RETRO_EXECUTION_PHASE_SPECULATIVE;
         core_unseen = core_unheard = k < n - 1;
      }
      run();
#ifdef core_run_done
      core_run_done();
#endif
   }
   core_phase   = RETRO_EXECUTION_PHASE_RETAINED;
   core_unseen  = core_unheard = false;
   core_runs    = was;
   if (!restore(mine, size))
   {
      fprintf(stderr, "%s: the state is not loaded after frame %d\n", who, i);
      return 1;
   }
   return 0;
}

/* Runs @core on @game for @frames frames with @environment; in the
 * middle the context is lost and made again, as when the frontend's video
 * driver starts over (@idle: called first, when everything submitted has
 * to have run). Returns 0 when the core ran. */
/* tools/rhitest/alloc_count.c, when it is preloaded */
#if defined(__GNUC__) && !defined(_WIN32)
extern void rhitest_alloc_arm(int on) __attribute__((weak));
extern unsigned long rhitest_alloc_count(const char *module) __attribute__((weak));
#else
#define rhitest_alloc_arm ((void (*)(int))0)
#define rhitest_alloc_count ((unsigned long (*)(const char *))0)
#endif

static int core_run(const char *who, const char *core, const char *game, int frames,
      retro_environment_t environment, void (*idle)(void))
{
   void *lib = CORE_OPEN(core);
   struct retro_game_info info;
   void (RETRO_CALLCONV *set_environment)(retro_environment_t);
   void (RETRO_CALLCONV *set_video)(retro_video_refresh_t);
   void (RETRO_CALLCONV *set_audio)(retro_audio_sample_t);
   void (RETRO_CALLCONV *set_audio_batch)(retro_audio_sample_batch_t);
   void (RETRO_CALLCONV *set_poll)(retro_input_poll_t);
   void (RETRO_CALLCONV *set_input)(retro_input_state_t);
   void (RETRO_CALLCONV *init)(void);
   bool (RETRO_CALLCONV *load)(const struct retro_game_info *);
   void (RETRO_CALLCONV *run)(void);
   void (RETRO_CALLCONV *av_info)(struct retro_system_av_info *);
   struct retro_system_av_info av;
   int i;
   if (!lib)
   {
      fprintf(stderr, "%s: cannot load the core %s\n", who, core);
      return 1;
   }
#define CORE_GET(var, name) \
   *(void **)&var = CORE_SYM(lib, name); \
   if (!var) { fprintf(stderr, "%s: the core has no %s\n", who, name); return 1; }
   CORE_GET(set_environment, "retro_set_environment")
   CORE_GET(set_video, "retro_set_video_refresh")
   CORE_GET(set_audio, "retro_set_audio_sample")
   CORE_GET(set_audio_batch, "retro_set_audio_sample_batch")
   CORE_GET(set_poll, "retro_set_input_poll")
   CORE_GET(set_input, "retro_set_input_state")
   CORE_GET(init, "retro_init")
   CORE_GET(load, "retro_load_game")
   CORE_GET(run, "retro_run")
   CORE_GET(av_info, "retro_get_system_av_info")
#undef CORE_GET
   set_environment(environment);
   set_video(core_video);
   set_audio(core_audio);
   set_audio_batch(core_audio_batch);
   set_poll(core_poll);
   set_input(core_input);
   memset(&info, 0, sizeof(info));
   /* (another game first, played a while and put away: the core is loaded
    * once, as a frontend it is linked into has it) */
   if (getenv("RHITEST_BEFORE"))
   {
      void (RETRO_CALLCONV *unload)(void);
      void (RETRO_CALLCONV *deinit)(void);
      *(void **)&unload = CORE_SYM(lib, "retro_unload_game");
      *(void **)&deinit = CORE_SYM(lib, "retro_deinit");
      core_is_before = true;
      init();
      info.path = getenv("RHITEST_BEFORE");
      if (!unload || !deinit || !load(&info))
      {
         fprintf(stderr, "%s: the core did not load %s\n", who, info.path);
         return 1;
      }
      if (!getenv("RHITEST_BEFORE_CONTEXT"))
      {
         if (core_hw.context_reset)
            core_hw.context_reset();
         for (i = 0; i < 100; i++)
            run();
         idle();
         if (core_hw.context_destroy)
            core_hw.context_destroy();
      }
      unload();
      deinit();
      core_runs = core_frames = core_soft_frames = 0;
      core_soft_hash = 2166136261u;
      memset(&core_hw, 0, sizeof(core_hw));
      core_is_before = false;
   }
   init();
   info.path = game;
   if (!load(&info))
   {
      fprintf(stderr, "%s: the core did not load %s\n", who, game);
      return 1;
   }
   /* (what is drawn in software, where that is asked for, is known by its
    * hash: there is no picture for the host to read) */
   if (getenv("RHITEST_RENDERER") && !strcmp(getenv("RHITEST_RENDERER"), "software"))
   {
      for (i = 0; i < frames; i++)
         run();
      printf("core: %u frames in software, hash %08lx\n", core_soft_frames, core_soft_hash);
      exit(core_soft_frames && !core_frames && !core_hw.context_reset ? 0 : 1);
   }
   if (!core_hw.context_reset)
   {
      fprintf(stderr, "%s: the core asked for no context of this host's\n", who);
      return 1;
   }
   core_hw.context_reset();
   for (i = 0; i < frames; i++)
   {
      if (i == frames / 2 && frames >= 8)
      {
         idle();
         core_hw.context_destroy();
         core_hw.context_reset();
      }
      if (rhitest_alloc_arm && i == frames - frames / 4)
         rhitest_alloc_arm(1);
      core_unseen = core_unheard = getenv("RHITEST_AHEAD") != NULL;
      run();
      core_unseen = core_unheard = false;
#ifdef core_run_done
      /* (a frame's time passes at the frontend) */
      core_run_done();
#endif
      if (core_states(lib, who, i, frames, run))
         return 1;
   }
   if (rhitest_alloc_count)
   {
      /* (the driver allocates as it pleases: the core's own are counted) */
      unsigned long count = rhitest_alloc_count(core);
      printf("core: %lu allocations by the core in the last %d frames\n", count, frames / 4);
      if (count)
      {
         fprintf(stderr, "%s: the core allocates during play\n", who);
         return 1;
      }
   }
   idle();
   memset(&av, 0, sizeof(av));
   av_info(&av);
   if (audio_report(who, av.timing.sample_rate, av.timing.fps, (unsigned)frames))
      return 1;
   if (getenv("RHITEST_HINT"))
   {
      printf("core: %u of %d frames drawn\n", core_frames, frames);
      /* (what is not play is drawn whatever the frontend says) */
      if (core_frames > (unsigned)frames / 2)
      {
         fprintf(stderr, "%s: the core drew frames it was told would be skipped\n", who);
         return 1;
      }
   }
   if (!core_frames)
   {
      fprintf(stderr, "%s: the core handed over no frame\n", who);
      return 1;
   }
   return 0;
}

/* Whether the core's picture has something in it; writes it to @path */
static int core_picture_check(const char *who, const char *path, const unsigned char *rgba)
{
   unsigned distinct = 0, i;
   FILE *f = fopen(path, "wb");
   if (f)
   {
      fwrite(rgba, 1, (size_t)core_width * core_height * 4, f);
      fclose(f);
   }
   for (i = 0; i < core_width * core_height; i++)
      distinct += memcmp(rgba + i * 4, rgba, 3) != 0;
   printf("core: %u frames of %ux%u, %u pixels drawn over\n", core_frames, core_width, core_height, distinct);
   if (distinct < 1000)
   {
      fprintf(stderr, "%s: the core's picture is empty\n", who);
      return 1;
   }
   return 0;
}

#endif
