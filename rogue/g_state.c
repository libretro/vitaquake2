/*
 * What a frame changes of the game, for the frontend's save states: as
 * game/g_state.c, which has more to say of it.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or (at
 * your option) any later version.
 */

#include "header/local.h"

extern edict_t *obstacle;
extern edict_t *pm_passent;
extern int trail_head;
extern qboolean trail_active;
extern int debristhisframe;
extern int gibsthisframe;
extern float xyspeed;
extern float bobmove;
extern int bobcycle;
extern float bobfracsin;
extern qboolean enemy_vis;
extern qboolean enemy_infront;
extern int enemy_range;
extern float enemy_yaw;
extern float orig_yaw_speed;
extern unsigned int widow_damage_multiplier;
extern edict_t *dball_ball_entity;
extern int dball_ball_startpt_count;
extern int dball_team1_goalscore;
extern int dball_team2_goalscore;
extern edict_t *tag_token;
extern edict_t *tag_owner;
extern int tag_count;
extern edict_t *trail[];

void Rand_VisitState(void (*visit)(void *, void *, int), void *ctx); /* game/shared/rand.c */
void Client_VisitState(void (*visit)(void *, void *, int), void *ctx);
void View_VisitState(void (*visit)(void *, void *, int), void *ctx);
void Weapon_VisitState(void (*visit)(void *, void *, int), void *ctx);
void Items_VisitState(void (*visit)(void *, void *, int), void *ctx);
void Flyer_VisitState(void (*visit)(void *, void *, int), void *ctx);
void Widow_VisitState(void (*visit)(void *, void *, int), void *ctx);
void Targ_VisitState(void (*visit)(void *, void *, int), void *ctx);

#define VISIT(v) visit(ctx, &(v), (int)sizeof(v))

void
G_VisitState(void (*visit)(void *ctx, void *ptr, int len), void *ctx)
{
	VISIT(game);
	VISIT(level);
	VISIT(globals.num_edicts);
	VISIT(meansOfDeath);
	visit(ctx, trail, 8 * (int)sizeof(trail[0])); /* TRAIL_LENGTH */
	VISIT(obstacle);
	VISIT(pm_passent);
	VISIT(trail_head);
	VISIT(trail_active);
	VISIT(debristhisframe);
	VISIT(gibsthisframe);
	VISIT(xyspeed);
	VISIT(bobmove);
	VISIT(bobcycle);
	VISIT(bobfracsin);
	VISIT(enemy_vis);
	VISIT(enemy_infront);
	VISIT(enemy_range);
	VISIT(enemy_yaw);
	VISIT(orig_yaw_speed);
	VISIT(widow_damage_multiplier);
	VISIT(dball_ball_entity);
	VISIT(dball_ball_startpt_count);
	VISIT(dball_team1_goalscore);
	VISIT(dball_team2_goalscore);
	VISIT(tag_token);
	VISIT(tag_owner);
	VISIT(tag_count);

	Rand_VisitState(visit, ctx);
	Client_VisitState(visit, ctx);
	View_VisitState(visit, ctx);
	Weapon_VisitState(visit, ctx);
	Items_VisitState(visit, ctx);
	Flyer_VisitState(visit, ctx);
	Widow_VisitState(visit, ctx);
	Targ_VisitState(visit, ctx);
}
