/*
 * This file is part of vitaQuakeII and is distributed under the terms of
 * the GNU General Public License, version 2 or later (see LICENSE).
 */

/* Soldier of Fortune: who walks is heard on what he walks on, and the
 * player as he jumps, falls, swims and is hit; then what is heard of a shot
 * besides itself: that it went by, and its case as it falls. */

#include "../header/local.h"
#include "../../qcommon/ghoulkit.h"
#include "sf_effects.h"

/* qcommon/ghoulkit.c */
qboolean GhoulKit_Bolt(const char *name, const char *held, const char *bolt,
		int frame, float m[4][3]);

#define STEPS_HEARD 700
#define NEAR_MISS 128

/* One of so many, as it comes, but not by chance: what is only heard changes
 * nothing of what comes after it, as a number drawn for it would. */
static int
SF_OneOf(const edict_t *who, const vec3_t at, int which, int of)
{
	unsigned n = (unsigned)(level.framenum * 73 + (who - g_edicts) * 31 + which * 977);

	n += (unsigned)((int)(at[0] * 8) * 7 + (int)(at[1] * 8) * 13 + (int)(at[2] * 8) * 29);
	n = (n ^ (n >> 15)) * 0x2c1b3c6dU;
	n = (n ^ (n >> 12)) * 0x297a2d39U;
	n ^= n >> 15;
	return (int)(n % (unsigned)of);
}

static int
SF_MaterialOf(const trace_t *tr)
{
	if (tr->contents & MASK_WATER)
	{
		return IMPACT_WATER;
	}

	return tr->surface ? (int)(((unsigned)tr->surface->flags >> 24) & 63) : 0;
}

/* (somebody is near enough to hear it, or what he looks through is) */
static qboolean
SF_IsHeard(const vec3_t at)
{
	vec3_t v;
	int i, k;

	for (i = 1; i <= (int)maxclients->value; i++)
	{
		if (g_edicts[i].inuse)
		{
			for (k = 0; k < 3; k++)
			{
				v[k] = g_edicts[i].client->ps.pmove.origin[k] * 0.125f - at[k];
			}

			if (DotProduct(v, v) < STEPS_HEARD * STEPS_HEARD)
			{
				return true;
			}
		}
	}

	return false;
}

/* STEP_...: a foot, or both, on what is below */
void
SF_Step(edict_t *who, int how)
{
	vec3_t right, from, to;
	int material;
	trace_t tr;

	if (!SF_IsHeard(who->s.origin))
	{
		return;
	}

	AngleVectors(who->s.angles, NULL, right, NULL);
	right[2] = 0;
	VectorCopy(who->s.origin, from);

	if (how < STEP_LANDS)
	{
		VectorMA(from, (how & STEP_LEFT) ? -5 : 5, right, from);
	}

	VectorCopy(from, to);
	from[2] += 10;
	to[2] -= 64;
	tr = gi.trace(from, NULL, NULL, to, who, MASK_SOLID | MASK_WATER);
	material = SF_MaterialOf(&tr);

	if ((tr.fraction >= 0.99f) || tr.startsolid || (material >= IMPACT_MATERIALS))
	{
		return;
	}

	gi.WriteByte(svc_temp_entity);
	gi.WriteByte(TE_SF_STEP);
	gi.WriteByte(material);
	gi.WriteByte(how);
	gi.WritePosition(tr.endpos);
	gi.WriteAngle(who->s.angles[YAW]);
	gi.multicast(tr.endpos, MULTICAST_PHS);
}

/* ---------------------------------------------------------------- people */

/* A step is when a heel that was up is down again. (feet: 1 and 2: that one
 * is up) */
int
SF_PersonSteps(edict_t *self, int feet, qboolean heavy)
{
	static const char *heels[2] = { "SBOLT_HEEL_R", "SBOLT_HEEL_L" };
	float m[4][3], high, size = self->s.modelindex2 ? self->s.modelindex2 / 32.0f : 1;
	int i;

	for (i = 0; i < 2; i++)
	{
		if (!GhoulKit_Bolt(self->model, NULL, heels[i], self->s.frame, m))
		{
			continue;
		}

		high = (m[3][2] - PERSON_FEET) * size;

		if (high > 9)
		{
			feet |= 1 << i;
		}
		else if ((high < 7) && (feet & (1 << i)))
		{
			feet &= ~(1 << i);

			if (self->groundentity)
			{
				SF_Step(self, (heavy ? STEP_RUNS : STEP_WALKS) | (i ? STEP_LEFT : 0));
			}
		}
	}

	return feet;
}

/* (he, or his knee, comes down) */
void
SF_Thud(edict_t *self)
{
	gi.sound(self, CHAN_BODY, gi.soundindex(va("impact/gore/fall%d.wav", 1 + SF_OneOf(self, self->s.origin, 4, 3))), 0.6f, ATTN_NORM, 0);
}

/* (a shot comes out of who is dead already: not each) */
qboolean
SF_ComesOut(edict_t *who, const vec3_t point)
{
	return !SF_OneOf(who, point, 5, 3);
}

/* ------------------------------------------------------------ the player */

void
SF_PlayerSteps(edict_t *ent, float speed, int cycle)
{
	SF_Step(ent, ((speed > 225) ? STEP_RUNS : STEP_WALKS) | ((cycle & 1) ? 0 : STEP_LEFT));
}

/* He comes down that hard; what he is hurt by it. */
int
SF_PlayerLands(edict_t *ent, float delta)
{
	SF_Step(ent, (delta < 15) ? STEP_LANDS : ((delta < 55) || (ent->health <= 0)) ? STEP_FALLS : STEP_FALLS_FAR);
	return (delta < 15) ? 0 : (int)((delta - 24) * 2);
}

void
SF_PlayerJumps(edict_t *ent)
{
	gi.sound(ent, CHAN_VOICE, gi.soundindex("player/jump.wav"), 0.6f, ATTN_NORM, 0);
}

/* something hurt him; or what he wears took all of it */
void
SF_PlayerHit(edict_t *ent, edict_t *by, int took)
{
	if (by && by->classname && !strcmp(by->classname, "sf_burning"))
	{
		gi.sound(ent, CHAN_BODY, gi.soundindex("impact/gore/sizzle.wav"), 0.6f, ATTN_NORM, 0);
	}
	else if (took > 0)
	{
		gi.sound(ent, CHAN_BODY, gi.soundindex(va("impact/gore/impact%d.wav", 1 + randk() % 3)), 0.6f, ATTN_NORM, 0);
		gi.sound(ent, CHAN_VOICE, gi.soundindex(va("impact/player/hit%d.wav", 1 + SF_OneOf(ent, ent->s.origin, ent->health, 4))), 0.6f, ATTN_NORM, 0);
	}
	else
	{
		gi.sound(ent, CHAN_BODY, gi.soundindex("impact/player/armor.wav"), 0.6f, ATTN_NORM, 0);
	}
}

/* what he is in does to him */
void
SF_PlayerWater(edict_t *ent)
{
	gclient_t *client = ent->client;
	int level_was = client->old_waterlevel;

	if (ent->movetype == MOVETYPE_NOCLIP)
	{
		ent->air_finished = level.time + 12;
		return;
	}

	client->old_waterlevel = ent->waterlevel;

	if (!level_was && ent->waterlevel)
	{
		gi.sound(ent, CHAN_BODY, gi.soundindex("player/land/water.wav"), 0.6f, ATTN_NORM, 0);
		ent->flags |= FL_INWATER;
		ent->damage_debounce_time = level.time - 1;
	}
	else if (level_was && !ent->waterlevel)
	{
		ent->flags &= ~FL_INWATER;
	}

	if (ent->waterlevel < 3)
	{
		ent->air_finished = level.time + 12;
		ent->dmg = 2;
	}
	else if ((ent->air_finished < level.time) && (client->next_drown_time < level.time) && (ent->health > 0))
	{
		client->next_drown_time = level.time + 1;
		ent->dmg = (ent->dmg + 2 > 15) ? 15 : ent->dmg + 2;

		if (ent->health <= ent->dmg)
		{
			gi.sound(ent, CHAN_VOICE, gi.soundindex("player/drown1.wav"), 0.6f, ATTN_NORM, 0);
		}

		T_Damage(ent, g_edicts, g_edicts, vec3_origin, ent->s.origin, vec3_origin, ent->dmg, 0, DAMAGE_NO_ARMOR, MOD_WATER);
	}

	if (ent->waterlevel && (ent->watertype & CONTENTS_LAVA))
	{
		T_Damage(ent, g_edicts, g_edicts, vec3_origin, ent->s.origin, vec3_origin, 3 * ent->waterlevel, 0, 0, MOD_LAVA);
	}

	if (ent->waterlevel && (ent->watertype & CONTENTS_SLIME))
	{
		T_Damage(ent, g_edicts, g_edicts, vec3_origin, ent->s.origin, vec3_origin, ent->waterlevel, 0, 0, MOD_SLIME);
	}
}

/* (what is heard all the time he is) */
int
SF_PlayerHums(edict_t *ent)
{
	return ent->client->weapon_sound ? ent->client->weapon_sound :
		(ent->waterlevel == 3) ? gi.soundindex("player/underwtr/underwtr.wav") : 0;
}

/* ----------------------------------------------------------------- shots */

static void
SF_SendNoise(edict_t *to, int what, vec3_t at)
{
	gi.WriteByte(svc_temp_entity);
	gi.WriteByte(TE_SF_NOISE);
	gi.WriteByte(what);
	gi.WritePosition(at);

	if (to)
	{
		gi.unicast(to, false);
	}
	else
	{
		gi.multicast(at, MULTICAST_PHS);
	}
}

/* Somebody's shot went into what is nobody: it came by the player, or it is
 * heard to bounce; and now and then it was seen. */
void
SF_WentBy(edict_t *self, vec3_t start, trace_t *tr, const char *tracer)
{
	edict_t *player = (self->enemy && self->enemy->client) ? self->enemy : level.sight_client;
	qboolean by = false, his;
	vec3_t eye, way, v, at;
	float len, along;
	int which;

	if (player && player->inuse && (player->health > 0))
	{
		his = player == self->enemy;
		VectorCopy(player->s.origin, eye);
		eye[2] += player->viewheight;
		VectorSubtract(tr->endpos, start, way);
		len = VectorNormalize(way);
		VectorSubtract(eye, start, v);
		along = DotProduct(v, way);
		along = (along < 0) ? 0 : (along > len) ? len : along;
		VectorMA(start, along, way, at);
		VectorSubtract(eye, at, v);
		by = his || (VectorLength(v) < NEAR_MISS);

		if (by)
		{
			which = SF_OneOf(self, tr->endpos, 0, his ? 2 : 3);
			SF_SendNoise((which < 2) ? player : NULL, (which == 0) ? NOISE_FLYBY : (which == 1) ? NOISE_CRACK : NOISE_RICOCHET,
					(which == 0) ? at : (which == 1) ? eye : tr->endpos);
		}
	}

	if (!by && (SF_OneOf(self, tr->endpos, 1, 10) < 3))
	{
		SF_SendNoise(NULL, NOISE_RICOCHET, tr->endpos);
	}

	if (tracer && (tr->ent == g_edicts) && !SF_OneOf(self, tr->endpos, 2, 4))
	{
		VectorSubtract(tr->endpos, start, way);
		VectorNormalize(way);
		SF_Effect(SF_EffectIndex(tracer), start, way, tr->endpos);
	}
}

/* his weapon throws out what the round was in, NOISE_CASE..., which is heard
 * so often in a hundred */
void
SF_Case(edict_t *ent, int what, int often)
{
	vec3_t from, to;
	trace_t tr;
	int m;

	if (SF_OneOf(ent, ent->client->v_angle, 3, 100) >= often)
	{
		return;
	}

	VectorCopy(ent->s.origin, from);
	from[2] += ent->viewheight;
	VectorCopy(from, to);
	to[2] -= 256;
	tr = gi.trace(from, NULL, NULL, to, ent, MASK_SOLID);
	m = SF_MaterialOf(&tr);

	/* (not on what is soft) */
	if ((tr.fraction == 1) || ((m >= 2) && (m <= 13)) || ((m >= 25) && (m <= 27)) || (m == 36))
	{
		return;
	}

	if ((what == NOISE_CASE) && ((m == 1) || ((m >= 28) && (m <= 32)) || ((m >= 37) && (m != 40))))
	{
		what = NOISE_CASE_METAL;
	}

	SF_SendNoise(NULL, what, tr.endpos);
}

void
SF_PrecacheSteps(void)
{
	static char *names[] = { "player/jump.wav", "player/land/water.wav", "player/drown1.wav", "player/underwtr/underwtr.wav",
		"impact/gore/sizzle.wav", "impact/player/armor.wav", "impact/player/hit1.wav", "impact/player/hit2.wav",
		"impact/player/hit3.wav", "impact/player/hit4.wav", "impact/gore/fall1.wav", "impact/gore/fall2.wav",
		"impact/gore/fall3.wav" };
	static const char *tracers[] = { "weapons/world/tracer", "weapons/world/tracer_s", "weapons/world/tracer_l",
		"weapons/world/tracer_n" };
	int i;

	for (i = 0; i < (int)(sizeof(names) / sizeof(names[0])); i++)
	{
		gi.soundindex(names[i]);
	}

	for (i = 0; i < 4; i++)
	{
		SF_EffectIndex(tracers[i]);
	}
}
