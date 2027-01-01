/*
 * This file is part of vitaQuakeII and is distributed under the terms of
 * the GNU General Public License, version 2 or later (see LICENSE).
 */

/* Soldier of Fortune: what shots and blasts do to somebody besides killing
 * him. Where he is wounded, how badly and what he has lost is in his skin
 * number (ghoulkit.h); how much each place has taken in two numbers of his
 * that are none of a person's else. */

#include "../header/local.h"
#include "../../qcommon/ghoulkit.h"
#include "sf_effects.h"
#include "sf_models.h"

qboolean GhoulKit_Cut(const char *name, int limb, qboolean own, int frame,
		float *at);

#define G_TAKEN1(ent) ((ent)->light_level) /* six bits a place, tens */
#define G_TAKEN2(ent) ((ent)->monsterinfo.power_armor_power)
#define TAKEN_MOST 63

#define LIMBS_FLYING 12 /* at a time */
#define KIND_FLESH 32

/* (of one blast: so many are torn to pieces, and no more) */
static int sf_burstframe, sf_bursts;

static int
SF_Taken(const edict_t *who, int place)
{
	return (((place < 5) ? G_TAKEN1(who) : G_TAKEN2(who)) >> (place % 5 * 6)) & TAKEN_MOST;
}

/* one more hurt there; how much that is in all */
static int
SF_Take(edict_t *who, int place, int tens)
{
	int all = SF_Taken(who, place) + tens, at = place % 5 * 6;
	int *in = (place < 5) ? &G_TAKEN1(who) : &G_TAKEN2(who);

	all = (all > TAKEN_MOST) ? TAKEN_MOST : all;
	*in = (*in & ~(TAKEN_MOST << at)) | (all << at);
	return all;
}

static void
SF_SetWound(edict_t *who, int place, int bad)
{
	int at = PERSON_WOUND_SHIFT(place);
	unsigned skin = (unsigned)who->s.skinnum;

	if (gi.cvar("lock_gorezones", "0", 0)->value)
	{
		return;
	}

	if (place >= WOUND_ARM_L)
	{
		skin |= (bad > 0) ? 1u << at : 0;
	}
	else if (((skin >> at) & 3) < (unsigned)bad)
	{
		skin = (skin & ~(3u << at)) | ((unsigned)bad << at);
	}

	who->s.skinnum = (int)skin;
}

/* from his space into the world's */
void
SF_OfHim(const edict_t *who, const float *in, vec3_t out)
{
	vec3_t forward, right, up;
	float size = who->s.modelindex2 ? who->s.modelindex2 / 32.0f : 1;

	AngleVectors((float *)who->s.angles, forward, right, up);
	VectorCopy(who->s.origin, out);
	VectorMA(out, in[0] * size, forward, out);
	VectorMA(out, -in[1] * size, right, out);
	VectorMA(out, in[2] * size, up, out);
}

qboolean
SF_BloodSeen(void)
{
	return !gi.cvar("lock_blood", "0", 0)->value;
}

static void
SF_Blood(const char *name, vec3_t at, vec3_t dir)
{
	if (SF_BloodSeen())
	{
		SF_Effect(SF_EffectIndex(name), at, dir, NULL);
	}
}

void
SF_LimbTouch(edict_t *self, edict_t *other, cplane_t *plane, csurface_t *surf)
{
	/* (without a plane somebody walks over it) */
	if ((other == self->owner) || !plane)
	{
		return;
	}

	if (!self->count++)
	{
		gi.sound(self, CHAN_AUTO, gi.soundindex("impact/gore/limbfall.wav"), 0.6f, ATTN_NORM, 0);
	}

	/* (half of somebody is too much to stand on its end; he lies when what
	 * is left of a bounce is what SV_Physics_Toss stops) */
	if ((plane->normal[2] > 0.7f) && (self->velocity[2] > -120) &&
		(PERSON_ROOT(self->s.skinnum) == HALF_UPPER))
	{
		self->s.angles[PITCH] = (sin(self->s.angles[PITCH] * M_PI / 180) > 0) ? 88 : -88;
		self->s.angles[ROLL] = 0;
	}

	if (VectorLength(self->velocity) < 40)
	{
		VectorClear(self->avelocity);
	}
	else if (self->count < 4)
	{
		SF_Blood("gore/danglyblood", self->s.origin, plane->normal);
	}
}

/* what is cut off flies the way of the blow */
static edict_t *
SF_ThrowLimb(edict_t *who, int limb, vec3_t dir)
{
	edict_t *it = NULL, *first = NULL;
	float cut[3];
	vec3_t v;
	int i, count = 0;

	if (!GhoulKit_Cut(who->model, (limb == HALF_UPPER) ? 0 : limb, true, who->s.frame, cut))
	{
		return NULL;
	}

	while ((it = G_Find(it, FOFS(classname), "sf_limb")) != NULL)
	{
		count++;
		first = (!first || (it->timestamp < first->timestamp)) ? it : first;
	}

	if (count >= LIMBS_FLYING)
	{
		G_FreeEdict(first);
	}

	it = G_Spawn();
	it->classname = "sf_limb";
	it->model = who->model;
	it->timestamp = level.time;
	it->owner = who;
	it->s.renderfx = who->s.renderfx;
	it->s.modelindex = who->s.modelindex;
	it->s.modelindex2 = who->s.modelindex2;
	it->s.frame = who->s.frame;
	it->s.skinnum = (int)((GhoulKit_SetFace(who->s.skinnum, FACE_DEAD) & ~((limb <= LIMBS) ? PERSON_LOST(limb) : 0)) |
			((unsigned)limb << PERSON_ROOT_SHIFT) | PERSON_NOWEAPON);
	VectorCopy(who->s.angles, it->s.angles);
	SF_OfHim(who, cut, it->s.origin);
	VectorCopy(it->s.origin, it->s.old_origin);
	VectorSubtract(it->s.origin, who->s.origin, v);
	VectorNormalize(v);

	for (i = 0; i < 3; i++)
	{
		it->velocity[i] = crandom() * 50 + v[i] * (60 + random() * 60) + dir[i] * (60 + random() * 80);
		it->avelocity[i] = crandom() * 240;
	}

	it->velocity[2] += 100;
	it->movetype = MOVETYPE_BOUNCE;
	it->solid = SOLID_TRIGGER; /* (it is told when it hits something) */
	it->clipmask = MASK_SOLID;
	VectorSet(it->mins, -3, -3, -3);
	VectorSet(it->maxs, 3, 3, 3);

	if (limb == HALF_UPPER)
	{
		it->mins[2] = -7;
	}

	it->touch = SF_LimbTouch;
	it->think = G_FreeEdict;
	it->nextthink = level.time + 40 + random() * 20;
	gi.linkentity(it);
	SF_EffectOn(SF_EffectIndex("gore/stumpblood"), it);
	return it;
}

/* He loses it. False: he cannot, or has already. */
static qboolean
SF_Sever(edict_t *who, int limb, vec3_t dir, qboolean flies)
{
	/* (what a limb is on, or itself) */
	static const byte on[LIMBS + 1] = { 0, LIMB_HEAD, LIMB_ARM_L, LIMB_ARM_R, LIMB_ARM_L, LIMB_ARM_R,
		LIMB_LEG_L, LIMB_LEG_R, LIMB_LEG_L, LIMB_LEG_R };
	float cut[3];
	vec3_t at, up = { 0, 0, 1 };

	if ((who->s.skinnum & (PERSON_LOST(limb) | PERSON_LOST(on[limb]))) ||
		!GhoulKit_Cut(who->model, limb, false, who->s.frame, cut) || gi.cvar("lock_sever", "0", 0)->value)
	{
		return false;
	}

	SF_OfHim(who, cut, at);

	if (limb == LIMB_HEAD)
	{
		SF_Chunks(at, dir, 1 + randk() % 3, 1, KIND_FLESH, 35, vec3_origin);
		SF_Chunks(at, dir, 3 + randk() % 4, 4, KIND_FLESH, 35, vec3_origin);
		SF_Blood("gore/headcloud", at, up);
		gi.sound(who, CHAN_BODY, gi.soundindex("impact/gore/headexp.wav"), 0.6f, ATTN_NORM, 0);
	}
	else if (flies)
	{
		SF_ThrowLimb(who, limb, dir);
	}

	who->s.skinnum |= (int)PERSON_LOST(limb);
	SF_Blood("gore/bloodcloud", at, up);
	SF_Blood("gore/stumpblood", at, up);
	return true;
}

/*
 * A shot goes into a part of somebody (dead or not), before he is hurt by it.
 * heavy: it is one that takes a limb off if it kills.
 */
void
SF_Wound(edict_t *who, const char *part, int damage, vec3_t dir, vec3_t point, qboolean heavy)
{
	int limb = GhoulKit_LimbOf(part), place, all, bad;
	qboolean kills = (damage >= who->health), behind;
	vec3_t forward;

	AngleVectors(who->s.angles, forward, NULL, NULL);
	behind = DotProduct(forward, dir) > 0;

	switch (limb)
	{
		case 0:
			place = strstr(part, "HIPS") ? WOUND_GUT_F : WOUND_CHEST_F;
			place += behind;
			break;
		case LIMB_HEAD:
			place = WOUND_HEAD_F + behind;
			break;
		case LIMB_ARM_L:
		case LIMB_FOREARM_L:
			place = WOUND_ARM_L;
			break;
		case LIMB_ARM_R:
		case LIMB_FOREARM_R:
			place = WOUND_ARM_R;
			break;
		case LIMB_LEG_L:
		case LIMB_CALF_L:
			place = WOUND_LEG_L;
			break;
		default:
			place = WOUND_LEG_R;
			break;
	}

	all = (who->health > 0) ? ((damage < who->health) ? damage : who->health) : damage;
	all = SF_Take(who, place, (all < 10) ? 1 : (all + 5) / 10);
	bad = (all <= 10) ? 1 : (all <= 20) ? 2 : 3;
	SF_SetWound(who, place, bad);

	if (!kills)
	{
		return;
	}

	/* (it comes out on the other side) */
	if ((who->health > 0) && (place < WOUND_ARM_L))
	{
		SF_SetWound(who, place ^ 1, 3);
	}

	SF_Blood("gore/bloodcloud_s", point, dir);

	if (limb && (heavy || (all > 50)))
	{
		SF_Sever(who, limb, dir, true);
	}
}

/* Something went off by somebody and left nothing, or not much, of him:
 * what flies is told by the number of others that did. */
void
SF_TearApart(edict_t *who, vec3_t from)
{
	static const int limbs[] = { LIMB_HEAD, LIMB_ARM_L, LIMB_ARM_R, LIMB_FOREARM_L, LIMB_FOREARM_R, LIMB_LEG_L, LIMB_LEG_R,
		LIMB_CALF_L, LIMB_CALF_R };
	vec3_t dir, d, up = { 0, 0, 1 };
	int i, k, flown = 0;

	if (gi.cvar("lock_sever", "0", 0)->value || (who->svflags & SVF_NOCLIENT))
	{
		return;
	}

	(*SF_Count(SF_GIBS))++;

	if (sf_burstframe != level.framenum)
	{
		sf_burstframe = level.framenum;
		sf_bursts = 0;
	}

	VectorSubtract(who->s.origin, from, dir);
	VectorNormalize(dir);

	if (sf_bursts++ < 4)
	{
		SF_Blood("gore/hugeburst2", who->s.origin, up);
	}

	for (i = 0; i < (int)(sizeof(limbs) / sizeof(limbs[0])); i++)
	{
		if (randk() & 1)
		{
			continue;
		}

		for (k = 0; k < 3; k++)
		{
			d[k] = dir[k] + ((k == 2) ? 1 + random() : crandom() * 1.5f);
		}

		if (SF_Sever(who, limbs[i], d, (flown < 3) && (sf_bursts <= 4)) && (limbs[i] != LIMB_HEAD))
		{
			flown++;
		}
	}

	/* (what is left of him above the waist) */
	if ((flown < 2) && (sf_bursts <= 2) && !(randk() % 3))
	{
		VectorSet(d, dir[0] + crandom() * 1.5f, dir[1] + crandom() * 1.5f, dir[2] + 1 + random());
		SF_ThrowLimb(who, HALF_UPPER, d);
	}

	SF_Chunks(who->s.origin, up, 6, 1, KIND_FLESH, 35, vec3_origin);
	SF_Effect(SF_EffectIndex("gore/gibbody"), who->s.origin, up, NULL);

	/* (he is not there any more; what waits for him to be dead has been told) */
	who->svflags |= SVF_NOCLIENT;
	who->solid = SOLID_NOT;
	who->takedamage = DAMAGE_NO;
	who->movetype = MOVETYPE_NONE;
	who->s.sound = 0;
	who->think = G_FreeEdict;
	who->nextthink = level.time + 1;
	gi.linkentity(who);
}

/* He is cut in two at the waist, and his legs stay where they were. False: he
 * cannot be. */
qboolean
SF_CutInTwo(edict_t *who, vec3_t dir)
{
	vec3_t up = { 0, 0, 1 };
	edict_t *half;

	if (PERSON_ROOT(who->s.skinnum))
	{
		return true; /* (he is already) */
	}

	if (gi.cvar("lock_sever", "0", 0)->value)
	{
		return false;
	}

	half = SF_ThrowLimb(who, HALF_UPPER, dir);

	if (!half)
	{
		return false;
	}

	who->s.skinnum = (int)(GhoulKit_SetFace(who->s.skinnum, FACE_DEAD) | ((unsigned)HALF_LOWER << PERSON_ROOT_SHIFT) | PERSON_NOWEAPON);
	SF_Blood("gore/hugeburst2", half->s.origin, up);
	SF_Chunks(half->s.origin, up, 6, 1, KIND_FLESH, 35, vec3_origin);
	return true;
}

void
SF_PrecacheGore(void)
{
	static const char *effects[] = { "stumpblood", "bloodcloud", "bloodcloud_s", "headcloud", "hugeburst2", "gibbody", "danglyblood" };
	int i;

	for (i = 0; i < (int)(sizeof(effects) / sizeof(effects[0])); i++)
	{
		SF_EffectIndex(va("gore/%s", effects[i]));
	}

	SF_EffectIndex("environ/gb_exitw");
	gi.soundindex("impact/gore/limbfall.wav");
	gi.soundindex("impact/gore/headexp.wav");

	/* (there before the first of them is shot) */
	gi.cvar("lock_gorezones", "0", 0);
	gi.cvar("lock_sever", "0", 0);
	gi.cvar("lock_deaths", "0", 0);
	gi.cvar("lock_blood", "0", 0);
}

/* What a frame changes (g_state.c) */
void
SF_VisitGore(void (*visit)(void *, void *, int), void *ctx)
{
	visit(ctx, &sf_burstframe, (int)sizeof(sf_burstframe));
	visit(ctx, &sf_bursts, (int)sizeof(sf_bursts));
}
