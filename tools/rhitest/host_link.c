/* host_link: a frontend that runs two consoles of the core in one session
 * and joins them with a link bus (RETRO_ENVIRONMENT_GET_LINK_INTERFACE),
 * to play a game of the core hosted on one and joined from the other.
 *
 *    host_link CORE_A CORE_B GAME_A GAME_B MODE
 *
 * The cores are two copies of the core's file (one file loaded twice is
 * one core). GAME_A is make_pak.py's "linkhost" data, GAME_B its
 * "linkjoin". MODE:
 *    play      the game is joined within a few frames, the joiner reads
 *              what the host says and the host hears from the joiner
 *    hostgone  ...then the host's console is unloaded: the other runs on
 *    joingone  ...then the joiner's is
 *    garbage   ...with messages on the bus that are no game's
 *    coop      GAME_A is "linkcoop": a cooperative game, which the host
 *              takes to another level with the joiner in it
 *              ("linkcoopsave": ...saves, and loads again)
 *    bystander CORE_C GAME_C
 *              a third console, first on the bus, with only its
 *              multiplayer menu up ("linkidle"; GAME_B is "linkjoin1").
 *              It is unloaded mid-game: host and joiner each move a
 *              place down the bus, and the game goes on
 *    three CORE_C GAME_C
 *              a third console joins the game too ("linkjoin2"): the
 *              host has two clients, and each reads what it says
 *
 * With any of them:
 *    RHITEST_AHEAD=n   every frame is run, a state of the session is taken -
 *                      each console's and the bus's - n more are run, and the
 *                      session goes back to it. Nothing of that is counted.
 *    RHITEST_AGAIN=n   from frame 60 on, every 40th: a state is taken, n frames
 *                      are run, the session goes back, and they are run again:
 *                      the same pictures and the same sound on every console.
 *    RHITEST_MOVE      the menus are put away and the players do something
 *                      else every 20 frames. RHITEST_MOVE=2: nobody shoots.
 *    RHITEST_LEAVE=n   the joiner presses the pad's L in frame n ("linkleaves",
 *                      "linkaway": he leaves the game)
 *    RHITEST_LIST=FILE what each console showed in each frame.
 *    RHITEST_SAVE=n:FILE  the state of the session at frame n, in a file
 *    RHITEST_LOAD=n:FILE  at frame n the session goes to the one in the file,
 *                      which may be of another level or of another run: every
 *                      console takes it, everybody is in the game again where
 *                      he was and as who he was (nobody "entered" it), and it
 *                      goes on for 200 frames, the test's end. The expectations
 *                      of MODE are not looked at. RHITEST_LOAD_ALIKE=0: not
 *                      by the pictures (the state has a shot in the air).
 *    RHITEST_LOAD_BAD=n   ...with a byte of the first console's changed (n
 *                      goes through it): none takes it, and the game goes on
 *
 * The bus here is the part of the interface two consoles of equal frame
 * rate need. A console whose advance cannot be granted yet is parked and
 * the other runs, as RetroArch's scheduler does with cothreads; here each
 * console's retro_run is on a thread of its own and one runs at a time. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>

#include <libretro.h>

#ifdef _WIN32
#include <windows.h>
#define CORE_OPEN(path) ((void *)LoadLibraryA(path))
#define CORE_SYM(lib, name) ((void *)GetProcAddress((HMODULE)(lib), name))
typedef HANDLE baton_t;
static void baton_make(baton_t *b) { *b = CreateSemaphoreA(NULL, 0, 1, NULL); }
static void baton_give(baton_t *b) { ReleaseSemaphore(*b, 1, NULL); }
static void baton_take(baton_t *b) { WaitForSingleObject(*b, INFINITE); }
#define THREAD_RETURN DWORD WINAPI
static void thread_start(DWORD (WINAPI *fn)(void *), void *arg) { CloseHandle(CreateThread(NULL, 8 << 20, fn, arg, 0, NULL)); }
#else
#include <dlfcn.h>
#include <pthread.h>
#include <semaphore.h>
#define CORE_OPEN(path) dlopen(path, RTLD_NOW | RTLD_LOCAL)
#define CORE_SYM(lib, name) dlsym(lib, name)
typedef sem_t baton_t;
static void baton_make(baton_t *b) { sem_init(b, 0, 0); }
static void baton_give(baton_t *b) { sem_post(b); }
static void baton_take(baton_t *b) { while (sem_wait(b)) { } }
#define THREAD_RETURN void *
static void thread_start(void *(*fn)(void *), void *arg)
{
   pthread_t t;
   pthread_attr_t attr;
   pthread_attr_init(&attr);
   pthread_attr_setstacksize(&attr, 8 << 20);
   pthread_create(&t, &attr, fn, arg);
   pthread_detach(t);
}
#endif

#define CONSOLES 3
#define SPAN     1024      /* a frame, in instants: the core's LINK_SPAN */
#define MESSAGES 1024

typedef struct
{
   uint64_t instant;       /* its stamp on the session's timeline */
   unsigned from, order, len;
   bool used;
   unsigned char data[RETRO_LINK_MAX_PAYLOAD];
} message_t;

#define SMALL 4             /* (large cells: water sways) */

typedef struct console
{
   int index;
   void *lib;
   void (RETRO_CALLCONV *run)(void);
   bool alive, done, parked, quit;
   baton_t baton;
   /* its port */
   bool attached, joined, placed;
   uint64_t rate;
   int64_t offset;         /* instant = tick + offset */
   uint64_t promise, grant, request;
   uint32_t wake;
   message_t *queue;
   /* what it did */
   unsigned runs;
   unsigned long audio_frames, audio_first;
   unsigned entered, said_host, again_host, left, found, garbage_in, nameless;
   /* the host's "status": how long ago, in ms, the joiner was heard from */
   unsigned statuses;
   int status_next, heard_ago;
   const char *game;
   /* save states */
   size_t (RETRO_CALLCONV *size)(void);
   bool (RETRO_CALLCONV *save)(void *, size_t);
   bool (RETRO_CALLCONV *restore)(const void *, size_t);
   unsigned long picture, sound;
   unsigned char view_cells[SMALL * SMALL];   /* the picture's light, in cells */
} console_t;

#define ALIKE 45           /* (the light of a cell, of 63, on average in tenths) */

static console_t consoles[CONSOLES];
static console_t *now;     /* the console whose code is running */
static baton_t main_baton;
static uint64_t frame;     /* frames of the session finished */
static unsigned order;
static int fails;
static uint64_t held;      /* the frame the players' hands are at */
static bool ahead, unseen;
static int context;
static unsigned again_done, levels;

/* --- the bus --- */

static unsigned bus_count(void)
{
   unsigned i, n = 0;
   for (i = 0; i < CONSOLES; i++)
      n += consoles[i].joined;
   return n;
}

static int bus_index(const console_t *c)
{
   int i, n = 0;
   if (!c->joined || bus_count() < 2)
      return -1;
   for (i = 0; i < c->index; i++)
      n += consoles[i].joined;
   return n;
}

static console_t *bus_at(unsigned index)
{
   unsigned i, n = 0;
   for (i = 0; i < CONSOLES; i++)
      if (consoles[i].joined && n++ == index)
         return &consoles[i];
   return NULL;
}

static void bus_changed(void)
{
   unsigned i;
   for (i = 0; i < CONSOLES; i++)
      if (consoles[i].attached)
         consoles[i].wake |= RETRO_LINK_WAKE_TOPOLOGY;
}

/* No grant passes the promise of another console on the bus; one that
 * has not said where it stands this frame bounds at the frame's edge. */
static bool bus_grantable(const console_t *c)
{
   unsigned i;
   for (i = 0; i < CONSOLES; i++)
   {
      const console_t *o = &consoles[i];
      if (o == c || !o->joined)
         continue;
      if ((o->placed ? o->promise : frame * SPAN) < c->request)
         return false;
   }
   return true;
}

static void bus_post(console_t *to, uint64_t instant, unsigned from, const void *buf, size_t len)
{
   unsigned i;
   for (i = 0; i < MESSAGES; i++)
   {
      message_t *m = &to->queue[i];
      if (m->used)
         continue;
      m->used = true;
      m->instant = instant;
      m->from = from;
      m->order = order++;
      m->len = (unsigned)len;
      if (len)
         memcpy(m->data, buf, len);
      return;
   }
   fprintf(stderr, "host_link: console %d does not take its messages\n", to->index);
   fails++;
}

static message_t *bus_next(console_t *c)
{
   message_t *best = NULL;
   unsigned i;
   if (!c->joined || !c->placed)
      return NULL;
   for (i = 0; i < MESSAGES; i++)
   {
      message_t *m = &c->queue[i];
      if (!m->used || m->instant >= c->grant)
         continue;
      if (!best || m->instant < best->instant || (m->instant == best->instant
               && (m->from < best->from || (m->from == best->from && m->order < best->order))))
         best = m;
   }
   return best;
}

static retro_link_port_t *RETRO_CALLCONV link_attach(unsigned port, const char *protocol_id, uint64_t clock_rate)
{
   console_t *c = now;
   if (port || !protocol_id || !clock_rate)
      return NULL;
   if (c->attached)
      return c->rate == clock_rate ? (retro_link_port_t *)c : NULL;
   /* (on the bus from its console's next frame edge) */
   c->attached = true;
   c->rate = clock_rate;
   c->wake = 0;
   return (retro_link_port_t *)c;
}

static void RETRO_CALLCONV link_detach(retro_link_port_t *handle)
{
   console_t *c = (console_t *)handle;
   if (!c || !c->attached)
      return;
   c->attached = false;
   if (c->joined)
   {
      c->joined = false;
      bus_changed();
   }
   memset(c->queue, 0, MESSAGES * sizeof(message_t));
}

static int RETRO_CALLCONV link_peers(retro_link_port_t *handle, unsigned *count)
{
   console_t *c = (console_t *)handle;
   int index = c ? bus_index(c) : -1;
   if (count)
      *count = index < 0 ? 0 : bus_count();
   return index;
}

static bool RETRO_CALLCONV link_send(retro_link_port_t *handle, uint64_t tick, unsigned to, const void *buf, size_t len)
{
   console_t *c = (console_t *)handle;
   uint64_t instant;
   unsigned i;
   if (!c || !c->attached || len > RETRO_LINK_MAX_PAYLOAD || (!buf && len))
      return false;
   if (bus_index(c) < 0 || !c->placed)
      return true;
   instant = (uint64_t)((int64_t)tick + c->offset);
   if (instant < c->promise)
      instant = c->promise;
   if (to == RETRO_LINK_BROADCAST)
   {
      for (i = 0; i < CONSOLES; i++)
         if (consoles[i].joined && &consoles[i] != c)
            bus_post(&consoles[i], instant, (unsigned)bus_index(c), buf, len);
      return true;
   }
   if (!bus_at(to) || bus_at(to) == c)
      return false;
   bus_post(bus_at(to), instant, (unsigned)bus_index(c), buf, len);
   return true;
}

static bool RETRO_CALLCONV link_recv(retro_link_port_t *handle, uint64_t *tick, unsigned *from, void *buf, size_t *len)
{
   console_t *c = (console_t *)handle;
   message_t *m = c && c->attached ? bus_next(c) : NULL;
   if (!m)
   {
      if (len)
         *len = 0;
      return false;
   }
   if (buf)
   {
      if (!len)
         return false;
      if (*len < m->len)
      {
         *len = m->len;
         return false;
      }
      memcpy(buf, m->data, m->len);
      *len = m->len;
   }
   if (tick)
      *tick = (uint64_t)((int64_t)m->instant - c->offset);
   if (from)
      *from = m->from;
   m->used = false;
   return true;
}

static const void *RETRO_CALLCONV link_peek(retro_link_port_t *handle, uint64_t *tick, unsigned *from, size_t *len)
{
   console_t *c = (console_t *)handle;
   message_t *m = c && c->attached ? bus_next(c) : NULL;
   if (len)
      *len = m ? m->len : 0;
   if (!m)
      return NULL;
   if (tick)
      *tick = (uint64_t)((int64_t)m->instant - c->offset);
   if (from)
      *from = m->from;
   return m->data;
}

static uint64_t RETRO_CALLCONV link_advance(retro_link_port_t *handle, uint64_t local_tick, uint64_t safe_tick,
      uint64_t request_tick, uint32_t *wake_flags)
{
   console_t *c = (console_t *)handle;
   uint32_t wake = 0;
   if (!c || !c->attached)
   {
      if (wake_flags)
         *wake_flags = RETRO_LINK_WAKE_DETACHED;
      return RETRO_LINK_UNBOUNDED;
   }
   if (c != now)
   {
      fprintf(stderr, "host_link: an advance from outside the console's retro_run\n");
      fails++;
      return RETRO_LINK_UNBOUNDED;
   }
   if (safe_tick < local_tick || request_tick < local_tick)
   {
      fprintf(stderr, "host_link: console %d: a promise or a request behind where it stands\n", c->index);
      fails++;
   }
   if (c->joined)
   {
      if (!c->placed)
      {
         /* its tick at the frame's edge, which the first advance gives */
         c->offset = (int64_t)(frame * SPAN) - (int64_t)local_tick;
         c->promise = frame * SPAN;
         c->grant = frame * SPAN;
         c->placed = true;
      }
      if ((uint64_t)((int64_t)local_tick + c->offset) > c->grant)
      {
         fprintf(stderr, "host_link: console %d ran past its grant\n", c->index);
         fails++;
      }
      if ((uint64_t)((int64_t)safe_tick + c->offset) > c->promise)
         c->promise = (uint64_t)((int64_t)safe_tick + c->offset);
      c->request = (uint64_t)((int64_t)(request_tick < safe_tick ? request_tick : safe_tick) + c->offset);
      if (c->request > c->promise)
         c->request = c->promise;
      if (c->request > (frame + 1) * SPAN)
         c->request = (frame + 1) * SPAN;
   }
   if (bus_index(c) >= 0)
   {
      while (!bus_grantable(c))
      {
         /* parked: the other console runs */
         c->parked = true;
         baton_give(&main_baton);
         baton_take(&c->baton);
         c->parked = false;
         now = c;
         if (bus_index(c) < 0)
            break;
      }
   }
   if (wake_flags)
   {
      wake = c->wake;
      c->wake = 0;
   }
   if (bus_index(c) < 0)
   {
      /* alone on the bus: nothing bounds it */
      c->grant = ~(uint64_t)0;
      c->placed = false;
      if (wake_flags)
         *wake_flags = wake;
      return RETRO_LINK_UNBOUNDED;
   }
   if (c->grant == ~(uint64_t)0)
      c->grant = (uint64_t)((int64_t)local_tick + c->offset);
   if (c->request > c->grant)
      c->grant = c->request;
   if (wake_flags)
      *wake_flags = wake | (bus_next(c) ? RETRO_LINK_WAKE_MESSAGE : 0);
   return (uint64_t)((int64_t)c->grant - c->offset);
}

static void RETRO_CALLCONV link_advance_multi(struct retro_link_wait *const *waits, unsigned count)
{
   unsigned i;
   for (i = 0; i < count; i++)
   {
      uint32_t wake = waits[i]->wake_flags;
      waits[i]->grant = link_advance(waits[i]->handle, waits[i]->local_tick, waits[i]->safe_tick,
            waits[i]->request_tick, wake ? &wake : NULL);
      waits[i]->wake_flags = wake;
   }
}

/* --- a console --- */

static unsigned count_in(const char *text, const char *what)
{
   return strstr(text, what) ? 1 : 0;
}

static void RETRO_CALLCONV logger(enum retro_log_level level, const char *fmt, ...)
{
   char text[2048];
   va_list ap;
   console_t *c = now;
   va_start(ap, fmt);
   vsnprintf(text, sizeof(text), fmt, ap);
   va_end(ap);
   if (c)
   {
      c->entered    += count_in(text, "entered the game");
      /* (a player with no name: the line begins with the space after it) */
      c->nameless   += !strncmp(text, " entered the game", 17) || !strncmp(text, ": ", 2);
      c->said_host  += count_in(text, "hello-host");
      c->again_host += count_in(text, "again-host");
      c->left       += count_in(text, "left the link");
      /* (the host's answer to the join menu's question: its name, map
       * and players) */
      c->found      += count_in(text, "rhitest") && count_in(text, "box");
      /* (a row of "status" is printed a column at a time: the name, then
       * the time since the client's last packet) */
      if (c->status_next)
      {
         /* (the name's padding comes first, a space at a time) */
         if (strspn(text, " ") != strlen(text))
         {
            c->heard_ago = atoi(text);
            c->statuses++;
            c->status_next = 0;
         }
      }
      else if (!strcmp(text, "joinman"))
         c->status_next = 1;
   }
   if (level >= RETRO_LOG_WARN || getenv("RHITEST_VERBOSE"))
      fprintf(stderr, "[%d @%lu] %s", c ? c->index : -1, (unsigned long)frame, text);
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
      case RETRO_ENVIRONMENT_GET_VARIABLE:
      {
         struct retro_variable *var = (struct retro_variable *)data;
         var->value = NULL;
         if (!strcmp(var->key, "vitaquakeii_resolution"))
            var->value = "480x272";
         return var->value != NULL;
      }
      case RETRO_ENVIRONMENT_GET_LINK_INTERFACE:
      {
         struct retro_link_interface *link = (struct retro_link_interface *)data;
         if (!link || !link->interface_version || getenv("RHITEST_NO_LINK"))
            return false;
         link->interface_version = 1;
         link->attach = link_attach;
         link->detach = link_detach;
         link->peers = link_peers;
         link->send_msg = link_send;
         link->recv_msg = link_recv;
         link->advance = link_advance;
         link->advance_multi = link_advance_multi;
         link->peek = link_peek;
         return true;
      }
      case RETRO_ENVIRONMENT_GET_CAN_DUPE:
         *(bool *)data = true;
         return true;
      case RETRO_ENVIRONMENT_GET_SAVESTATE_CONTEXT:
         if (data)
            *(int *)data = context;
         return true;
      case RETRO_ENVIRONMENT_GET_EXECUTION_PHASE:
         *(enum retro_execution_phase *)data = ahead ? RETRO_EXECUTION_PHASE_SPECULATIVE : RETRO_EXECUTION_PHASE_RETAINED;
         return true;
      case RETRO_ENVIRONMENT_GET_AUDIO_VIDEO_ENABLE:
         *(int *)data = unseen ? 0 : RETRO_AV_ENABLE_VIDEO | RETRO_AV_ENABLE_AUDIO;
         return true;
      default:
         break;
   }
   return false;
}

static void expect(bool ok, const char *what)
{
   if (!ok)
   {
      fprintf(stderr, "host_link: %s\n", what);
      fails++;
   }
}

static unsigned long hash(unsigned long h, const void *data, size_t len)
{
   const unsigned char *p = (const unsigned char *)data;
   while (len--)
      h = ((h ^ *p++) * 16777619ul) & 0xfffffffful;
   return h;
}

static void RETRO_CALLCONV video(const void *data, unsigned w, unsigned h, size_t pitch)
{
   unsigned y;
   if (!data)
      return;
   now->picture = 2166136261ul;
   for (y = 0; y < h; y++)
      now->picture = hash(now->picture, (const char *)data + y * pitch, w * 2);
   for (y = 0; y < SMALL * SMALL; y++)
   {
      unsigned x0 = (y % SMALL) * w / SMALL, y0 = y / SMALL * h / SMALL, x, k, sum = 0;
      for (k = 0; k < 24; k++)
         for (x = 0; x < 24; x++)
            sum += (((const uint16_t *)((const char *)data + (y0 + k * h / SMALL / 24) * pitch))[x0 + x * w / SMALL / 24] >> 5) & 63;
      now->view_cells[y] = (unsigned char)(sum / (24 * 24));
   }
}

/* How much two pictures differ: tenths of a level a cell */
static unsigned unlike(const unsigned char *a, const unsigned char *b)
{
   unsigned i, sum = 0;
   for (i = 0; i < SMALL * SMALL; i++)
      sum += a[i] > b[i] ? a[i] - b[i] : b[i] - a[i];
   return sum * 10 / (SMALL * SMALL);
}
static void RETRO_CALLCONV audio(int16_t left, int16_t right) { (void)left; (void)right; }
static size_t RETRO_CALLCONV audio_batch(const int16_t *data, size_t count)
{
   size_t i;
   now->sound = hash(2166136261ul, data, count * 4);
   for (i = 0; i < count; i++)
   {
      if ((data[i * 2] || data[i * 2 + 1]) && now->audio_first == ~0ul)
         now->audio_first = now->audio_frames;
      now->audio_frames++;
   }
   return count;
}
static void RETRO_CALLCONV input_poll(void) { }
static int16_t RETRO_CALLCONV input_state(unsigned port, unsigned device, unsigned index, unsigned id)
{
   unsigned long t = (unsigned long)(held / 20) * 8 + (unsigned)now->index, r = hash(2166136261ul, &t, sizeof(t));
   (void)index;
   if (device == RETRO_DEVICE_JOYPAD && id == RETRO_DEVICE_ID_JOYPAD_L && getenv("RHITEST_LEAVE"))
      return !port && now->index == 1 && frame == (uint64_t)atoi(getenv("RHITEST_LEAVE"));
   if (port || held < 40 || !getenv("RHITEST_MOVE"))
      return 0;
   if (held < 60)
      return device == RETRO_DEVICE_JOYPAD && id == RETRO_DEVICE_ID_JOYPAD_B && held == 40 && now->index;
   if (device == RETRO_DEVICE_ANALOG)
      return (int16_t)(((r >> (index * 2 + id) * 4) & 15) * 4000 - 30000);
   if (device == RETRO_DEVICE_JOYPAD && id == RETRO_DEVICE_ID_JOYPAD_R2)
      return (r & 0x300) != 0 && atoi(getenv("RHITEST_MOVE")) != 2;
   return 0;
}

static THREAD_RETURN console_thread(void *arg)
{
   console_t *c = (console_t *)arg;
   for (;;)
   {
      baton_take(&c->baton);
      if (c->quit)
         break;
      now = c;
      c->run();
      c->runs++;
      c->done = true;
      baton_give(&main_baton);
   }
   baton_give(&main_baton);
   return 0;
}

static bool console_load(console_t *c, int index, const char *core, const char *game)
{
   static const char *const setters[] = {
      "retro_set_environment", "retro_set_video_refresh", "retro_set_audio_sample",
      "retro_set_audio_sample_batch", "retro_set_input_poll", "retro_set_input_state"
   };
   void *callbacks[6];
   void (RETRO_CALLCONV *set)(void *);
   void (RETRO_CALLCONV *init)(void);
   bool (RETRO_CALLCONV *load)(const struct retro_game_info *);
   struct retro_game_info info;
   int i;
   c->index = index;
   c->game = game;
   c->audio_first = ~0ul;
   c->queue = (message_t *)calloc(MESSAGES, sizeof(message_t));
   *(void **)&callbacks[0] = (void *)environment;
   *(void **)&callbacks[1] = (void *)video;
   *(void **)&callbacks[2] = (void *)audio;
   *(void **)&callbacks[3] = (void *)audio_batch;
   *(void **)&callbacks[4] = (void *)input_poll;
   *(void **)&callbacks[5] = (void *)input_state;
   if (!c->queue || !(c->lib = CORE_OPEN(core)))
      return false;
   now = c;
   for (i = 0; i < 6; i++)
   {
      *(void **)&set = CORE_SYM(c->lib, setters[i]);
      if (!set)
         return false;
      set(callbacks[i]);
   }
   *(void **)&init   = CORE_SYM(c->lib, "retro_init");
   *(void **)&load   = CORE_SYM(c->lib, "retro_load_game");
   *(void **)&c->run = CORE_SYM(c->lib, "retro_run");
   *(void **)&c->size    = CORE_SYM(c->lib, "retro_serialize_size");
   *(void **)&c->save    = CORE_SYM(c->lib, "retro_serialize");
   *(void **)&c->restore = CORE_SYM(c->lib, "retro_unserialize");
   if (!init || !load || !c->run || !c->size || !c->save || !c->restore)
      return false;
   init();
   memset(&info, 0, sizeof(info));
   info.path = game;
   if (!load(&info))
      return false;
   c->alive = true;
   baton_make(&c->baton);
   thread_start(console_thread, c);
   return true;
}

/* The console is switched off: its port leaves the bus. */
static void console_unload(console_t *c)
{
   void (RETRO_CALLCONV *fn)(void);
   c->quit = true;
   baton_give(&c->baton);
   baton_take(&main_baton);
   now = c;
   *(void **)&fn = CORE_SYM(c->lib, "retro_unload_game");
   if (fn)
      fn();
   *(void **)&fn = CORE_SYM(c->lib, "retro_deinit");
   if (fn)
      fn();
   c->alive = false;
   c->attached = false;
   if (c->joined)
   {
      c->joined = false;
      bus_changed();
   }
}

/* A frame of the session: every console's retro_run, each run for as long
 * as the bus lets it. */
static bool session_frame(void)
{
   unsigned i;
   for (i = 0; i < CONSOLES; i++)
   {
      consoles[i].done = !consoles[i].alive;
      consoles[i].parked = false;
   }
   for (;;)
   {
      bool all = true, ran = false;
      for (i = 0; i < CONSOLES; i++)
      {
         /* (RHITEST_LINK_ORDER: the other console first) */
         console_t *c = &consoles[getenv("RHITEST_LINK_ORDER") ? CONSOLES - 1 - i : i];
         if (c->done)
            continue;
         all = false;
         if (c->parked && !bus_grantable(c))
            continue;
         now = c;
         baton_give(&c->baton);
         baton_take(&main_baton);
         ran = true;
      }
      if (all)
         break;
      if (!ran)
      {
         fprintf(stderr, "host_link: frame %lu: every console waits for another\n", (unsigned long)frame);
         return false;
      }
   }
   now = NULL;
   frame++;
   /* the frame edge: ports attached within the frame are on the bus, and
    * each console says anew where it stands */
   for (i = 0; i < CONSOLES; i++)
   {
      console_t *c = &consoles[i];
      if (c->alive && c->attached && !c->joined)
      {
         c->joined = true;
         bus_changed();
      }
      c->placed = false;
   }
   return true;
}

/* A state of the session, at a frame's edge: every console's, and the bus. A
 * console's thread is its own, and so is what it waits on */
typedef struct
{
   console_t was[CONSOLES];
   message_t *queue[CONSOLES];
   void *state[CONSOLES];
   size_t size[CONSOLES];
   uint64_t frame;
   unsigned order;
} session_t;

static bool session_save(session_t *s)
{
   unsigned i;
   s->frame = frame;
   s->order = order;
   for (i = 0; i < CONSOLES; i++)
   {
      console_t *c = &consoles[i];
      s->was[i] = *c;
      if (!c->alive)
         continue;
      if (!s->queue[i])
         s->queue[i] = (message_t *)malloc(MESSAGES * sizeof(message_t));
      memcpy(s->queue[i], c->queue, MESSAGES * sizeof(message_t));
      now = c;
      s->size[i] = c->size();
      if (!s->state[i])
         s->state[i] = calloc(1, s->size[i] ? s->size[i] : 1);
      if (!s->size[i] || !c->save(s->state[i], s->size[i]))
      {
         now = NULL;
         return false;
      }
   }
   now = NULL;
   return true;
}

/* What came of loading one: all of it, none of it, or something in between, a
 * fault */
typedef enum { LOADED, REFUSED, TORN } loaded_t;

static loaded_t session_load(session_t *s)
{
   unsigned i, took = 0, not = 0;
   frame = s->frame;
   order = s->order;
   for (i = 0; i < CONSOLES; i++)
   {
      console_t *c = &consoles[i], *w = &s->was[i];
      if (!c->alive)
         continue;
      memcpy(c->queue, s->queue[i], MESSAGES * sizeof(message_t));
      c->attached = w->attached; c->joined = w->joined; c->placed = w->placed;
      c->rate = w->rate; c->offset = w->offset; c->promise = w->promise;
      c->grant = w->grant; c->request = w->request; c->wake = w->wake;
      c->runs = w->runs; c->audio_frames = w->audio_frames; c->audio_first = w->audio_first;
      c->entered = w->entered; c->said_host = w->said_host; c->again_host = w->again_host;
      c->left = w->left; c->found = w->found; c->nameless = w->nameless;
      c->statuses = w->statuses; c->status_next = w->status_next; c->heard_ago = w->heard_ago;
      now = c;
      if (c->restore(s->state[i], s->size[i]))
         took++;
      else
         not++;
   }
   now = NULL;
   if (took && not)
      fprintf(stderr, "host_link: only some of the consoles load their state of frame %lu\n", (unsigned long)frame);
   return !not ? LOADED : took ? TORN : REFUSED;
}

/* A frame; with @n that many more behind it, which are taken back */
static bool session_step(int n)
{
   static session_t s;
   unsigned long at = (unsigned long)frame;
   int i;
   unseen = n > 0;
   if (!session_frame())
      return false;
   if (!n)
      return true;
   context = RETRO_SAVESTATE_CONTEXT_RUNAHEAD_SAME_INSTANCE;
   if (!session_save(&s))
   {
      fprintf(stderr, "host_link: no state of frame %lu\n", at);
      return false;
   }
   ahead = true;
   for (i = 0; i < n; i++)
   {
      unseen = i < n - 1;
      if (!session_frame())
         return false;
   }
   ahead = unseen = false;
   if (session_load(&s) != LOADED)
   {
      fprintf(stderr, "host_link: back to frame %lu, and a console refuses\n", at);
      return false;
   }
   context = RETRO_SAVESTATE_CONTEXT_NORMAL;
   return true;
}

/* In a file, for another run of this program */
static bool session_file(session_t *s, const char *name, bool write)
{
   FILE *f = fopen(name, write ? "wb" : "rb");
   unsigned i;
   bool ok = f != NULL;
#define ALL(p, len) (ok = ok && (write ? fwrite(p, 1, len, f) : fread(p, 1, len, f)) == (len))
   ALL(&s->frame, sizeof(s->frame));
   ALL(&s->order, sizeof(s->order));
   ALL(s->was, sizeof(s->was));
   ALL(s->size, sizeof(s->size));
   for (i = 0; ok && i < CONSOLES; i++)
   {
      if (!s->was[i].alive)
         continue;
      if (!write)
      {
         s->queue[i] = (message_t *)malloc(MESSAGES * sizeof(message_t));
         s->state[i] = malloc(s->size[i]);
      }
      ALL(s->queue[i], MESSAGES * sizeof(message_t));
      ALL(s->state[i], s->size[i]);
   }
#undef ALL
   if (f)
      fclose(f);
   if (!ok)
      fprintf(stderr, "host_link: the state's file %s: not %s\n", name, write ? "written" : "read");
   return ok;
}

static bool loaded;        /* RHITEST_LOAD: it was, and the game went on */

/* RHITEST_SAVE and RHITEST_LOAD, before a frame */
static bool session_files(void)
{
   const char *save = getenv("RHITEST_SAVE"), *load = getenv("RHITEST_LOAD"), *bad = getenv("RHITEST_LOAD_BAD");
   static session_t s, l;
   unsigned best[CONSOLES], before[CONSOLES], entered[CONSOLES], runs[CONSOLES];
   unsigned i, k;
   bool walked = false;
   if (save && frame == (uint64_t)atoi(save))
      if (!session_save(&s) || !session_file(&s, strchr(save, ':') + 1, true))
      {
         fprintf(stderr, "host_link: no state of frame %s\n", save);
         return false;
      }
   if (!load || loaded || frame != (uint64_t)atoi(load))
      return true;
   loaded = true;
   if (!session_file(&l, strchr(load, ':') + 1, false))
      return false;
   if (bad)
   {
      /* (the image and the game; what is behind them is none of it) */
      unsigned char *head = (unsigned char *)l.state[0];
      unsigned image, game, at;
      memcpy(&image, head + 16, 4);
      memcpy(&game, head + 20, 4);
      at = 32 + (unsigned)(((uint64_t)atoi(bad) * 7919 * 104729) % (image + game));
      head[at] ^= 0x41;
      now = &consoles[0];
      if (now->restore(l.state[0], l.size[0]))
      {
         fprintf(stderr, "host_link: a state with its byte %u changed was loaded\n", at);
         return false;
      }
      now = NULL;
      return true;
   }
   for (i = 0; i < CONSOLES; i++)
      if (consoles[i].alive)
         before[i] = unlike(consoles[i].view_cells, l.was[i].view_cells);
   if (session_load(&l) != LOADED)
   {
      fprintf(stderr, "host_link: the state in the file is not loaded\n");
      return false;
   }
   for (i = 0; i < CONSOLES; i++)
   {
      best[i] = ~0u;
      entered[i] = consoles[i].entered;
      runs[i] = consoles[i].runs;
   }
   /* (nobody touches a thing: held says so) */
   for (k = 0; k < 200; k++)
   {
      held = k < 60 ? 0 : 100 + k;
      if (!session_step(getenv("RHITEST_AHEAD") ? atoi(getenv("RHITEST_AHEAD")) : 0))
         return false;
      for (i = 0; i < CONSOLES; i++)
         if (consoles[i].alive)
         {
            unsigned d = unlike(consoles[i].view_cells, l.was[i].view_cells);
            if (k < 60 && d < best[i])
               best[i] = d;
            walked = walked || (k > 100 && d > ALIKE);
            if (getenv("RHITEST_VERBOSE"))
               fprintf(stderr, "[%u +%u] unlike %u\n", i, k, d);
         }
   }
   for (i = 0; i < CONSOLES; i++)
   {
      console_t *c = &consoles[i];
      if (!c->alive)
         continue;
      printf("link: console %u: %u unlike the state before it was loaded, %u after\n", i, before[i], best[i]);
      expect(c->entered == entered[i], "a player came into the game anew");
      expect(!c->left, "a console left the game");
      expect(c->runs == runs[i] + 200, "a console stopped");
      if (!getenv("RHITEST_LOAD_ALIKE"))
         expect(best[i] <= ALIKE, "a player is not where he was");
   }
   expect(walked || !getenv("RHITEST_MOVE"), "nobody moves");
   /* (each is in play: a state is had) */
   expect(session_save(&s), "a console is not in the game");
   return true;
}

/* A frame of the session as it is asked for (RHITEST_AHEAD, RHITEST_AGAIN) */
static bool session_run(void)
{
   static session_t s, here;
   static FILE *list;
   int n = getenv("RHITEST_AHEAD") ? atoi(getenv("RHITEST_AHEAD")) : 0;
   int m = getenv("RHITEST_AGAIN") ? atoi(getenv("RHITEST_AGAIN")) : 0;
   int i, k;
   unsigned long at = (unsigned long)frame;

   if (!session_files())
      return false;
   if (loaded && !getenv("RHITEST_LOAD_BAD"))
      return true;
   held = frame;
   if (!session_step(n))
      return false;
   if (!n && m && at >= 60 && at % 40 == 0 && session_save(&s))
   {
      static unsigned long seen[200][CONSOLES][2];
      for (i = 0; i < m && i < 200; i++)
      {
         held = frame;
         if (!session_frame())
            return false;
         for (k = 0; k < CONSOLES; k++)
         {
            seen[i][k][0] = consoles[k].picture;
            seen[i][k][1] = consoles[k].sound;
         }
      }
      if (!session_save(&here))
         return false;
      for (k = 0; k < CONSOLES && consoles[k].entered == s.was[k].entered; k++) { }
      if (session_load(&s) != LOADED)
         return false;
      if (k < CONSOLES)
      {
         /* (another level since, which would be loaded as the next frame is
          * run - RHITEST_LOAD does. The session goes on from here) */
         levels++;
         if (session_load(&here) != LOADED)
            return false;
         for (k = 0; k < CONSOLES; k++)
         {
            consoles[k].runs = s.was[k].runs;
            consoles[k].audio_frames = s.was[k].audio_frames;
         }
         return true;
      }
      for (i = 0; i < m && i < 200; i++)
      {
         held = frame;
         if (!session_frame())
            return false;
         for (k = 0; k < CONSOLES; k++)
            if (consoles[k].alive && (seen[i][k][0] != consoles[k].picture || seen[i][k][1] != consoles[k].sound))
            {
               fprintf(stderr, "host_link: console %d, %d frames after the state of frame %lu: another %s the second time\n",
                     k, i, at, seen[i][k][0] != consoles[k].picture ? "picture" : "sound");
               return false;
            }
      }
      again_done++;
      if (session_load(&s) != LOADED)
         return false;
   }
   if (getenv("RHITEST_LIST"))
   {
      if (!list)
         list = fopen(getenv("RHITEST_LIST"), "w");
      fprintf(list, "%lu", at + n);
      for (k = 0; k < CONSOLES; k++)
         if (consoles[k].alive)
            fprintf(list, " %08lx", consoles[k].picture);
      fprintf(list, "\n");
      fflush(list);
   }
   return true;
}

/* Messages that are not this game's, as from the other console: of no
 * length, too long, of another protocol, and noise behind a good header
 * - for a server, and (@sequenced) for a client, whose connection takes
 * the noise for the server's next packet. */
static void garbage(bool sequenced)
{
   /* (RHITEST_SEED: other noise) */
   static unsigned seed;
   unsigned i, k, n;
   static unsigned char buf[RETRO_LINK_MAX_PAYLOAD];
   if (!seed)
      seed = getenv("RHITEST_SEED") ? (unsigned)atoi(getenv("RHITEST_SEED")) | 1 : 12345;
   for (i = 0; i < 2; i++)
   {
      console_t *c = &consoles[i];
      if (!c->joined || bus_index(c) < 0)
         continue;
      for (k = 0; k < 8; k++)
      {
         size_t len;
         for (n = 0; n < sizeof(buf); n++)
         {
            seed = seed * 1103515245u + 12345u;
            buf[n] = (unsigned char)(seed >> 16);
         }
         len = (k == 0) ? 0 : (k == 1) ? sizeof(buf) : (k == 2) ? 3 : 8 + (seed >> 8) % 1400;
         if (k >= 3)
         {
            buf[0] = 'Q';
            buf[1] = '2';
            buf[2] = (unsigned char)(sequenced ? 0 : 1);
            buf[3] = 0;
            if (k == 4 && !sequenced)
               buf[2] = 9;
            /* (bytes 4 to 7: a connection's tag, noise here unless the
             * packet says it is connectionless) */
            if (k >= 5 && k < 7)
            {
               memset(buf + 4, 0, 4);
               memset(buf + 8, 0xff, 4);     /* connectionless, and nonsense */
            }
            if (k == 7 && !sequenced)
            {
               memset(buf + 4, 0, 4);
               memset(buf + 8, 0xff, 4);
               strcpy((char *)buf + 12, "connect 34 1 2 \"\\name\\x\"");
            }
            if (k == 6)
               len = 8 + 1400;
         }
         bus_post(c, frame * SPAN + 1 + k, (unsigned)bus_index(&consoles[i ? 0 : 1]), buf, len);
         c->garbage_in++;
      }
   }
}


int main(int argc, char **argv)
{
   console_t *a = &consoles[0], *b = &consoles[1], *c = NULL;
   const char *mode;
   unsigned i, total;
   bool three = argc == 8 && !strcmp(argv[5], "bystander");
   bool third = argc == 8 && !strcmp(argv[5], "three");
   if (argc != 6 && !three && !third)
   {
      fprintf(stderr, "usage: host_link CORE_A CORE_B GAME_A GAME_B play|hostgone|joingone|garbage|coop|bystander|three [CORE_C GAME_C]\n");
      return 2;
   }
   mode = argv[5];
   baton_make(&main_baton);
   if (three)
   {
      /* (the bystander first on the bus: when it goes, the others move) */
      c = &consoles[0];
      a = &consoles[1];
      b = &consoles[2];
      if (!console_load(c, 0, argv[6], argv[7]))
      {
         fprintf(stderr, "host_link: a console did not load\n");
         return 1;
      }
   }
   if (!console_load(a, (int)(a - consoles), argv[1], argv[3]) || !console_load(b, (int)(b - consoles), argv[2], argv[4]))
   {
      fprintf(stderr, "host_link: a console did not load\n");
      return 1;
   }
   if (third)
   {
      c = &consoles[2];
      if (!console_load(c, 2, argv[6], argv[7]))
      {
         fprintf(stderr, "host_link: a console did not load\n");
         return 1;
      }
   }
   total = !strcmp(mode, "play") ? 150 : (!strcmp(mode, "garbage") || three || third) ? 330 : 240;
   if (!strcmp(mode, "coop"))
      total = 560;
   for (i = 0; i < total; i++)
   {
      if (three && i == 225)
      {
         expect(c->joined && bus_index(a) == 1 && bus_index(b) == 2, "the bystander was not on the bus with the game");
         console_unload(c);
      }
      if (!strcmp(mode, "garbage") && ((i >= 130 && i < 220) || i >= 280))
         garbage(i >= 280);
      if (i == 150 && !strcmp(mode, "hostgone"))
         console_unload(a);
      if (i == 150 && !strcmp(mode, "joingone"))
         console_unload(b);
      if (!session_run())
         return 1;
      if (loaded && !getenv("RHITEST_LOAD_BAD"))
         return fails ? 1 : 0;
   }
   if (getenv("RHITEST_AGAIN"))
      printf("link: went back and played again %u times, %u from another level\n", again_done, levels);
   printf("link: host heard after %lu frames, joiner after %lu; %u and %u runs\n",
         a->audio_first / 735, b->audio_first / 735, a->runs, b->runs);
   if (getenv("RHITEST_NO_LINK"))
   {
      /* a frontend without the bus: the host plays alone and nothing is joined */
      expect(a->audio_first != ~0ul && !b->said_host && !b->found && !a->statuses,
            "without a link bus the two still met");
      return fails ? 1 : 0;
   }
   /* (the joiner asks to connect in its tenth frame: default.cfg) */
   expect(b->audio_first != ~0ul && b->audio_first / 735 <= 16, "the game was not joined within six frames of asking");
   expect(b->found >= 1, "the join menu did not find the hosted game");
   expect(a->entered >= 1 && b->entered >= 1, "the joiner did not enter the game on both consoles");
   expect(b->said_host >= 1, "the joiner did not read what the host said");
   expect(a->statuses >= 1 && (strcmp(mode, "play") || a->heard_ago <= 200), "the host did not hear from the joiner");
   for (i = 0; i < CONSOLES; i++)
      expect(consoles[i].audio_frames == (unsigned long)consoles[i].runs * 735, "a console's frames were not whole");
   if (three)
   {
      /* (said and asked again at frame 255 or so, with host and joiner
       * each a place down the bus from where the game was joined) */
      expect(bus_index(a) == 0 && bus_index(b) == 1, "the bus did not close up behind the bystander");
      expect(a->runs == total && b->runs == total, "a console stopped");
      expect(!a->left && !b->left, "the game ended when a console that was not in it left the bus");
      expect(b->again_host >= 1 && a->statuses >= 2 && a->heard_ago <= 200,
            "the game did not go on when host and joiner moved on the bus");
   }
   if (third)
   {
      printf("link: the third console heard after %lu frames\n", c->audio_first / 735);
      expect(c->audio_first != ~0ul && c->found >= 1, "the third console did not join the game");
      expect(a->entered >= 2 && b->entered >= 2 && c->entered >= 1, "the host does not have two clients in the game");
      expect(b->again_host >= 1 && c->again_host >= 1, "the two joiners did not both read what the host said");
      expect(a->runs == total && b->runs == total && c->runs == total, "a console stopped");
      expect(!a->left && !b->left && !c->left, "a game of three ended");
   }
   if (!strcmp(mode, "coop"))
   {
      /* (GAME_A is "linkcoop": the host changes level at frame 200 or so,
       * and says and asks again 300 frames on) */
      printf("link: the joiner entered %u times, read the host %u and %u times\n", b->entered, b->said_host, b->again_host);
      expect(b->again_host >= 1 && a->statuses >= 2 && a->heard_ago <= 200, "the joiner was not in the game after the change of level");
      expect(b->entered >= 2 && !a->nameless && !b->nameless, "a player was not in the new level by name");
      expect(a->runs == total && b->runs == total, "a console stopped");
      expect(!a->left && !b->left, "the game ended at the change of level");
   }
   if (!strcmp(mode, "hostgone"))
      expect(b->runs == total && b->left >= 1 && a->runs == 150, "the joiner did not go on when the host was gone");
   if (!strcmp(mode, "joingone"))
      expect(a->runs == total && a->left >= 1 && b->runs == 150, "the host did not go on when the joiner was gone");
   if (!strcmp(mode, "garbage"))
   {
      printf("link: %u and %u messages of garbage\n", a->garbage_in, b->garbage_in);
      /* (said and asked after the first lot, at frame 255 or so) */
      expect(b->again_host >= 1 && a->statuses >= 2 && a->heard_ago <= 200, "the game did not go on through garbage on the bus");
      expect(a->runs == total && b->runs == total, "a console stopped");
   }
   return fails ? 1 : 0;
}
