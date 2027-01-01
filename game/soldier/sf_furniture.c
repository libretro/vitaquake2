/*
 * This file is part of vitaQuakeII and is distributed under the terms of
 * the GNU General Public License, version 2 or later (see LICENSE).
 */

/* Soldier of Fortune: furniture is shot to pieces one at a time. What a
 * piece of it is made of are the pieces of its kit (ghoulkit.c), in that
 * order; one that is gone has its bit in the thing's picture number. On what
 * legs are left it stands, leans or lies. */

#include "../header/local.h"
#include "sf_effects.h"

#define GONE(ent, part) (((ent)->s.skinnum >> (15 + (part))) & 1)

/* qcommon/ghoulkit.c */
qboolean GhoulKit_PieceBox(const char *name, int piece, float *mins, float *maxs);

typedef struct
{
	const char *classname, *kit;
	int parts, legs; /* (the legs are the first) */
	int front, rear, left; /* which are at that side, a bit for each; the others: 0xf less it */
	float pitch, roll; /* how far it leans */
	float leans, lies; /* how low it is then */
} sf_furniture_t;

static const sf_furniture_t sf_furniture[] = {
	{ "light_generic_candelabra", "ghoul/:candelabra", 3, 0, 0, 0, 0, 0, 0, 0, 0 },
	{ "misc_castle_chair", "ghoul/:castle_chair", 5, 4, 3, 12, 10, 38, 40, -6, -2 },
	{ "misc_castle_chair_big", "ghoul/:castle_chair_big", 5, 2, 0, 0, 2, 0, 40, -8.7f, -2 },
	{ "misc_generic_bench", "ghoul/:bench", 1, 0, 0, 0, 0, 0, 0, 0, 0 },
	{ "misc_generic_bookshelf", "ghoul/:bookshelf", 3, 0, 0, 0, 0, 0, 0, 0, 0 },
	{ "misc_generic_bunk", "ghoul/:bunk", 4, 0, 0, 0, 0, 0, 0, 0, 0 },
	{ "misc_generic_chair_legs", "ghoul/:chair_legs", 4, 4, 3, 12, 6, 40, 40, -6, 4 },
	{ "misc_generic_table1", "ghoul/:table1", 5, 4, 10, 5, 12, 20, 30, -7, 9 }
};

/* where what hurts somebody or something just now hits, and its way
 * (T_Damage, before it tells who is hurt) */
static vec3_t sf_hit_at, sf_hit_way;

void
SF_HitAt(const vec3_t at, const vec3_t way)
{
	VectorCopy(at, sf_hit_at);
	VectorCopy(way, sf_hit_way);
}

void
SF_LastHit(vec3_t at, vec3_t way)
{
	VectorCopy(sf_hit_at, at);
	VectorCopy(sf_hit_way, way);
}

static const sf_furniture_t *
SF_Furniture(const edict_t *ent)
{
	int i;

	for (i = 0; i < (int)(sizeof(sf_furniture) / sizeof(sf_furniture[0])); i++)
	{
		if (!strcmp(sf_furniture[i].classname, ent->classname))
		{
			return &sf_furniture[i];
		}
	}

	return NULL;
}

static void
SF_IntoModel(edict_t *self, const vec3_t v, float size, vec3_t out)
{
	vec3_t forward, right, up;

	AngleVectors(self->s.angles, forward, right, up);
	out[0] = DotProduct(v, forward) / size;
	out[1] = -DotProduct(v, right) / size;
	out[2] = DotProduct(v, up) / size;
}

/* the piece that the shot comes to first: 0 if it is what the others are on,
 * or none */
static int
SF_PartHit(edict_t *self, const sf_furniture_t *f)
{
	float mins[3], maxs[3], enter, leave, a, b, t, first = 9999;
	float size = self->s.modelindex2 ? self->s.modelindex2 / 32.0f : 1;
	vec3_t v, at, way;
	int i, j, part = 0;

	VectorSubtract(sf_hit_at, self->s.origin, v);
	SF_IntoModel(self, v, size, at);
	SF_IntoModel(self, sf_hit_way, 1, way);

	if (VectorNormalize(way) < 0.1f)
	{
		return 0;
	}

	/* (a bookcase is open to its shelves, which its box is not) */
	i = !strcmp(f->classname, "misc_generic_bookshelf");

	for (; i <= f->parts; i++)
	{
		if ((i && GONE(self, i)) || !GhoulKit_PieceBox(f->kit, i, mins, maxs))
		{
			continue;
		}

		enter = -4;
		leave = 200;

		for (j = 0; j < 3; j++)
		{
			a = mins[j] - (i ? 2 : 0) - at[j];
			b = maxs[j] + (i ? 2 : 0) - at[j];

			if (fabs(way[j]) < 0.0001f)
			{
				leave = ((a > 0) || (b < 0)) ? -99 : leave;
				continue;
			}

			a /= way[j];
			b /= way[j];

			if (a > b)
			{
				t = a;
				a = b;
				b = t;
			}

			enter = (a > enter) ? a : enter;
			leave = (b < leave) ? b : leave;
		}

		if ((enter <= leave) && (enter < first))
		{
			first = enter;
			part = i;
		}
	}

	return part;
}

/* a piece is gone; with what is left of it, if that is to be seen */
static void
SF_Loses(edict_t *self, const sf_furniture_t *f, int part, qboolean pieces)
{
	float mins[3], maxs[3];
	vec3_t forward, right, up, at, none;
	int kind, surface;

	self->s.skinnum |= 1 << (15 + part);

	if (!pieces || !GhoulKit_PieceBox(f->kit, part, mins, maxs))
	{
		return;
	}

	AngleVectors(self->s.angles, forward, right, up);
	VectorMA(self->s.origin, (mins[0] + maxs[0]) / 2, forward, at);
	VectorMA(at, -(mins[1] + maxs[1]) / 2, right, at);
	VectorMA(at, (mins[2] + maxs[2]) / 2, up, at);
	VectorClear(none);
	SF_MadeOf(self, &kind, &surface);

	if (!strcmp(f->classname, "light_generic_candelabra"))
	{
		kind = 31;
		surface = 35;
	}

	SF_Chunks(at, none, 5, 1, kind, surface, none);
}

static void
SF_Tilts(edict_t *self, float pitch, float roll, float low)
{
	self->s.angles[PITCH] += pitch;
	self->s.angles[ROLL] += roll;
	self->mins[2] = (low < self->maxs[2] - 1) ? low : self->maxs[2] - 1;
	gi.linkentity(self);
	SF_ThingSinks(self);
}

/* On what is left of its legs. (pos1: how it stood) */
static void
SF_Stands(edict_t *self, const sf_furniture_t *f)
{
	int i, left = 0, count = 0, all = (1 << f->legs) - 1;
	qboolean table = !strcmp(f->classname, "misc_generic_table1");
	qboolean leant = (self->s.angles[PITCH] != self->pos1[PITCH]) || (self->s.angles[ROLL] != self->pos1[ROLL]);
	qboolean back = table && !GONE(self, 5);

	for (i = 1; i <= f->legs; i++)
	{
		if (!GONE(self, i))
		{
			left |= 1 << (i - 1);
			count++;
		}
	}

	if (count >= 3)
	{
		return;
	}

	/* (one or two that do not hold it break too) */
	if (!table && !leant && (f->legs == 4) && count &&
		((count == 1) || ((left != f->front) && (left != f->rear) && (left != f->left) && (left != (all & ~f->left)))))
	{
		for (i = 1; i <= f->legs; i++)
		{
			if (left & (1 << (i - 1)))
			{
				SF_Loses(self, f, i, true);
			}
		}

		left = 0;
	}

	if (!left)
	{
		/* (what is at a table's side holds it up still) */
		if (!back)
		{
			VectorCopy(self->pos1, self->s.angles);
			SF_Tilts(self, 0, 0, f->lies);
		}

		return;
	}

	if (leant)
	{
		return;
	}

	if (!(left & ~f->left))
	{
		SF_Tilts(self, 0, f->roll, f->leans);
	}
	else if (!(left & f->left) && !back)
	{
		SF_Tilts(self, 0, -f->roll, f->leans);
	}
	else if (f->front && !(left & f->front) && !back)
	{
		SF_Tilts(self, f->pitch, 0, f->leans);
	}
	else if (f->rear && !(left & f->rear) && !back)
	{
		SF_Tilts(self, -f->pitch, 0, f->leans);
	}
}

/* Two beds (2: the upper, 3: the lower) between two sides (1: the rear, 4:
 * the front) */
static void
SF_BunkStands(edict_t *self, const sf_furniture_t *f)
{
	qboolean rear = !GONE(self, 1), front = !GONE(self, 4), upper = !GONE(self, 2), lower = !GONE(self, 3);
	float lean;

	if (rear && front)
	{
		return;
	}

	VectorCopy(self->pos1, self->s.angles);

	if (!rear && !front)
	{
		if (upper && lower)
		{
			SF_Loses(self, f, 2, true);
		}

		SF_Tilts(self, 0, 0, (lower || !upper) ? -20 : 14);
		return;
	}

	lean = lower ? 6 : upper ? 30 : 90;
	SF_Tilts(self, front ? -lean : lean, 0, lower ? -24 : upper ? -10 : -3);
}

/* (it goes over, away from where it is hit, if there is room) */
static void
SF_BenchFalls(edict_t *self)
{
	vec3_t forward, up, to, v;
	qboolean behind;
	trace_t tr;
	float d;

	AngleVectors(self->s.angles, forward, NULL, up);

	if (up[2] <= 0.9f)
	{
		return;
	}

	VectorSubtract(sf_hit_at, self->s.origin, v);
	behind = DotProduct(v, forward) <= 0;
	d = behind ? 20.0f : -20.0f;
	VectorMA(self->s.origin, d * 5, forward, to);
	tr = gi.trace(self->s.origin, NULL, NULL, to, self, MASK_SOLID);

	if (tr.fraction < 1)
	{
		return;
	}

	/* (its room stays where it was) */
	self->s.angles[PITCH] = behind ? 70 : -90;
	VectorScale(forward, d, v);
	v[2] = behind ? -7 : 0;
	VectorAdd(self->s.origin, v, self->s.origin);
	VectorSubtract(self->mins, v, self->mins);
	VectorSubtract(self->maxs, v, self->maxs);
	gi.linkentity(self);
}

void
SF_FurnitureHit(edict_t *self)
{
	const sf_furniture_t *f = SF_Furniture(self);
	int part;

	if (!f)
	{
		return;
	}

	part = SF_PartHit(self, f);
	SF_ThrowsOff(self);

	if (!strcmp(f->classname, "misc_generic_bench"))
	{
		SF_BenchFalls(self);
	}

	if (!part)
	{
		return;
	}

	/* (a shelf is only gone, and a leg that the others make up for) */
	SF_Loses(self, f, part, strcmp(f->classname, "misc_generic_bookshelf") != 0);

	if (!strcmp(f->classname, "misc_generic_bunk"))
	{
		SF_BunkStands(self, f);
	}
	else if (!strcmp(f->classname, "misc_castle_chair_big") && (part == 5))
	{
		/* (the arms are held by the back) */
		if (!GONE(self, 3))
		{
			SF_Loses(self, f, 3, true);
		}

		if (!GONE(self, 4))
		{
			SF_Loses(self, f, 4, true);
		}
	}
	else if (f->legs && ((part <= f->legs) || !strcmp(f->classname, "misc_generic_table1")))
	{
		SF_Stands(self, f);
	}

	gi.linkentity(self);
}

qboolean
SF_IsFurniture(edict_t *ent)
{
	if (!SF_Furniture(ent))
	{
		return false;
	}

	VectorCopy(ent->s.angles, ent->pos1);
	return true;
}

/* ------------------------------------------------------ an office chair's seat */

/* It is a thing of its own once it turns: "teamchain". (accel: how fast, in
 * radians a second) */
void
SF_SeatHit(edict_t *self, edict_t *by, int damage)
{
	edict_t *seat = self->teamchain;
	vec3_t d, r;
	float c, w;

	VectorSubtract(by->s.origin, self->s.origin, d);
	VectorNormalize(d);
	VectorSubtract(sf_hit_at, self->s.origin, r);
	c = d[0] * r[1] - d[1] * r[0];

	if (fabs(c) < 0.01f)
	{
		return;
	}

	if (!seat)
	{
		seat = G_Spawn();
		seat->classname = "sf_seat";
		VectorCopy(self->s.origin, seat->s.origin);
		VectorCopy(self->s.angles, seat->s.angles);
		seat->s.skinnum = self->s.skinnum & 255;
		seat->s.modelindex2 = self->s.modelindex2;
		SF_SetModel(seat, "ghoul/objects/generic/chair_office/top.ghb");
		gi.linkentity(seat);
		self->teamchain = seat;
		self->s.skinnum |= 1 << 16;
	}

	w = damage * 0.1f;
	w = (w > 30) ? 30 : w;
	self->accel += (c > 0) ? w : -w;
	self->accel = (self->accel > 31) ? 31 : (self->accel < -31) ? -31 : self->accel;
}

/* false: it stands still again */
qboolean
SF_SeatTurns(edict_t *self)
{
	edict_t *seat = self->teamchain;
	float fast = (float)fabs(self->accel);

	if (!seat || !seat->inuse)
	{
		return false;
	}

	seat->s.angles[YAW] = (float)fmod(seat->s.angles[YAW] + self->accel * 5.73f, 360);

	if (level.framenum % 5)
	{
		return true;
	}

	if ((fast > 3.9f) || ((fast > 1.95f) && ((level.framenum / 5) % 7 < 3)))
	{
		gi.sound(self, CHAN_BODY, gi.soundindex("impact/chair/squeak1.wav"), 0.8f, ATTN_NORM, 0);
	}

	self->accel *= 0.75f;

	if (fast * 0.75f < 0.3f)
	{
		self->accel = 0;
		return false;
	}

	return true;
}
