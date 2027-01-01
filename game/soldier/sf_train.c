/*
 * This file is part of vitaQuakeII and is distributed under the terms of
 * the GNU General Public License, version 2 or later (see LICENSE).
 */

/* Soldier of Fortune: the trains of the underground. One that is set off
 * goes along its rails to what is in its way at their end, and is the death
 * of who stands on them. (style: how fast, in units a second; accel: how much
 * faster in each frame; pos1: where its middle is to stop) */

#include "../header/local.h"
#include "sf_effects.h"

#define TRAIN_USED 1
#define TRAIN_BEGINS 4
#define TRAIN_BRAKES 8
#define TRAIN_GOES 16 /* it is gone when it has stopped */
#define TRAIN_FRONT 167

#define MOVE_SOUND "ambient/locs/subway/train/move.wav"
#define HORN_SOUND "ambient/locs/subway/train/horn2.wav"
#define HIT_SOUND "ambient/locs/subway/train/impact.wav"

enum { TRAIN_STANDS, TRAIN_SPEEDS, TRAIN_RUNS, TRAIN_SLOWS, TRAIN_STOPS };

#define TRAIN_DOES(ent) ((ent)->moveinfo.state)

static void
SF_TrainWay(const edict_t *self, vec3_t way)
{
	float yaw = self->s.angles[YAW] * (float)(M_PI / 180);

	VectorSet(way, -(float)sin(yaw), (float)cos(yaw), 0);
}

static float
SF_TrainSpeed(const edict_t *self)
{
	return (float)sqrt(self->velocity[0] * self->velocity[0] + self->velocity[1] * self->velocity[1]);
}

/* Who is where it is now: before it, he is run over; beside it, he is put
 * out of its way. Who stands on it goes with it. */
static void
SF_TrainMoves(edict_t *self)
{
	edict_t *found[64], *ent;
	vec3_t step, way, side, v, to, back, none;
	float half, off;
	trace_t tr;
	int i, n;

	VectorClear(none);
	SF_TrainWay(self, way);
	VectorSet(side, way[1], -way[0], 0);
	VectorScale(self->velocity, FRAMETIME, step);

	for (i = 1; i <= (int)maxclients->value; i++)
	{
		ent = &g_edicts[i];

		if (ent->inuse && (ent->groundentity == self) && (ent->movetype != MOVETYPE_NOCLIP))
		{
			VectorAdd(ent->s.origin, step, to);
			tr = gi.trace(ent->s.origin, ent->mins, ent->maxs, to, ent, MASK_SOLID);

			if (!tr.startsolid)
			{
				VectorCopy(tr.endpos, ent->s.origin);
				gi.linkentity(ent);
			}
		}
	}

	VectorAdd(self->s.origin, step, self->s.origin);
	gi.linkentity(self);

	if (!step[0] && !step[1])
	{
		return;
	}

	VectorMA(self->s.origin, -165, way, back);
	half = (fabs(side[0]) > 0.5f) ? self->maxs[0] : self->maxs[1];
	n = gi.BoxEdicts(self->absmin, self->absmax, found, 64, AREA_SOLID);

	for (i = 0; i < n; i++)
	{
		ent = found[i];

		if ((ent == self) || !ent->inuse || (ent->solid == SOLID_BSP) || (ent->groundentity == self) ||
			(ent->absmin[2] + 1 >= self->absmax[2]) || !strcmp(ent->classname, self->classname))
		{
			continue;
		}

		if (!ent->client && !ent->takedamage)
		{
			G_FreeEdict(ent);
			continue;
		}

		VectorSubtract(ent->s.origin, back, v);
		VectorNormalize(v);

		if (fabs(DotProduct(v, side)) < 0.25f)
		{
			gi.sound(self, CHAN_ITEM, gi.soundindex(HIT_SOUND), 1, ATTN_NORM, 0);
			T_Damage(ent, self, self, way, ent->s.origin, none, 9000, 1000, DAMAGE_RADIUS | DAMAGE_NO_KNOCKBACK, MOD_CRUSH);
			continue;
		}

		VectorSubtract(ent->s.origin, self->s.origin, v);
		off = DotProduct(v, side);
		VectorMA(ent->s.origin, ((off < 0) ? -1 : 1) * (half + ent->maxs[0] + 2 - (float)fabs(off)), side, to);
		tr = gi.trace(to, ent->mins, ent->maxs, to, ent, MASK_SOLID);

		if (!tr.startsolid)
		{
			VectorCopy(to, ent->s.origin);
			gi.linkentity(ent);
		}
		else
		{
			T_Damage(ent, self, self, way, ent->s.origin, none, 9000, 1000, DAMAGE_RADIUS | DAMAGE_NO_KNOCKBACK, MOD_CRUSH);
		}
	}
}

void
SF_TrainThink(edict_t *self)
{
	vec3_t v, way;
	float left, step, speed;

	if (TRAIN_DOES(self) == TRAIN_STANDS)
	{
		SF_TrainUse(self, self, self);
		return;
	}

	self->nextthink = level.time + FRAMETIME;

	if (TRAIN_DOES(self) == TRAIN_STOPS)
	{
		VectorClear(self->velocity);
		self->s.sound = 0;
		self->nextthink = 0;
		gi.linkentity(self);

		if (self->spawnflags & TRAIN_GOES)
		{
			G_FreeEdict(self);
		}

		return;
	}

	SF_TrainWay(self, way);
	speed = SF_TrainSpeed(self);

	if (TRAIN_DOES(self) == TRAIN_SPEEDS)
	{
		if (speed >= self->style)
		{
			TRAIN_DOES(self) = TRAIN_RUNS;
		}
		else
		{
			speed += self->accel;
		}
	}

	VectorSubtract(self->pos1, self->s.origin, v);
	left = DotProduct(v, way) - TRAIN_FRONT;
	left = (left < 0) ? 0 : left;
	step = speed * FRAMETIME;

	if (TRAIN_DOES(self) == TRAIN_SLOWS)
	{
		if (speed < 20)
		{
			TRAIN_DOES(self) = TRAIN_STOPS;
			speed = left / FRAMETIME;
		}
		else
		{
			speed = left / (6 * FRAMETIME);
		}
	}
	else if (!(self->spawnflags & TRAIN_BRAKES) && (left < step))
	{
		speed = left / FRAMETIME;
		TRAIN_DOES(self) = TRAIN_STOPS;
	}
	else if ((self->spawnflags & TRAIN_BRAKES) && (left < 5 * step))
	{
		speed = left / (6 * FRAMETIME);
		TRAIN_DOES(self) = TRAIN_SLOWS;
	}

	VectorScale(way, speed, self->velocity);

	/* (sparks from its wheels) */
	if (!((level.framenum + (self - g_edicts)) % 7))
	{
		VectorMA(self->s.origin, (level.framenum & 1) ? 100 : -100, way, v);
		VectorMA(v, (level.framenum & 2) ? 52 : -52, tv(way[1], -way[0], 0), v);
		v[2] -= 55;
		SF_Effect(SF_EffectIndex("environ/wallspark"), v, tv(0, 0, 1), NULL);
	}

	SF_TrainMoves(self);
}

void
SF_TrainUse(edict_t *self, edict_t *other, edict_t *activator)
{
	vec3_t way, from, to, v;
	edict_t *it = NULL;
	float far_off, d;
	trace_t tr;

	SF_TrainWay(self, way);
	VectorCopy(self->s.origin, from);
	from[2] += 40;
	VectorMA(from, 8000, way, to);
	tr = gi.trace(from, NULL, NULL, to, self, MASK_SOLID);
	far_off = 8000 * tr.fraction;

	/* (or a train that stands there) */
	while ((it = G_Find(it, FOFS(classname), self->classname)) != NULL)
	{
		VectorSubtract(it->s.origin, self->s.origin, v);
		d = DotProduct(v, way);

		if ((it != self) && !(it->spawnflags & (TRAIN_USED | TRAIN_BEGINS)) && (d > 2 * TRAIN_FRONT) && (d - TRAIN_FRONT < far_off) &&
			(fabs(v[0] * way[1] - v[1] * way[0]) < 60) && (fabs(v[2]) < 60))
		{
			far_off = d - TRAIN_FRONT;
		}
	}

	VectorMA(self->s.origin, far_off, way, self->pos1);
	VectorScale(way, self->accel, self->velocity);
	self->use = NULL;
	self->s.sound = gi.soundindex(MOVE_SOUND);

	if (!((level.framenum + (self - g_edicts)) % 3))
	{
		gi.sound(self, CHAN_VOICE, gi.soundindex(HORN_SOUND), 1, ATTN_NORM, 0);
	}

	TRAIN_DOES(self) = TRAIN_SPEEDS;
	self->think = SF_TrainThink;
	self->nextthink = level.time + FRAMETIME;
}

void
SF_Train(edict_t *ent)
{
	/* (only the first kind has its lights on) */
	if (ent->s.skinnum >= 1)
	{
		ent->s.skinnum |= 1 << 8;
	}

	/* (without the light before it) */
	VectorSet(ent->mins, -54, -164, -60);
	VectorSet(ent->maxs, 55, 168, 60);
	SF_TurnBox(ent);
	ent->takedamage = DAMAGE_NO;

	if (!(ent->spawnflags & (TRAIN_USED | TRAIN_BEGINS)))
	{
		return;
	}

	gi.soundindex(MOVE_SOUND);
	gi.soundindex(HORN_SOUND);
	gi.soundindex(HIT_SOUND);
	SF_EffectIndex("environ/wallspark");
	ent->style = ent->style ? ent->style : 600;
	ent->accel = ent->accel ? ent->accel : 100;
	ent->s.origin[2] += 1;
	ent->use = SF_TrainUse;
	TRAIN_DOES(ent) = TRAIN_STANDS;
	ent->nextthink = 0;

	if (ent->spawnflags & TRAIN_BEGINS)
	{
		ent->think = SF_TrainThink;
		ent->nextthink = level.time + FRAMETIME;
	}
}
