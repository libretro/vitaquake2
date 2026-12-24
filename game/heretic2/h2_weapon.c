/*
 * Heretic II in the base game's module: Corvus's weapons and his
 * offensive spells.
 *
 * What he holds is part of his own model (R_FlexNodes): the entity's
 * second model is his hands with one weapon or none in them, posed by the
 * same frame as he is. A weapon is fired by a pose of the whole of him,
 * over the frames below, and does what it does at one of them.
 */

#include "../header/local.h"

extern void ChangeWeapon(edict_t *ent);
extern gitem_t itemlist[];

/* What is in his hands: the numbers of the models H2_WeaponModels asks
 * for, in their order. */
#define HOLDS_NOTHING 1
#define HOLDS_STAFF 2
#define HOLDS_HELLSTAFF 3
#define HOLDS_BOW 4

void
H2_WeaponModels(void)
{
	gi.modelindex("#w_h2hands.md2");
	gi.modelindex("#w_h2staff.md2");
	gi.modelindex("#w_h2hell.md2");
	gi.modelindex("#w_h2bow.md2");
	gi.modelindex("players/male/a_h2armor.md2");
}

/* --------------------------------------------------------------- aim */

/*
 * Where a shot starts, and which way it goes: to what is in the middle
 * of the picture. The player is seen from behind and above, so that is
 * not straight ahead of the hands.
 */
static void
H2_Aim(edict_t *ent, vec3_t start, vec3_t dir)
{
	vec3_t forward, right, eye, end;
	trace_t tr;

	AngleVectors(ent->client->v_angle, forward, right, NULL);

	VectorCopy(ent->s.origin, eye);
	eye[2] += 34;
	VectorMA(eye, 8192, forward, end);
	tr = gi.trace(eye, NULL, NULL, end, ent, MASK_SHOT);

	VectorCopy(ent->s.origin, start);
	start[2] += ent->viewheight - 10;
	VectorMA(start, 14, forward, start);
	VectorMA(start, 4, right, start);

	/* (what is nearer than the hands reach is what they are at) */
	if (tr.fraction * 8192 < 40)
	{
		VectorCopy(forward, dir);
		return;
	}

	VectorSubtract(tr.endpos, start, dir);
	VectorNormalize(dir);
}

/* ------------------------------------------------------------ effects */

/* (a sprite played once where something ends) */
void
H2_BurstThink(edict_t *self)
{
	if (!self)
	{
		return;
	}

	if (++self->s.frame >= self->count)
	{
		G_FreeEdict(self);
		return;
	}

	self->nextthink = level.time + FRAMETIME;
}

void
H2_Burst(vec3_t at, const char *sprite, int frames, const char *noise)
{
	edict_t *burst = G_Spawn();

	burst->classname = "burst";
	VectorCopy(at, burst->s.origin);
	burst->s.modelindex = gi.modelindex((char *)sprite);
	burst->s.renderfx = RF_TRANSLUCENT;
	burst->movetype = MOVETYPE_NONE;
	burst->solid = SOLID_NOT;
	burst->count = frames;
	burst->think = H2_BurstThink;
	burst->nextthink = level.time + FRAMETIME;
	gi.linkentity(burst);

	if (noise)
	{
		gi.sound(burst, CHAN_AUTO, gi.soundindex((char *)noise), 1, ATTN_NORM, 0);
	}
}

/* ------------------------------------------------------------- shots */

typedef struct
{
	const char *classname;
	const char *model;
	int effects, renderfx;
	float speed, life;
	short damage, more;	/* (at least, and as much again at random) */
	short splash, radius;	/* (to what is around it) */
	const char *burst;
	short frames;
	const char *noise;
} h2_shot_t;

static const h2_shot_t h2_shots[] = {
	{ "flying_fist", "sprites/fx/fire.sp2", EF_ANIM_ALLFAST | EF_BLASTER, RF_TRANSLUCENT,
		1000, 3, 20, 5, 0, 0, "sprites/fx/redexpl.sp2", 6, "weapons/flyingfistimpact.wav" },
	{ "thunder_blast", "sprites/fx/bluestreak.sp2", EF_ANIM_ALLFAST | EF_BLUEHYPERBLASTER, RF_TRANSLUCENT,
		1500, 3, 30, 10, 20, 48, "sprites/fx/haloblue.sp2", 3, "weapons/magicmissilehit.wav" },
	{ "hellorb", "sprites/fx/halored.sp2", 0, RF_TRANSLUCENT,
		1000, 3, 7, 3, 0, 0, "sprites/fx/halored.sp2", 1, "weapons/hellhit.wav" },
	{ "sphere", "models/spells/sphere/tris.fm", EF_BLUEHYPERBLASTER, RF_FULLBRIGHT,
		600, 6, 100, 0, 100, 120, "sprites/fx/haloblue.sp2", 4, "weapons/sphereimpact.wav" },
	{ "storm_arrow", "models/spells/redrainarrow/tris.fm", EF_GIB, RF_FULLBRIGHT,
		1000, 6, 35, 10, 0, 0, NULL, 0, "weapons/redrainhit.wav" },
	{ "phoenix_arrow", "models/spells/phoenixarrow/tris.fm", EF_ROCKET, RF_FULLBRIGHT,
		640, 8, 175, 0, 175, 128, "sprites/fx/redexpl.sp2", 12, "weapons/phoenixhit.wav" },
	/* (the monsters') */
	{ "elf_spell", "sprites/fx/fire.sp2", EF_ANIM_ALLFAST, RF_TRANSLUCENT,
		500, 4, 4, 4, 0, 0, "sprites/fx/redexpl.sp2", 4, "monsters/plagueelf/spellhit.wav" },
	{ "guard_spell", "sprites/fx/haloblue.sp2", 0, RF_TRANSLUCENT,
		600, 4, 5, 5, 0, 0, "sprites/fx/haloblue.sp2", 2, "monsters/plagueelf/spell2hit.wav" },
	{ "arrow", "models/objects/projectiles/sitharrow/tris.fm", 0, RF_FULLBRIGHT,
		750, 4, 6, 2, 0, 0, NULL, 0, "weapons/ssithraarrowimpact.wav" },
	{ "spoo", "sprites/fx/halogreen.sp2", 0, RF_TRANSLUCENT,
		450, 4, 4, 4, 0, 0, "sprites/fx/halogreen.sp2", 2, "monsters/beetle/spoo_hit.wav" },
	{ "insect_spell", "sprites/fx/halo.sp2", EF_ANIM_ALLFAST, RF_TRANSLUCENT,
		700, 4, 8, 6, 0, 0, "sprites/fx/halo.sp2", 3, "weapons/magicmissilehit.wav" },
	{ "dagger", "models/objects/projectiles/assasinknife/tris.fm", 0, RF_FULLBRIGHT,
		500, 4, 7, 6, 0, 0, NULL, 0, "monsters/assassin/daghitw.wav" },
	{ "seraph_spell", "sprites/fx/haloblue.sp2", EF_BLUEHYPERBLASTER, RF_TRANSLUCENT,
		600, 4, 10, 6, 0, 0, "sprites/fx/haloblue.sp2", 3, "monsters/seraph/guard/spellhit.wav" },
	{ "gas_bomb", "models/monsters/spreader/bomb/tris.fm", 0, 0,
		450, 4, 0, 0, 14, 110, "sprites/fx/puff.sp2", 5, "monsters/spreader/gasbomb.wav" },
	/* (the leaders') */
	{ "mutant_arrow", "models/objects/exarrow/tris.fm", EF_BLASTER, RF_FULLBRIGHT,
		600, 5, 8, 8, 14, 128, "sprites/fx/redexpl.sp2", 8, "weapons/flyingfistimpact.wav" },
	{ "lord_star", "sprites/fx/bluestar.sp2", EF_BLUEHYPERBLASTER, RF_TRANSLUCENT,
		750, 4, 8, 4, 0, 0, "sprites/fx/haloblue.sp2", 4, "monsters/elflord/impact.wav" },
	{ "lord_sphere", "models/spells/sphere/tris.fm", EF_BLUEHYPERBLASTER, RF_FULLBRIGHT,
		600, 6, 30, 10, 40, 100, "sprites/fx/haloblue.sp2", 4, "weapons/sphereimpact.wav" },
	{ "priestess_ball", "sprites/fx/hpproj1_1.sp2", 0, RF_TRANSLUCENT,
		550, 4, 4, 4, 0, 0, "sprites/fx/hp_halo.sp2", 3, "monsters/highpriestess/ballhit.wav" },
	{ "priestess_homing", "sprites/fx/hpproj1_2.sp2", EF_BLUEHYPERBLASTER, RF_TRANSLUCENT,
		400, 4, 6, 4, 0, 0, "sprites/fx/hp_halo.sp2", 3, "monsters/highpriestess/homhit.wav" },
	{ "priestess_bug", "sprites/fx/hp_light.sp2", 0, RF_TRANSLUCENT,
		450, 4, 4, 4, 0, 0, "sprites/fx/hp_halo.sp2", 3, "monsters/highpriestess/bughit.wav" },
	{ "mork_beam", "sprites/fx/morc_halo.sp2", EF_BLUEHYPERBLASTER, RF_TRANSLUCENT,
		1250, 3, 10, 10, 0, 0, "sprites/fx/morc_halo.sp2", 3, "monsters/seraph/guard/spellhit.wav" },
	{ "mork_homing", "sprites/fx/halogreen.sp2", EF_GREENGIB, RF_TRANSLUCENT,
		350, 8, 5, 5, 0, 0, "sprites/fx/halogreen.sp2", 3, "monsters/mork/homehit.wav" },
	{ "mork_missile", "sprites/fx/morc_halo.sp2", EF_BFG, RF_TRANSLUCENT,
		600, 5, 40, 0, 20, 96, "sprites/fx/redexpl.sp2", 8, "monsters/mork/ppexplode.wav" }
};

/*
 * Storm arrows bring rain down where they land: for eight seconds, what
 * stands in it is hurt four times a second.
 */
void
H2_RainThink(edict_t *self)
{
	edict_t *other = NULL;
	vec3_t drop, foot;
	trace_t tr;
	int i;

	if (!self)
	{
		return;
	}

	if (level.time >= self->timestamp)
	{
		G_FreeEdict(self);
		return;
	}

	for (i = 0; i < 3; i++)
	{
		VectorCopy(self->s.origin, drop);
		drop[0] += crandom() * 60;
		drop[1] += crandom() * 60;
		VectorCopy(drop, foot);
		foot[2] -= 512;
		tr = gi.trace(drop, NULL, NULL, foot, self, MASK_SOLID);
		gi.WriteByte(svc_temp_entity);
		gi.WriteByte(TE_LASER_SPARKS);
		gi.WriteByte(6);
		gi.WritePosition(tr.endpos);
		gi.WriteDir(tv(0, 0, 1));
		gi.WriteByte(0xb4);	/* (red) */
		gi.multicast(tr.endpos, MULTICAST_PVS);
	}

	if ((level.time >= self->touch_debounce_time) && self->owner)
	{
		self->touch_debounce_time = level.time + 0.25;

		while ((other = findradius(other, self->s.origin, 512)) != NULL)
		{
			if (!other->takedamage || (other == self->owner) ||
				(other->absmin[0] > self->s.origin[0] + 60) || (other->absmax[0] < self->s.origin[0] - 60) ||
				(other->absmin[1] > self->s.origin[1] + 60) || (other->absmax[1] < self->s.origin[1] - 60) ||
				(other->absmin[2] > self->s.origin[2]) || !CanDamage(other, self))
			{
				continue;
			}

			T_Damage(other, self, self->owner, vec3_origin, other->s.origin,
					vec3_origin, 10, 0, 0, MOD_UNKNOWN);
		}
	}

	self->nextthink = level.time + FRAMETIME;
}

static void
H2_Rain(edict_t *owner, vec3_t at)
{
	edict_t *rain = G_Spawn();
	vec3_t up;
	trace_t tr;

	rain->classname = "storm";
	VectorCopy(at, up);
	up[2] += 160;
	tr = gi.trace(at, NULL, NULL, up, owner, MASK_SOLID);

	if (tr.startsolid)
	{
		VectorCopy(at, rain->s.origin);
	}
	else
	{
		VectorCopy(tr.endpos, rain->s.origin);
	}

	rain->owner = owner;
	rain->movetype = MOVETYPE_NONE;
	rain->solid = SOLID_NOT;
	rain->s.sound = gi.soundindex("weapons/redrainfall.wav");
	rain->timestamp = level.time + 8;
	rain->think = H2_RainThink;
	rain->nextthink = level.time + FRAMETIME;
	gi.linkentity(rain);
}

/* (some shots follow whom they were meant for, none too sharply) */
void
H2_ShotHome(edict_t *self)
{
	vec3_t way, to;
	float speed;

	if (!self || (level.time >= self->timestamp))
	{
		G_FreeEdict(self);
		return;
	}

	self->nextthink = level.time + FRAMETIME;

	if (!self->enemy || !self->enemy->inuse || (self->enemy->health <= 0))
	{
		return;
	}

	speed = VectorLength(self->velocity);
	VectorCopy(self->velocity, way);
	VectorNormalize(way);
	VectorSubtract(self->enemy->s.origin, self->s.origin, to);
	VectorNormalize(to);
	VectorMA(way, 0.22f, to, way);
	VectorNormalize(way);
	VectorScale(way, speed, self->velocity);
	vectoangles(way, self->s.angles);
}

void
H2_ShotTouch(edict_t *self, edict_t *other, cplane_t *plane, csurface_t *surf)
{
	const h2_shot_t *shot;
	edict_t *owner;
	vec3_t at;
	int damage;

	/* (a table of kinds, and a saved game says which) */
	if (!self || !other || (other == self->owner) || (self->style < 0) ||
		(self->style >= (int)(sizeof(h2_shots) / sizeof(h2_shots[0]))))
	{
		return;
	}

	if (surf && (surf->flags & SURF_SKY))
	{
		G_FreeEdict(self);
		return;
	}

	shot = &h2_shots[self->style];
	owner = self->owner ? self->owner : self;

	/* (back where it came from, and his who sent it back) */
	if (other->client && (H2_REFLECT_TIME(other) > level.time))
	{
		VectorNegate(self->velocity, self->velocity);
		vectoangles(self->velocity, self->s.angles);
		self->owner = other;
		gi.sound(other, CHAN_ITEM, gi.soundindex("weapons/reflect.wav"), 1, ATTN_NORM, 0);
		gi.linkentity(self);
		return;
	}

	if (other->takedamage && shot->damage)
	{
		damage = shot->damage + (shot->more ? (randk() & 0x7fff) % (shot->more + 1) : 0);
		T_Damage(other, self, owner, self->velocity, self->s.origin,
				plane ? plane->normal : vec3_origin, damage, damage, 0, MOD_UNKNOWN);
	}

	if (shot->splash)
	{
		T_RadiusDamage(self, owner, shot->splash, other, shot->radius, MOD_UNKNOWN);
	}

	/* (a little out of what it struck) */
	VectorCopy(self->s.origin, at);

	if (plane)
	{
		VectorMA(at, 6, plane->normal, at);
	}

	if (shot->burst)
	{
		H2_Burst(at, shot->burst, shot->frames, shot->noise);
	}
	else if (shot->noise)
	{
		gi.positioned_sound(at, self, CHAN_AUTO, gi.soundindex((char *)shot->noise), 1, ATTN_NORM, 0);
	}

	if (self->style == SHOT_STORM)
	{
		H2_Rain(owner, at);
	}

	G_FreeEdict(self);
}

void
H2_PrecacheShot(int kind)
{
	const h2_shot_t *shot = &h2_shots[kind];

	gi.modelindex((char *)shot->model);

	if (shot->burst)
	{
		gi.modelindex((char *)shot->burst);
	}

	gi.soundindex((char *)shot->noise);
}

void
H2_Shoot(edict_t *ent, int kind, vec3_t start, vec3_t dir)
{
	const h2_shot_t *shot = &h2_shots[kind];
	edict_t *bolt;
	trace_t tr;

	bolt = G_Spawn();
	bolt->classname = (char *)shot->classname;
	bolt->svflags = SVF_DEADMONSTER; /* (the client does not run into it) */
	VectorCopy(start, bolt->s.origin);
	VectorCopy(start, bolt->s.old_origin);
	vectoangles(dir, bolt->s.angles);
	VectorScale(dir, shot->speed, bolt->velocity);
	bolt->movetype = MOVETYPE_FLYMISSILE;
	bolt->clipmask = MASK_SHOT;
	bolt->solid = SOLID_BBOX;
	bolt->s.modelindex = gi.modelindex((char *)shot->model);
	bolt->s.effects = shot->effects;
	bolt->s.renderfx = shot->renderfx | RF_NOSHADOW;
	bolt->style = kind;
	bolt->owner = ent;
	bolt->touch = H2_ShotTouch;
	bolt->think = G_FreeEdict;
	bolt->nextthink = level.time + shot->life;

	if ((kind == SHOT_HPHOMING) || (kind == SHOT_HPBUG) || (kind == SHOT_MHOMING))
	{
		bolt->enemy = ent->enemy;
		bolt->timestamp = bolt->nextthink;
		bolt->think = H2_ShotHome;
		bolt->nextthink = level.time + 3 * FRAMETIME;
	}

	/* (translucent and nothing else, or it is not drawn so) */
	if (shot->renderfx == RF_TRANSLUCENT)
	{
		bolt->s.renderfx = RF_TRANSLUCENT;
	}

	gi.linkentity(bolt);

	/* (a wall between the player and his hands) */
	tr = gi.trace(ent->s.origin, NULL, NULL, bolt->s.origin, bolt, MASK_SHOT);

	if ((tr.fraction < 1.0) && (tr.ent != ent))
	{
		VectorCopy(tr.endpos, bolt->s.origin);
		bolt->touch(bolt, tr.ent, &tr.plane, tr.surface);
	}
}

static void
H2_FireShot(edict_t *ent, int kind, const char *noise)
{
	vec3_t start, dir;

	H2_Aim(ent, start, dir);
	H2_Shoot(ent, kind, start, dir);
	gi.sound(ent, CHAN_WEAPON, gi.soundindex((char *)noise), 1, ATTN_NORM, 0);
	PlayerNoise(ent, start, PNOISE_WEAPON);
}

/* ------------------------------------------------------- each weapon */

static void
H2_FireStaff(edict_t *ent)
{
	vec3_t forward, start, end, mins, maxs;
	trace_t tr;
	int strength;

	AngleVectors(ent->client->v_angle, forward, NULL, NULL);
	VectorCopy(ent->s.origin, start);
	start[2] += ent->viewheight - 12;
	VectorMA(start, 72, forward, end);

	/* (whoever is before him, from his feet to his head: a rat is no
	   higher than his knee) */
	VectorSet(mins, -12, -12, -22 - (ent->viewheight - 12));
	VectorSet(maxs, 12, 12, 16);
	tr = gi.trace(start, mins, maxs, end, ent, CONTENTS_MONSTER);

	if ((tr.fraction == 1.0) || !tr.ent || !tr.ent->takedamage || !CanDamage(tr.ent, ent))
	{
		VectorSet(mins, -10, -10, -10);
		VectorSet(maxs, 10, 10, 10);
		tr = gi.trace(start, mins, maxs, end, ent, MASK_SHOT);

		if (tr.fraction == 1.0)
		{
			return;
		}
	}

	if (tr.ent && tr.ent->takedamage)
	{
		/* (each blade shrine has made it stronger) */
		strength = ent->client->pers.inventory[ITEM_INDEX(ent->client->pers.weapon)];
		strength = (strength < 1) ? 1 : ((strength > 3) ? 3 : strength);
		T_Damage(tr.ent, ent, ent, forward, tr.endpos, tr.plane.normal,
				15 * strength + (randk() & 0x7fff) % 11, 60, 0, MOD_HIT);
		gi.sound(ent, CHAN_WEAPON, gi.soundindex("weapons/staffhit.wav"), 1, ATTN_NORM, 0);
	}
	else
	{
		gi.WriteByte(svc_temp_entity);
		gi.WriteByte(TE_SPARKS);
		gi.WritePosition(tr.endpos);
		gi.WriteDir(tr.plane.normal);
		gi.multicast(tr.endpos, MULTICAST_PVS);
		gi.sound(ent, CHAN_WEAPON, gi.soundindex("weapons/staffhitwall.wav"), 1, ATTN_NORM, 0);
	}

	PlayerNoise(ent, start, PNOISE_WEAPON);
}

static void
H2_FireFist(edict_t *ent)
{
	H2_FireShot(ent, SHOT_FIST, "weapons/flyingfistcast.wav");
}

static void
H2_FireHellstaff(edict_t *ent)
{
	H2_FireShot(ent, SHOT_HELLORB, "weapons/hellfire.wav");
}

static void
H2_FireSphere(edict_t *ent)
{
	H2_FireShot(ent, SHOT_SPHERE, "weapons/spherefire.wav");
}

static void
H2_FireStorm(edict_t *ent)
{
	H2_FireShot(ent, SHOT_STORM, "weapons/redrainfire.wav");
}

static void
H2_FirePhoenix(edict_t *ent)
{
	H2_FireShot(ent, SHOT_PHOENIX, "weapons/phoenixfire.wav");
}

/* (three at once, side by side) */
static void
H2_FireThunder(edict_t *ent)
{
	vec3_t start, dir, right, way;
	int i;

	H2_Aim(ent, start, dir);
	AngleVectors(ent->client->v_angle, NULL, right, NULL);

	for (i = -1; i <= 1; i++)
	{
		VectorMA(dir, i * 0.07f, right, way);
		VectorNormalize(way);
		H2_Shoot(ent, SHOT_THUNDER, start, way);
	}

	gi.sound(ent, CHAN_WEAPON, gi.soundindex("weapons/magicmissilespreadfire.wav"), 1, ATTN_NORM, 0);
	PlayerNoise(ent, start, PNOISE_WEAPON);
}

/* Iron doom: a ball that rolls through what it meets, for five seconds. */
void
H2_BallTouch(edict_t *self, edict_t *other, cplane_t *plane, csurface_t *surf /* unused */)
{
	if (!self || !other || (other == self->owner))
	{
		return;
	}

	if (other->takedamage)
	{
		if (level.time >= self->touch_debounce_time)
		{
			self->touch_debounce_time = level.time + 0.2;
			T_Damage(other, self, self->owner ? self->owner : self, self->velocity,
					self->s.origin, plane ? plane->normal : vec3_origin, 1000, 100, 0, MOD_UNKNOWN);
		}

		return;
	}

	if (level.time >= self->pain_debounce_time)
	{
		self->pain_debounce_time = level.time + 0.3;
		gi.sound(self, CHAN_VOICE, gi.soundindex("weapons/maceballbounce.wav"), 1, ATTN_NORM, 0);
	}
}

/* (it slows for nothing: what a bounce takes from its speed is given
 * back, along the way it goes then) */
void
H2_BallThink(edict_t *self)
{
	vec3_t way;
	float speed;

	if (!self)
	{
		return;
	}

	if (level.time >= self->timestamp)
	{
		H2_Burst(self->s.origin, "sprites/fx/redexpl.sp2", 12, "weapons/maceballdeath.wav");
		G_FreeEdict(self);
		return;
	}

	VectorSet(way, self->velocity[0], self->velocity[1], 0);
	speed = VectorNormalize(way);

	if (speed > 1)
	{
		self->velocity[0] = way[0] * 250;
		self->velocity[1] = way[1] * 250;
	}

	self->nextthink = level.time + FRAMETIME;
}

static void
H2_FireBall(edict_t *ent)
{
	vec3_t start, dir;
	edict_t *ball;

	H2_Aim(ent, start, dir);
	ball = G_Spawn();
	ball->classname = "iron_doom";
	VectorCopy(ent->s.origin, ball->s.origin);
	VectorScale(dir, 250, ball->velocity);
	ball->velocity[2] += 150;
	VectorSet(ball->avelocity, 300, 0, 0);
	VectorSet(ball->mins, -12, -12, -12);
	VectorSet(ball->maxs, 12, 12, 12);
	ball->svflags = SVF_DEADMONSTER;
	ball->movetype = MOVETYPE_BOUNCE;
	ball->clipmask = MASK_SHOT;
	ball->solid = SOLID_BBOX;
	ball->s.modelindex = gi.modelindex("models/spells/maceball/tris.fm");
	ball->owner = ent;
	ball->touch = H2_BallTouch;
	ball->think = H2_BallThink;
	ball->timestamp = level.time + 5;
	ball->nextthink = level.time + FRAMETIME;
	gi.linkentity(ball);
	gi.sound(ent, CHAN_WEAPON, gi.soundindex("weapons/maceballcast.wav"), 1, ATTN_NORM, 0);
	PlayerNoise(ent, start, PNOISE_WEAPON);
}

/* The firewall: flames side by side that run along the floor, and burn
 * what they pass, each once. */
void
H2_FlameThink(edict_t *self)
{
	edict_t *other = NULL;
	vec3_t next, down, mins, maxs;
	trace_t tr;

	if (!self)
	{
		return;
	}

	VectorSet(mins, -8, -8, 0);
	VectorSet(maxs, 8, 8, 16);
	VectorMA(self->s.origin, FRAMETIME, self->velocity, next);

	/* (up a step, along, and down to the floor again) */
	next[2] += 18;
	VectorCopy(self->s.origin, down);
	down[2] += 18;
	tr = gi.trace(down, mins, maxs, next, self, MASK_SOLID);

	if (tr.startsolid || (tr.fraction < 1.0) || (level.time >= self->timestamp))
	{
		G_FreeEdict(self);
		return;
	}

	VectorCopy(next, down);
	down[2] -= 18 + 32;
	tr = gi.trace(next, mins, maxs, down, self, MASK_SOLID);
	VectorCopy(tr.endpos, self->s.origin);
	gi.linkentity(self);

	while ((other = findradius(other, self->s.origin, 40)) != NULL)
	{
		if (!other->takedamage || (other == self->owner) || (other == self->enemy))
		{
			continue;
		}

		self->enemy = other;
		T_Damage(other, self, self->owner ? self->owner : self, self->velocity,
				other->s.origin, vec3_origin, 50 + (randk() & 0x7fff) % 26, 20, 0, MOD_UNKNOWN);
	}

	self->nextthink = level.time + FRAMETIME;
}

static void
H2_FireWall(edict_t *ent)
{
	vec3_t angles, forward, right, at, down, side;
	edict_t *flame;
	trace_t tr;
	int i;

	VectorSet(angles, 0, ent->client->v_angle[YAW], 0);
	AngleVectors(angles, forward, right, NULL);

	for (i = -2; i <= 2; i++)
	{
		VectorMA(ent->s.origin, 32, forward, at);
		VectorMA(at, i * 24, right, side);
		tr = gi.trace(ent->s.origin, NULL, NULL, side, ent, MASK_SOLID);

		if (tr.fraction < 1.0)
		{
			continue;
		}

		VectorCopy(side, down);
		down[2] -= 128;
		tr = gi.trace(side, NULL, NULL, down, ent, MASK_SOLID);

		flame = G_Spawn();
		flame->classname = "firewall";
		VectorCopy(tr.endpos, flame->s.origin);
		VectorScale(forward, 320, flame->velocity);
		flame->movetype = MOVETYPE_NONE;
		flame->solid = SOLID_NOT;
		flame->s.modelindex = gi.modelindex("sprites/fx/nflame.sp2");
		flame->s.effects = EF_ANIM_ALLFAST;
		flame->s.renderfx = RF_TRANSLUCENT;
		flame->owner = ent;
		flame->timestamp = level.time + 3;
		flame->think = H2_FlameThink;
		flame->nextthink = level.time + FRAMETIME;
		gi.linkentity(flame);
	}

	gi.sound(ent, CHAN_WEAPON, gi.soundindex("weapons/firewallcast.wav"), 1, ATTN_NORM, 0);
	PlayerNoise(ent, ent->s.origin, PNOISE_WEAPON);
}

/* ----------------------------------------------------------- the lot */

typedef struct
{
	const char *classname;
	short holds;
	short first, last, step;	/* the pose's frames */
	short at;			/* the one it is fired on */
	void (*fire)(edict_t *ent);
	const char *swing;		/* heard as it starts */
} h2_weapon_t;

static const h2_weapon_t h2_weapons[] = {
	{ "weapon_h2staff", HOLDS_STAFF, 1207, 1217, 2, 1213, H2_FireStaff, "weapons/staffswing.wav" },
	{ "weapon_h2fist", HOLDS_NOTHING, 1273, 1283, 2, 1277, H2_FireFist, NULL },
	{ "item_weapon_hellstaff", HOLDS_HELLSTAFF, 476, 477, 1, 476, H2_FireHellstaff, NULL },
	{ "item_weapon_magicmissile", HOLDS_NOTHING, 220, 234, 2, 226, H2_FireThunder, NULL },
	{ "item_weapon_redrain_bow", HOLDS_BOW, 301, 305, 1, 305, H2_FireStorm, "weapons/bowdraw2.wav" },
	{ "item_weapon_sphereofannihilation", HOLDS_NOTHING, 176, 184, 1, 181, H2_FireSphere, NULL },
	{ "item_weapon_phoenixbow", HOLDS_BOW, 301, 305, 1, 305, H2_FirePhoenix, "weapons/bowdraw2.wav" },
	{ "item_weapon_maceballs", HOLDS_NOTHING, 54, 61, 1, 58, H2_FireBall, NULL },
	{ "item_weapon_firewall", HOLDS_NOTHING, 220, 234, 2, 226, H2_FireWall, NULL }
};

/* (the shots, their ends and sounds are asked for before they are first
 * needed: with the weapon, when it or the player who has it is there) */
void
H2_WeaponPrecache(void)
{
	static const char *sounds[] = {
		"weapons/staffswing.wav", "weapons/staffhit.wav", "weapons/staffhitwall.wav",
		"weapons/flyingfistcast.wav", "weapons/magicmissilespreadfire.wav",
		"weapons/hellfire.wav", "weapons/spherefire.wav", "weapons/bowdraw2.wav",
		"weapons/redrainfire.wav", "weapons/redrainfall.wav", "weapons/phoenixfire.wav",
		"weapons/maceballcast.wav", "weapons/maceballbounce.wav", "weapons/maceballdeath.wav",
		"weapons/firewallcast.wav", "corvus/nomana.wav"
	};
	int i;

	H2_WeaponModels();

	for (i = SHOT_FIST; i <= SHOT_PHOENIX; i++)
	{
		H2_PrecacheShot(i);
	}

	gi.modelindex("models/spells/maceball/tris.fm");
	gi.modelindex("sprites/fx/nflame.sp2");

	for (i = 0; i < (int)(sizeof(sounds) / sizeof(sounds[0])); i++)
	{
		gi.soundindex((char *)sounds[i]);
	}
}

static const h2_weapon_t *
H2_Weapon(const gitem_t *item)
{
	int i;

	for (i = 0; item && item->classname && (i < (int)(sizeof(h2_weapons) / sizeof(h2_weapons[0]))); i++)
	{
		if (!strcmp(h2_weapons[i].classname, item->classname))
		{
			return &h2_weapons[i];
		}
	}

	return NULL;
}

/* What is in the player's hands, and on his chest. */
void
H2_SetHeld(edict_t *ent)
{
	const h2_weapon_t *weapon = H2_Weapon(ent->client->pers.weapon);
	int holds = (weapon && (ent->health > 0) && !H2_ROPE(ent)) ? weapon->holds : HOLDS_NOTHING;

	if (ent->s.modelindex != 255)
	{
		return;
	}

	ent->s.modelindex2 = 255;
	ent->s.skinnum = (ent - g_edicts - 1) | (holds << 8);
	ent->s.modelindex3 = ((ent->health > 0) && ArmorIndex(ent)) ?
		gi.modelindex("players/male/a_h2armor.md2") : 0;
}

static qboolean
H2_HasAmmo(edict_t *ent, const gitem_t *item)
{
	gitem_t *ammo = item->ammo ? FindItem(item->ammo) : NULL;

	return !ammo || (ent->client->pers.inventory[ITEM_INDEX(ammo)] >= item->quantity);
}

void
H2_UseWeapon(edict_t *ent, gitem_t *item)
{
	if (!ent || !ent->client || !item || (item == ent->client->pers.weapon))
	{
		return;
	}

	ent->client->newweapon = item;
}

/* (the weapon in his hands gives way to the new one) */
static void
H2_TakeWeapon(edict_t *ent)
{
	ChangeWeapon(ent);
	ent->client->weaponstate = WEAPON_READY;
	ent->client->ps.gunindex = 0;
	H2_SetHeld(ent);

	if (ent->client->pers.weapon && (ent->health > 0))
	{
		gi.sound(ent, CHAN_ITEM, gi.soundindex("weapons/spellchange.wav"), 0.5, ATTN_NORM, 0);
	}
}

void
H2_WeaponThink(edict_t *ent)
{
	gclient_t *client;
	const h2_weapon_t *weapon;
	gitem_t *item;

	if (!ent || !ent->client || ent->deadflag || (ent->health <= 0))
	{
		return;
	}

	client = ent->client;
	item = client->pers.weapon;
	weapon = H2_Weapon(item);

	if (client->weaponstate == WEAPON_FIRING)
	{
		/* (gunframe is the pose's: the client is sent no gun) */
		if (weapon && (client->ps.gunframe < weapon->last))
		{
			int was = client->ps.gunframe;

			client->ps.gunframe += weapon->step;

			if ((was < weapon->at) && (client->ps.gunframe >= weapon->at))
			{
				weapon->fire(ent);
			}

			if (client->ps.gunframe > weapon->last)
			{
				client->ps.gunframe = weapon->last;
			}

			ent->s.frame = client->ps.gunframe;
			return;
		}

		client->weaponstate = WEAPON_READY;
	}

	if (client->newweapon)
	{
		H2_TakeWeapon(ent);
		return;
	}

	if (!weapon || !((client->latched_buttons | client->buttons) & BUTTON_ATTACK))
	{
		return;
	}

	client->latched_buttons &= ~BUTTON_ATTACK;

	if (!H2_HasAmmo(ent, item))
	{
		if (level.time >= ent->pain_debounce_time)
		{
			gi.sound(ent, CHAN_VOICE, gi.soundindex("corvus/nomana.wav"), 1, ATTN_NORM, 0);
			ent->pain_debounce_time = level.time + 1;
		}

		/* (the staff needs none) */
		item = FindItemByClassname("weapon_h2staff");

		if (item && client->pers.inventory[ITEM_INDEX(item)])
		{
			client->newweapon = item;
		}

		return;
	}

	if (item->ammo && !((int)dmflags->value & DF_INFINITE_AMMO))
	{
		client->pers.inventory[ITEM_INDEX(FindItem(item->ammo))] -= item->quantity;
	}

	client->weaponstate = WEAPON_FIRING;
	client->ps.gunframe = weapon->first;
	ent->s.frame = weapon->first;

	if (weapon->swing)
	{
		gi.sound(ent, CHAN_WEAPON, gi.soundindex((char *)weapon->swing), 1, ATTN_NORM, 0);
	}

	/* (one that is fired as the pose begins) */
	if (weapon->at == weapon->first)
	{
		weapon->fire(ent);
	}
}

/* Corvus starts with his staff and his fists' fire, and half his mana. */
void
H2_StartKit(gclient_t *client)
{
	gitem_t *item;

	item = FindItemByClassname("weapon_h2staff");
	client->pers.inventory[ITEM_INDEX(item)] = 1;
	client->pers.weapon = item;

	item = FindItemByClassname("weapon_h2fist");
	client->pers.inventory[ITEM_INDEX(item)] = 1;

	/* (and the Tome, for when he has the mana for it) */
	item = FindItemByClassname("item_defense_powerup");
	client->pers.inventory[ITEM_INDEX(item)] = 1;
	client->pers.selected_item = ITEM_INDEX(item);

	client->pers.inventory[ITEM_INDEX(FindItem("Offensive mana"))] = 50;
	client->pers.inventory[ITEM_INDEX(FindItem("Defensive mana"))] = 50;
}
