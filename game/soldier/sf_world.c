/*
 * This file is part of vitaQuakeII and is distributed under the terms of
 * the GNU General Public License, version 2 or later (see LICENSE).
 */

/* Soldier of Fortune: what its levels are worked by - what breaks, what the
 * use button is for, doors that open away from who opens them. */

#include "../header/local.h"
#include "sf_effects.h"
#include "sf_models.h"

/* (st.item says what a thing is broken into: a number of the game's) */
#define SF_GLASS 7

#define SPAWNER_AMBUSH 128

void SP_func_door_rotating(edict_t *ent);
void door_secret_use(edict_t *self, edict_t *other, edict_t *activator);
void door_go_down(edict_t *self);
void ED_CallSpawn(edict_t *ent);

void
SF_BreakDie(edict_t *self, edict_t *inflictor, edict_t *attacker,
		int damage /* unused */, vec3_t point /* unused */)
{
	vec3_t at, dir;

	if (!self)
	{
		return;
	}

	SF_Middle(self, at);
	VectorClear(dir);

	if (attacker && (attacker != self))
	{
		VectorSubtract(attacker->s.origin, at, dir);
		VectorNormalize(dir);
	}

	if (self->style > 0)
	{
		SF_ChunksOf(self, dir, self->count, self->count ? self->mass : 0, self->style, self->sounds);
	}
	else
	{
		gi.positioned_sound(at, g_edicts, CHAN_AUTO, gi.soundindex("impact/break/wood.wav"), 1, ATTN_NORM, 0);
	}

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

/* (some of it comes off as it is shot at) */
void
SF_BreakPain(edict_t *self, edict_t *other, float kick, int damage)
{
	vec3_t dir;

	if (level.time < self->pain_debounce_time)
	{
		return;
	}

	self->pain_debounce_time = level.time + 0.5f;
	VectorSubtract(other->s.origin, self->s.origin, dir);
	VectorNormalize(dir);
	SF_ChunksOf(self, dir, 5, 1, self->style, self->sounds);
}

static void
SF_func_breakable_brush(edict_t *ent)
{
	ent->movetype = MOVETYPE_NONE;
	ent->solid = SOLID_BSP;
	gi.setmodel(ent, ent->model);
	ent->style = st.material;
	ent->sounds = st.surfacetype;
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

		if (ent->spawnflags & 2)
		{
			ent->pain = SF_BreakPain;
		}
	}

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

/* What the key works: a trigger that is for it, a button or a door that
 * nothing else does (or that says so), a wall that is a door. */
static qboolean
SF_ForKey(const edict_t *it)
{
	if (!it->inuse || !it->use || !it->classname)
	{
		return false;
	}

	if (it->solid == SOLID_TRIGGER)
	{
		return (it->use == SF_KeyUse) || (it->use == SF_HealUse) || (it->use == SF_WheelUse) ||
			((it->spawnflags & SF_USE_KEY) && (!strcmp(it->classname, "trigger_multiple") ||
			!strcmp(it->classname, "trigger_once")));
	}

	if ((it->use == door_secret_use) || SF_ThingForKey(it))
	{
		return true;
	}

	if (!strcmp(it->classname, "func_button"))
	{
		return !it->targetname;
	}

	return (!strcmp(it->classname, "func_door") || !strcmp(it->classname, "func_door_rotating")) &&
		(!it->targetname || (it->spawnflags & SF_DOOR_KEY));
}

static edict_t *
SF_TriggerIn(const vec3_t at, float size)
{
	edict_t *found[64];
	vec3_t mins, maxs;
	int n, i;

	for (i = 0; i < 3; i++)
	{
		mins[i] = at[i] - size;
		maxs[i] = at[i] + size;
	}

	n = gi.BoxEdicts(mins, maxs, found, 64, AREA_TRIGGERS);

	for (i = 0; i < n; i++)
	{
		if (SF_ForKey(found[i]))
		{
			return found[i];
		}
	}

	return NULL;
}

/* The button is pressed. What is worked is a trigger he stands in (there is
 * one on each side of many a door, and only one of them opens it), else what
 * he faces most of the solid ones in reach, else what he looks at - which may
 * be a trigger too, before him or beside him. */
void
SF_PressUse(edict_t *ent)
{
	edict_t *found[64], *best;
	vec3_t forward, flat, eye, mins, maxs, to, end;
	float most = 0.2f, dot;
	trace_t tr;
	int n, i, k;

	VectorCopy(ent->s.origin, eye);
	eye[2] += ent->viewheight;
	AngleVectors(ent->client->v_angle, forward, NULL, NULL);
	best = SF_TriggerIn(eye, 16);

	if (!best)
	{
		VectorSet(flat, forward[0], forward[1], 0);
		VectorNormalize(flat);

		for (i = 0; i < 3; i++)
		{
			mins[i] = eye[i] - 80;
			maxs[i] = eye[i] + 80;
		}

		n = gi.BoxEdicts(mins, maxs, found, 64, AREA_SOLID);

		for (i = 0; i < n; i++)
		{
			if (!SF_ForKey(found[i]))
			{
				continue;
			}

			VectorMA(found[i]->absmin, 0.5f, found[i]->size, end);
			VectorSubtract(end, eye, to);

			if (VectorLength(to) > 80)
			{
				/* (of a wide one, what is nearest) */
				for (k = 0; k < 3; k++)
				{
					end[k] = (eye[k] < found[i]->absmin[k]) ? found[i]->absmin[k] :
						(eye[k] > found[i]->absmax[k]) ? found[i]->absmax[k] : eye[k];
				}

				VectorSubtract(end, eye, to);

				if (VectorLength(to) > 60)
				{
					continue;
				}
			}

			to[2] = 0;
			VectorNormalize(to);
			dot = DotProduct(to, flat);

			if (dot <= most)
			{
				continue;
			}

			tr = gi.trace(eye, NULL, NULL, end, ent, MASK_SOLID);

			if ((tr.fraction == 1) || (tr.ent == found[i]))
			{
				most = dot;
				best = found[i];
			}
		}
	}

	if (!best)
	{
		VectorMA(eye, 75, forward, end);
		tr = gi.trace(eye, NULL, NULL, end, ent, MASK_PLAYERSOLID);

		if (tr.ent && SF_ForKey(tr.ent))
		{
			best = tr.ent;
		}
		else
		{
			VectorMA(eye, 40, forward, end);
			best = SF_TriggerIn(end, 20);
			best = best ? best : SF_TriggerIn(ent->s.origin, 32);
		}
	}

	/* (there is nothing to use, but somebody to talk to) */
	if (!best && tr.ent && SF_MayGreet(tr.ent))
	{
		SF_Greet(tr.ent);
	}

	if (best)
	{
		best->use(best, ent, ent);
	}
}

/* (16) a lock: no hand opens it, and the first thing that is to open it
 * unlocks it */
qboolean
SF_LockedDoor(edict_t *self, const edict_t *other)
{
	edict_t *ent;

	if (!(self->spawnflags & SF_DOOR_LOCKED))
	{
		return false;
	}

	if (!other || (!other->client && !(other->svflags & SVF_MONSTER)))
	{
		for (ent = self; ent; ent = ent->teamchain)
		{
			ent->spawnflags &= ~SF_DOOR_LOCKED;
		}
	}

	return true;
}

/* A door that turns does not shut on who stands in it: it is looked again in
 * a second. */
void
SF_DoorClose(edict_t *self)
{
	edict_t *door, *who = NULL;

	for (door = self->teammaster; door; door = door->teamchain)
	{
		if (strcmp(door->classname, "func_door_rotating"))
		{
			continue;
		}

		while ((who = findradius(who, door->s.origin, 96)) != NULL)
		{
			if ((who->client || (who->svflags & SVF_MONSTER)) && (who->health > 0) && !(who->svflags & SVF_NOCLIENT))
			{
				self->think = SF_DoorClose;
				self->nextthink = level.time + 1;
				return;
			}
		}
	}

	door_go_down(self);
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
			rocket->s.effects = 0;
			rocket->s.sound = gi.soundindex("weapons/rocket/flylp.wav");
			rocket->s.modelindex3 = SF_EffectIndex(self->client ? "weapons/world/rockettrail_p" : "weapons/world/rockettrail2");
			rocket->s.modelindex4 = SF_EFFECT_ENTITY;
		}
	}
}

/* ------------------------------------------------- what scenes are made of */

/* func_fade: to a color, or (1) from it, in so many seconds */
void
SF_FadeUse(edict_t *self, edict_t *other, edict_t *activator)
{
	SF_Fade(self->move_angles, self->delay, self->spawnflags & 1);
}

/* func_camerashake: for whom it is near enough to */
void
SF_ShakeUse(edict_t *self, edict_t *other, edict_t *activator)
{
	edict_t *player = &g_edicts[1];
	vec3_t v;
	float much;

	if (!player->inuse)
	{
		return;
	}

	VectorSubtract(player->s.origin, self->s.origin, v);
	much = self->count * (1 - VectorLength(v) / self->health);

	if (much > 0)
	{
		SF_Shake(much * 0.1f, self->delay);
	}

	if (self->style)
	{
		gi.sound(player, CHAN_AUTO, gi.soundindex("ambient/gen/battle/exprvb.wav"), 0.8f, ATTN_NONE, 0);
	}
}

/* environ_explosion: as often as it is used; (2) nobody is hurt by it */
void
SF_ExplosionUse(edict_t *self, edict_t *other, edict_t *activator)
{
	vec3_t up = { 0, 0, 1 };

	SF_Effect(self->count, self->s.origin, up, NULL);
	gi.positioned_sound(self->s.origin, g_edicts, CHAN_AUTO,
			gi.soundindex(va("impact/explosion/exp%d.wav", 1 + randk() % 3)), 1, ATTN_NORM, 0);

	SF_Noise(self->s.origin);

	if (!(self->spawnflags & 2))
	{
		T_RadiusDamage(self, (activator && activator->inuse) ? activator : self,
				2.0f * self->health, NULL, (float)self->health, MOD_EXPLOSIVE);
	}
}

/* trigger_activate: other triggers are there, or not any more */
void
SF_ActivateUse(edict_t *self, edict_t *other, edict_t *activator)
{
	edict_t *t = NULL;

	while (self->target && ((t = G_Find(t, FOFS(targetname), self->target)) != NULL))
	{
		if ((t != self) && ((t->solid == SOLID_NOT) || (t->solid == SOLID_TRIGGER)))
		{
			t->solid = (t->solid == SOLID_NOT) ? SOLID_TRIGGER : SOLID_NOT;
			gi.linkentity(t);
		}
	}
}

void
SF_HealthUse(edict_t *self, edict_t *other, edict_t *activator)
{
	edict_t *player = &g_edicts[1];
	int health = player->health + self->count;

	if (player->inuse && (player->health > 0))
	{
		player->health = (health < 1) ? 1 : (health > 100) ? 100 : health;
	}
}

void
SF_ArmorUse(edict_t *self, edict_t *other, edict_t *activator)
{
	edict_t *player = &g_edicts[1];
	int *have;

	if (player->inuse && player->client)
	{
		have = &player->client->pers.inventory[ITEM_INDEX(FindItemByClassname("item_armor_combat"))];
		*have += self->count;
		*have = (*have < 0) ? 0 : (*have > 100) ? 100 : *have;
	}
}

/* func_hide_the_players_gun: he puts it away, or takes it again */
void
SF_HolsterUse(edict_t *self, edict_t *other, edict_t *activator)
{
	if (self->wait == -1)
	{
		self->wait = 0;
		return;
	}

	g_edicts->style ^= SF_HOLSTERED;
}

/*
 * spawner, spawner_monster: people come in where the player does not look,
 * count at a time and mass of them at once, every "delay" seconds, health
 * of them in all; then what its killtarget names is set off.
 *
 * (1) it is off till it is used, (2) all of a burst are alike, (4) they know
 * where the player is, (8) it does not matter whether he looks
 *
 * spawner_boosterpack (128): one after another as soon as it is used, and no
 * more once he saw where they come from
 */
static qboolean
SF_SpotSeen(edict_t *spot)
{
	edict_t *player = &g_edicts[1];

	return player->inuse && player->client && !SF_Held(player) &&
		gi.inPVS(spot->s.origin, player->s.origin) && visible(player, spot);
}

static edict_t *
SF_SpawnerSpot(edict_t *self)
{
	edict_t *spot, *player = &g_edicts[1], *found = NULL;
	vec3_t v, forward, down, mins, maxs;
	trace_t tr;
	float dist;
	int n = 0;

	if (!player->inuse || !player->client)
	{
		return NULL;
	}

	VectorSet(mins, -16, -16, -32);
	VectorSet(maxs, 16, 16, 41);
	AngleVectors(player->client->v_angle, forward, NULL, NULL);

	/* (one of its team's, whichever is as good) */
	for (spot = self->teammaster ? self->teammaster : self; spot; spot = spot->teamchain)
	{
		VectorSubtract(spot->s.origin, player->s.origin, v);
		dist = VectorNormalize(v);

		if ((dist > 769) || (!(self->spawnflags & (8 | SPAWNER_AMBUSH)) && gi.inPVS(spot->s.origin, player->s.origin) &&
			 ((dist < self->dmg_radius) || (DotProduct(v, forward) > 0.3f))))
		{
			continue;
		}

		VectorCopy(spot->s.origin, down);
		down[2] -= 256;
		tr = gi.trace(spot->s.origin, NULL, NULL, down, spot, MASK_SOLID);
		VectorCopy(tr.endpos, down);
		down[2] += 34;
		tr = gi.trace(down, mins, maxs, down, spot, MASK_MONSTERSOLID);

		if (tr.startsolid || (randk() % ++n))
		{
			continue;
		}

		VectorCopy(down, spot->move_origin);
		found = spot;
	}

	return found;
}

void
SF_SpawnerThink(edict_t *self)
{
	char *names[3], *name = NULL;
	edict_t *ent, *spot;
	int i, n = 0, alive = 0, burst;

	self->nextthink = level.time + 1;

	if (self->spawnflags & SPAWNER_AMBUSH)
	{
		self->nextthink = level.time + 0.4f;

		if (SF_SpotSeen(self))
		{
			self->nextthink = 0;
			self->use = NULL;
			return;
		}

		if (self->spawnflags & 1)
		{
			return;
		}
	}

	for (i = 1; i < globals.num_edicts; i++)
	{
		alive += g_edicts[i].inuse && (g_edicts[i].svflags & SVF_MONSTER) &&
			(g_edicts[i].activator == self) && (g_edicts[i].health > 0);
	}

	if (self->health == 0)
	{
		/* (they were all there were) */
		if (!alive)
		{
			self->nextthink = 0;

			if (self->killtarget)
			{
				self->target = self->killtarget;
				self->killtarget = NULL;
				G_UseTargets(self, self);
			}
		}

		return;
	}

	if ((level.time - self->timestamp < self->delay) || SF_Held(&g_edicts[1]))
	{
		return;
	}

	for (i = 0; i < 3; i++)
	{
		names[n] = (i == 0) ? self->pathtarget : (i == 1) ? self->combattarget : self->deathtarget;
		n += (names[n] && names[n][0]) ? 1 : 0;
	}

	for (burst = 0; n && (burst < self->count) && self->health &&
		((self->mass < 0) || (alive < self->mass)); burst++)
	{
		spot = SF_SpawnerSpot(self);

		if (!spot)
		{
			return;
		}

		name = (name && (self->spawnflags & 2)) ? name : names[randk() % n];
		ent = G_Spawn();
		memset(&st, 0, sizeof(st));
		ent->classname = name;
		VectorCopy(spot->move_origin, ent->s.origin);
		ent->s.angles[YAW] = spot->s.angles[YAW];
		ent->target = spot->target;
		sf_person_look = 0x50 + (randk() & 1);
		ED_CallSpawn(ent);
		sf_person_look = -1;

		if (!ent->inuse)
		{
			return;
		}

		ent->activator = self;
		alive++;
		self->health -= (self->health > 0) ? 1 : 0;
		self->timestamp = level.time;

		if ((self->spawnflags & (4 | SPAWNER_AMBUSH)) && ent->use)
		{
			ent->use(ent, self, &g_edicts[1]);
		}
	}
}

void
SF_SpawnerUse(edict_t *self, edict_t *other, edict_t *activator)
{
	if (self->think != SF_SpawnerThink)
	{
		return;
	}

	if (self->spawnflags & SPAWNER_AMBUSH)
	{
		self->spawnflags &= ~1;
		return;
	}

	self->nextthink = self->nextthink ? 0 : level.time + 1;
	self->timestamp = -1000;
}

/* (they are loaded with the level) */
void
SF_LoadPeople(char **names, int count)
{
	edict_t *one;
	int i, look;

	for (i = 0; i < count; i++)
	{
		for (look = 0; names[i] && names[i][0] && (look < 2); look++)
		{
			one = G_Spawn();
			one->classname = names[i];
			sf_person_look = 0x50 + look;

			if (SF_SpawnPerson(one) && one->inuse)
			{
				level.total_monsters -= (one->monsterinfo.aiflags & AI_GOOD_GUY) ? 0 : 1;
			}

			sf_person_look = -1;
			G_FreeEdict(one);
		}
	}
}

static void
SF_spawner(edict_t *ent)
{
	ent->svflags |= SVF_NOCLIENT;

	if (!strcmp(ent->classname, "spawner_boosterpack"))
	{
		ent->spawnflags |= SPAWNER_AMBUSH | 1;
		ent->health = ent->health ? ent->health : 8;
		ent->mass = ent->mass ? ent->mass : 20;
		ent->delay = ent->delay ? ent->delay : 1;
	}

	ent->pathtarget = st.spawns[0];
	ent->combattarget = st.spawns[1];
	ent->deathtarget = st.spawns[2];
	ent->dmg_radius = st.lip ? (float)st.lip : 450;
	ent->delay = ent->delay ? ent->delay : 30;
	ent->count = ent->count ? ent->count : 1;
	ent->mass = ent->mass ? ent->mass : 1;
	ent->health = ent->health ? ent->health : -1;
	ent->timestamp = level.time;
	ent->use = SF_SpawnerUse;

	if (ent->delay > 0)
	{
		ent->think = SF_SpawnerThink;
		ent->nextthink = ((ent->spawnflags & 1) && !(ent->spawnflags & SPAWNER_AMBUSH)) ? 0 : level.time + 1;
	}

	SF_LoadPeople(st.spawns, 3);
}

typedef struct
{
	const char *classname;
	void (*use)(edict_t *self, edict_t *other, edict_t *activator);
} sf_point_t;

static const sf_point_t sf_points[] = {
	{ "func_fade", SF_FadeUse },
	{ "func_camerashake", SF_ShakeUse },
	{ "environ_explosion", SF_ExplosionUse },
	{ "trigger_activate", SF_ActivateUse },
	{ "func_player_health", SF_HealthUse },
	{ "func_player_armor", SF_ArmorUse },
	{ "func_hide_the_players_gun", SF_HolsterUse },
	{ NULL, NULL }
};

static qboolean
SF_SpawnPoint(edict_t *ent)
{
	const sf_point_t *p;
	int i;

	if (!strcmp(ent->classname, "spawner") || !strcmp(ent->classname, "spawner_monster") ||
		!strcmp(ent->classname, "spawner_boosterpack"))
	{
		SF_spawner(ent);
		return true;
	}

	for (p = sf_points; p->classname && strcmp(p->classname, ent->classname); p++)
	{
	}

	if (!p->classname)
	{
		return false;
	}

	ent->movetype = MOVETYPE_NONE;
	ent->solid = SOLID_NOT;
	ent->svflags |= SVF_NOCLIENT;
	ent->use = p->use;

	if (p->use == SF_FadeUse)
	{
		VectorCopy(st.color, ent->move_angles);
		ent->delay = ent->delay ? ent->delay : 5;
	}
	else if (p->use == SF_ShakeUse)
	{
		ent->count = ent->count ? ent->count : 30;
		ent->health = ent->health ? ent->health : 300;
		ent->delay = ent->delay ? ent->delay : 3;

		if (ent->style)
		{
			gi.soundindex("ambient/gen/battle/exprvb.wav");
		}
	}
	else if (p->use == SF_ExplosionUse)
	{
		ent->health = ent->health ? ent->health : 150;
		ent->count = SF_EffectIndex("weapons/world/airexplodemute");

		for (i = 1; i <= 3; i++)
		{
			gi.soundindex(va("impact/explosion/exp%d.wav", i));
		}
	}

	return true;
}

qboolean
SF_SpawnWorld(edict_t *ent)
{
	if (SF_SpawnPoint(ent))
	{
		return true;
	}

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
