/* host_state: the core's save states, in software.
 *
 *    host_state CORE GAME FRAMES TEST [N]
 *
 * The game is played for FRAMES frames, and then
 *
 *  replay N   a state is saved, N frames are played, the state is loaded and
 *             the same N are played again: every picture and all of the sound
 *             are the same. Then again with another state, a few times.
 *  ahead N    from there on as a frontend that runs N frames ahead has it: a
 *             frame nobody sees, a state, N more of which the last is shown,
 *             and the state again. What is shown is what a game without it
 *             shows N frames later, and after 120 of them the game goes on as
 *             that one does.
 *  list N     what is shown in the next 200 frames, N of them run ahead: with
 *             a film or a menu up that is what is shown with none.
 *  rewind N   a state each frame for N frames, and back through all of them.
 *  film N     a state is saved in a film, which is seen to its end, and N
 *             frames after that the state is loaded: the film is shown again
 *             from there, picture by picture, to its end. Then from halfway
 *             there, while it is on. RHITEST_KEEP=FILE: the state, and how
 *             many pictures that were
 *  filmed FILE  ...loaded, in another run: there are as many.
 *  save FILE  the state is written to FILE, and what is shown after it into
 *             RHITEST_PICTURE; load FILE: it is loaded from FILE instead, 60
 *             frames are played and the last picture is put into
 *             RHITEST_PICTURE. RHITEST_SHOWN: 200 frames, listed as "list" has
 *             them.
 *  damage     states that are cut short, changed or nonsense are refused, or
 *             loaded; the game goes on.
 *
 * RHITEST_SOUND=FILE, with list: what is heard of it, 16-bit stereo.
 * RHITEST_CONTEXT=n: the frontend's word for what the states are for (0).
 * RHITEST_MENU: all the player does is to open the menu, or to leave it, in the
 * thirtieth frame of every hundred.
 * RHITEST_DUMP=PREFIX, with replay: the core's variables after the first and
 * the second time, for state_diff.py to say which are not the same. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE /* dladdr */
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <dlfcn.h>
#include <libretro.h>

typedef struct { unsigned video, audio; } hash_t;

static hash_t   now;
static unsigned at;                     /* the frame being played: a state has it */
static int      seen = 1, heard = 1;
static enum retro_execution_phase phase;
static int      context, throttle;
static FILE    *picture, *sound;
static unsigned light;

static void     (*c_run)(void);
static size_t   (*c_size)(void);
static bool     (*c_save)(void *, size_t);
static bool     (*c_load)(const void *, size_t);

static unsigned hash(unsigned h, const void *data, size_t len)
{
   const unsigned char *p = (const unsigned char *)data;
   while (len--)
      h = (h ^ *p++) * 16777619u;
   return h;
}

static void logger(enum retro_log_level level, const char *fmt, ...)
{
   va_list ap;
   if (level < RETRO_LOG_WARN && !getenv("RHITEST_VERBOSE"))
      return;
   va_start(ap, fmt);
   vfprintf(stderr, fmt, ap);
   va_end(ap);
}

static bool environment(unsigned cmd, void *data)
{
   switch (cmd)
   {
      case RETRO_ENVIRONMENT_GET_LOG_INTERFACE:
         ((struct retro_log_callback *)data)->log = logger;
         return true;
      case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT:
         return true;
      case RETRO_ENVIRONMENT_GET_CAN_DUPE:
         *(bool *)data = true;
         return true;
      case RETRO_ENVIRONMENT_GET_AUDIO_VIDEO_ENABLE:
         *(int *)data = (seen ? RETRO_AV_ENABLE_VIDEO : 0) | (heard ? RETRO_AV_ENABLE_AUDIO : 0);
         return true;
      case RETRO_ENVIRONMENT_GET_SAVESTATE_CONTEXT:
         if (data)
            *(int *)data = context;
         return true;
      case RETRO_ENVIRONMENT_GET_EXECUTION_PHASE:
         *(enum retro_execution_phase *)data = phase;
         return true;
      case RETRO_ENVIRONMENT_SET_SAVESTATE_LIFETIME:
         return true;
      case RETRO_ENVIRONMENT_GET_THROTTLE_STATE:
         ((struct retro_throttle_state *)data)->mode = (unsigned)throttle;
         return true;
      case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY:
         *(const char **)data = getenv("RHITEST_SAVES");
         return *(const char **)data != NULL;
      case RETRO_ENVIRONMENT_GET_VARIABLE:
      {
         struct retro_variable *var = (struct retro_variable *)data;
         var->value = NULL;
         if (!strcmp(var->key, "vitaquakeii_resolution"))
            var->value = getenv("RHITEST_SIZE") ? getenv("RHITEST_SIZE") : "480x272";
         else if (!strcmp(var->key, "vitaquakeii_framerate"))
            var->value = getenv("RHITEST_FPS");
         return var->value != NULL;
      }
      default:
         break;
   }
   return false;
}

static void video(const void *data, unsigned w, unsigned h, size_t pitch)
{
   unsigned x, y;

   if (!data)
      return;
   now.video = 2166136261u;
   light = 0;
   for (y = 0; y < h; y++)
   {
      const unsigned short *row = (const unsigned short *)((const char *)data + y * pitch);
      now.video = hash(now.video, row, w * 2);
      for (x = 0; x < w; x++)
      {
         light += row[x] != 0;
         if (picture)
         {
            putc((row[x] >> 11) << 3, picture);
            putc(((row[x] >> 5) & 63) << 2, picture);
            putc((row[x] & 31) << 3, picture);
            putc(255, picture);
         }
      }
   }
}

static void   audio(int16_t l, int16_t r) { (void)l; (void)r; }
static size_t audio_batch(const int16_t *data, size_t count)
{
   if (heard)
      now.audio = hash(now.audio, data, count * 4);
   if (heard && sound)
      fwrite(data, 4, count, sound);
   return count;
}
static void   poll(void) { }

/* A player who does something else every so often, by the frame alone. (With
 * RHITEST_IDLE he does nothing, with RHITEST_LEAN he holds A and the stick to
 * one side or the other) */
static int16_t state(unsigned port, unsigned device, unsigned index, unsigned id)
{
   unsigned t = at / 20, r = hash(2166136261u, &t, sizeof(t));
   int16_t  mask = 0;

   if (port || getenv("RHITEST_IDLE") || at < 60)
      return 0;
   if (getenv("RHITEST_LEAN"))
   {
      if (device == RETRO_DEVICE_ANALOG)
         return index || id != RETRO_DEVICE_ID_ANALOG_X || at % 50 < 10 ? 0 : at % 100 < 50 ? -32767 : 32767;
      if (device != RETRO_DEVICE_JOYPAD)
         return 0;
      return id == RETRO_DEVICE_ID_JOYPAD_MASK ? 1 << RETRO_DEVICE_ID_JOYPAD_A : id == RETRO_DEVICE_ID_JOYPAD_A;
   }
   if (device == RETRO_DEVICE_ANALOG)
      return (int16_t)(((r >> (index * 2 + id) * 4) & 15) * 4000 - 30000);
   if (device != RETRO_DEVICE_JOYPAD)
      return 0;
   if (r & 3)
      mask |= 1 << RETRO_DEVICE_ID_JOYPAD_R2;
   if (!(r & 0x70))
      mask |= 1 << RETRO_DEVICE_ID_JOYPAD_L2;
   if (!(r & 0x700))
      mask |= 1 << RETRO_DEVICE_ID_JOYPAD_R;
   if (!(r & 0x3000) && at % 20 < 3)
      mask |= 1 << RETRO_DEVICE_ID_JOYPAD_Y;
   if (getenv("RHITEST_MENU"))
      mask = at % 100 >= 30 && at % 100 < 33 ? 1 << RETRO_DEVICE_ID_JOYPAD_START : 0;
   if (id == RETRO_DEVICE_ID_JOYPAD_MASK)
      return mask;
   return (mask >> id) & 1;
}

static hash_t frame(void)
{
   now.audio = 2166136261u;
   c_run();
   at++;
   return now;
}

static void dump(void *core, const char *prefix, int n)
{
   char        name[1024], line[1024];
   Dl_info     info;
   FILE       *maps, *out;
   unsigned long lo, hi, off, end = 0;

   snprintf(name, sizeof(name), "%s.%d", prefix, n);
   if (!dladdr(dlsym(core, "retro_run"), &info) || !(maps = fopen("/proc/self/maps", "r")))
      return;
   out = fopen(name, "wb");
   while (fgets(line, sizeof(line), maps))
   {
      char rights[8], path[512];
      path[0] = 0;
      if (sscanf(line, "%lx-%lx %7s %lx %*s %*s %511s", &lo, &hi, rights, &off, path) < 4 || rights[1] != 'w')
         continue;
      if (strcmp(path, info.dli_fname) && !(lo == end && !path[0]))
         continue;
      end = hi;
      lo -= (unsigned long)info.dli_fbase;
      hi -= (unsigned long)info.dli_fbase;
      fwrite(&lo, sizeof(lo), 1, out);
      fwrite(&hi, sizeof(hi), 1, out);
      fwrite((char *)info.dli_fbase + lo, 1, hi - lo, out);
   }
   fclose(out);
   fclose(maps);
}

static int fail(const char *what, int n)
{
   printf("host_state: %s (%d)\n", what, n);
   return 1;
}

static int differs(const char *what, int n, hash_t a, hash_t b)
{
   if (a.video == b.video && a.audio == b.audio)
      return 0;
   printf("host_state: %s, frame %d: %s%s not the same\n", what, n,
         a.video != b.video ? "the picture is " : "", a.audio != b.audio ? "the sound is" : "");
   return 1;
}

/* What there is to come is played once and forgotten: a picture that is not in
 * the made-up data is said to be missing the first time it is asked for */
static int once(int n, void *data, size_t size)
{
   unsigned was = at;
   if (!c_save(data, size))
      return fail("no state is saved", -1);
   while (n--)
      frame();
   at = was;
   return c_load(data, size) ? 0 : fail("the state is not loaded", -1);
}

static int test_replay(void *core, int n, void *data, size_t size)
{
   hash_t  *first = (hash_t *)malloc(n * sizeof(*first));
   char    *ends[2];
   size_t   b;
   int      i, k;
   unsigned was;

   ends[0] = (char *)calloc(1, size);
   ends[1] = (char *)calloc(1, size);
   for (k = 0; k < (getenv("RHITEST_MENU") ? 1 : 4); k++)
   {
      was = at;
      if (once(n, data, size))
         return 1;
      if (!c_save(data, size))
         return fail("no state is saved", k);
      for (i = 0; i < n; i++)
         first[i] = frame();
      if (getenv("RHITEST_DUMP") && !k)
         dump(core, getenv("RHITEST_DUMP"), 1);
      c_save(ends[0], size);
      if (!c_load(data, size))
         return fail("the state is not loaded", k);
      at = was;
      for (i = 0; i < n; i++)
         if (differs("played again", i, first[i], frame()))
            return 1;
      if (getenv("RHITEST_DUMP") && !k)
         dump(core, getenv("RHITEST_DUMP"), 2);
      c_save(ends[1], size);
      /* (behind its head, which has a sum) */
      for (b = 32; b < size && ends[0][b] == ends[1][b]; b++) { }
      if (b < size)
         return fail("the state after it is another", (int)b);
      for (i = 0; i < 37; i++)
         frame();
   }
   free(first);
   free(ends[0]);
   free(ends[1]);
   printf("core: %d frames played again, %d times\n", n, k);
   return 0;
}

/* (the frames of a game without it are had from a state: replay has shown
 * that they are what they would be) */
static int test_ahead(int n, void *data, size_t size)
{
   enum { LONG = 120 };
   hash_t  *plain = (hash_t *)malloc((LONG + 64) * sizeof(*plain)), shown;
   void    *own = malloc(size);
   int      i, k, same = 0, was_context = context;
   unsigned was = at;

   if (once(LONG + 64, own, size) || !c_save(own, size))
      return fail("no state is saved", 0);
   for (i = 0; i < LONG + 64; i++)
      plain[i] = frame();
   if (!c_load(own, size))
      return fail("the state is not loaded", 0);
   at = was;
   context = getenv("RHITEST_CONTEXT") ? atoi(getenv("RHITEST_CONTEXT")) : RETRO_SAVESTATE_CONTEXT_RUNAHEAD_SAME_INSTANCE;
   /* (the core knows from the second frame on that it is run ahead) */
   phase = RETRO_EXECUTION_PHASE_SPECULATIVE;
   frame();
   if (!c_load(own, size))
      return fail("the state is not loaded", 1);
   at = was;
   for (i = 0; i < LONG; i++)
   {
      unsigned mine;
      seen = heard = 0;
      phase = RETRO_EXECUTION_PHASE_RETAINED;
      frame();
      if (!c_save(data, size))
         return fail("no state is saved", i);
      mine = at;
      phase = RETRO_EXECUTION_PHASE_SPECULATIVE;
      for (k = 0; k < n; k++)
      {
         seen = heard = k == n - 1;
         at = mine - 1;             /* (what is held is held on) */
         shown = frame();
      }
      at = mine;
      if (!c_load(data, size))
         return fail("the state is not loaded", i);
      /* (where the player held on, that is what he does) */
      if ((mine - 1) / 20 == (mine - 1 + n) / 20 && (int)((mine - 1 + n) % 20) >= 3 + n)
      {
         /* (RHITEST_HELD: there is a film or a menu, which is not run ahead) */
         hash_t *is = &plain[getenv("RHITEST_HELD") ? i : i + n];
         if (shown.video != is->video)
            return differs("run ahead", i, shown, *is);
         same++;
      }
   }
   phase = RETRO_EXECUTION_PHASE_RETAINED;
   seen = heard = 1;
   context = was_context;
   for (i = LONG; i < LONG + 64; i++)
      if (differs("after it was run ahead", i, plain[i], frame()))
         return 1;
   free(plain);
   free(own);
   printf("core: %d ahead, %d of %d pictures compared\n", n, same, LONG);
   return same < 30;
}

/* What is shown and heard in 200 frames from there on, @n frames run ahead or
 * none, as text */
static int test_list(int n, void *data, size_t size)
{
   hash_t shown;
   int    i, k;

   if (getenv("RHITEST_SOUND"))
      sound = fopen(getenv("RHITEST_SOUND"), "wb");
   for (i = 0; i < 200; i++)
   {
      unsigned mine;
      seen  = heard = !n;
      phase = RETRO_EXECUTION_PHASE_RETAINED;
      shown = frame();
      mine  = at;
      context = RETRO_SAVESTATE_CONTEXT_RUNAHEAD_SAME_INSTANCE;
      if (n && !c_save(data, size))
         return fail("no state is saved", i);
      phase = RETRO_EXECUTION_PHASE_SPECULATIVE;
      for (k = 0; k < n; k++)
      {
         seen = heard = k == n - 1;
         at = mine - 1;
         shown = frame();
      }
      at = mine;
      if (n && !c_load(data, size))
         return fail("the state is not loaded", i);
      printf("shown %d: %08x %08x\n", i, shown.video, shown.audio);
   }
   if (sound)
      fclose(sound);
   sound = NULL;
   return 0;
}

static int test_rewind(int n, size_t size)
{
   char    *all = (char *)malloc(size * n);
   hash_t  *first = (hash_t *)malloc(n * sizeof(*first));
   int      i, loaded = 0, need = getenv("RHITEST_LEAST") ? atoi(getenv("RHITEST_LEAST")) : n;

   for (i = 0; i < n; i++)
   {
      /* (there is none of the frames in which a level starts) */
      if (!c_save(all + size * i, size))
         memset(all + size * i, 0, size);
      first[i] = frame();
   }
   throttle = RETRO_THROTTLE_REWINDING;
   for (i = n - 1; i >= 0; i--)
   {
      at--;
      if (!c_load(all + size * i, size))
         break;
      loaded++;
      if (differs("gone back to", i, first[i], frame()))
         return 1;
      at--;
   }
   throttle = 0;
   for (i = 0; i < 30; i++)
      frame();
   free(all);
   free(first);
   printf("core: %d of %d frames gone back\n", loaded, n);
   return loaded < need;
}

static int test_damage(char *data, size_t size)
{
   char    *copy = (char *)malloc(size);
   unsigned r = 1, i, k, taken = 0, was = at;

   if (!c_save(data, size))
      return fail("no state is saved", 0);
   for (i = 0; i < 200; i++)
   {
      memcpy(copy, data, size);
      for (k = 0; k < 1 + i % 4; k++)
      {
         r = r * 1103515245u + 12345u;
         copy[(r >> 4) % (i % 3 ? 64 : size)] ^= (char)(1 << (r & 7));
      }
      if (c_load(copy, i % 5 ? size : (r >> 8) % size))
         taken++;
      frame();
   }
   memset(copy, 0xff, size);
   if (c_load(copy, size) || c_load(copy, 3))
      return fail("nonsense is loaded", 0);
   if (!c_load(data, size))
      return fail("the state itself is not loaded any more", 0);
   at = was;
   for (i = 0; i < 60; i++)
      frame();
   free(copy);
   printf("core: 200 damaged states, %u of them loaded\n", taken);
   return !light;
}

/* The pictures of a film, each once, until there are none that a film of
 * make_pak.py's has: sixteen, over and over */
static int film_pictures(unsigned *list, int most, int frames)
{
   int i, k, n = 0;
   for (i = 0; i < frames && n < most; i++)
   {
      frame();
      if (n && list[n - 1] == now.video)
         continue;
      if (n >= 24)
      {
         for (k = 1; k <= 20 && list[n - k] != now.video; k++) { }
         if (k > 20)
            break;
      }
      list[n++] = now.video;
   }
   return n;
}

static int test_film(int after, char *data, size_t size)
{
   static unsigned first[200], again[200];
   int i, k, a, b;
   if (!c_save(data, size))
      return fail("no state is saved", 0);
   a = film_pictures(first, 200, 1000);
   if (a < 30 || a == 200)
      return fail("that is no film", a);
   for (k = 0; k < 2; k++)
   {
      for (i = 0; i < (k ? 60 : after); i++)
         frame();
      if (!c_load(data, size))
         return fail("the state is not loaded", k);
      /* (what was shown stays until the film is read again) */
      i = now.video;
      do
         frame();
      while (now.video == (unsigned)i);
      b = film_pictures(again, 200, k ? 40 : 1000);
      /* (the picture it starts with was looked at) */
      for (i = 0; i < b && first[i + (first[0] != again[0])] == again[i]; i++) { }
      if (i < b || (!k && b != a - (first[0] != again[0])))
         return fail("the film is another", k * 1000 + i);
      if (!k && !c_load(data, size))
         return fail("the state is not loaded again", 0);
   }
   printf("core: %d pictures of the film, and again\n", a);
   if (getenv("RHITEST_KEEP"))
   {
      FILE *f = fopen(getenv("RHITEST_KEEP"), "wb");
      a -= first[0] != again[0];
      k = fwrite(data, 1, size, f) != size || fwrite(&a, sizeof(a), 1, f) != 1;
      fclose(f);
      return k;
   }
   return 0;
}

static int test_filmed(const char *name, char *data, size_t size)
{
   static unsigned list[200];
   FILE *f = fopen(name, "rb");
   int n, i, was;
   if (!f || fread(data, 1, size, f) != size || fread(&n, sizeof(n), 1, f) != 1)
      return fail("there is no state", 0);
   fclose(f);
   if (!c_load(data, size))
      return fail("the state is not loaded", 0);
   was = now.video;
   do
      frame();
   while (now.video == (unsigned)was);
   i = film_pictures(list, 200, 1000);
   printf("core: %d pictures of the film, of %d\n", i, n);
   /* (the first may be the one that was up) */
   return i != n && i != n - 1;
}

int main(int argc, char **argv)
{
   static const char *const setters[] = {
      "retro_set_environment", "retro_set_video_refresh", "retro_set_audio_sample",
      "retro_set_audio_sample_batch", "retro_set_input_poll", "retro_set_input_state" };
   void  *callbacks[6];
   void  *core;
   void (*call)(void);
   void (*set)(void *);
   bool (*load)(const struct retro_game_info *);
   struct retro_game_info info;
   int    i, n, ret = 2;
   size_t size;
   char  *data;

   if (argc < 5 || !(core = dlopen(argv[1], RTLD_NOW)))
   {
      fprintf(stderr, "usage: host_state CORE GAME FRAMES TEST [N]\n");
      return 2;
   }
   callbacks[0] = (void *)environment;
   callbacks[1] = (void *)video;
   callbacks[2] = (void *)audio;
   callbacks[3] = (void *)audio_batch;
   callbacks[4] = (void *)poll;
   callbacks[5] = (void *)state;
   for (i = 0; i < 6; i++)
   {
      *(void **)&set = dlsym(core, setters[i]);
      set(callbacks[i]);
   }
   *(void **)&c_run  = dlsym(core, "retro_run");
   *(void **)&c_size = dlsym(core, "retro_serialize_size");
   *(void **)&c_save = dlsym(core, "retro_serialize");
   *(void **)&c_load = dlsym(core, "retro_unserialize");
   *(void **)&load   = dlsym(core, "retro_load_game");
   *(void **)&call   = dlsym(core, "retro_init");
   call();
   memset(&info, 0, sizeof(info));
   info.path = argv[2];
   if (!load(&info))
      return fail("the game is not loaded", 0);
   context = getenv("RHITEST_CONTEXT") ? atoi(getenv("RHITEST_CONTEXT")) : 0;
   for (i = 0; i < atoi(argv[3]); i++)
      frame();
   size = c_size();
   data = (char *)calloc(1, size ? size : 1);
   n    = argc > 5 ? atoi(argv[5]) : 60;

   if (!strcmp(argv[4], "none"))
      ret = printf("core: states of %lu bytes\n", (unsigned long)size) && size != 0;
   else if (!size)
      ret = fail("there are no states", 0);
   else if (!strcmp(argv[4], "replay"))
      ret = test_replay(core, n, data, size);
   else if (!strcmp(argv[4], "ahead"))
      ret = test_ahead(n, data, size);
   else if (!strcmp(argv[4], "list"))
      ret = test_list(n, data, size);
   else if (!strcmp(argv[4], "rewind"))
      ret = test_rewind(n, size);
   else if (!strcmp(argv[4], "damage"))
      ret = test_damage(data, size);
   else if (!strcmp(argv[4], "film"))
      ret = test_film(n, data, size);
   else if (!strcmp(argv[4], "filmed") && argc > 5)
      ret = test_filmed(argv[5], data, size);
   else if (!strcmp(argv[4], "save") && argc > 5)
   {
      FILE *f = fopen(argv[5], "wb");
      ret = !c_save(data, size) || fwrite(data, 1, size, f) != size;
      fclose(f);
      if (ret)
         fail("no state is saved", 0);
      else if (getenv("RHITEST_PICTURE") && (picture = fopen(getenv("RHITEST_PICTURE"), "wb")))
      {
         frame();
         fclose(picture);
         picture = NULL;
      }
   }
   else if (!strcmp(argv[4], "load") && argc > 5)
   {
      FILE *f = fopen(argv[5], "rb");
      ret = fread(data, 1, size, f) != size || !c_load(data, size);
      fclose(f);
      if (ret)
         fail("the state is not loaded", 0);
      n = getenv("RHITEST_SHOWN") ? 200 : 60;
      while (n--)
      {
         if (!n && getenv("RHITEST_PICTURE"))
            picture = fopen(getenv("RHITEST_PICTURE"), "wb");
         frame();
         if (getenv("RHITEST_SHOWN"))
            printf("shown %d: %08x\n", 199 - n, now.video);
      }
      if (picture)
         fclose(picture);
      picture = NULL;
      printf("core: loaded, picture %08x\n", now.video);
      /* (and has states of its own again) */
      if (!ret)
         ret = !light || test_replay(core, 30, data, size);
   }
   *(void **)&call = dlsym(core, "retro_unload_game");
   call();
   *(void **)&call = dlsym(core, "retro_deinit");
   call();
   free(data);
   return ret;
}
