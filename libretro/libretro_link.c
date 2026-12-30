/* The link bus transport: see libretro_link.h and AGENTS.md, "Link play".
 *
 * A frame of this core is LINK_SPAN ticks. Before anything of a frame is
 * run the port is advanced to the frame's first point - its end or, while
 * a connection is being made, LINK_STEP on - with a promise of the same
 * tick: nothing is sent before it, so every other console may run up to
 * it meanwhile. What landed before the point is then taken and the game
 * runs "at" it, and what it sends is stamped with it. Every byte off the
 * bus is another program's: lengths are checked before anything is read,
 * and what does not fit is dropped. No clock, no lock, nothing allocated. */
#include <string.h>

#include "libretro_link.h"

#define LINK_HEADER 8
#define LINK_QUEUE  32   /* a power of two */

typedef struct
{
   unsigned short len;
   unsigned char from;
   unsigned tag;
   unsigned char data[LINK_MAX_PACKET];
} link_packet_t;

typedef struct
{
   link_packet_t packets[LINK_QUEUE];
   unsigned get, put;
} link_queue_t;

static retro_environment_t link_env;
static struct retro_link_interface link_if;
static struct retro_link_port_info link_info;
static const struct retro_link_port_info *link_list[2];
static retro_link_port_t *link_port;
static int link_have;
static int link_fps;         /* the rate the port is attached at */
static int link_run_fps;     /* the rate retro_run has */
static int link_in_frame;
static int link_fine;
static uint64_t link_tick;   /* where the port stands, which is its promise */
static uint64_t link_end;    /* the frame's end */
static int link_index = -1;
static unsigned link_count;
static int link_lost = -1;
static unsigned link_traffic;
static int link_courting;
static int link_look;        /* a state was loaded: who is on the bus is asked again */
static link_queue_t link_queues[2];
static unsigned char link_buf[LINK_HEADER + LINK_MAX_PACKET];

static void link_reset(void)
{
   link_port = NULL;
   link_fps = 0;
   link_in_frame = 0;
   link_tick = 0;
   link_index = -1;
   link_count = 0;
   link_courting = 0;
   link_look = 0;
   memset(link_queues, 0, sizeof(link_queues));
}

static int link_ask(int fps)
{
   memset(&link_if, 0, sizeof(link_if));
   link_info.port = 0;
   link_info.protocol_id = LINK_PROTOCOL;
   link_info.desc = "Link game";
   link_info.clock_rate = (uint64_t)(fps > 0 ? fps : 60) * LINK_SPAN;
   /* a network every console shares: no cabling step */
   link_info.max_ports = 0;
   link_info.flags = RETRO_LINK_PORT_SHARED_MEDIUM;
   link_info.idle_ticks = 0;
   link_list[0] = &link_info;
   link_list[1] = NULL;
   link_if.interface_version = RETRO_LINK_INTERFACE_VERSION;
   link_if.ports = link_list;
   return link_env && link_env(RETRO_ENVIRONMENT_GET_LINK_INTERFACE, &link_if)
      && link_if.interface_version >= 1;
}

void Link_Init(retro_environment_t env)
{
   link_reset();
   link_env = env;
   link_lost = -1;
   link_have = link_ask(60);
}

void Link_Unload(void)
{
   if (link_have && link_port)
      link_if.detach(link_port);
   link_have = 0;
   link_reset();
}

static void link_attach(int fps)
{
   /* (the list names the port's clock: given again when the rate is
    * another) */
   if (fps <= 0)
      fps = 60;
   if (link_info.clock_rate != (uint64_t)fps * LINK_SPAN && !link_ask(fps))
   {
      link_have = 0;
      link_reset();
      return;
   }
   link_port = link_if.attach(0, LINK_PROTOCOL, link_info.clock_rate);
   link_fps = link_port ? fps : 0;
   link_tick = 0;
   link_index = -1;
   link_count = 0;
}

void Link_Config(int open)
{
   if (!link_have || !open == !link_port)
      return;
   if (open)
      link_attach(link_run_fps);
   else
   {
      link_if.detach(link_port);
      link_reset();
   }
}

int Link_State(unsigned *consoles)
{
   if (consoles)
      *consoles = link_count;
   if (!link_have)
      return LINK_NONE;
   if (!link_port)
      return LINK_OFF;
   return link_count > 1 ? LINK_PEERS : LINK_ALONE;
}

/* What a grant made receivable: into the queue of the socket it is for,
 * or nowhere. */
static void link_drain(void)
{
   for (;;)
   {
      unsigned from = 0;
      size_t len = sizeof(link_buf);
      link_queue_t *q;
      link_packet_t *p;
      if (!link_if.recv_msg(link_port, NULL, &from, link_buf, &len))
      {
         if (!len)
            break;
         /* longer than anything this core sends: not one of ours */
         if (!link_if.recv_msg(link_port, NULL, NULL, NULL, NULL))
            break;
         continue;
      }
      if (len < LINK_HEADER || len > sizeof(link_buf) || link_buf[0] != 'Q'
            || link_buf[1] != '2' || link_buf[2] > 1 || link_buf[3] || from > 254)
         continue;
      q = &link_queues[link_buf[2]];
      /* full: the oldest goes, as a datagram may */
      if (q->put - q->get >= LINK_QUEUE)
         q->get = q->put - (LINK_QUEUE - 1);
      p = &q->packets[q->put++ & (LINK_QUEUE - 1)];
      p->len = (unsigned short)(len - LINK_HEADER);
      p->from = (unsigned char)from;
      p->tag = (unsigned)link_buf[4] | ((unsigned)link_buf[5] << 8)
         | ((unsigned)link_buf[6] << 16) | ((unsigned)link_buf[7] << 24);
      memcpy(p->data, link_buf + LINK_HEADER, len - LINK_HEADER);
      if (p->len >= 4 && p->data[0] == 0xff && p->data[1] == 0xff
            && p->data[2] == 0xff && p->data[3] == 0xff)
         link_courting = 8;
   }
}

/* To @to: the port's place and promise published, what has landed taken. */
static void link_advance(uint64_t to)
{
   uint32_t wake = RETRO_LINK_WAKE_MESSAGE;
   link_if.advance(link_port, link_tick, to, to, &wake);
   link_tick = to;
   if ((wake & RETRO_LINK_WAKE_TOPOLOGY) || link_look)
   {
      unsigned count = 0;
      link_look  = 0;
      link_index = link_if.peers(link_port, &count);
      if (link_index < 0)
         count = 0;
      if (count < link_count)
         link_lost = (int)count;
      link_count = count;
   }
   link_drain();
}

int Link_FrameBegin(int fps, int fine)
{
   link_run_fps = fps;
   if (!link_have || !link_port)
      return 0;
   if (fps != link_fps)
   {
      /* the frame's span on the old clock is no longer a frame */
      link_if.detach(link_port);
      link_reset();
      link_attach(fps);
      if (!link_port)
         return 0;
   }
   if (link_courting)
      link_courting--;
   link_in_frame = 1;
   link_fine = fine;
   link_end = link_tick + LINK_SPAN;
   link_advance(fine ? link_tick + LINK_STEP : link_end);
   return 1;
}

int Link_Step(void)
{
   if (!link_in_frame || !link_fine || link_tick >= link_end)
      return 0;
   link_advance(link_tick + LINK_STEP);
   return 1;
}

void Link_FrameEnd(void)
{
   uint32_t wake = RETRO_LINK_WAKE_NONE;
   if (!link_in_frame)
      return;
   if (link_tick < link_end)
      link_advance(link_end);
   /* the frame-end publish: asks for nothing */
   link_if.advance(link_port, link_end, link_end, link_end, &wake);
   link_drain();
   link_in_frame = 0;
}

int Link_Index(void)
{
   return link_port ? link_index : -1;
}

void Link_Send(int sock, int to, unsigned tag, const void *data, int len)
{
   if (!link_in_frame || len < 0 || len > LINK_MAX_PACKET || to > 254 || (sock & ~1))
      return;
   link_buf[0] = 'Q';
   link_buf[1] = '2';
   link_buf[2] = (unsigned char)sock;
   link_buf[3] = 0;
   link_buf[4] = (unsigned char)tag;
   link_buf[5] = (unsigned char)(tag >> 8);
   link_buf[6] = (unsigned char)(tag >> 16);
   link_buf[7] = (unsigned char)(tag >> 24);
   memcpy(link_buf + LINK_HEADER, data, (size_t)len);
   link_if.send_msg(link_port, link_tick, to < 0 ? RETRO_LINK_BROADCAST : (unsigned)to,
         link_buf, (size_t)len + LINK_HEADER);
   link_traffic++;
}

int Link_Recv(int sock, int *from, unsigned *tag, void *data, int max, int *len)
{
   link_queue_t *q = &link_queues[sock & 1];
   while (q->get != q->put)
   {
      link_packet_t *p = &q->packets[q->get++ & (LINK_QUEUE - 1)];
      if ((int)p->len > max)
         continue;
      memcpy(data, p->data, p->len);
      *len = p->len;
      *from = p->from;
      *tag = p->tag;
      link_traffic++;
      return 1;
   }
   return 0;
}

unsigned Link_Traffic(void)
{
   return link_traffic;
}

int Link_Courting(void)
{
   return link_courting;
}

int Link_Lost(void)
{
   int lost = link_lost;
   link_lost = -1;
   return lost;
}

typedef struct
{
   int attached, index, lost, courting;
   unsigned count, traffic;
   int packets[2];
   uint64_t tick;
} link_state_t;

/* (a packet's head, and its bytes behind it) */
#define LINK_PACKET_HEAD 8

int Link_StateSave(unsigned char *data, int room)
{
   link_state_t st;
   int at = (int)sizeof(st), sock;
   unsigned i;

   memset(&st, 0, sizeof(st));
   st.attached   = link_port != NULL;
   st.index      = link_index;
   st.lost       = link_lost;
   st.courting   = link_courting;
   st.count      = link_count;
   st.traffic    = link_traffic;
   st.packets[0] = (int)(link_queues[0].put - link_queues[0].get);
   st.packets[1] = (int)(link_queues[1].put - link_queues[1].get);
   st.tick       = link_tick;
   if (room < at)
      return -1;
   memcpy(data, &st, sizeof(st));
   for (sock = 0; sock < 2; sock++)
   {
      const link_queue_t *q = &link_queues[sock];
      for (i = q->get; i != q->put; i++)
      {
         const link_packet_t *p = &q->packets[i & (LINK_QUEUE - 1)];
         if (room - at < LINK_PACKET_HEAD + (int)p->len)
            return -1;
         data[at]     = (unsigned char)p->len;
         data[at + 1] = (unsigned char)(p->len >> 8);
         data[at + 2] = p->from;
         data[at + 3] = 0;
         memcpy(data + at + 4, &p->tag, 4);
         memcpy(data + at + LINK_PACKET_HEAD, p->data, p->len);
         at += LINK_PACKET_HEAD + p->len;
      }
   }
   return at;
}

int Link_StateLoad(const unsigned char *data, int len, int put)
{
   link_state_t st;
   int at = (int)sizeof(st), sock, i;

   if (len < at)
      return 0;
   memcpy(&st, data, sizeof(st));
   if (put)
   {
      if (link_have && !st.attached != !link_port)
         Link_Config(st.attached);
      link_look     = link_port != NULL;
      link_index    = st.index;
      link_lost     = st.lost;
      link_courting = st.courting;
      link_count    = link_port ? st.count : 0;
      link_traffic  = st.traffic;
      link_tick     = st.tick;
      link_queues[0].get = link_queues[0].put = 0;
      link_queues[1].get = link_queues[1].put = 0;
   }
   for (sock = 0; sock < 2; sock++)
   {
      if (st.packets[sock] < 0 || st.packets[sock] > LINK_QUEUE)
         return 0;
      for (i = 0; i < st.packets[sock]; i++)
      {
         int bytes;
         if (len - at < LINK_PACKET_HEAD)
            return 0;
         bytes = data[at] | (data[at + 1] << 8);
         if (bytes > LINK_MAX_PACKET || len - at - LINK_PACKET_HEAD < bytes)
            return 0;
         if (put)
         {
            link_packet_t *p = &link_queues[sock].packets[link_queues[sock].put++ & (LINK_QUEUE - 1)];
            p->len  = (unsigned short)bytes;
            p->from = data[at + 2];
            memcpy(&p->tag, data + at + 4, 4);
            memcpy(p->data, data + at + LINK_PACKET_HEAD, (size_t)bytes);
         }
         at += LINK_PACKET_HEAD + bytes;
      }
   }
   return at == len;
}
