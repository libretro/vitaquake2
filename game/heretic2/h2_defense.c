/*
 * Heretic II in the base game's module: Corvus's defensive spells.
 *
 * Each is an item he has for good and a price in blue mana, and is cast
 * as an item is used: chosen with the inventory's keys, or by name. What
 * lasts longer than its casting is an entity of its own that belongs to
 * him, so a saved game keeps it.
 */

#include "../header/local.h"

extern void SelectSpawnPoint(edict_t *ent, vec3_t origin, vec3_t angles);

#define RING_RADIUS 200
#define SHIELD_TIME 23
#define SHIELD_RADIUS 96
#define METEORS 4
#define METEOR_SIGHT 800
#define METEOR_SPEED 600
#define EGGS 6
#define EGG_SPEED 400
#define EGG_TIME 20
#define TOME_TIME 30
/* (in the palette made for a game that has none: R_SynthPalette) */
#define BOLT_BLUE 0x5fad5fad

/* ------------------------------------------------------------ effects */

/* (its other end is put back each frame: that is where an entity was, to
 * all but those that draw it) */
void
H2_BoltThink(edict_t *self)
{
	if (!self)
	{
		return;
	}

	if (level.time >= self->timestamp)
	{
		G_FreeEdict(self);
		return;
	}

	VectorCopy(self->pos1, self->s.old_origin);
	self->nextthink = level.time + FRAMETIME;
}

/* (lightning, from here to there, and gone) */
void
H2_Bolt(vec3_t from, vec3_t to, int color, int width, float time)
{
	edict_t *bolt = G_Spawn();

	bolt->classname = "bolt";
	bolt->movetype = MOVETYPE_NONE;
	bolt->solid = SOLID_NOT;
	bolt->s.renderfx = RF_BEAM | RF_TRANSLUCENT;
	bolt->s.modelindex = 1;
	bolt->s.frame = width;
	bolt->s.skinnum = color;
	VectorCopy(from, bolt->s.origin);
	VectorCopy(to, bolt->s.old_origin);
	VectorCopy(to, bolt->pos1);
	VectorSet(bolt->mins, -8, -8, -8);
	VectorSet(bolt->maxs, 8, 8, 8);
	bolt->timestamp = level.time + time - 0.01f;
	bolt->think = H2_BoltThink;
	bolt->nextthink = level.time;
	gi.linkentity(bolt);
}

/* (whom a spell may harm: monsters, and in a deathmatch the others) */
static qboolean
H2_Harms(edict_t *owner, edict_t *ent)
{
	if ((ent == owner) || !ent->inuse || !ent->takedamage || (ent->health <= 0))
	{
		return false;
	}

	if (ent->client)
	{
		return deathmatch->value && !OnSameTeam(ent, owner);
	}

	return (ent->svflags & SVF_MONSTER) && !(ent->svflags & SVF_DEADMONSTER);
}

/* (something of the player's own that he has out already) */
static edict_t *
H2_Own(edict_t *owner, const char *classname, edict_t *after)
{
	while ((after = G_Find(after, FOFS(classname), (char *)classname)) != NULL)
	{
		if (after->owner == owner)
		{
			break;
		}
	}

	return after;
}

/* --------------------------------------------------- ring of repulsion */

/* What flies at him goes back whence it came, and who is near is thrown
 * from him. */
static void
H2_CastRing(edict_t *ent)
{
	edict_t *close = NULL, *spark;
	vec3_t way, at;
	float gap, push;
	int i;

	while ((close = findradius(close, ent->s.origin, RING_RADIUS)) != NULL)
	{
		if ((close->movetype == MOVETYPE_FLYMISSILE) && (close->owner != ent) && close->touch)
		{
			VectorSubtract(close->s.origin, ent->s.origin, way);
			VectorNormalize(way);
			VectorScale(way, VectorLength(close->velocity), close->velocity);
			vectoangles(way, close->s.angles);
			close->owner = ent;
			continue;
		}

		if (!H2_Harms(ent, close) || !CanDamage(close, ent))
		{
			continue;
		}

		VectorSubtract(close->s.origin, ent->s.origin, way);
		gap = VectorNormalize(way);
		push = 150 + (RING_RADIUS - gap) * (float)sqrt(200.0 / ((close->mass > 10) ? close->mass : 10));
		VectorCopy(close->s.origin, at);
		T_Damage(close, ent, ent, way, at, vec3_origin, 4, 0, DAMAGE_RADIUS, MOD_UNKNOWN);

		if (close->inuse && (close->movetype != MOVETYPE_NONE) && !(close->flags & FL_NO_KNOCKBACK))
		{
			VectorMA(close->velocity, 2 * push, way, close->velocity);
			close->velocity[2] += 120;
			close->groundentity = NULL;
		}
	}

	/* (the ring itself, as far as it reaches) */
	for (i = 0; i < 16; i++)
	{
		spark = G_Spawn();
		spark->classname = "ring";
		spark->movetype = MOVETYPE_NOCLIP;
		spark->solid = SOLID_NOT;
		VectorCopy(ent->s.origin, spark->s.origin);
		VectorSet(spark->velocity, (float)cos(i * M_PI / 8) * RING_RADIUS / 0.4f,
				(float)sin(i * M_PI / 8) * RING_RADIUS / 0.4f, 0);
		spark->s.modelindex = gi.modelindex("sprites/fx/haloblue.sp2");
		spark->s.renderfx = RF_TRANSLUCENT;
		spark->think = G_FreeEdict;
		spark->nextthink = level.time + 0.4f;
		gi.linkentity(spark);
	}

	gi.sound(ent, CHAN_VOICE, gi.soundindex("weapons/reflect.wav"), 1, ATTN_NORM, 0);
}

/* ---------------------------------------------------- lightning shield */

void
H2_ShieldThink(edict_t *self)
{
	edict_t *owner, *other = NULL;
	vec3_t from, to, way;
	int i, struck = 0;

	if (!self)
	{
		return;
	}

	owner = self->owner;

	if (!owner || !owner->inuse || (owner->health <= 0) || (level.time >= self->timestamp))
	{
		G_FreeEdict(self);
		return;
	}

	VectorCopy(owner->s.origin, self->s.origin);
	gi.linkentity(self);
	self->nextthink = level.time + FRAMETIME;

	while ((other = findradius(other, owner->s.origin, SHIELD_RADIUS)) != NULL)
	{
		/* (not all of them, nor each time) */
		if (!H2_Harms(owner, other) || !CanDamage(other, owner) ||
			((randk() & 0x7fff) % (struck ? 3 : 2)))
		{
			continue;
		}

		VectorSubtract(other->s.origin, owner->s.origin, way);
		VectorNormalize(way);
		H2_Bolt(owner->s.origin, other->s.origin, BOLT_BLUE, 6, 0.2f);
		T_Damage(other, self, owner, way, other->s.origin, vec3_origin,
				15 + (randk() & 0x7fff) % 6, 0, DAMAGE_ENERGY, MOD_UNKNOWN);
		struck++;
	}

	if (struck)
	{
		gi.sound(self, CHAN_WEAPON, gi.soundindex("weapons/shieldattack.wav"), 1, ATTN_NORM, 0);
	}

	/* (what plays about him) */
	for (i = 0; i < 2; i++)
	{
		VectorSet(from, crandom() * 24, crandom() * 24, crandom() * 30);
		VectorSet(to, crandom() * 24, crandom() * 24, crandom() * 30);
		VectorAdd(from, owner->s.origin, from);
		VectorAdd(to, owner->s.origin, to);
		H2_Bolt(from, to, BOLT_BLUE, 2, 2 * FRAMETIME);
	}
}

static void
H2_CastShield(edict_t *ent)
{
	edict_t *shield = H2_Own(ent, "lightning_shield", NULL);

	if (!shield)
	{
		shield = G_Spawn();
		shield->classname = "lightning_shield";
		shield->owner = ent;
		shield->movetype = MOVETYPE_NONE;
		shield->solid = SOLID_NOT;
		shield->s.sound = gi.soundindex("weapons/shieldidle.wav");
		shield->think = H2_ShieldThink;
		shield->nextthink = level.time + FRAMETIME;
	}

	VectorCopy(ent->s.origin, shield->s.origin);
	shield->timestamp = level.time + SHIELD_TIME;
	gi.linkentity(shield);
	gi.sound(ent, CHAN_WEAPON, gi.soundindex("weapons/shield.wav"), 1, ATTN_NORM, 0);
}

/* -------------------------------------------------------- meteor swarm */

void
H2_MeteorTouch(edict_t *self, edict_t *other, cplane_t *plane, csurface_t *surf)
{
	edict_t *owner;

	if (!self || !other || (other == self->owner))
	{
		return;
	}

	if (surf && (surf->flags & SURF_SKY))
	{
		G_FreeEdict(self);
		return;
	}

	owner = self->owner ? self->owner : self;

	if (other->takedamage)
	{
		T_Damage(other, self, owner, self->velocity, self->s.origin,
				plane ? plane->normal : vec3_origin, 35 + (randk() & 0x7fff) % 6, 20, 0, MOD_UNKNOWN);
	}

	H2_Burst(self->s.origin, "sprites/fx/redexpl.sp2", 6, "weapons/meteorbarrierimpact.wav");
	G_FreeEdict(self);
}

/* About him until it sees somebody to go for, and then after that one. */
void
H2_MeteorThink(edict_t *self)
{
	edict_t *owner, *other = NULL;
	vec3_t way;
	float angle;

	if (!self)
	{
		return;
	}

	owner = self->owner;

	if (!owner || !owner->inuse || (owner->health <= 0) || (level.time >= self->timestamp))
	{
		H2_Burst(self->s.origin, "sprites/fx/redexpl.sp2", 6, NULL);
		G_FreeEdict(self);
		return;
	}

	self->nextthink = level.time + FRAMETIME;

	if (self->enemy)
	{
		/* (he it was after is dead: on as it was) */
		if (H2_Harms(owner, self->enemy))
		{
			VectorSubtract(self->enemy->s.origin, self->s.origin, way);
			VectorNormalize(way);
			VectorScale(way, METEOR_SPEED, self->velocity);
		}

		return;
	}

	angle = level.time * 2.6f + self->count * (float)(M_PI / 2);
	VectorSet(way, (float)cos(angle) * 32, (float)sin(angle) * 32, 14 + (float)sin(angle * 2) * 8);
	VectorAdd(owner->s.origin, way, self->s.origin);
	gi.linkentity(self);

	if ((randk() & 0x7fff) % 12)
	{
		return;
	}

	while ((other = findradius(other, owner->s.origin, METEOR_SIGHT)) != NULL)
	{
		if (H2_Harms(owner, other) && visible(self, other))
		{
			self->enemy = other;
			self->movetype = MOVETYPE_FLYMISSILE;
			self->solid = SOLID_BBOX;
			self->clipmask = MASK_SHOT;
			self->touch = H2_MeteorTouch;
			self->timestamp = level.time + 5;
			gi.sound(self, CHAN_BODY, gi.soundindex("weapons/meteorbarrierseek.wav"), 1, ATTN_NORM, 0);
			gi.linkentity(self);
			break;
		}
	}
}

/* (as many as are gone of the four) */
static qboolean
H2_CastMeteors(edict_t *ent)
{
	edict_t *meteor = NULL;
	int i, have = 0;

	while ((meteor = H2_Own(ent, "meteor", meteor)) != NULL)
	{
		if (!meteor->enemy)
		{
			have |= 1 << (meteor->count & (METEORS - 1));
		}
	}

	if (have == (1 << METEORS) - 1)
	{
		return false;
	}

	for (i = 0; i < METEORS; i++)
	{
		if (have & (1 << i))
		{
			continue;
		}

		meteor = G_Spawn();
		meteor->classname = "meteor";
		meteor->owner = ent;
		meteor->count = i;
		meteor->movetype = MOVETYPE_NONE;
		meteor->solid = SOLID_NOT;
		meteor->svflags = SVF_DEADMONSTER;
		VectorSet(meteor->mins, -4, -4, -4);
		VectorSet(meteor->maxs, 4, 4, 4);
		VectorSet(meteor->avelocity, 100, 200, 0);
		VectorCopy(ent->s.origin, meteor->s.origin);
		meteor->s.modelindex = gi.modelindex("models/spells/meteorbarrier/tris.fm");
		meteor->s.effects = EF_ROCKET;
		meteor->s.renderfx = RF_FULLBRIGHT;
		meteor->s.sound = gi.soundindex("weapons/meteorbarrierambient.wav");
		meteor->timestamp = level.time + 60;
		meteor->think = H2_MeteorThink;
		meteor->nextthink = level.time + FRAMETIME;
		gi.linkentity(meteor);
	}

	gi.sound(ent, CHAN_WEAPON, gi.soundindex("weapons/meteorbarriercast.wav"), 1, ATTN_NORM, 0);
	return true;
}

/* ----------------------------------------------------------- teleport */

/* Away: to where he came into the level, or where a deathmatch puts him. */
static void
H2_CastTeleport(edict_t *ent)
{
	vec3_t to, angles;
	int i;

	gi.WriteByte(svc_temp_entity);
	gi.WriteByte(TE_BOSSTPORT);
	gi.WritePosition(ent->s.origin);
	gi.multicast(ent->s.origin, MULTICAST_PVS);

	H2_LeaveRope(ent);
	SelectSpawnPoint(ent, to, angles);
	gi.unlinkentity(ent);
	VectorCopy(to, ent->s.origin);
	VectorCopy(to, ent->s.old_origin);
	ent->s.origin[2] += 10;
	VectorClear(ent->velocity);
	ent->groundentity = NULL;
	ent->client->ps.pmove.pm_time = 160 >> 3;
	ent->client->ps.pmove.pm_flags |= PMF_TIME_TELEPORT;
	ent->s.event = EV_PLAYER_TELEPORT;

	for (i = 0; i < 3; i++)
	{
		ent->client->ps.pmove.delta_angles[i] = ANGLE2SHORT(angles[i] - ent->client->resp.cmd_angles[i]);
	}

	VectorClear(ent->s.angles);
	VectorCopy(angles, ent->client->ps.viewangles);
	VectorCopy(angles, ent->client->v_angle);
	KillBox(ent);
	gi.linkentity(ent);
	gi.sound(ent, CHAN_VOICE, gi.soundindex("weapons/teleport.wav"), 1, ATTN_NORM, 0);
}

/* --------------------------------------------------------- morph ovum */

/*
 * Whom an egg struck is out of the world while a chicken is there for
 * him: this is with both, and gives him back when the time is up. A
 * chicken killed is he killed.
 */
void
H2_MorphThink(edict_t *self)
{
	edict_t *bird, *was;
	vec3_t at;
	trace_t tr;
	int i;

	if (!self)
	{
		return;
	}

	bird = self->enemy;
	was = self->target_ent;

	if (!was || !was->inuse)
	{
		G_FreeEdict(self);
		return;
	}

	self->nextthink = level.time + FRAMETIME;

	if (!bird || !bird->inuse || (bird->health <= 0))
	{
		was->enemy = self->owner ? self->owner : was;
		monster_death_use(was);

		/* (it may have done away with itself) */
		if (was->inuse)
		{
			G_FreeEdict(was);
		}

		G_FreeEdict(self);
		return;
	}

	if (level.time < self->timestamp)
	{
		return;
	}

	/* (the chicken's feet are where his will be, or beside them, or where
	 * he was: he needs the room) */
	for (i = 0; i < 6; i++)
	{
		if (i == 5)
		{
			VectorCopy(self->s.origin, at);
		}
		else
		{
			VectorCopy(bird->s.origin, at);
			at[0] += (i == 1) ? 48 : (i == 2) ? -48 : 0;
			at[1] += (i == 3) ? 48 : (i == 4) ? -48 : 0;
			at[2] += bird->mins[2] - was->mins[2] + 1;
			tr = gi.trace(bird->s.origin, NULL, NULL, at, bird, MASK_SOLID);

			if (tr.fraction < 1)
			{
				continue;
			}
		}

		tr = gi.trace(at, was->mins, was->maxs, at, bird, MASK_MONSTERSOLID);

		if (!tr.startsolid)
		{
			break;
		}
	}

	if (i == 6)
	{
		return;
	}

	VectorCopy(at, was->s.origin);
	VectorCopy(at, was->s.old_origin);
	G_FreeEdict(bird);
	was->svflags &= ~SVF_NOCLIENT;
	was->solid = SOLID_BBOX;
	was->takedamage = DAMAGE_AIM;
	was->movetype = MOVETYPE_STEP;
	was->think = monster_think;
	was->nextthink = level.time + FRAMETIME;
	was->s.event = EV_PLAYER_TELEPORT;
	gi.linkentity(was);
	G_FreeEdict(self);
}

void
H2_EggTouch(edict_t *self, edict_t *other, cplane_t *plane /* unused */, csurface_t *surf)
{
	edict_t *bird, *keeper;

	if (!self || !other || (other == self->owner))
	{
		return;
	}

	if (surf && (surf->flags & SURF_SKY))
	{
		G_FreeEdict(self);
		return;
	}

	H2_Burst(self->s.origin, "sprites/fx/puff.sp2", 4, "monsters/chicken/bite1.wav");

	/* (a leader is not made a chicken, nor a chicken, nor who has not
	 * begun to think yet) */
	if ((other->svflags & SVF_MONSTER) && (other->health > 0) && !(other->flags & FL_NO_KNOCKBACK) &&
		(other->think == monster_think) && strcmp(other->classname, "monster_chicken"))
	{
		bird = G_Spawn();
		bird->classname = "monster_chicken";
		VectorCopy(other->s.origin, bird->s.origin);
		bird->s.origin[2] += other->mins[2] + 9;
		bird->s.angles[YAW] = other->s.angles[YAW];
		bird->owner = NULL;
		memset(&st, 0, sizeof(st));

		other->svflags |= SVF_NOCLIENT;
		other->solid = SOLID_NOT;
		other->takedamage = DAMAGE_NO;
		other->movetype = MOVETYPE_NONE;
		other->think = NULL;
		other->nextthink = 0;
		other->s.sound = 0;
		VectorClear(other->velocity);
		gi.linkentity(other);

		H2_SpawnMonster(bird);
		/* (it is not one more to be killed, but he) */
		level.total_monsters--;
		bird->s.event = EV_PLAYER_TELEPORT;

		keeper = G_Spawn();
		keeper->classname = "morphed";
		keeper->movetype = MOVETYPE_NONE;
		keeper->solid = SOLID_NOT;
		keeper->svflags = SVF_NOCLIENT;
		VectorCopy(other->s.origin, keeper->s.origin);
		keeper->owner = self->owner;
		keeper->enemy = bird;
		keeper->target_ent = other;
		keeper->timestamp = level.time + EGG_TIME;
		keeper->think = H2_MorphThink;
		keeper->nextthink = level.time + FRAMETIME;
		gi.sound(bird, CHAN_VOICE, gi.soundindex("weapons/teleport.wav"), 1, ATTN_NORM, 0);
	}

	G_FreeEdict(self);
}

/* (six, all about him) */
static void
H2_CastEggs(edict_t *ent)
{
	edict_t *egg;
	vec3_t angles;
	int i;

	for (i = 0; i < EGGS; i++)
	{
		egg = G_Spawn();
		egg->classname = "ovum";
		egg->owner = ent;
		egg->movetype = MOVETYPE_FLYMISSILE;
		egg->solid = SOLID_BBOX;
		egg->clipmask = MASK_SHOT;
		egg->svflags = SVF_DEADMONSTER;
		VectorCopy(ent->s.origin, egg->s.origin);
		VectorSet(angles, 0, ent->client->v_angle[YAW] + i * (360 / EGGS), 0);
		AngleVectors(angles, egg->velocity, NULL, NULL);
		VectorScale(egg->velocity, EGG_SPEED, egg->velocity);
		VectorSet(egg->avelocity, 0, 300, 200);
		egg->s.modelindex = gi.modelindex("models/objects/eggs/chickenegg/tris.fm");
		egg->s.renderfx = RF_FULLBRIGHT;
		egg->touch = H2_EggTouch;
		egg->think = G_FreeEdict;
		egg->nextthink = level.time + 3;
		gi.linkentity(egg);
	}

	gi.sound(ent, CHAN_WEAPON, gi.soundindex("weapons/ovumfire.wav"), 1, ATTN_NORM, 0);
}

/* ------------------------------------------------------------- casting */

/* An item's use: the spell it is, if there is mana for it. */
void
H2_UseSpell(edict_t *ent, gitem_t *item)
{
	int *mana;

	if (!ent || !ent->client || !item || (ent->health <= 0) || H2_Held(ent) || level.intermissiontime)
	{
		return;
	}

	mana = &ent->client->pers.inventory[ITEM_INDEX(FindItem("Defensive mana"))];

	if ((*mana < item->quantity) && !((int)dmflags->value & DF_INFINITE_AMMO))
	{
		gi.sound(ent, CHAN_VOICE, gi.soundindex("corvus/nomana.wav"), 1, ATTN_NORM, 0);
		return;
	}

	if (strstr(item->classname, "ringofrepulsion"))
	{
		H2_CastRing(ent);
	}
	else if (strstr(item->classname, "_shield"))
	{
		H2_CastShield(ent);
	}
	else if (strstr(item->classname, "meteorbarrier"))
	{
		/* (they are all there: nothing is paid) */
		if (!H2_CastMeteors(ent))
		{
			return;
		}
	}
	else if (strstr(item->classname, "teleport"))
	{
		H2_CastTeleport(ent);
	}
	else if (strstr(item->classname, "polymorph"))
	{
		H2_CastEggs(ent);
	}
	else
	{
		/* the Tome of Power: twice the harm, for a while (T_Damage) */
		ent->client->quad_framenum = level.framenum + TOME_TIME * 10;
		gi.sound(ent, CHAN_ITEM, gi.soundindex("items/shrine5.wav"), 1, ATTN_NORM, 0);
	}

	if (!((int)dmflags->value & DF_INFINITE_AMMO))
	{
		*mana -= item->quantity;
	}
}

/* (asked for when a spell is there to be had, and by who has it) */
void
H2_DefensePrecache(void)
{
	static const char *sounds[] = {
		"weapons/reflect.wav", "weapons/shield.wav", "weapons/shieldidle.wav", "weapons/shieldattack.wav",
		"weapons/meteorbarriercast.wav", "weapons/meteorbarrierambient.wav", "weapons/meteorbarrierseek.wav",
		"weapons/meteorbarrierimpact.wav", "weapons/teleport.wav", "weapons/ovumfire.wav",
		"monsters/chicken/bite1.wav", "items/shrine5.wav"
	};
	int i;

	for (i = 0; i < (int)(sizeof(sounds) / sizeof(sounds[0])); i++)
	{
		gi.soundindex((char *)sounds[i]);
	}

	gi.modelindex("models/spells/meteorbarrier/tris.fm");
	gi.modelindex("models/objects/eggs/chickenegg/tris.fm");
	gi.modelindex("sprites/fx/haloblue.sp2");
	gi.modelindex("sprites/fx/redexpl.sp2");
	gi.modelindex("sprites/fx/puff.sp2");
	H2_PrecacheKind("monster_chicken");
}
