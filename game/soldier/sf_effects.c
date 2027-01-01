/*
 * This file is part of vitaQuakeII and is distributed under the terms of
 * the GNU General Public License, version 2 or later (see LICENSE).
 */

/* Soldier of Fortune: what smokes, burns, drips and sparks in a level
 * (environ_...), and what says to the client that an effect is seen. */

#include "../header/local.h"
#include "sf_effects.h"

#define START_OFF 1

/* what an entity has about it: its effect, if it is there now */
#define E_EFFECT(ent) ((ent)->count)
#define E_LOOP(ent) ((ent)->noise_index)

static char sf_effects[SF_EFFECTS][MAX_QPATH];

void
SF_ClearEffects(void)
{
	memset(sf_effects, 0, sizeof(sf_effects));
}

/* the number of effects/NAME.eft, from now on one of the level's; 0: there
 * is no room for it */
int
SF_EffectIndex(const char *name)
{
	int i;

	if (!name || !name[0] || (strlen(name) >= MAX_QPATH))
	{
		return 0;
	}

	for (i = 1; (i < SF_EFFECTS) && sf_effects[i][0]; i++)
	{
		if (!Q_stricmp(sf_effects[i], (char *)name))
		{
			return i;
		}
	}

	if (i == SF_EFFECTS)
	{
		return 0;
	}

	Q_strlcpy(sf_effects[i], name, sizeof(sf_effects[i]));
	gi.configstring(CS_EFFECTS + i, sf_effects[i]);
	return i;
}

/* an effect is seen once: there, that way, and as far as "to" (or NULL) */
void
SF_Effect(int effect, vec3_t origin, vec3_t dir, const vec3_t to)
{
	vec3_t end;

	if (effect <= 0)
	{
		return;
	}

	gi.WriteByte(svc_temp_entity);
	gi.WriteByte(TE_SF_EFFECT);
	gi.WriteByte(effect);
	gi.WritePosition(origin);
	gi.WriteDir(dir);
	gi.WriteByte(to != NULL);

	if (to)
	{
		VectorCopy(to, end);
		gi.WritePosition(end);
	}

	gi.multicast(origin, MULTICAST_PVS);
}

/* (electric) */
void
SF_Arc(vec3_t origin, vec3_t to)
{
	gi.WriteByte(svc_temp_entity);
	gi.WriteByte(TE_SF_ARC);
	gi.WritePosition(origin);
	gi.WritePosition(to);
	gi.multicast(origin, MULTICAST_PVS);
}

/* ...from one place to another */
void
SF_EffectTo(int effect, vec3_t origin, vec3_t to)
{
	vec3_t dir;

	VectorSubtract(to, origin, dir);
	VectorNormalize(dir);
	SF_Effect(effect, origin, dir, to);
}

/* ...on somebody, and goes along with him */
void
SF_EffectOn(int effect, edict_t *who)
{
	if (effect <= 0)
	{
		return;
	}

	gi.WriteByte(svc_temp_entity);
	gi.WriteByte(TE_SF_ON);
	gi.WriteByte(effect);
	gi.WriteShort(who - g_edicts);
	gi.multicast(who->s.origin, MULTICAST_PVS);
}

/* Something is in pieces: around a place, away from it or that way. */
void
SF_Chunks(vec3_t at, vec3_t dir, int count, int size, int kind, int surface, const vec3_t room)
{
	int i;

	gi.WriteByte(svc_temp_entity);
	gi.WriteByte(TE_SF_CHUNKS);
	gi.WritePosition(at);
	gi.WriteDir(dir);
	gi.WriteByte(count);
	gi.WriteByte(size);
	gi.WriteByte(kind);
	gi.WriteByte((surface < 0) ? 0 : surface);

	for (i = 0; i < 3; i++)
	{
		gi.WriteByte((room[i] > 255) ? 255 : (int)room[i]);
	}

	/* (the middle of what is set into a wall may see nobody) */
	gi.multicast(at, (gi.pointcontents(at) & CONTENTS_SOLID) ? MULTICAST_ALL : MULTICAST_PVS);
}

/* the middle of an entity; of one with a brush model, turned as that is */
void
SF_Middle(edict_t *ent, vec3_t at)
{
	vec3_t v, forward, right, up;

	VectorMA(ent->mins, 0.5f, ent->size, v);
	VectorCopy(ent->s.origin, at);

	if (ent->solid != SOLID_BSP)
	{
		VectorAdd(at, v, at);
		return;
	}

	AngleVectors(ent->s.angles, forward, right, up);
	VectorMA(at, v[0], forward, at);
	VectorMA(at, -v[1], right, at);
	VectorMA(at, v[2], up, at);
}

/* ...that was an entity (no count: as many as it is large) */
void
SF_ChunksOf(edict_t *ent, vec3_t dir, int count, int size, int kind, int surface)
{
	float room = ent->size[0] * ent->size[1] * ent->size[2];
	vec3_t at, half;

	if (kind <= 0)
	{
		return;
	}

	if (!count)
	{
		count = (int)(((room > 200000) ? 200000 : room) / 9000 + 2);
		count = (count < 10) ? 10 : (count > 20) ? 20 : count;
	}

	if (!size)
	{
		size = (room > 250000) ? 3 : (room > 40000) ? 2 : 1;
	}

	SF_Middle(ent, at);
	VectorScale(ent->size, 0.5f, half);
	SF_Chunks(at, dir, count, size, kind, surface, half);
}

/* a shot goes into what is not somebody */
void
SF_Impact(trace_t *tr, vec3_t dir, int damage)
{
	int material = tr->surface ? (int)(((unsigned)tr->surface->flags >> 24) & 63) : 0;
	int power = 2 + damage / 30;

	if (tr->contents & MASK_WATER)
	{
		material = IMPACT_WATER;
	}

	power = (power > 6) ? 6 : power;

	if ((tr->ent != g_edicts) || (tr->contents & MASK_WATER))
	{
		power |= IMPACT_NOMARK;
	}

	gi.WriteByte(svc_temp_entity);
	gi.WriteByte(TE_SF_IMPACT);
	gi.WriteByte((material < IMPACT_MATERIALS) ? material : 0);
	gi.WriteByte(power);
	gi.WritePosition(tr->endpos);
	gi.WriteDir(tr->plane.normal);
	gi.WriteDir(dir);
	gi.multicast(tr->endpos, MULTICAST_PVS);
}

/* a shot that way goes into somebody: he bleeds, and so does the wall that
 * is close behind him */
void
SF_Bleed(edict_t *who, vec3_t point, vec3_t dir)
{
	vec3_t way, back, end;
	trace_t tr;

	VectorCopy(dir, way);

	if (VectorNormalize(way) < 0.01f)
	{
		return;
	}

	VectorNegate(way, back);
	SF_Effect(SF_EffectIndex("gore/bloodcloud_s"), point, back, NULL);

	if (!who->client)
	{
		gi.sound(who, CHAN_BODY, gi.soundindex(va("impact/gore/impact%d.wav", 1 + randk() % 3)), 0.6f, ATTN_NORM, 0);
	}

	VectorMA(point, 128, way, end);
	tr = gi.trace(point, NULL, NULL, end, who, MASK_SOLID);

	if ((tr.fraction < 1) && !tr.startsolid && (tr.ent == g_edicts) &&
		!(tr.surface && (tr.surface->flags & (SURF_SKY | SURF_NODRAW))))
	{
		gi.WriteByte(svc_temp_entity);
		gi.WriteByte(TE_SF_IMPACT);
		gi.WriteByte(IMPACT_BLOOD);
		gi.WriteByte(0);
		gi.WritePosition(tr.endpos);
		gi.WriteDir(tr.plane.normal);
		gi.WriteDir(way);
		gi.multicast(tr.endpos, MULTICAST_PVS);
	}
}

/* a rocket is no more */
void
SF_Burst(edict_t *rocket, cplane_t *plane)
{
	vec3_t normal = { 0, 0, 1 };

	if (plane)
	{
		VectorCopy(plane->normal, normal);
	}

	SF_Effect(SF_EffectIndex("weapons/world/rocketexplode"), rocket->s.origin, normal, NULL);
	SF_Heard(rocket->owner ? rocket->owner : g_edicts, rocket->s.origin, 128, NULL);
	SF_Alarm(0.4f);
}

/* what any level can have */
void
SF_PrecacheEffects(void)
{
	int i;

	SF_EffectIndex("gore/bloodcloud_s");
	SF_EffectIndex("gore/bloodpool");
	SF_EffectIndex("armorhit");
	SF_PrecacheGore();
	SF_PrecacheSteps();
	SF_EffectIndex("weapons/world/rocketexplode");
	SF_EffectIndex("weapons/world/rockettrail_p");
	SF_EffectIndex("weapons/world/rockettrail2");

	for (i = 1; i <= 3; i++)
	{
		gi.soundindex(va("impact/gore/impact%d.wav", i));
	}
}

/* ------------------------------------------------------- what stays there */

static qboolean
SF_IsOn(const edict_t *self)
{
	return self->s.frame != 0;
}

static void
SF_TurnOn(edict_t *self, qboolean on)
{
	self->s.modelindex4 = SF_EFFECT_ENTITY;
	self->s.frame = on ? E_EFFECT(self) : 0;
	self->s.sound = on ? E_LOOP(self) : 0;

	/* (what is off is not sent) */
	if (on)
	{
		self->svflags &= ~SVF_NOCLIENT;
	}
	else
	{
		self->svflags |= SVF_NOCLIENT;
	}

	gi.linkentity(self);
}

void
SF_ThereUse(edict_t *self, edict_t *other, edict_t *activator)
{
	SF_TurnOn(self, !SF_IsOn(self));
}

/* steam: on and off by turns, and it burns who is in it */
void
SF_SteamThink(edict_t *self)
{
	float reach = self->accel * 96 / 35;
	vec3_t v, forward;
	edict_t *who = NULL;

	self->nextthink = level.time + FRAMETIME;

	if (SF_IsOn(self) && self->dmg)
	{
		AngleVectors(self->s.angles, forward, NULL, NULL);

		while ((who = findradius(who, self->s.origin, reach)) != NULL)
		{
			if (!who->takedamage)
			{
				continue;
			}

			VectorSubtract(who->s.origin, self->s.origin, v);
			VectorNormalize(v);

			if (DotProduct(v, forward) > 0.7f)
			{
				T_Damage(who, self, self, forward, who->s.origin, vec3_origin,
						self->dmg, 0, DAMAGE_NO_KNOCKBACK, MOD_TRIGGER_HURT);
			}
		}
	}

	if (self->timestamp && (level.time > self->timestamp))
	{
		if (SF_IsOn(self))
		{
			SF_TurnOn(self, false);
			self->timestamp = self->delay ? level.time + self->delay : 0;
		}
		else
		{
			SF_TurnOn(self, true);
			self->timestamp = level.time + self->wait;
		}
	}
}

void
SF_SteamUse(edict_t *self, edict_t *other, edict_t *activator)
{
	SF_TurnOn(self, !SF_IsOn(self));
	self->timestamp = (SF_IsOn(self) && self->wait) ? level.time + self->wait : 0;
}

/* ------------------------------------------------------- what is now and then */

void
SF_EffectUse(edict_t *self, edict_t *other, edict_t *activator)
{
	vec3_t forward;

	AngleVectors(self->s.angles, forward, NULL, NULL);
	SF_Effect(E_EFFECT(self), self->s.origin, forward, NULL);
}

static void
SF_NextSpark(edict_t *self)
{
	self->nextthink = level.time + self->delay + crandom() * 0.5f * self->wait;

	if (self->nextthink < level.time + FRAMETIME)
	{
		self->nextthink = level.time + FRAMETIME;
	}
}

void
SF_SparkThink(edict_t *self)
{
	vec3_t forward;

	AngleVectors(self->s.angles, forward, NULL, NULL);
	SF_Effect(E_EFFECT(self), self->s.origin, forward, NULL);
	gi.positioned_sound(self->s.origin, g_edicts, CHAN_AUTO,
			gi.soundindex(va("ambient/gen/electric/spark%d.wav", 1 + (randk() & 1))), 0.6f, ATTN_STATIC, 0);

	if (!(self->spawnflags & 2))
	{
		SF_NextSpark(self);
	}
}

void
SF_SparkUse(edict_t *self, edict_t *other, edict_t *activator)
{
	SF_NextSpark(self);
}

/* dust falls from where it is, by itself and when it is used */
void
SF_DustUse(edict_t *self, edict_t *other, edict_t *activator)
{
	vec3_t down = { 0, 0, -1 };

	SF_Effect(E_EFFECT(self), self->s.origin, down, NULL);
}

void
SF_DustThink(edict_t *self)
{
	SF_DustUse(self, self, self);
	self->nextthink = level.time + self->delay * (0.8f + 0.4f * random());
}

/* a beam that sees who goes through it (1: once), and (4) hurts him */
void
SF_TripThink(edict_t *self)
{
	vec3_t dir;
	trace_t tr;

	self->nextthink = level.time + FRAMETIME;
	tr = gi.trace(self->s.origin, NULL, NULL, self->pos1, self, MASK_PLAYERSOLID);

	if ((tr.fraction < 1) && tr.ent && (tr.ent != g_edicts))
	{
		if ((self->spawnflags & 4) && tr.ent->client)
		{
			T_Damage(tr.ent, self, self, vec3_origin, tr.ent->s.origin, vec3_origin,
					self->dmg, self->dmg, 0, MOD_TRIGGER_HURT);
		}

		G_UseTargets(self, tr.ent);

		if (!self->inuse)
		{
			return;
		}

		if (self->spawnflags & 1)
		{
			self->nextthink = 0;
			return;
		}
	}

	VectorSubtract(self->pos1, self->s.origin, dir);
	VectorNormalize(dir);
	SF_Effect(E_EFFECT(self), self->s.origin, dir, self->pos1);
}

void
SF_TripUse(edict_t *self, edict_t *other, edict_t *activator)
{
	self->nextthink = self->nextthink ? 0 : level.time + FRAMETIME;
}

/* somebody who is not seen shoots from there */
void
SF_AttackThink(edict_t *self)
{
	vec3_t angles, forward;
	int i;

	self->nextthink = level.time + self->delay;

	for (i = 0; i < 3; i++)
	{
		angles[i] = self->s.angles[i] + crandom() * self->random;
	}

	AngleVectors(angles, forward, NULL, NULL);
	gi.sound(self, CHAN_WEAPON, E_LOOP(self), 1, ATTN_NORM, 0);
	SF_Bullet(self, self->s.origin, forward, (self->spawnflags & 2) ? 0 : 8, 2, 0, 8192, MOD_MACHINEGUN);
}

void
SF_AttackUse(edict_t *self, edict_t *other, edict_t *activator)
{
	self->nextthink = self->nextthink ? 0 : level.time + self->delay;
}

/* --------------------------------------------------------------- spawned */

enum
{
	KIND_THERE, KIND_FOUND, KIND_FIRE, KIND_STEAM, KIND_ONCE, KIND_SPARKS, KIND_DUST,
	KIND_TRIP, KIND_ATTACK, KIND_NOTHING
};

typedef struct
{
	const char *classname;
	int kind;
	const char *effect; /* NULL: it says itself, by "soundname" */
} sf_environ_t;

static const sf_environ_t sf_environs[] = {
	{ "environ_steamgen", KIND_STEAM, "environ/normalsteam" },
	{ "environ_smokegen", KIND_THERE, "environ/normalsmoke" },
	{ "environ_waterglobgen", KIND_FOUND, "environ/waterdrip" },
	{ "environ_bloodrain", KIND_THERE, "environ/bloodrain" },
	{ "environ_linefountain", KIND_THERE, "environ/stream" },
	{ "environ_fire", KIND_FIRE, "gbfire" },
	{ "environ_effect_continual", KIND_THERE, NULL },
	{ "environ_effect", KIND_ONCE, NULL },
	{ "environ_smoke_burst", KIND_ONCE, "environ/gb_dustcloud01" },
	{ "environ_sparkgen", KIND_SPARKS, "spark" },
	{ "environ_dustsource", KIND_DUST, "environ/gb_dustcloud01" },
	{ "environ_linetrap", KIND_TRIP, "environ/tripbeam" },
	{ "environ_invisible_attack", KIND_ATTACK, NULL },
	{ "environ_inferno", KIND_NOTHING, NULL },
	{ NULL, 0, NULL }
};

static void
SF_StartFire(edict_t *ent)
{
	int size = ent->health ? ent->health : 12;

	E_EFFECT(ent) = SF_EffectIndex((size <= 3) ? "environ/firesmall2" : (size < 20) ? "gbfire" :
			(size < 30) ? "environ/firelarge2" : "environ/firelarge3");

	if (!(ent->spawnflags & 2))
	{
		E_LOOP(ent) = gi.soundindex((size <= 10) ? "Ambient/Gen/FireFX/FireSmall.wav" :
				(size <= 20) ? "Ambient/Gen/FireFX/FireMed.wav" : "Ambient/Gen/FireFX/FireBig.wav");
	}

	ent->health = 0;
}

static void
SF_StartTrip(edict_t *ent)
{
	vec3_t forward, end;
	trace_t tr;

	AngleVectors(ent->s.angles, forward, NULL, NULL);
	VectorMA(ent->s.origin, 2000, forward, end);
	tr = gi.trace(ent->s.origin, NULL, NULL, end, ent, MASK_SOLID);

	if (tr.fraction > 0.99f)
	{
		return;
	}

	VectorCopy(tr.endpos, ent->pos1);
	ent->dmg = ent->dmg ? ent->dmg : (ent->spawnflags & 4) ? 2 : 0;
	ent->think = SF_TripThink;
	ent->use = SF_TripUse;
	ent->nextthink = (ent->spawnflags & 2) ? 0 : level.time + FRAMETIME;
}

qboolean
SF_SpawnEffect(edict_t *ent)
{
	const sf_environ_t *e;
	float scale = 0;
	int count = ent->count;

	for (e = sf_environs; e->classname && strcmp(e->classname, ent->classname); e++)
	{
	}

	if (!e->classname)
	{
		return false;
	}

	ent->movetype = MOVETYPE_NONE;
	ent->solid = SOLID_NOT;
	ent->svflags |= SVF_NOCLIENT;
	E_EFFECT(ent) = 0;

	if (e->kind == KIND_NOTHING)
	{
		return true;
	}

	/* (it is at a brush's top) */
	if ((e->kind == KIND_FOUND) && ent->model)
	{
		gi.setmodel(ent, ent->model);
		ent->s.origin[0] = (ent->absmin[0] + ent->absmax[0]) * 0.5f;
		ent->s.origin[1] = (ent->absmin[1] + ent->absmax[1]) * 0.5f;
		ent->s.origin[2] = ent->absmax[2];
		ent->s.modelindex = 0;
		ent->model = NULL;
	}

	VectorSet(ent->mins, -5, -5, -7);
	VectorSet(ent->maxs, 5, 5, 12);

	if (e->kind != KIND_FIRE)
	{
		E_EFFECT(ent) = SF_EffectIndex(e->effect ? e->effect : st.soundname);
	}

	switch (e->kind)
	{
		case KIND_FIRE:
			SF_StartFire(ent);
			ent->use = SF_ThereUse;
			break;
		case KIND_STEAM:
			ent->accel = st.height ? (float)st.height : 35;
			scale = (float)((int)ent->accel / 35);
			ent->use = SF_SteamUse;
			ent->think = SF_SteamThink;
			ent->nextthink = level.time + FRAMETIME;
			ent->timestamp = (ent->wait && !(ent->spawnflags & START_OFF)) ? level.time + ent->wait : 0;
			break;
		case KIND_THERE:
			ent->use = SF_ThereUse;

			if (!strcmp(ent->classname, "environ_smokegen") && st.height)
			{
				scale = 60.0f / st.height;
			}
			else if (!strcmp(ent->classname, "environ_linefountain"))
			{
				scale = (float)(count / 50);
			}

			break;
		case KIND_ONCE:
			ent->use = SF_EffectUse;
			break;
		case KIND_SPARKS:
			ent->use = SF_SparkUse;
			ent->think = SF_SparkThink;
			gi.soundindex("ambient/gen/electric/spark1.wav");
			gi.soundindex("ambient/gen/electric/spark2.wav");

			if (!(ent->spawnflags & 3))
			{
				SF_NextSpark(ent);
			}

			break;
		case KIND_DUST:
			ent->use = SF_DustUse;
			ent->think = SF_DustThink;
			ent->delay = ent->delay ? ent->delay : 10;

			if (ent->health != -1)
			{
				ent->nextthink = level.time + ent->delay * (0.8f + 0.4f * random());
			}

			break;
		case KIND_TRIP:
			SF_StartTrip(ent);
			break;
		case KIND_ATTACK:

			/* (one that is of somebody's mouth is a scene's) */
			if (ent->wait == -1)
			{
				break;
			}

			ent->delay = ent->delay ? ent->delay : 0.2f;
			ent->random = ent->random ? ent->random : 5;
			E_LOOP(ent) = gi.soundindex("weapons/assault/fire.wav");
			ent->use = SF_AttackUse;
			ent->think = SF_AttackThink;
			ent->nextthink = (ent->spawnflags & START_OFF) ? 0 : level.time + ent->delay;
			break;
		default:
			break;
	}

	gi.linkentity(ent);

	if (e->kind <= KIND_STEAM)
	{
		ent->s.skinnum = (int)(scale * 16);
		SF_TurnOn(ent, (e->kind == KIND_FOUND) || !(ent->spawnflags & START_OFF));
	}

	return true;
}
