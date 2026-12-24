/*
 * This file is part of vitaQuakeII and is distributed under the terms of
 * the GNU General Public License, version 2 or later (see LICENSE).
 */

/* Soldier of Fortune: what its levels are worked by - what breaks, what the
 * use button is for, doors that open away from who opens them. */

#include "../header/local.h"
#include "sf_models.h"

/* (st.item says what a thing is broken into: a number of the game's) */
#define SF_GLASS 7

void SP_func_door_rotating(edict_t *ent);

void
SF_BreakDie(edict_t *self, edict_t *inflictor, edict_t *attacker,
		int damage /* unused */, vec3_t point /* unused */)
{
	vec3_t at;

	if (!self)
	{
		return;
	}

	VectorMA(self->absmin, 0.5, self->size, at);
	gi.positioned_sound(at, g_edicts, CHAN_AUTO, gi.soundindex((self->style == SF_GLASS) ?
			"impact/glassbreak/gbmed.wav" : "impact/break/wood.wav"), 1, ATTN_NORM, 0);

	/* (splinters, till there are its own) */
	gi.WriteByte(svc_temp_entity);
	gi.WriteByte(TE_SPLASH);
	gi.WriteByte(32);
	gi.WritePosition(at);
	gi.WriteDir(vec3_origin);
	gi.WriteByte((self->style == SF_GLASS) ? 2 : 4);
	gi.multicast(at, MULTICAST_PVS);
	self->takedamage = DAMAGE_NO;

	if (self->dmg)
	{
		T_RadiusDamage(self, attacker, self->dmg, self, self->dmg_radius ?
				self->dmg_radius : self->dmg, MOD_EXPLOSIVE);
	}

	G_UseTargets(self, attacker);

	if (self->inuse)
	{
		G_FreeEdict(self);
	}
}

void
SF_BreakUse(edict_t *self, edict_t *other, edict_t *activator)
{
	SF_BreakDie(self, other, activator, self->health, vec3_origin);
}

static void
SF_func_breakable_brush(edict_t *ent)
{
	ent->movetype = MOVETYPE_NONE;
	ent->solid = SOLID_BSP;
	gi.setmodel(ent, ent->model);
	ent->style = st.material;
	ent->dmg_radius = ent->volume;

	if (!ent->health)
	{
		ent->health = ((st.material == SF_GLASS) || (st.surfacetype == 37)) ? 50 : 100;
	}

	if (ent->targetname)
	{
		ent->use = SF_BreakUse;
	}

	if (!(ent->spawnflags & 1))
	{
		ent->takedamage = DAMAGE_YES;
		ent->die = SF_BreakDie;
	}

	gi.soundindex("impact/glassbreak/gbmed.wav");
	gi.soundindex("impact/break/wood.wav");
	gi.linkentity(ent);
}

/* What the use button works, and nothing else does. */
void
SF_KeyUse(edict_t *self, edict_t *other, edict_t *activator)
{
	G_UseTargets(self, activator);
}

void
SF_HealUse(edict_t *self, edict_t *other /* unused */, edict_t *activator)
{
	if (!activator || !activator->client)
	{
		return;
	}

	if (!self->count || (activator->health >= activator->max_health))
	{
		gi.sound(self, CHAN_AUTO, gi.soundindex("misc/hlthstation/full.wav"), 1, ATTN_NORM, 0);
		return;
	}

	activator->health += self->health;

	if (activator->health > activator->max_health)
	{
		activator->health = activator->max_health;
	}

	self->count = 0;
	gi.sound(self, CHAN_AUTO, gi.soundindex("misc/hlthstation/health.wav"), 1, ATTN_NORM, 0);
	G_UseTargets(self, activator);
}

static void
SF_SetKeyUse(edict_t *ent, void (*use)(edict_t *, edict_t *, edict_t *))
{
	ent->movetype = MOVETYPE_NONE;
	ent->solid = SOLID_TRIGGER;
	ent->svflags |= SVF_NOCLIENT;
	gi.setmodel(ent, ent->model);
	ent->use = use;
	gi.linkentity(ent);
}

/* The button is pressed: what is within reach before him is worked - a thing
 * that is for it, a door or a button. */
void
SF_PressUse(edict_t *ent)
{
	edict_t *found[64], *it, *best = NULL;
	vec3_t forward, eye, mins, maxs;
	int n, i;

	VectorCopy(ent->s.origin, eye);
	eye[2] += ent->viewheight;
	AngleVectors(ent->client->v_angle, forward, NULL, NULL);

	for (i = 0; i < 3; i++)
	{
		mins[i] = eye[i] + forward[i] * 40 - 20;
		maxs[i] = eye[i] + forward[i] * 40 + 20;
	}

	n = gi.BoxEdicts(mins, maxs, found, 64, AREA_TRIGGERS);

	for (i = 0; i < n && !best; i++)
	{
		if ((found[i]->use == SF_KeyUse) || (found[i]->use == SF_HealUse))
		{
			best = found[i];
		}
	}

	n = best ? 0 : gi.BoxEdicts(mins, maxs, found, 64, AREA_SOLID);

	for (i = 0; i < n && !best; i++)
	{
		it = found[i];

		if (it->use && !it->targetname &&
			(!strncmp(it->classname, "func_door", 9) || !strcmp(it->classname, "func_button")))
		{
			best = it;
		}
	}

	if (best)
	{
		best->use(best, ent, ent);
	}
}

/* A door that turns opens away from who opens it: which way that is, his side
 * of it says. */
void
SF_SmartDoor(edict_t *self, edict_t *activator)
{
	vec3_t center, arm, axis, normal, to;

	if (!self->count)
	{
		return;
	}

	VectorMA(self->absmin, 0.5, self->size, center);
	VectorSubtract(center, self->s.origin, arm);
	VectorSet(axis, self->movedir[ROLL] ? 1 : 0, self->movedir[PITCH] ? 1 : 0, self->movedir[YAW] ? 1 : 0);
	CrossProduct(arm, axis, normal);
	VectorSubtract(activator->s.origin, center, to);
	VectorMA(self->pos1, (DotProduct(normal, to) < 0) ? -self->count : self->count, self->movedir, self->pos2);
	VectorCopy(self->pos2, self->moveinfo.end_angles);
}

void
SF_FireRocket(edict_t *self, vec3_t start, vec3_t dir, int damage)
{
	edict_t *rocket;

	fire_rocket(self, start, dir, damage, 900, 225, 225);
	rocket = NULL;

	while ((rocket = G_Find(rocket, FOFS(classname), "rocket")) != NULL)
	{
		if ((rocket->owner == self) && (rocket->s.modelindex != SF_HASMODEL))
		{
			SF_SetModel(rocket, "ghoul/weapon/projectiles/rocket/rocket.ghb");
		}
	}
}

qboolean
SF_SpawnWorld(edict_t *ent)
{
	if (!strcmp(ent->classname, "func_breakable_brush"))
	{
		SF_func_breakable_brush(ent);
		return true;
	}

	if (!strcmp(ent->classname, "trigger_useable"))
	{
		SF_SetKeyUse(ent, SF_KeyUse);
		return true;
	}

	if (!strcmp(ent->classname, "trigger_heal"))
	{
		ent->health = ent->health ? ent->health : 25;
		ent->count = 1;
		SF_SetKeyUse(ent, SF_HealUse);
		gi.soundindex("misc/hlthstation/full.wav");
		gi.soundindex("misc/hlthstation/health.wav");
		return true;
	}

	if (!strcmp(ent->classname, "func_door_rotating_smart"))
	{
		ent->classname = "func_door_rotating";
		ent->spawnflags &= ~2;
		SP_func_door_rotating(ent);
		ent->count = st.distance ? st.distance : 90;
		return true;
	}

	return false;
}
