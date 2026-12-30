/* host_soft: a frontend with no hardware context to give, so the core
 * has to fall back to its software renderer whatever renderer it was
 * asked for.
 *
 *    host_soft CORE GAME FRAMES RESOLUTION MAX_WIDTH MAX_HEIGHT
 *
 * RESOLUTION is the core's resolution option.  Passes when the core
 * hands over frames with something drawn, no larger than the maximum.
 * RHITEST_PICTURE=FILE has the last of them put there, as RGBA. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>

#include <libretro.h>

#ifdef _WIN32
#include <windows.h>
#define CORE_OPEN(path) ((void *)LoadLibraryA(path))
#define CORE_SYM(lib, name) ((void *)GetProcAddress((HMODULE)(lib), name))
#else
#include <dlfcn.h>
#define CORE_OPEN(path) dlopen(path, RTLD_NOW)
#define CORE_SYM(lib, name) dlsym(lib, name)
#endif

/* tools/rhitest/alloc_count.c, when it is preloaded */
#if defined(__GNUC__) && !defined(_WIN32)
extern void rhitest_alloc_arm(int on) __attribute__((weak));
extern unsigned long rhitest_alloc_count(const char *module) __attribute__((weak));
#else
#define rhitest_alloc_arm ((void (*)(int))0)
#define rhitest_alloc_count ((unsigned long (*)(const char *))0)
#endif

static const char *resolution;
static unsigned frames, runs, width, height, distinct;
/* (of every pixel of every frame) */
static double last_light[3];	/* (the last one's red, green and blue) */
static unsigned picture_hash = 2166136261u, last_hash;	/* (of all the pictures, and of the last) */

static void RETRO_CALLCONV logger(enum retro_log_level level, const char *fmt, ...)
{
   va_list ap;
   if (level < RETRO_LOG_WARN && !getenv("RHITEST_VERBOSE"))
      return;
   va_start(ap, fmt);
   vfprintf(stderr, fmt, ap);
   va_end(ap);
}

#include "audio_check.h"

/* RHITEST_LUMPY: a frontend whose buffer is full now and then - two
 * calls in every fifty take nothing. The core has to offer that sound
 * again, and all of it gets across unbroken. */
static unsigned audio_calls;
static int audio_refused(void)
{
   return getenv("RHITEST_LUMPY") && (audio_calls++ % 50) < 2;
}

static size_t RETRO_CALLCONV audio_batch_float(const float *data, size_t count)
{
   size_t i;
   if (audio_refused())
      return 0;
   for (i = 0; i < count; i++)
   {
      int16_t pair[2];
      /* (out of [-1, 1] is the core's error: it would show as a step) */
      pair[0] = (int16_t)(data[i * 2] * 32767.0f);
      pair[1] = (int16_t)(data[i * 2 + 1] * 32767.0f);
      if (data[i * 2] > 1.0f || data[i * 2] < -1.0f || data[i * 2 + 1] > 1.0f || data[i * 2 + 1] < -1.0f)
         pair[0] = pair[1] = (int16_t)((audio_frames & 1) ? 32767 : -32768);
      audio_take(pair, 1);
   }
   return count;
}

static bool RETRO_CALLCONV environment(unsigned cmd, void *data)
{
   switch (cmd)
   {
      case RETRO_ENVIRONMENT_GET_LOG_INTERFACE:
         ((struct retro_log_callback *)data)->log = logger;
         return true;
      case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT:
         return true;
      /* (RHITEST_HINT with RHITEST_SKIP=n: a frontend fast-forwarding,
       * which shows one frame in n + 1 and says so) */
      /* (RHITEST_FLOAT: a frontend that takes float samples) */
      case RETRO_ENVIRONMENT_GET_AUDIO_SAMPLE_BATCH_FLOAT:
         if (!getenv("RHITEST_FLOAT"))
            return false;
         ((struct retro_audio_sample_float_callback *)data)->batch = audio_batch_float;
         return true;
      case RETRO_ENVIRONMENT_GET_CAN_DUPE:
         if (!getenv("RHITEST_HINT"))
            return false;
         *(bool *)data = true;
         return true;
      case RETRO_ENVIRONMENT_GET_AUDIO_VIDEO_ENABLE:
      {
         unsigned skip = getenv("RHITEST_SKIP") ? (unsigned)atoi(getenv("RHITEST_SKIP")) : 0;
         if (!getenv("RHITEST_HINT"))
            return false;
         *(int *)data = RETRO_AV_ENABLE_AUDIO | ((runs + 1) % (skip + 1) ? 0 : RETRO_AV_ENABLE_VIDEO);
         return true;
      }
      case RETRO_ENVIRONMENT_SET_VARIABLE:
      {
         /* (an option the core sets itself: said, for run.sh to read) */
         const struct retro_variable *set = (const struct retro_variable *)data;
         if (set && set->key && set->value)
            printf("host_soft: the core set %s to %s\n", set->key, set->value);
         return true;
      }
      case RETRO_ENVIRONMENT_GET_VARIABLE:
      {
         struct retro_variable *var = (struct retro_variable *)data;
         var->value = NULL;
         if (!strcmp(var->key, "vitaquakeii_resolution"))
            var->value = resolution;
         /* (RHITEST_FPS, RHITEST_RATE, RHITEST_COLORED: the options of the
          * frame rate, the sound rate and colored light) */
         else if (!strcmp(var->key, "vitaquakeii_framerate"))
            var->value = getenv("RHITEST_FPS");
         else if (!strcmp(var->key, "vitaquakeii_sound_samplerate"))
            var->value = getenv("RHITEST_RATE");
         else if (!strcmp(var->key, "vitaquakeii_sw_colored_lighting"))
            var->value = getenv("RHITEST_COLORED");
         return var->value != NULL;
      }
      default:
         /* (SET_HW_RENDER among them: there is no context to have) */
         break;
   }
   return false;
}

static FILE *picture;	/* where this frame goes */

static void RETRO_CALLCONV video(const void *data, unsigned w, unsigned h, size_t pitch)
{
   unsigned x, y;
   runs++;
   if (!data || data == RETRO_HW_FRAME_BUFFER_VALID)
      return;
   frames++;
   width    = w;
   height   = h;
   distinct = 0;
   last_hash = 2166136261u;
   last_light[0] = last_light[1] = last_light[2] = 0;
   /* (RGB565) */
   for (y = 0; y < h; y++)
   {
      const unsigned short *row = (const unsigned short *)((const char *)data + y * pitch);
      for (x = 0; x < w; x++)
      {
         distinct += row[x] != ((const unsigned short *)data)[0];
         picture_hash = (picture_hash ^ row[x]) * 16777619u;
         last_hash = (last_hash ^ row[x]) * 16777619u;
         last_light[0] += row[x] >> 11;
         last_light[1] += (row[x] >> 5) & 63;
         last_light[2] += row[x] & 31;
         if (picture)
         {
            unsigned r = row[x] >> 11, g = (row[x] >> 5) & 63, b = row[x] & 31;
            putc((int)(r << 3 | r >> 2), picture);
            putc((int)(g << 2 | g >> 4), picture);
            putc((int)(b << 3 | b >> 2), picture);
            putc(255, picture);
         }
      }
   }
}

static void RETRO_CALLCONV audio(int16_t left, int16_t right) { (void)left; (void)right; }
static size_t RETRO_CALLCONV audio_batch(const int16_t *data, size_t count)
{
   if (audio_refused())
      return 0;
   audio_take(data, count);
   return count;
}
static void RETRO_CALLCONV input_poll(void) { }
/* RHITEST_PAD="run:button[:runs],...": the first pad's button (a
 * RETRO_DEVICE_ID_JOYPAD_ number) held from that run on, for three runs
 * or as many as given - a menu worked as a player works it. */
static int16_t RETRO_CALLCONV input_state(unsigned port, unsigned device, unsigned index, unsigned id)
{
   const char *script = getenv("RHITEST_PAD");
   int16_t mask = 0;
   /* RHITEST_STICK="run:runs[:l|r]": the left stick held forward, or to
    * that side, from that run on, for that many */
   if (!port && device == RETRO_DEVICE_ANALOG && index == RETRO_DEVICE_INDEX_ANALOG_LEFT
         && getenv("RHITEST_STICK"))
   {
      unsigned at = 0, held = 0;
      char     way = 'f';
      sscanf(getenv("RHITEST_STICK"), "%u:%u:%c", &at, &held, &way);
      if ((id == RETRO_DEVICE_ID_ANALOG_Y) != (way == 'f') || runs < at || runs >= at + held)
         return 0;
      return way == 'r' ? 32767 : -32767;
   }
   /* RHITEST_KEYS="run:key[:runs],...": a key of the keyboard (a RETROK_
    * number) held from that run on; RHITEST_MOUSE the same for the mouse
    * (a RETRO_DEVICE_ID_MOUSE_ number: a button, or the wheel a notch).
    * With either, the first port is given a keyboard and mouse. */
   if (!port && (device == RETRO_DEVICE_KEYBOARD || device == RETRO_DEVICE_MOUSE))
   {
      const char *keys = getenv(device == RETRO_DEVICE_KEYBOARD ? "RHITEST_KEYS" : "RHITEST_MOUSE");
      while (keys && *keys)
      {
         unsigned at = (unsigned)strtoul(keys, (char **)&keys, 10);
         unsigned key = 0, held = 3;
         if (*keys == ':')
            key = (unsigned)strtoul(keys + 1, (char **)&keys, 10);
         if (*keys == ':')
            held = (unsigned)strtoul(keys + 1, (char **)&keys, 10);
         if (key == id && runs >= at && runs < at + held)
            return 1;
         if (*keys == ',')
            keys++;
         else
            break;
      }
      return 0;
   }
   if (!script || port || device != RETRO_DEVICE_JOYPAD)
      return 0;
   while (*script)
   {
      unsigned at = (unsigned)strtoul(script, (char **)&script, 10);
      unsigned button = 0, held = 3;
      if (*script == ':')
         button = (unsigned)strtoul(script + 1, (char **)&script, 10);
      if (*script == ':')
         held = (unsigned)strtoul(script + 1, (char **)&script, 10);
      if (runs >= at && runs < at + held && button < 16)
         mask |= (int16_t)(1 << button);
      if (*script == ',')
         script++;
      else
         break;
   }
   if (id == RETRO_DEVICE_ID_JOYPAD_MASK)
      return mask;
   return (id < 16 && (mask & (1 << id))) ? 1 : 0;
}

int main(int argc, char **argv)
{
   void *lib;
   struct retro_game_info info;
   void (RETRO_CALLCONV *set)(void *);
   void (RETRO_CALLCONV *run)(void);
   bool (RETRO_CALLCONV *load)(const struct retro_game_info *);
   static const char *const setters[] = {
      "retro_set_environment", "retro_set_video_refresh", "retro_set_audio_sample",
      "retro_set_audio_sample_batch", "retro_set_input_poll", "retro_set_input_state"
   };
   void *callbacks[6];
   unsigned max_width, max_height;
   int i, count;

   if (argc != 7)
   {
      fprintf(stderr, "usage: host_soft CORE GAME FRAMES RESOLUTION MAX_WIDTH MAX_HEIGHT\n");
      return 2;
   }
   count      = atoi(argv[3]);
   resolution = argv[4];
   max_width  = (unsigned)atoi(argv[5]);
   max_height = (unsigned)atoi(argv[6]);
   *(void **)&callbacks[0] = (void *)environment;
   *(void **)&callbacks[1] = (void *)video;
   *(void **)&callbacks[2] = (void *)audio;
   *(void **)&callbacks[3] = (void *)audio_batch;
   *(void **)&callbacks[4] = (void *)input_poll;
   *(void **)&callbacks[5] = (void *)input_state;

   if (!(lib = CORE_OPEN(argv[1])))
   {
      fprintf(stderr, "host_soft: cannot load the core %s\n", argv[1]);
      return 1;
   }
   for (i = 0; i < 6; i++)
   {
      *(void **)&set = CORE_SYM(lib, setters[i]);
      if (!set)
         return 1;
      set(callbacks[i]);
   }
   *(void **)&run  = CORE_SYM(lib, "retro_init");
   *(void **)&load = CORE_SYM(lib, "retro_load_game");
   if (!run || !load)
      return 1;
   memset(&info, 0, sizeof(info));
   /* (RHITEST_REFUSED: a content first that does not load; the frontend puts
    * the core away after it as after any other) */
   if (getenv("RHITEST_REFUSED"))
   {
      void (RETRO_CALLCONV *deinit)(void);
      run();
      *(void **)&deinit = CORE_SYM(lib, "retro_deinit");
      info.path = getenv("RHITEST_REFUSED");
      if (!deinit || load(&info))
      {
         fprintf(stderr, "host_soft: the core loaded %s\n", info.path);
         return 1;
      }
      deinit();
   }
   /* (another game first, played a while and put away: the core is loaded
    * once, as a frontend it is linked into has it) */
   if (getenv("RHITEST_BEFORE"))
   {
      static const char *const ends[] = { "retro_unload_game", "retro_deinit" };
      void (RETRO_CALLCONV *step)(void);
      run();
      *(void **)&step = CORE_SYM(lib, "retro_run");
      if (getenv("RHITEST_BEFORE_SIZE"))
         resolution = getenv("RHITEST_BEFORE_SIZE");
      info.path = getenv("RHITEST_BEFORE");
      if (!step || !load(&info))
      {
         fprintf(stderr, "host_soft: the core did not load %s\n", info.path);
         return 1;
      }
      /* (RHITEST_BEFORE_FRAMES: how long; RHITEST_BEFORE_SIZE: at another
       * resolution than the one that is asked for by the second) */
      for (i = 0; i < (getenv("RHITEST_BEFORE_FRAMES") ? atoi(getenv("RHITEST_BEFORE_FRAMES")) : 100); i++)
         step();
      for (i = 0; i < 2; i++)
      {
         *(void **)&step = CORE_SYM(lib, ends[i]);
         if (!step)
            return 1;
         step();
      }
      frames = runs = 0;
      picture_hash = audio_hash = 2166136261u;
      resolution = argv[4];
   }
   run();
   *(void **)&run = CORE_SYM(lib, "retro_run");
   info.path = argv[2];
   if (!run || !load(&info))
   {
      fprintf(stderr, "host_soft: the core did not load %s\n", argv[2]);
      return 1;
   }
   if (getenv("RHITEST_KEYS") || getenv("RHITEST_MOUSE"))
   {
      void (RETRO_CALLCONV *port_device)(unsigned, unsigned) = NULL;
      *(void **)&port_device = CORE_SYM(lib, "retro_set_controller_port_device");
      if (port_device)
         port_device(0, RETRO_DEVICE_KEYBOARD);
   }
   for (i = 0; i < count; i++)
   {
      if (rhitest_alloc_arm && i == count - count / 4)
         rhitest_alloc_arm(1);
      if (i == count - 1 && getenv("RHITEST_PICTURE"))
         picture = fopen(getenv("RHITEST_PICTURE"), "wb");
      run();
   }
   if (picture)
      fclose(picture);
   if (rhitest_alloc_count)
   {
      unsigned long allocations = rhitest_alloc_count(NULL);
      printf("core: %lu allocations in the last %d frames\n", allocations, count / 4);
      if (allocations)
      {
         fprintf(stderr, "host_soft: the core allocates during play\n");
         return 1;
      }
   }
   printf("software: %u frames of %ux%u, %u pixels drawn over\n", frames, width, height, distinct);
   if (width && height)
      printf("last picture's light: %.1f %.1f %.1f\n", last_light[0]/width/height*255/31,
            last_light[1]/width/height*255/63, last_light[2]/width/height*255/31);
   printf("last picture: %08x\n", last_hash);
   printf("picture hash: %08x\n", picture_hash);
   printf("all there was: %08x %08x\n", picture_hash, audio_hash);
   {
      struct retro_system_av_info av;
      void (RETRO_CALLCONV *av_info)(struct retro_system_av_info *) = NULL;
      *(void **)&av_info = CORE_SYM(lib, "retro_get_system_av_info");
      memset(&av, 0, sizeof(av));
      if (av_info)
         av_info(&av);
      if (audio_report("host_soft", av.timing.sample_rate, av.timing.fps, (unsigned)count))
         return 1;
      /* (the frame rate asked for is the one the core runs at) */
      if (getenv("RHITEST_FPS") && av.timing.fps != atof(getenv("RHITEST_FPS")))
      {
         fprintf(stderr, "host_soft: asked for %s frames a second, the core runs at %g\n", getenv("RHITEST_FPS"), av.timing.fps);
         return 1;
      }
   }
   if (getenv("RHITEST_HINT") && frames > (unsigned)count / 2)
   {
      fprintf(stderr, "host_soft: the core drew frames it was told would be skipped\n");
      return 1;
   }
   if (!frames || distinct < 1000)
   {
      fprintf(stderr, "host_soft: the core's picture is empty\n");
      return 1;
   }
   if (width > max_width || height > max_height)
   {
      fprintf(stderr, "host_soft: larger than the software renderer's %ux%u\n", max_width, max_height);
      return 1;
   }
   return 0;
}
