/*
 * The frontend's save states (savestate.c, server/sv_state.c).
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 */
#ifndef SAVESTATE_H
#define SAVESTATE_H

#include <stddef.h>

/* What a state is asked for by, and what it is then held to. */
typedef enum
{
	SS_KEEP,		/* the player's: it may be loaded by another run of the core,
					 * so it has the game's own saved game in it as well */
	SS_REWIND,		/* loaded by this run of it or never */
	SS_AHEAD		/* the same, and it takes back what nobody was shown */
} ss_use_t;

typedef enum
{
	SS_REFUSED,		/* nothing was changed */
	SS_RESTORED,	/* everything is as it was */
	SS_LOADING		/* the saved game in it is loaded in the next frame */
} ss_result_t;

/* Bytes that are part of a state. Every subsystem hands its own to @visit, the
 * same ones in the same order each time for as long as a level lasts. */
typedef void (*ss_visit_t) (void *ctx, void *ptr, int len);

#define	SS_VAR(v)	visit (ctx, &(v), (int)sizeof(v))
/* (the members of a structure from one up to, and without, another) */
#define	SS_SPAN(s, type, from, to)	visit (ctx, (char *)&(s) + offsetof(type, from), \
		(int)(offsetof(type, to) - offsetof(type, from)))
/* (...from one to its end) */
#define	SS_TAIL(s, type, from)	visit (ctx, (char *)&(s) + offsetof(type, from), \
		(int)(sizeof(s) - offsetof(type, from)))

/* The room a state takes: the same as long as the core is up */
size_t		SS_Size (ss_use_t use);
int			SS_Save (void *data, size_t size, ss_use_t use);
ss_result_t	SS_Load (const void *data, size_t size, ss_use_t use, int rewinding);
/* What states have pointers to is gone, or somewhere else: none that was
 * saved until now is put back in place */
void		SS_NewWorld (void);
void		SS_Shutdown (void);
/* Once a frame, before anything of it is run */
void		SS_Frame (void);
unsigned	SS_Hash (unsigned hash, const void *p, size_t len);

/* Memory of the game modules (gi.TagMalloc). It is taken from a few large
 * blocks, so that a state has it by copying those. */
void		*SS_GameAlloc (int size, int tag);
void		SS_GameFree (int tag);

/* Frames that are run ahead and then taken back by a state. One loads nothing,
 * opens nothing and ends nothing: what would (Com_AheadHolds) is left for the
 * next frame that is kept, and until then what there is is shown. */
void		Com_SetAhead (int ahead);
int			Com_Ahead (void);
void		Com_AheadHold (void);
/* Whether this frame is only shown */
int			Com_AheadShows (void);

/* Runs @what; false if it ended on an error, which is said and has no other
 * effect: neither the level nor the connection is ended by it */
int			Com_Try (void (*what) (void));

/* The subsystems' own */
void		Com_VisitState (ss_visit_t visit, void *ctx);
void		Cbuf_VisitState (ss_visit_t visit, void *ctx);
void		CM_VisitState (ss_visit_t visit, void *ctx);
void		CM_StateLoaded (void);
void		CL_MainVisitState (ss_visit_t visit, void *ctx);
void		M_VisitState (ss_visit_t visit, void *ctx);
void		SV_VisitState (ss_visit_t visit, void *ctx);
void		SV_VisitWorld (ss_visit_t visit, void *ctx);
void		CL_VisitState (ss_visit_t visit, void *ctx);
void		CL_FxVisitState (ss_visit_t visit, void *ctx);
void		CL_EntsVisitState (ss_visit_t visit, void *ctx);
void		CL_TentVisitState (ss_visit_t visit, void *ctx);
void		CL_EffectsVisitState (ss_visit_t visit, void *ctx);
void		CL_ChunksVisitState (ss_visit_t visit, void *ctx);
void		CL_InputVisitState (ss_visit_t visit, void *ctx);
void		SCR_VisitState (ss_visit_t visit, void *ctx);
void		Con_VisitState (ss_visit_t visit, void *ctx);
void		Key_VisitState (ss_visit_t visit, void *ctx);
void		S_VisitState (ss_visit_t visit, void *ctx);
void		S_MixVisitState (ss_visit_t visit, void *ctx);
void		S_SetsVisitState (ss_visit_t visit, void *ctx);
void		S_DitherVisitState (ss_visit_t visit, void *ctx);
void		Sys_VisitState (ss_visit_t visit, void *ctx);

/* client/cl_state.c: whether a level is being played and shown, and nothing is
 * in front of it; what is put right about the client after a load */
int			CL_InPlay (void);
/* ...or one is about to be */
int			CL_Starting (void);
void		CL_StateLoading (void);
void		CL_StateLoaded (ss_use_t use);
unsigned	CL_StateWorld (unsigned hash);

/* server/sv_state.c: the saved game in a state */
int			SV_StateGame (unsigned char *data, int room, unsigned frame);
int			SV_StateGameValid (const unsigned char *data, int len);
/* (the files are put where a saved game is loaded from; then it is) */
int			SV_StateGameLoad (const unsigned char *data, int len);
void		SV_StateGameStart (void);
/* (whether it is played from its own place though the image is good) */
int			SV_StateGameFilm (const unsigned char *data, int len);
/* (what of it is the frontend's bus's is put back at once) */
void		SV_StateGamePort (const unsigned char *data, int len);
unsigned	SV_StateWorld (unsigned hash);
/* what is kept of the last one is not what it would be now; @levels: nor is
 * what is kept of the other levels */
void		SV_StateForget (int levels);
void		SV_StateShutdown (void);
/* (the platform's: its port on the link bus, Link_StateSave, Link_StateLoad) */
int			Sys_LinkSave (unsigned char *data, int room);
int			Sys_LinkLoad (const unsigned char *data, int len, int put);

#endif
