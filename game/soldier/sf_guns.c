/*
 * This file is part of vitaQuakeII and is distributed under the terms of
 * the GNU General Public License, version 2 or later (see LICENSE).
 */

/* Soldier of Fortune: the guns that nobody holds. What stands there is one
 * entity, which is what is hit; what turns on it are others (target_ent, and
 * the big ones' two pairs of barrels, mynoise and mynoise2). */

#include "../header/local.h"

void SF_PointOf(const vec3_t origin, vec3_t angles, const vec3_t point, vec3_t at);
float SF_YawOff(float want, float is);
qboolean SF_Toward(float *is, float want, float step);
int SF_Tough(void);
void SF_PropDie(edict_t *self, edict_t *inflictor, edict_t *attacker, int damage, vec3_t point);
void SF_IgniteUse(edict_t *self, edict_t *other, edict_t *activator);

#define GUN_ACTIVE 4
#define GUN_LIMITS 8
#define GUN_USED 16		/* (castle) it is switched on and off */
#define GUN_WAITS 32	/* (castle) it is off when the level begins */

/* (of an entity's fields, those it has no other use for) */
#define G_ON(ent) ((ent)->style)
#define G_SHOTS(ent) ((ent)->count)			/* of three */
#define G_BURSTS(ent) ((ent)->dmg)			/* of six */
#define G_NEXT(ent) ((ent)->touch_debounce_time)
#define G_DOWN(ent) ((ent)->pos1[0])		/* how far it looks down, and up */
#define G_UP(ent) ((ent)->pos1[1])
#define G_ASIDE(ent) ((ent)->pos1[2])

/* what is in the way of what it sees */
#define MASK_SEES (CONTENTS_SOLID | CONTENTS_LAVA | CONTENTS_SLIME | CONTENTS_WATER | CONTENTS_MONSTER | CONTENTS_DEADMONSTER)

typedef struct
{
	const char *classname, *model, *top;
	vec3_t mins, maxs;
	vec3_t pivot;	/* what its gun turns about */
	float size;
	int health, tougher;
	float wait;
	int skin, skin1, skin2;	/* (of the .ifl's: which for 0, 1 and 2) */
} sf_gun_t;

static const sf_gun_t sf_guns[] = {
	{ "misc_generic_gun_auto", "ghoul/objects/generic/gun_auto/base.ghb", "ghoul/objects/generic/gun_auto/gun.ghb",
		{ -28, -21, -34 }, { 21, 21, 19 }, { -8, 0, -6 }, 1, 100, 1, 30, 0, 1, 0 },
	{ "misc_generic_gun_auto2", "ghoul/objects/generic/gun_auto/arm.ghb", "ghoul/objects/generic/gun_auto/gun.ghb",
		{ -27, -18, -8 }, { 21, 21, 18 }, { -8, -8, -2 }, 1, 100, 1, 30, 0, 1, 0 },
	{ "misc_generic_gun_auto3", NULL, "ghoul/objects/generic/gun_auto/gun.ghb",
		{ -21, -18, -8 }, { 21, 21, 8 }, { -8, 0, -6 }, 1, 100, 1, 30, 0, 1, 0 },
	{ "misc_generic_gun_castle", "ghoul/objects/generic/gun_big/base.ghb", "ghoul/objects/generic/gun_big/shield.ghb",
		{ -56, -37, -29 }, { 24, 38, 19 }, { -10, 0, -31 }, 0.5f, 200, 150, 15, 2, 0, 1 },
	{ "misc_generic_gun_big", "ghoul/objects/generic/gun_big/base.ghb", "ghoul/objects/generic/gun_big/shield.ghb",
		{ -111, -74, -58 }, { 47, 75, 38 }, { -10, 0, -31 }, 1, 400, 200, 30, 0, 1, 0 }
};

#define SF_GUNS ((int)(sizeof(sf_guns) / sizeof(sf_guns[0])))

/* (the barrels' own pivot, and where the two pairs of them are on the shield) */
static const vec3_t sf_barrels = { -31, 0, 6 };
static const vec3_t sf_lower = { -52, 0, -13 };

static const sf_gun_t *
SF_Gun(const edict_t *ent)
{
	int i;

	for (i = 0; ent->classname && (i < SF_GUNS); i++)
	{
		if (!strcmp(ent->classname, sf_guns[i].classname))
		{
			return &sf_guns[i];
		}
	}

	return NULL;
}

static qboolean
SF_IsBig(const sf_gun_t *is)
{
	return is->health > 100;
}

/* a part so that what it turns about is at a place of what it is on */
static void
SF_PutPart(edict_t *part, edict_t *on, const vec3_t place, const vec3_t pivot, float size)
{
	vec3_t at, v;

	VectorScale(place, size, v);
	SF_PointOf(on->s.origin, on->s.angles, v, at);
	VectorScale(pivot, -size, v);
	SF_PointOf(at, part->s.angles, v, part->s.origin);
	gi.linkentity(part);
}

static void
SF_PutGun(edict_t *self, const sf_gun_t *is)
{
	edict_t *top = self->target_ent;

	SF_PutPart(top, self, is->pivot, is->pivot, is->size);

	if (self->mynoise && self->mynoise2)
	{
		self->mynoise->s.angles[YAW] = self->mynoise2->s.angles[YAW] = top->s.angles[YAW];
		SF_PutPart(self->mynoise, top, sf_barrels, sf_barrels, is->size);
		SF_PutPart(self->mynoise2, top, sf_lower, sf_barrels, is->size);
	}
}

/* is he the first thing between here and there */
static qboolean
SF_GunSees(edict_t *self, edict_t *foe, float up)
{
	vec3_t to;
	trace_t tr;

	VectorCopy(foe->s.origin, to);
	to[2] += up;
	tr = gi.trace(self->s.origin, NULL, NULL, to, self, MASK_SEES);
	return tr.ent == foe;
}

/* (how far down somebody is from where a part turns, less than nothing: up) */
static float
SF_PitchTo(const edict_t *part, const vec3_t at)
{
	vec3_t v;

	VectorSubtract(at, part->s.origin, v);
	return -(float)(atan2(v[2], sqrt(v[0] * v[0] + v[1] * v[1])) * 180 / M_PI);
}

static float
SF_Between(float v, float least, float most)
{
	return (v < least) ? least : (v > most) ? most : v;
}

/* a barrel's shot: where it is on its part, and which way */
static void
SF_GunShot(edict_t *self, edict_t *part, float x, float y, float z, float size, const vec3_t at)
{
	vec3_t place, start, dir;

	VectorSet(place, x * size, y * size, z * size);
	SF_PointOf(part->s.origin, part->s.angles, place, start);

	if (at)
	{
		VectorSubtract(at, start, dir);
		VectorNormalize(dir);
	}
	else
	{
		AngleVectors(part->s.angles, dir, NULL, NULL);
	}

	SF_Effect(SF_EffectIndex("weapons/othermz/autogun"), start, dir, NULL);
	SF_Bullet(self, start, dir, 10, 3, 0.1f, 8192, MOD_MACHINEGUN);
}

static void
SF_GunQuiet(edict_t *self)
{
	self->target_ent->s.sound = 0;
}

/* The small ones': three shots, half a second, and after six times that three
 * seconds. */
static void
SF_GunFires(edict_t *self, edict_t *foe)
{
	edict_t *top = self->target_ent;

	if (level.time < G_NEXT(self))
	{
		return;
	}

	if (SF_GunSees(self, foe, 20) || SF_GunSees(self, foe, 0))
	{
		SF_GunShot(self, top, 23, -5, 0, 1, NULL);
		SF_GunShot(self, top, 23, 5, 0, 1, NULL);
		gi.sound(top, CHAN_ITEM, gi.soundindex("weapons/autoshot/fire.wav"), 0.9f, ATTN_NORM, 0);
		SF_Danger(foe);
	}

	if (++G_SHOTS(self) >= 3)
	{
		G_SHOTS(self) = 0;
		G_NEXT(self) = level.time + 0.5f;

		if (++G_BURSTS(self) >= 6)
		{
			G_BURSTS(self) = 0;
			G_NEXT(self) = level.time + 3;
		}
	}
}

static void
SF_AutoAims(edict_t *self, const sf_gun_t *is, edict_t *foe)
{
	edict_t *top = self->target_ent;
	int still = gi.soundindex("enemy/mgun/trnstop.wav"), turns = gi.soundindex("enemy/mgun/trnslow.wav");
	vec3_t v, forward, was;
	float off, step = self->speed * FRAMETIME;

	VectorSubtract(foe->s.origin, top->s.origin, v);
	off = SF_YawOff(vectoyaw(v), top->s.angles[YAW]);
	VectorCopy(top->s.angles, was);

	if (fabs(off) > step)
	{
		top->s.angles[YAW] = anglemod(top->s.angles[YAW] + ((off > 0) ? step : -step));
		top->s.sound = turns;
	}
	else
	{
		top->s.angles[YAW] = anglemod(top->s.angles[YAW] + off);

		if (self->spawnflags & GUN_LIMITS)
		{
			SF_Toward(&top->s.angles[PITCH], SF_Between(SF_PitchTo(top, foe->s.origin), -G_UP(self), G_DOWN(self)), step);
		}
	}

	/* (one that hangs turns with the arm it hangs from) */
	if (!strcmp(self->classname, "misc_generic_gun_auto2"))
	{
		self->s.angles[YAW] = top->s.angles[YAW];
	}

	if (!VectorCompare(was, top->s.angles))
	{
		SF_PutGun(self, is);
	}

	VectorNormalize(v);
	AngleVectors(top->s.angles, forward, NULL, NULL);

	if (DotProduct(v, forward) < 0.9f)
	{
		return;
	}

	if (top->s.sound == turns)
	{
		SF_GunQuiet(self);
		gi.sound(top, CHAN_BODY, still, 0.6f, ATTN_NORM, 0);
	}

	SF_GunFires(self, foe);
}

static void
SF_BigAims(edict_t *self, const sf_gun_t *is, edict_t *foe)
{
	edict_t *top = self->target_ent;
	vec3_t v, forward, at, lower;
	float step = (is->size == 1) ? 2.29f : self->speed * FRAMETIME, base = self->s.angles[YAW], is_at, want;
	qboolean there;

	VectorCopy(foe->s.origin, at);
	at[2] += 30;
	VectorCopy(at, lower);
	lower[0] -= 20;
	VectorSubtract(at, top->s.origin, v);
	want = SF_YawOff(vectoyaw(v), base);

	if ((is->size != 1) && (self->spawnflags & GUN_LIMITS))
	{
		want = SF_Between(want, -G_ASIDE(self), G_ASIDE(self));
		is_at = SF_YawOff(top->s.angles[YAW], base);
	}
	else
	{
		/* (the short way round) */
		is_at = SF_YawOff(top->s.angles[YAW], base);
		want = is_at + SF_YawOff(want, is_at);
	}

	there = SF_Toward(&is_at, want, step);
	top->s.angles[YAW] = anglemod(base + is_at);

	if (there)
	{
		SF_Toward(&self->mynoise->s.angles[PITCH], SF_Between(SF_PitchTo(self->mynoise, at), -45, 18), step);
		SF_Toward(&self->mynoise2->s.angles[PITCH], SF_Between(SF_PitchTo(self->mynoise2, lower), -45, 18), step);
	}

	SF_PutGun(self, is);
	VectorNormalize(v);
	AngleVectors(top->s.angles, forward, NULL, NULL);
	self->mynoise->s.frame = self->mynoise2->s.frame = 0;

	if ((DotProduct(v, forward) < 0.95f) || !SF_GunSees(self, foe, 0))
	{
		return;
	}

	/* (its barrels go back and forth) */
	self->mynoise->s.frame = level.framenum & 1;
	self->mynoise2->s.frame = !self->mynoise->s.frame;
	SF_GunShot(self, self->mynoise, 49, -37, 7, is->size, at);
	SF_GunShot(self, self->mynoise, 51, 37, 7, is->size, at);
	SF_GunShot(self, self->mynoise2, 49, -37, 7, is->size, at);
	SF_GunShot(self, self->mynoise2, 51, 37, 7, is->size, at);
	SF_Danger(foe);
}

void
SF_GunThink(edict_t *self)
{
	const sf_gun_t *is = SF_Gun(self);
	edict_t *foe = &g_edicts[1];
	vec3_t v;

	if (!is || !self->target_ent)
	{
		return;
	}

	self->nextthink = level.time + FRAMETIME;
	VectorSubtract(foe->s.origin, self->s.origin, v);

	if (!foe->inuse || !foe->client || (foe->health <= 0) || (foe->flags & FL_NOTARGET) || SF_Held(foe) ||
		(VectorLength(v) > self->volume) || !SF_GunSees(self, foe, 0))
	{
		self->enemy = NULL;
		SF_GunQuiet(self);
		return;
	}

	if (!self->enemy && !SF_IsBig(is))
	{
		gi.sound(self->target_ent, CHAN_VOICE, gi.soundindex("enemy/mgun/wake.wav"), 0.6f, ATTN_NORM, 0);
	}

	self->enemy = foe;

	if (SF_IsBig(is))
	{
		SF_BigAims(self, is, foe);
	}
	else
	{
		SF_AutoAims(self, is, foe);
	}
}

void
SF_GunWakes(edict_t *self)
{
	gi.sound(self, CHAN_VOICE, gi.soundindex("enemy/mgun/wake2.wav"), 1, ATTN_NORM, 0);
	self->think = SF_GunThink;
	self->nextthink = level.time + 5;
}

/* (the castle's) */
void
SF_GunUse(edict_t *self, edict_t *other, edict_t *activator)
{
	G_ON(self) = !G_ON(self);

	if (!G_ON(self))
	{
		self->enemy = NULL;
		self->nextthink = 0;
		return;
	}

	self->think = SF_GunWakes;
	self->nextthink = level.time + ((self->wait > 10) ? self->wait * 0.5f - 5 : FRAMETIME);
}

void
SF_GunPain(edict_t *self, edict_t *other, float kick, int damage)
{
}

void
SF_GunDie(edict_t *self, edict_t *inflictor, edict_t *attacker, int damage, vec3_t point)
{
	vec3_t up = { 0, 0, 1 };
	edict_t **part[3];
	int i;

	part[0] = &self->target_ent;
	part[1] = &self->mynoise;
	part[2] = &self->mynoise2;

	for (i = 0; i < 3; i++)
	{
		if (*part[i])
		{
			G_FreeEdict(*part[i]);
			*part[i] = NULL;
		}
	}

	self->takedamage = DAMAGE_NO;
	SF_Effect(SF_EffectIndex("weapons/world/autogundeath"), self->s.origin, up, NULL);
	SF_Effect(SF_EffectIndex("weapons/world/airexplode"), self->s.origin, up, NULL);
	SF_Noise(self->s.origin);
	SF_Shake(1, 0.3f);
	SF_Blast(self, self, self, self->s.origin, 100, 0, 100, MOD_EXPLOSIVE);
	self->health = 100;
	SF_IgniteUse(self, self, self);
	SF_PropDie(self, inflictor, attacker, damage, point);
}

static edict_t *
SF_GunPart(edict_t *self, const char *model, const sf_gun_t *is)
{
	edict_t *part = G_Spawn();

	part->classname = "sf_gunpart";
	SF_SetModel(part, model);
	part->solid = SOLID_NOT;
	part->movetype = MOVETYPE_NONE;
	part->owner = self;
	part->s.skinnum = self->s.skinnum;
	VectorCopy(self->s.angles, part->s.angles);

	if (is->size != 1)
	{
		SF_Resize(part, is->size);
	}

	return part;
}

qboolean
SF_SpawnGun(edict_t *ent)
{
	static const char *sounds[] = { "enemy/mgun/trnslow.wav", "enemy/mgun/trnstop.wav", "enemy/mgun/wake.wav",
		"enemy/mgun/wake2.wav", "weapons/autoshot/fire.wav", NULL };
	static const char *effects[] = { "weapons/othermz/autogun", "weapons/world/autogundeath", "weapons/world/airexplode",
		"environ/quickfireburst", NULL };
	const sf_gun_t *is = SF_Gun(ent);
	vec3_t mins, maxs;
	int frames, i;
	float ms;

	if (!is)
	{
		return false;
	}

	if (!SF_ModelSize(is->top, mins, maxs, &frames, &ms))
	{
		gi.dprintf("%s: no %s\n", ent->classname, is->top);
		G_FreeEdict(ent);
		return true;
	}

	VectorCopy(is->mins, ent->mins);
	VectorCopy(is->maxs, ent->maxs);
	SF_TurnBox(ent);
	ent->solid = SOLID_BBOX;
	ent->movetype = MOVETYPE_NONE;
	ent->clipmask = MASK_SOLID;
	ent->flags |= FL_NO_KNOCKBACK;
	ent->mass = 800;
	ent->s.skinnum = (st.skin == 1) ? is->skin1 : (st.skin == 2) ? is->skin2 : is->skin;
	ent->speed = ent->speed ? ent->speed : 45;
	ent->volume = ent->volume ? ent->volume : 400;
	ent->wait = ent->wait ? ent->wait : is->wait;
	G_DOWN(ent) = st.minpitch;
	G_UP(ent) = st.maxpitch;
	G_ASIDE(ent) = st.maxyaw;

	if (is->model)
	{
		SF_SetModel(ent, is->model);

		if (is->size != 1)
		{
			SF_Resize(ent, is->size);
		}
	}
	else
	{
		ent->svflags |= SVF_NOCLIENT;
	}

	ent->target_ent = SF_GunPart(ent, is->top, is);

	if (SF_IsBig(is))
	{
		ent->mynoise = SF_GunPart(ent, "ghoul/:gun_big_barrels", is);
		ent->mynoise2 = SF_GunPart(ent, "ghoul/:gun_big_barrels", is);
	}

	SF_PutGun(ent, is);

	if (ent->spawnflags & GUN_ACTIVE)
	{
		for (i = 0; sounds[i]; i++)
		{
			gi.soundindex(sounds[i]);
		}

		for (i = 0; effects[i]; i++)
		{
			SF_EffectIndex(effects[i]);
		}

		ent->think = SF_GunThink;
		ent->nextthink = level.time + ent->wait * 0.1f + FRAMETIME;

		/* (a castle's is not to be broken) */
		if (is->size == 1)
		{
			ent->health = ent->health ? ent->health : is->health + is->tougher * SF_Tough();
			ent->takedamage = DAMAGE_YES;
			ent->pain = SF_GunPain;
			ent->die = SF_GunDie;
		}
		else
		{
			ent->nextthink = 0;
			ent->use = (ent->spawnflags & GUN_USED) ? SF_GunUse : NULL;

			if (!(ent->spawnflags & GUN_WAITS))
			{
				SF_GunUse(ent, ent, ent);
			}
		}
	}

	gi.linkentity(ent);
	return true;
}
