/*
 * This file is part of vitaQuakeII and is distributed under the terms of
 * the GNU General Public License, version 2 or later (see LICENSE).
 */

/* Soldier of Fortune: what is thrown, laid down and worn, and what goes from
 * the larger weapons: grenades, charges, rockets that come apart, fire. */

#include "../header/local.h"
#include "sf_effects.h"
#include "sf_models.h"

/* (of a thing that was thrown) */
#define T_KIND(ent) ((ent)->style)
#define T_TICKS(ent) ((ent)->count)

typedef struct
{
	const char *model; /* ghoul/items/projectiles */
	float ahead, side, up_lo, up_hi; /* how it is thrown */
	float first, every; /* seconds to when it is looked at, and between */
	int ticks; /* so often, and it goes off */
	const char *trail, *burst;
	int most, least;
	float radius;
} sf_thrown_t;

static const sf_thrown_t sf_thrown[THROWN_KINDS] = {
	{ "grenade", 475, 15, 300, 350, 0.1f, 0.1f, 20, NULL, "weapons/world/grenadeexplode", 200, 40, 200 },
	{ "c4", 410, 30, 150, 180, 0.5f, 0.4f, 4, NULL, "weapons/world/c4explode", 250, 32, 200 },
	{ "claymore", 0, 0, 0, 0, 3, 0.2f, 200, NULL, "weapons/world/claymore", 300, 150, 100 },
	{ "flashpak", 400, 0, 200, 400, 1.5f, 0.1f, 0, NULL, NULL, 20, 0, 100 },
	{ "grenade", 800, 0, 150, 150, 6, 0.1f, 0, "weapons/world/conctrail", "weapons/world/sluggren", 0, 0, 210 },
	{ "grenade", 600, 0, 100, 300, 1.5f, 0.1f, 0, "weapons/world/phostrail", "weapons/world/phosexplode", 75, 15, 120 }
};

static char *
SF_ThrownModel(int kind)
{
	return va("ghoul/items/projectiles/%s.ghb", sf_thrown[kind].model);
}

/* (what is not to be waited for as it is thrown) */
void
SF_PrecacheThrown(int kind)
{
	const sf_thrown_t *is = &sf_thrown[kind];

	SV_GhoulIndex(SF_ThrownModel(kind));

	if (is->trail)
	{
		SF_EffectIndex(is->trail);
	}

	if (is->burst)
	{
		SF_EffectIndex(is->burst);
	}

	gi.soundindex("weapons/gren/throw.wav");
	gi.soundindex("weapons/gren/bounce.wav");

	switch (kind)
	{
		case THROWN_C4:
			gi.soundindex("weapons/c4/c4attch.wav");
			gi.soundindex("weapons/c4/beep.wav");
			break;
		case THROWN_CLAYMORE:
			gi.soundindex("weapons/c4/c4attch.wav");
			gi.soundindex("weapons/claymore/beep.wav");
			break;
		case THROWN_FLASHPACK:
			gi.soundindex("weapons/flshgren/flshexp.wav");
			break;
		case THROWN_BURNING:
			SF_EffectIndex("weapons/world/phosburn");
			break;
		default:
			break;
	}
}

/* what is within a radius is hurt, by how far off it is */
void
SF_Blast(edict_t *self, edict_t *attacker, edict_t *spare, vec3_t point, float most,
		float least, float radius, int mod)
{
	edict_t *who = NULL;
	vec3_t v, middle;
	float d, points;

	while ((who = findradius(who, point, radius)) != NULL)
	{
		if (!who->takedamage || (who == spare))
		{
			continue;
		}

		VectorAdd(who->mins, who->maxs, middle);
		VectorMA(who->s.origin, 0.5f, middle, middle);
		VectorSubtract(middle, point, v);
		d = VectorLength(v) / radius;
		d = (d > 1) ? 1 : d;
		points = least + (most - least) * (1 - d);

		if ((points >= 1) && CanDamage(who, self))
		{
			T_Damage(who, self, attacker, v, middle, vec3_origin, (int)points, (int)points,
					DAMAGE_RADIUS, mod);
		}
	}
}

/* who sees it is blinded, and who is near it is shaken */
static void
SF_Dazzle(vec3_t point, float radius, float most, float seconds)
{
	static const vec3_t white = { 1, 1, 1 };
	edict_t *who = &g_edicts[1];
	vec3_t v, forward, eye;
	trace_t tr;
	float d, much;

	if (who->inuse && who->client && (who->health > 0))
	{
		VectorCopy(who->s.origin, eye);
		eye[2] += who->viewheight;
		VectorSubtract(point, eye, v);
		d = VectorNormalize(v);
		AngleVectors(who->client->v_angle, forward, NULL, NULL);
		tr = gi.trace(point, NULL, NULL, eye, NULL, MASK_OPAQUE);

		if ((d < radius) && (tr.fraction == 1.0))
		{
			much = radius * 0.03f / (d + 1) * DotProduct(forward, v);
			much = (much > most) ? most : much;

			if (much > 0.05f)
			{
				SF_FadeFrom(white, much, seconds * much / most);
			}
		}

		if (d < 400)
		{
			SF_Shake((1 - d / 400) * 4, 0.7f);
		}
	}

	SF_StunNear(point, radius);
}

static void
SF_GoOff(edict_t *self, vec3_t up)
{
	const sf_thrown_t *is = &sf_thrown[T_KIND(self)];
	edict_t *who = NULL, *owner = self->owner ? self->owner : g_edicts;
	vec3_t at, v;
	float d, much;

	VectorMA(self->s.origin, 10, up, at);
	self->takedamage = DAMAGE_NO;

	if (is->burst)
	{
		SF_Effect(SF_EffectIndex(is->burst), at, up, NULL);
	}

	SF_Heard(owner, self->s.origin, 128, NULL);
	SF_Alarm((T_KIND(self) == THROWN_C4) ? 0.6f : (T_KIND(self) == THROWN_BLAST) ? 0.1f :
			(T_KIND(self) == THROWN_BURNING) ? 0.3f : (T_KIND(self) == THROWN_FLASHPACK) ? 0 : 0.4f);

	switch (T_KIND(self))
	{
		case THROWN_FLASHPACK:
			gi.positioned_sound(at, g_edicts, CHAN_AUTO, gi.soundindex("weapons/flshgren/flshexp.wav"), 1, 0.3f, 0);
			SF_Blast(self, owner, self, at, 20, 0, 100, MOD_HANDGRENADE);
			SF_Dazzle(at, 10000, 1, 4);
			break;
		case THROWN_BLAST:

			while ((who = findradius(who, at, is->radius)) != NULL)
			{
				if (!who->takedamage || !CanDamage(who, self))
				{
					continue;
				}

				VectorSubtract(who->s.origin, at, v);
				d = VectorNormalize(v);
				much = 400 * (1 - 0.004f * d);
				v[2] = (v[2] < 0.3f) ? 0.3f : v[2];
				T_Damage(who, self, owner, v, who->s.origin, vec3_origin,
						(int)(much * (who->client ? 0.15f : 0.03f)), (int)(much * 0.6f), DAMAGE_RADIUS, MOD_GRENADE);
			}

			SF_Dazzle(at, 210, 0.6f, 1);
			break;
		case THROWN_BURNING:

			while ((who = findradius(who, at, is->radius)) != NULL)
			{
				if ((who->client || (who->svflags & SVF_MONSTER)) && who->takedamage && CanDamage(who, self))
				{
					SF_Burn(who, owner, "weapons/world/phosburn", 4);
				}
			}

			SF_Blast(self, owner, self, at, (float)is->most, (float)is->least, is->radius, MOD_GRENADE);
			break;
		default:
			SF_Blast(self, owner, self, at, (float)is->most, (float)is->least, is->radius, MOD_HANDGRENADE);
			SF_Dazzle(at, 2000, 0.8f, 1);
			break;
	}

	G_FreeEdict(self);
}

void
SF_ThrownThink(edict_t *self)
{
	const sf_thrown_t *is = &sf_thrown[T_KIND(self)];
	vec3_t up = { 0, 0, 1 };
	edict_t *who = NULL;

	self->nextthink = level.time + is->every;

	if (T_KIND(self) == THROWN_BLAST)
	{
		/* (it goes off where it lands, or not at all) */
		G_FreeEdict(self);
		return;
	}

	if (T_KIND(self) == THROWN_CLAYMORE)
	{
		if (!T_TICKS(self)++)
		{
			gi.sound(self, CHAN_BODY, gi.soundindex("weapons/claymore/beep.wav"), 0.6f, ATTN_NORM, 0);
		}

		while ((who = findradius(who, self->s.origin, 128)) != NULL)
		{
			if ((who != self) && (who->solid != SOLID_NOT) && (who->solid != SOLID_TRIGGER) &&
				(((who->client || (who->svflags & SVF_MONSTER)) && (who->health > 0)) ||
				 ((T_TICKS(self) > is->ticks) && (who->solid == SOLID_BBOX))))
			{
				SF_GoOff(self, up);
				return;
			}
		}

		return;
	}

	if (T_KIND(self) != THROWN_FLASHPACK)
	{
		SF_Fear(self->s.origin);
	}

	if (T_TICKS(self)++ < is->ticks)
	{
		if (T_KIND(self) == THROWN_C4)
		{
			gi.sound(self, CHAN_BODY, gi.soundindex("weapons/c4/beep.wav"), 0.6f, ATTN_NORM, 0);
		}

		return;
	}

	if (T_KIND(self) == THROWN_C4)
	{
		VectorCopy(self->movedir, up);
	}

	SF_GoOff(self, up);
}

void
SF_ThrownTouch(edict_t *self, edict_t *other, cplane_t *plane, csurface_t *surf)
{
	vec3_t up = { 0, 0, 1 };

	if (other == self->owner)
	{
		return;
	}

	if (surf && (surf->flags & SURF_SKY))
	{
		G_FreeEdict(self);
		return;
	}

	switch (T_KIND(self))
	{
		case THROWN_BLAST:

			if (plane)
			{
				VectorCopy(plane->normal, up);
			}

			SF_GoOff(self, up);
			return;
		case THROWN_C4:

			if ((other != g_edicts) || !plane || (self->movetype == MOVETYPE_NONE))
			{
				break;
			}

			VectorCopy(plane->normal, self->movedir);
			vectoangles(plane->normal, self->s.angles);
			VectorClear(self->velocity);
			VectorClear(self->avelocity);
			self->movetype = MOVETYPE_NONE;
			gi.sound(self, CHAN_VOICE, gi.soundindex("weapons/c4/c4attch.wav"), 0.6f, ATTN_NORM, 0);
			gi.linkentity(self);
			return;
		case THROWN_CLAYMORE:

			if (!self->wait)
			{
				self->wait = 1;
				gi.sound(self, CHAN_VOICE, gi.soundindex("weapons/c4/c4attch.wav"), 0.6f, ATTN_NORM, 0);
			}

			return;
		case THROWN_BURNING:

			if (other->client || (other->svflags & SVF_MONSTER))
			{
				SF_GoOff(self, up);
				return;
			}

			break;
		default:
			break;
	}

	/* (it does not go on for ever) */
	VectorScale(self->velocity, 0.7f, self->velocity);
	VectorScale(self->avelocity, 0.7f, self->avelocity);

	if (VectorLength(self->velocity) > 40)
	{
		gi.sound(self, CHAN_VOICE, gi.soundindex("weapons/gren/bounce.wav"), 0.6f, ATTN_IDLE, 0);
	}
}

void
SF_ThrownDie(edict_t *self, edict_t *inflictor, edict_t *attacker, int damage, vec3_t point)
{
	self->takedamage = DAMAGE_NO;
	T_TICKS(self) = sf_thrown[THROWN_CLAYMORE].ticks + 1;
	self->think = SF_ClaymoreGoOff;
	self->nextthink = level.time + 0.2f;
}

void
SF_ClaymoreGoOff(edict_t *self)
{
	vec3_t up = { 0, 0, 1 };

	SF_GoOff(self, up);
}

/* something leaves a hand, or a weapon */
static edict_t *
SF_Leaves(edict_t *owner, int kind, vec3_t start, vec3_t angles)
{
	const sf_thrown_t *is = &sf_thrown[kind];
	vec3_t forward, right, up;
	edict_t *it = G_Spawn();
	int i;

	AngleVectors(angles, forward, right, up);
	it->classname = "sf_thrown";
	it->owner = owner;
	it->movetype = (kind == THROWN_C4 || kind == THROWN_CLAYMORE) ? MOVETYPE_TOSS : MOVETYPE_BOUNCE;
	it->solid = SOLID_BBOX;
	it->clipmask = MASK_SHOT;
	T_KIND(it) = kind;
	VectorCopy(start, it->s.origin);
	VectorCopy(start, it->s.old_origin);
	VectorSet(it->movedir, 0, 0, 1);
	SF_SetModel(it, SF_ThrownModel(kind));
	VectorSet(it->mins, -2, -2, -3);
	VectorSet(it->maxs, 2, 2, 3);

	for (i = 0; i < 3; i++)
	{
		it->velocity[i] = forward[i] * is->ahead + right[i] * crandom() * is->side +
			up[i] * (is->up_lo + random() * (is->up_hi - is->up_lo));
		it->avelocity[i] = (kind == THROWN_CLAYMORE) ? 0 : crandom() * 300;

		if (kind == THROWN_GRENADE)
		{
			it->velocity[i] += owner->velocity[i];
		}
	}

	if (kind == THROWN_CLAYMORE)
	{
		VectorSet(it->s.angles, 0, owner->s.angles[YAW], 0);
		it->health = 1;
		it->takedamage = DAMAGE_YES;
		it->die = SF_ThrownDie;
		VectorSet(it->mins, -4, -4, 0);
		VectorSet(it->maxs, 4, 4, 6);
	}

	if (is->trail)
	{
		it->s.modelindex3 = SF_EffectIndex(is->trail);
		it->s.modelindex4 = SF_EFFECT_ENTITY;
	}

	it->touch = SF_ThrownTouch;
	it->think = SF_ThrownThink;
	it->nextthink = level.time + is->first;
	gi.linkentity(it);
	return it;
}

void
SF_Throw(edict_t *owner, int kind, vec3_t start, vec3_t angles)
{
	SF_Leaves(owner, kind, start, angles);
}

/* ...just so */
void
SF_Lob(edict_t *owner, int kind, vec3_t start, vec3_t velocity)
{
	edict_t *it = SF_Leaves(owner, kind, start, owner->s.angles);

	VectorCopy(velocity, it->velocity);
}

/* ---------------------------------------------------------------- burning */

/* (the fire about somebody) */
void
SF_BurnThink(edict_t *self)
{
	edict_t *who = self->enemy;

	if (!who || !who->inuse || (who->health <= 0) || (T_TICKS(self)-- <= 0) ||
		(who->waterlevel > 1))
	{
		G_FreeEdict(self);
		return;
	}

	VectorCopy(who->s.origin, self->s.origin);
	self->nextthink = level.time + 0.5f;
	T_Damage(who, self, self->owner ? self->owner : g_edicts, vec3_origin, who->s.origin, vec3_origin,
			who->client ? 4 : 12, 0, DAMAGE_NO_KNOCKBACK, MOD_HIT);
}

void
SF_Burn(edict_t *who, edict_t *attacker, const char *effect, int seconds)
{
	edict_t *fire = NULL;

	if ((who->health <= 0) || !who->takedamage || SF_SameSide(who, attacker))
	{
		return;
	}

	while ((fire = G_Find(fire, FOFS(classname), "sf_burning")) != NULL)
	{
		if (fire->enemy == who)
		{
			T_TICKS(fire) = (T_TICKS(fire) < seconds * 2) ? seconds * 2 : T_TICKS(fire);
			return;
		}
	}

	fire = G_Spawn();
	fire->classname = "sf_burning";
	fire->enemy = who;
	fire->owner = attacker;
	fire->svflags |= SVF_NOCLIENT;
	T_TICKS(fire) = seconds * 2;
	fire->think = SF_BurnThink;
	fire->nextthink = level.time + 0.5f;
	SF_EffectOn(SF_EffectIndex(effect), who);
}

/* the flamethrower's stream: what it reaches burns, and what is behind it */
void
SF_FireFlame(edict_t *self, vec3_t start, vec3_t dir)
{
	vec3_t end, from;
	trace_t tr;
	edict_t *skip = self;
	int i;

	VectorMA(start, 280, dir, end);
	SF_EffectTo(SF_EffectIndex("weapons/world/fthrower"), start, end);
	VectorCopy(start, from);

	for (i = 0; i < 3; i++)
	{
		tr = gi.trace(from, NULL, NULL, end, skip, MASK_SHOT);

		if (tr.fraction == 1.0)
		{
			return;
		}

		if (!tr.ent->takedamage)
		{
			if (level.framenum & 1)
			{
				SF_Effect(SF_EffectIndex("weapons/world/flamehitwall"), tr.endpos, tr.plane.normal, NULL);
			}

			return;
		}

		T_Damage(tr.ent, self, self, dir, tr.endpos, tr.plane.normal, 10, 0, DAMAGE_NO_KNOCKBACK, MOD_HIT);

		if ((level.framenum & 1) && tr.ent->inuse && (tr.ent->client || (tr.ent->svflags & SVF_MONSTER)))
		{
			SF_Burn(tr.ent, self, "environ/onfireburst", 6);
		}

		skip = tr.ent;
		VectorMA(tr.endpos, 8, dir, from);
	}
}

/* its ball of fire: it bounces off walls, and where it lands there is fire */
void
SF_PoolThink(edict_t *self)
{
	if (T_TICKS(self)-- <= 0)
	{
		G_FreeEdict(self);
		return;
	}

	SF_Blast(self, self->owner ? self->owner : self, self, self->s.origin,
			2.0f * T_TICKS(self), 0, 100, MOD_HIT);
	self->nextthink = level.time + 0.2f;
}

void
SF_FireballTouch(edict_t *self, edict_t *other, cplane_t *plane, csurface_t *surf)
{
	vec3_t up = { 0, 0, 1 };

	if (other == self->owner)
	{
		return;
	}

	if (surf && (surf->flags & SURF_SKY))
	{
		G_FreeEdict(self);
		return;
	}

	if (plane && (plane->normal[2] <= 0.5f) && !other->takedamage && (T_TICKS(self)-- > 0))
	{
		VectorScale(self->velocity, 0.5f, self->velocity);
		return;
	}

	if (plane)
	{
		VectorCopy(plane->normal, up);
	}

	SF_Effect(SF_EffectIndex("weapons/world/fballimpact"), self->s.origin, up, NULL);
	SF_Noise(self->s.origin);
	SF_Blast(self, self->owner ? self->owner : self, self, self->s.origin, 300, 0, 150, MOD_HIT);
	self->s.modelindex4 = 0;
	self->s.frame = 0;
	self->svflags |= SVF_NOCLIENT;
	self->solid = SOLID_NOT;
	self->movetype = MOVETYPE_NONE;
	self->touch = NULL;
	T_TICKS(self) = 15;
	self->think = SF_PoolThink;
	self->nextthink = level.time + 0.2f;
	gi.linkentity(self);
}

/* (what has no model but its effect) */
static edict_t *
SF_Missile(edict_t *owner, vec3_t start, vec3_t dir, float speed, const char *effect, float lives)
{
	edict_t *it = G_Spawn();

	it->classname = "sf_missile";
	it->owner = owner;
	it->movetype = MOVETYPE_FLYMISSILE;
	it->solid = SOLID_BBOX;
	it->clipmask = MASK_SHOT;
	VectorSet(it->mins, -1, -1, -1);
	VectorSet(it->maxs, 1, 1, 1);
	VectorCopy(start, it->s.origin);
	VectorCopy(start, it->s.old_origin);
	vectoangles(dir, it->s.angles);
	VectorScale(dir, speed, it->velocity);

	if (effect)
	{
		it->s.modelindex4 = SF_EFFECT_ENTITY;
		it->s.frame = SF_EffectIndex(effect);
	}

	it->think = G_FreeEdict;
	it->nextthink = level.time + lives;
	gi.linkentity(it);
	return it;
}

void
SF_FireFireball(edict_t *self, vec3_t start, vec3_t dir)
{
	edict_t *ball = SF_Missile(self, start, dir, 600, "weapons/world/fballtrail", 10);

	ball->movetype = MOVETYPE_BOUNCE;
	ball->velocity[2] += 250;
	ball->gravity = 1.6f;
	T_TICKS(ball) = 5;
	ball->touch = SF_FireballTouch;
}

/* ------------------------------------------------------------ slug, rockets */

void
SF_SlugTouch(edict_t *self, edict_t *other, cplane_t *plane, csurface_t *surf)
{
	edict_t *owner = self->owner ? self->owner : self;
	vec3_t up = { 0, 0, 1 }, dir;

	if (other == self->owner)
	{
		return;
	}

	if (surf && (surf->flags & SURF_SKY))
	{
		G_FreeEdict(self);
		return;
	}

	VectorCopy(self->velocity, dir);
	VectorNormalize(dir);

	if (plane)
	{
		VectorCopy(plane->normal, up);
	}

	if (other->takedamage)
	{
		T_Damage(other, self, owner, dir, self->s.origin, up, self->dmg, 100, 0, MOD_ROCKET);
	}

	SF_Effect(SF_EffectIndex("weapons/world/slugexplode"), self->s.origin, up, NULL);
	SF_Noise(self->s.origin);
	SF_Blast(self, owner, other, self->s.origin, 60, 0, 80, MOD_R_SPLASH);
	G_FreeEdict(self);
}

void
SF_FireSlug(edict_t *self, vec3_t start, vec3_t dir, int damage)
{
	edict_t *slug = SF_Missile(self, start, dir, self->client ? 1200 : 600, NULL, 5);

	slug->dmg = damage;
	slug->touch = SF_SlugTouch;
	SF_Effect(SF_EffectIndex(self->client ? "weapons/world/slugthrow" : "weapons/world/enemyslug"), start, dir, NULL);
}

/* a rocket that comes apart into two on its way */
void
SF_HalfTouch(edict_t *self, edict_t *other, cplane_t *plane, csurface_t *surf)
{
	edict_t *owner = self->owner ? self->owner : self;
	vec3_t up = { 0, 0, 1 }, dir;

	if ((other == self->owner) || (other->touch == SF_HalfTouch))
	{
		return;
	}

	if (surf && (surf->flags & SURF_SKY))
	{
		G_FreeEdict(self);
		return;
	}

	VectorCopy(self->velocity, dir);
	VectorNormalize(dir);

	if (plane)
	{
		VectorCopy(plane->normal, up);
	}

	if (other->takedamage)
	{
		T_Damage(other, self, owner, dir, self->s.origin, up, 150, 175, 0, MOD_ROCKET);
	}

	SF_Effect(SF_EffectIndex(self->count ? "weapons/world/rocketexplode" : "weapons/world/rocketexplode_alt"),
			self->s.origin, up, NULL);
	SF_Noise(self->s.origin);
	SF_Alarm(0.4f);
	SF_Blast(self, owner, other, self->s.origin, 200, 32, 150, MOD_R_SPLASH);
	SF_Dazzle(self->s.origin, 1000, 0.7f, 1);
	G_FreeEdict(self);
}

static edict_t *
SF_HalfRocket(edict_t *owner, vec3_t start, vec3_t dir, const char *trail)
{
	edict_t *it = SF_Missile(owner, start, dir, 700, NULL, 10);

	SF_SetModel(it, "ghoul/weapon/projectiles/rocket/rocket.ghb");
	VectorSet(it->mins, -1, -1, -1);
	VectorSet(it->maxs, 1, 1, 1);
	it->s.sound = gi.soundindex("weapons/rocket/flylp.wav");
	it->s.modelindex3 = SF_EffectIndex(trail);
	it->s.modelindex4 = SF_EFFECT_ENTITY;
	it->touch = SF_HalfTouch;
	gi.linkentity(it);
	return it;
}

void
SF_SplitThink(edict_t *self)
{
	vec3_t angles, up, dir, start;
	edict_t *half;
	int i;

	VectorCopy(self->s.angles, angles);
	angles[ROLL] = random() * 180;
	AngleVectors(angles, NULL, NULL, up);
	VectorCopy(self->velocity, dir);
	VectorNormalize(dir);
	SF_Effect(SF_EffectIndex("weapons/world/rocketsplit"), self->s.origin, dir, NULL);

	for (i = -1; i <= 1; i += 2)
	{
		VectorMA(self->s.origin, 6.0f * i, up, start);
		half = SF_HalfRocket(self->owner, start, dir, "weapons/world/rockettrail_alt2");
		VectorMA(half->velocity, 48.0f * i, up, half->velocity);
	}

	G_FreeEdict(self);
}

void
SF_FireSplit(edict_t *self, vec3_t start, vec3_t dir)
{
	edict_t *it;
	vec3_t way;
	int i;

	for (i = 0; i < 3; i++)
	{
		way[i] = dir[i] + 0.1f * crandom();
	}

	VectorNormalize(way);
	it = SF_HalfRocket(self, start, way, "weapons/world/rockettrail_alt1");
	it->count = 1;
	it->think = SF_SplitThink;
	it->nextthink = level.time + 0.2f;
}

/* ------------------------------------------------------------- microwaves */

void
SF_FireBeam(edict_t *self, vec3_t start, vec3_t dir, qboolean burst)
{
	vec3_t end, from;
	edict_t *skip = self;
	trace_t tr;
	float over;
	int i, damage;

	VectorMA(start, 1024, dir, end);
	VectorCopy(start, from);

	for (i = 0; i < 12; i++)
	{
		tr = gi.trace(from, NULL, NULL, end, skip, MASK_SHOT);

		if ((tr.fraction == 1.0) || !tr.ent->takedamage)
		{
			break;
		}

		/* (the longer it is held on somebody the worse it is) */
		over = tr.ent->touch_debounce_time - level.time;
		damage = burst ? 240 : (over > 0) ? (int)(over * 15) : 2;
		damage = (damage < 1) ? 1 : damage;

		if (!burst)
		{
			tr.ent->touch_debounce_time = ((over > 0) ? tr.ent->touch_debounce_time : level.time) + 0.2f;
		}

		if (!(level.framenum & 7) || burst)
		{
			SF_EffectOn(SF_EffectIndex("weapons/world/mpgzap"), tr.ent);
		}

		if (tr.ent->client && !self->client)
		{
			damage = SF_ToPlayer(damage);
		}

		if (!burst && tr.ent->classname && !strstr(tr.ent->classname, "boss"))
		{
			SF_Daze(tr.ent, 25);
		}

		T_Damage(tr.ent, self, self, dir, tr.endpos, tr.plane.normal, damage, burst ? 100 : 0,
				burst ? 0 : DAMAGE_NO_KNOCKBACK, MOD_RAILGUN);
		skip = tr.ent;
		VectorMA(tr.endpos, 8, dir, from);
	}

	if (burst)
	{
		SF_EffectTo(SF_EffectIndex(self->client ? "weapons/world/mpgburst" : "weapons/world/gb_dek2"), start, tr.endpos);
	}
}

/* ------------------------------------------------------------ thrown knives */

void
SF_KnifeTouch(edict_t *self, edict_t *other, cplane_t *plane, csurface_t *surf)
{
	edict_t *left;
	vec3_t dir;

	if (other == self->owner)
	{
		return;
	}

	VectorCopy(self->velocity, dir);
	VectorNormalize(dir);

	if (other->takedamage)
	{
		T_Damage(other, self, self->owner ? self->owner : self, dir, self->s.origin,
				plane ? plane->normal : vec3_origin, 60, 0, 0, MOD_BLASTER);
	}
	else if (!(surf && (surf->flags & SURF_SKY)))
	{
		gi.positioned_sound(self->s.origin, g_edicts, CHAN_AUTO, gi.soundindex("weapons/knife/impact.wav"), 0.6f, ATTN_NORM, 0);
	}

	/* (it can be picked up) */
	left = G_Spawn();
	left->classname = "item_weapon_knife";
	VectorMA(self->s.origin, -4, dir, left->s.origin);
	VectorCopy(self->s.angles, left->s.angles);
	left->s.angles[PITCH] = 0;
	left->spawnflags = DROPPED_ITEM;
	SF_SpawnItem(left);
	G_FreeEdict(self);
}

void
SF_FireKnife(edict_t *self, vec3_t start, vec3_t dir)
{
	edict_t *knife = SF_Missile(self, start, dir, 900, NULL, 30);

	knife->movetype = MOVETYPE_TOSS;
	knife->gravity = 0.7f;
	SF_SetModel(knife, "ghoul/enemy/bolt/w_knife.ghb");
	VectorSet(knife->mins, -1, -1, -1);
	VectorSet(knife->maxs, 1, 1, 1);
	knife->avelocity[PITCH] = 1200;
	knife->s.sound = gi.soundindex("weapons/knife/throwloop.wav");
	knife->touch = SF_KnifeTouch;
	gi.linkentity(knife);
}

/* -------------------------------------------------------------- what is held */

typedef struct
{
	const char *classname;
	int kind; /* THROWN_..., or */
} sf_equip_t;

#define EQUIP_GOGGLES -1
#define EQUIP_MEDKIT -2

/* (in the order of the panel's pictures, client/cl_sofhud.c) */
static const sf_equip_t sf_equip[] = {
	{ "item_equip_flashpack", THROWN_FLASHPACK },
	{ "item_equip_c4", THROWN_C4 },
	{ "item_equip_light_goggles", EQUIP_GOGGLES },
	{ "item_equip_claymore", THROWN_CLAYMORE },
	{ "item_equip_medkit", EQUIP_MEDKIT },
	{ "item_equip_grenade", THROWN_GRENADE },
	{ NULL, 0 }
};

static const sf_equip_t *
SF_Equip(const gitem_t *item)
{
	const sf_equip_t *e;

	for (e = sf_equip; item && item->classname && e->classname; e++)
	{
		if (!strcmp(e->classname, item->classname))
		{
			return e;
		}
	}

	return NULL;
}

void
SF_PrecacheEquip(const gitem_t *item)
{
	const sf_equip_t *e = SF_Equip(item);

	if (!e)
	{
		return;
	}


	if (e->kind >= 0)
	{
		SF_PrecacheThrown(e->kind);
	}
	else if (e->kind == EQUIP_GOGGLES)
	{
		gi.soundindex("weapons/goggles/on.wav");
		gi.soundindex("weapons/goggles/off.wav");
	}
	else
	{
		gi.soundindex("dm/healthpu.wav");
	}
}

/* (what a player has as a level begins) */
void
SF_PrecacheEquipHeld(void)
{
	const sf_equip_t *e;
	gitem_t *item;
	int n;

	for (e = sf_equip; e->classname; e++)
	{
		item = FindItemByClassname((char *)e->classname);

		for (n = 0; item && (n < game.maxclients); n++)
		{
			if (game.clients[n].pers.inventory[ITEM_INDEX(item)])
			{
				SF_PrecacheEquip(item);
				break;
			}
		}
	}
}

/* the goggles are on: how much is left in them is how many of them there are */
#define SF_GOGGLES(client) ((client)->enviro_framenum)

void
SF_UseEquip(edict_t *ent, gitem_t *item)
{
	const sf_equip_t *e = SF_Equip(item);
	gclient_t *client = ent->client;
	int *have = &client->pers.inventory[ITEM_INDEX(item)];
	vec3_t start;

	if (!e || !*have || (ent->health <= 0) || SF_Held(ent))
	{
		return;
	}

	if (e->kind == EQUIP_GOGGLES)
	{
		SF_GOGGLES(client) = !SF_GOGGLES(client);
		gi.sound(ent, CHAN_ITEM, gi.soundindex(SF_GOGGLES(client) ? "weapons/goggles/on.wav" : "weapons/goggles/off.wav"),
				0.6f, ATTN_IDLE, 0);
		return;
	}

	/* (one at a time) */
	if (level.time < client->flood_locktill)
	{
		return;
	}

	client->flood_locktill = level.time + 0.4f;

	if (e->kind == EQUIP_MEDKIT)
	{
		if (ent->health >= ent->max_health)
		{
			gi.cprintf(ent, PRINT_HIGH, "You are uninjured, medical attention not necessary.\n");
			return;
		}

		ent->health += 25;
		ent->health = (ent->health > ent->max_health) ? ent->max_health : ent->health;
		gi.sound(ent, CHAN_ITEM, gi.soundindex("dm/healthpu.wav"), 1, ATTN_IDLE, 0);
	}
	else
	{
		SF_Eye(ent, start);

		if (e->kind == THROWN_CLAYMORE)
		{
			VectorCopy(ent->s.origin, start);
			start[2] += 24;
		}
		else if (e->kind == THROWN_GRENADE)
		{
			start[2] -= 8;
		}

		SF_Throw(ent, e->kind, start, client->v_angle);
		gi.sound(ent, CHAN_ITEM, gi.soundindex("weapons/gren/throw.wav"), 0.6f, ATTN_NORM, 0);
	}

	if (!--*have)
	{
		ValidateSelectedItem(ent);
	}
}

/* what is picked up is what will be used, if nothing else is */
void
SF_SelectEquip(gclient_t *client, const gitem_t *item)
{
	int now = client->pers.selected_item;

	if ((now < 0) || !client->pers.inventory[now] || !SF_Equip(&itemlist[now]))
	{
		client->pers.selected_item = ITEM_INDEX(item);
	}
}

/* what he has of it is before him, to be taken again */
void
SF_DropEquip(edict_t *ent)
{
	gclient_t *client = ent->client;
	int now = client->pers.selected_item;
	const sf_equip_t *e = ((now >= 0) && client->pers.inventory[now]) ? SF_Equip(&itemlist[now]) : NULL;
	edict_t *drop;

	/* (goggles that are on are not put away) */
	if (!e || (ent->health <= 0) || SF_Held(ent) || ((e->kind == EQUIP_GOGGLES) && SF_GOGGLES(client)))
	{
		return;
	}

	drop = SF_DropItem(ent, itemlist[now].classname);

	if (drop)
	{
		drop->count = client->pers.inventory[now];
		client->pers.inventory[now] = 0;
		ValidateSelectedItem(ent);
	}
}

/* the status bar has which it is (from 1), and how many */
void
SF_EquipStats(edict_t *ent)
{
	gclient_t *client = ent->client;
	int now = client->pers.selected_item;
	const sf_equip_t *e = ((now >= 0) && client->pers.inventory[now]) ? SF_Equip(&itemlist[now]) : NULL;

	client->ps.stats[STAT_TIMER_ICON] = e ? (short)(e - sf_equip) + 1 : 0;
	client->ps.stats[STAT_TIMER] = e ? client->pers.inventory[now] : 0;
	SF_MissionStats(ent);
}

/* the goggles run down, and fill up again */
void
SF_GogglesFrame(edict_t *ent)
{
	gclient_t *client = ent->client;
	gitem_t *item = FindItemByClassname("item_equip_light_goggles");
	int *have = item ? &client->pers.inventory[ITEM_INDEX(item)] : NULL;
	qboolean on = SF_GOGGLES(client) && have && *have && (ent->health > 0);

	if (on && !(level.framenum % 3) && (--*have <= 1))
	{
		*have = 1;
		on = false;
		gi.sound(ent, CHAN_ITEM, gi.soundindex("weapons/goggles/off.wav"), 0.6f, ATTN_IDLE, 0);
	}
	else if (!on && have && *have && (*have < 100) && !(level.framenum % 5))
	{
		++*have;
	}

	SF_GOGGLES(client) = on;

	if (on)
	{
		client->ps.rdflags |= RDF_BRIGHT;
	}
	else
	{
		client->ps.rdflags &= ~RDF_BRIGHT;
	}
}
