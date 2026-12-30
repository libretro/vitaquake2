/* Head-to-head over the frontend's link bus: Quake II's own packets, a
 * datagram a message, between the instances of this core a frontend runs
 * in one session (RETRO_ENVIRONMENT_GET_LINK_INTERFACE). AGENTS.md, "Link
 * play", has the rules. */
#ifndef LIBRETRO_LINK_H
#define LIBRETRO_LINK_H

#include <libretro.h>

/* The port's protocol id: this core defines its payloads. A message is
 * eight bytes - 'Q', '2', the socket it is for (0 a client's, 1 a
 * server's), 0, and the tag of the connection it belongs to, low byte
 * first (0: none, a connectionless packet) - and then one Quake II
 * datagram (protocol 34) of at most LINK_MAX_PACKET bytes. Anything else
 * is ignored.
 *
 * A console's index on the bus is its place among the consoles there, and
 * changes when another comes or goes. So only what is asked and answered
 * within a frame or two - a challenge, a status - goes to an index. A
 * connection's packets go to every console with the connection's tag, and
 * the two ends know them by it wherever they now sit. */
#define LINK_PROTOCOL   "quake2-net2"
#define LINK_MAX_PACKET 1400

/* A frame is LINK_SPAN ticks of the port's clock whatever the frame rate
 * (the rate is LINK_SPAN times it), and a connection in the making is
 * given a turn every LINK_STEP of them. */
#define LINK_SPAN 1024
#define LINK_STEP 16

enum
{
   LINK_NONE = 0, /* the frontend has no link bus */
   LINK_OFF,      /* it has; the port is not attached */
   LINK_ALONE,    /* attached, no other console on the bus */
   LINK_PEERS     /* other consoles are there */
};

/* In retro_load_game: asks for the interface. */
void Link_Init(retro_environment_t env);
/* In retro_unload_game: the port goes and the interface is forgotten. */
void Link_Unload(void);
/* NET_Config: attaches the port, or detaches it. In retro_run only. */
void Link_Config(int open);
/* LINK_*, and with LINK_PEERS the consoles on the bus, this one included */
int Link_State(unsigned *consoles);

/* A frame of retro_run at @fps: Link_FrameBegin, the game's frame, then
 * while Link_Step() a turn of the connection, then Link_FrameEnd. With
 * @fine the frame is given LINK_SPAN / LINK_STEP turns, else one. Returns
 * whether the port is attached. Never waits for time to pass: an advance
 * the bus cannot grant yet returns when the other consoles have run. */
int Link_FrameBegin(int fps, int fine);
int Link_Step(void);
void Link_FrameEnd(void);

/* @to: an index on the bus, or -1 for every other console. @sock: the
 * socket the datagram is for at the other end. @tag: its connection's, or
 * 0. */
void Link_Send(int sock, int to, unsigned tag, const void *data, int len);
/* The next datagram for @sock, at most @max bytes of it. */
int Link_Recv(int sock, int *from, unsigned *tag, void *data, int max, int *len);
/* This console's index on the bus as it stands, -1 off it */
int Link_Index(void);

/* Datagrams sent and taken, to tell a connection that talks from one
 * that waits */
unsigned Link_Traffic(void);
/* Whether a connectionless packet (a challenge, a connect) came lately:
 * a connection is being made */
int Link_Courting(void);
/* Once after the bus lost a console: how many are left (0 for none, or
 * for a port that is cabled to nothing). -1 when nothing was lost. */
int Link_Lost(void);

/* The port in a save state: where it stands and what has come that was not
 * read yet. (The bus is the frontend's, which has it in the session's state.)
 * Link_StateSave: into at most @room bytes, how many or -1. Link_StateLoad:
 * whether the @len bytes at @data are one; with @put they are taken, in
 * retro_unserialize only: the port stays attached, or is attached or detached
 * for it to be as it was. */
int Link_StateSave(unsigned char *data, int room);
int Link_StateLoad(const unsigned char *data, int len, int put);

#endif
