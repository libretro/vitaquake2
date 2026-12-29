/*
 * What a frame changes of the game, for the frontend's save states
 * (qcommon/savestate.h): what of it is not in the level's or the game's memory
 * (gi.TagMalloc), which a state has as it is.
 *
 * A variable that a frame changes and that is not here is not taken back, and
 * what is run again from a state is not what it was: tools/rhitest/host_state
 * finds it.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or (at
 * your option) any later version.
 */

#include "header/local.h"

extern edict_t *obstacle;
extern edict_t *pm_passent;
extern edict_t *trail[];
extern int trail_head;
extern qboolean trail_active;
extern int debristhisframe;
extern int gibsthisframe;
extern float xyspeed;
extern float bobmove;
extern int bobcycle;
extern float bobfracsin;

void AI_VisitState(void (*visit)(void *, void *, int), void *ctx);
void Items_VisitState(void (*visit)(void *, void *, int), void *ctx);
void Rand_VisitState(void (*visit)(void *, void *, int), void *ctx);
void Client_VisitState(void (*visit)(void *, void *, int), void *ctx);
void View_VisitState(void (*visit)(void *, void *, int), void *ctx);
void Weapon_VisitState(void (*visit)(void *, void *, int), void *ctx);
void H2_VisitScripts(void (*visit)(void *, void *, int), void *ctx);
void SF_VisitScripts(void (*visit)(void *, void *, int), void *ctx);
void SF_VisitAlarm(void (*visit)(void *, void *, int), void *ctx);
void SF_VisitGore(void (*visit)(void *, void *, int), void *ctx);
void SF_VisitSound(void (*visit)(void *, void *, int), void *ctx);
void Flyer_VisitState(void (*visit)(void *, void *, int), void *ctx);

#define VISIT(v) visit(ctx, &(v), (int)sizeof(v))

void
G_VisitState(void (*visit)(void *ctx, void *ptr, int len), void *ctx)
{
	VISIT(game);
	VISIT(level);
	VISIT(globals.num_edicts);
	VISIT(meansOfDeath);
	VISIT(debristhisframe);
	VISIT(gibsthisframe);
	VISIT(obstacle);
	VISIT(pm_passent);
	visit(ctx, trail, 8 * (int)sizeof(trail[0])); /* TRAIL_LENGTH */
	VISIT(trail_head);
	VISIT(trail_active);
	VISIT(xyspeed);
	VISIT(bobmove);
	VISIT(bobcycle);
	VISIT(bobfracsin);

	AI_VisitState(visit, ctx);
	Items_VisitState(visit, ctx);
	Rand_VisitState(visit, ctx);
	Client_VisitState(visit, ctx);
	View_VisitState(visit, ctx);
	Weapon_VisitState(visit, ctx);
	Flyer_VisitState(visit, ctx);

	if (h2_active)
	{
		H2_VisitScripts(visit, ctx);
	}

	if (sof_active)
	{
		SF_VisitScripts(visit, ctx);
		SF_VisitAlarm(visit, ctx);
		SF_VisitGore(visit, ctx);
		SF_VisitSound(visit, ctx);
	}
}
