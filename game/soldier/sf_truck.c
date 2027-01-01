/*
 * This file is part of vitaQuakeII and is distributed under the terms of
 * the GNU General Public License, version 2 or later (see LICENSE).
 */

/* Soldier of Fortune: the trucks. Their wheels turn when their level has them
 * used (who moves such a one is a script), or they drive a way themselves and
 * stop. One that is shot to a wreck smokes, and stays. (speed: how far the
 * wheels turn in a frame of the game's; wait: how far they have; decel: how
 * fast it is to be, in units a second) */

#include "../header/local.h"
#include "sf_models.h"
#include "sf_effects.h"

/* qcommon/ghoulkit.c */
qboolean GhoulKit_Bolt(const char *name, const char *held, const char *bolt,
		int frame, float m[4][3]);

#define TRUCK_DRIVES 4
#define TRUCK_LIT 8
#define TRUCK_TURNS 16
#define WHEEL_TURN 128 /* once round (GHOUL_TURN) */

#define WRECK_SOUND "impact/explosion/med.wav"

enum { TRUCK_STANDS, TRUCK_RUNS, TRUCK_BRAKES };

#define TRUCK_DOES(ent) ((ent)->moveinfo.state)
#define TRUCK_LEFT(ent) ((ent)->moveinfo.distance)
#define TRUCK_SPEED(ent) ((ent)->moveinfo.speed)

static float
SF_WheelTurn(float speed)
{
	float turn = speed * (float)(M_PI / 94) * FRAMETIME * (float)(WHEEL_TURN / (2 * M_PI));

	/* (by half a turn nobody sees which way) */
	return (turn > WHEEL_TURN / 2 - 4) ? WHEEL_TURN / 2 - 4 : (turn < 4 - WHEEL_TURN / 2) ? 4 - WHEEL_TURN / 2 : turn;
}

static const char *
SF_TruckModel(const edict_t *self, qboolean lit)
{
	if (strcmp(self->classname, "misc_iraq_flatbed"))
	{
		return "ghoul/:truck_old";
	}

	if (lit)
	{
		return self->style ? "ghoul/:flatbed_on" : "ghoul/:flatbed_on_bare";
	}

	return self->style ? "ghoul/:flatbed" : "ghoul/:flatbed_bare";
}

/* so far ahead, or as far as there is room; who stands on it comes along */
static void
SF_TruckMoves(edict_t *self, float step)
{
	vec3_t way, to, moved;
	trace_t tr;
	edict_t *ent;
	int i;

	AngleVectors(self->s.angles, way, NULL, NULL);
	way[2] = 0;
	VectorNormalize(way);
	VectorMA(self->s.origin, step, way, to);
	tr = gi.trace(self->s.origin, self->mins, self->maxs, to, self, MASK_MONSTERSOLID);

	/* (it waits for who is in its way) */
	if (!tr.startsolid && (tr.fraction < 1))
	{
		if (!tr.ent || !tr.ent->client)
		{
			TRUCK_LEFT(self) = 0;
		}

		VectorCopy(tr.endpos, to);
	}

	VectorSubtract(to, self->s.origin, moved);

	for (i = 1; i <= (int)maxclients->value; i++)
	{
		ent = &g_edicts[i];

		if (ent->inuse && (ent->groundentity == self) && (ent->movetype != MOVETYPE_NOCLIP))
		{
			VectorAdd(ent->s.origin, moved, way);
			tr = gi.trace(ent->s.origin, ent->mins, ent->maxs, way, ent, MASK_SOLID);

			if (!tr.startsolid)
			{
				VectorCopy(tr.endpos, ent->s.origin);
				gi.linkentity(ent);
			}
		}
	}

	TRUCK_LEFT(self) -= (float)fabs(step);
	VectorCopy(to, self->s.origin);
	gi.linkentity(self);
}

void
SF_TruckThink(edict_t *self)
{
	float step;

	if (TRUCK_DOES(self) != TRUCK_STANDS)
	{
		if ((TRUCK_DOES(self) == TRUCK_RUNS) && (TRUCK_SPEED(self) < fabs(self->decel)))
		{
			TRUCK_SPEED(self) += 30;
			TRUCK_SPEED(self) = (TRUCK_SPEED(self) > fabs(self->decel)) ? (float)fabs(self->decel) : TRUCK_SPEED(self);
		}

		step = TRUCK_SPEED(self) * FRAMETIME;

		if ((TRUCK_DOES(self) == TRUCK_BRAKES) || (TRUCK_LEFT(self) < 3 * step))
		{
			TRUCK_DOES(self) = TRUCK_BRAKES;
			step = (TRUCK_LEFT(self) < 2) ? TRUCK_LEFT(self) : TRUCK_LEFT(self) / 4;
			TRUCK_SPEED(self) = step / FRAMETIME;
		}

		step = (self->decel < 0) ? -step : step;
		SF_TruckMoves(self, step);
		self->speed = SF_WheelTurn(step / FRAMETIME);

		if (TRUCK_LEFT(self) < 0.1f)
		{
			TRUCK_DOES(self) = TRUCK_STANDS;
			self->speed = 0;
		}
	}

	self->wait = (float)fmod(self->wait + self->speed + WHEEL_TURN, WHEEL_TURN);
	self->s.frame = (WHEEL_TURN - (int)self->wait) % WHEEL_TURN;
	self->nextthink = self->speed ? level.time + FRAMETIME : 0;
}

void
SF_TruckUse(edict_t *self, edict_t *other, edict_t *activator)
{
	if (self->spawnflags & TRUCK_DRIVES)
	{
		if (TRUCK_LEFT(self) <= 0)
		{
			return;
		}

		self->use = NULL;
		TRUCK_DOES(self) = TRUCK_RUNS;
		TRUCK_SPEED(self) = 0;
	}
	else
	{
		self->speed = self->speed ? 0 : SF_WheelTurn(self->decel);
	}

	self->think = SF_TruckThink;
	self->nextthink = level.time + FRAMETIME;
}

/* (its engine smokes for a while) */
void
SF_TruckDie(edict_t *self, edict_t *inflictor, edict_t *attacker, int damage, vec3_t point)
{
	vec3_t forward, right, up;
	edict_t *smoke;
	float m[4][3];

	self->takedamage = DAMAGE_NO;
	self->die = NULL;
	gi.sound(self, CHAN_AUTO, gi.soundindex(WRECK_SOUND), 1, ATTN_NORM, 0);

	if (self->spawnflags & TRUCK_LIT)
	{
		SF_SetModel(self, SF_TruckModel(self, false));
	}

	if (!GhoulKit_Bolt(SF_TruckModel(self, false), NULL, "ENGINE", 0, m))
	{
		return;
	}

	smoke = G_Spawn();
	smoke->classname = "sf_truck_smoke";
	AngleVectors(self->s.angles, forward, right, up);
	VectorMA(self->s.origin, m[3][0], forward, smoke->s.origin);
	VectorMA(smoke->s.origin, -m[3][1], right, smoke->s.origin);
	VectorMA(smoke->s.origin, m[3][2], up, smoke->s.origin);
	smoke->s.modelindex4 = SF_EFFECT_ENTITY;
	smoke->s.frame = SF_EffectIndex("environ/normalsmoke");
	smoke->think = G_FreeEdict;
	smoke->nextthink = level.time + 5;
	gi.linkentity(smoke);
}

void
SF_Truck(edict_t *ent, float speed, int distance)
{
	qboolean flatbed = !strcmp(ent->classname, "misc_iraq_flatbed");

	SF_SetModel(ent, SF_TruckModel(ent, (ent->spawnflags & TRUCK_LIT) != 0));
	VectorSet(ent->mins, flatbed ? -95 : -96, flatbed ? -40 : -39, flatbed ? -42 : -45);
	VectorSet(ent->maxs, flatbed ? 95 : 96, flatbed ? 40 : 39, 45);
	SF_TurnBox(ent);
	ent->decel = speed ? speed : 200;
	ent->speed = ent->wait = 0;
	TRUCK_DOES(ent) = TRUCK_STANDS;
	TRUCK_LEFT(ent) = (float)distance;

	if (ent->targetname && (ent->spawnflags & (TRUCK_DRIVES | TRUCK_TURNS)))
	{
		ent->use = SF_TruckUse;
		ent->s.origin[2] += (ent->spawnflags & TRUCK_DRIVES) ? 1 : 0;
	}

	if (!(ent->spawnflags & 1))
	{
		ent->health = ent->health ? ent->health : flatbed ? 500 : 1000;
		ent->takedamage = DAMAGE_YES;
		ent->die = SF_TruckDie;
		gi.soundindex(WRECK_SOUND);
		SF_EffectIndex("environ/normalsmoke");
		SV_GhoulIndex((char *)SF_TruckModel(ent, false));
	}
}
