/*
 * This file is part of vitaQuakeII and is distributed under the terms of
 * the GNU General Public License, version 2 or later (see LICENSE).
 */

/* Soldier of Fortune's effects: smoke, fire, sparks, water, what flies about.
 *
 * An effect (effects/NAME.eft) is up to ten parts: what sends out particles,
 * a sound, a light, a mark on a wall. One that is seen (fx_t) is somewhere, or
 * goes along with an entity or a particle, and lasts for as long as any of
 * its particles does. All of them go a sixtieth of a second at a time, and a
 * particle is handed to the renderer as a quad (ref.h), or as an entity if it
 * is a model. The effects are read as a level loads, with those they make in
 * turn; what they need as they are seen is all there from then on.
 *
 * The files are what the game's own editor left of its memory: a record of
 * each part, of which some lengths go by its version, with floats for its
 * numbers. Names have anything at all after their end.
 */

#include "client.h"
#include "../qcommon/savestate.h"
#include "../game/soldier/sf_effects.h"
#include "../game/soldier/sf_models.h"

/* qcommon/ghoulkit.c */
qboolean GhoulKit_Bolt (const char *name, const char *held, const char *bolt, int frame, float m[4][3]);
qboolean GhoulKit_Event (const char *name, int sequence, int n, float *ms, const char **type, const char **what);

extern void vectoangles2 (vec3_t value1, vec3_t angles);

#define FX_DEFS			320
#define FX_PARTS		10
#define FX_RUNNING		256
#define FX_PARTICLES	1024
#define FX_MARKS		96
#define FX_STEP			(1.0/60)
#define FX_BEHIND		0.2

enum { PART_EMITTER, PART_SOUND, PART_LIGHT, PART_MARK, PART_VIEW };

/* an emitter's flags */
#define EMIT_ATTACHED	0x01
#define EMIT_BYELEMENT	0x02
#define EMIT_BYTIME		0x04
#define EMIT_FARLESS	0x10
#define EMIT_OUTWARD	0x20

/* what its scale is of */
#define SCALE_VELOCITY	0x01
#define SCALE_ACCEL		0x02
#define SCALE_HEIGHT	0x04
#define SCALE_WIDTH		0x08
#define SCALE_ALPHA		0x10
#define SCALE_LIFE		0x20

/* a particle's flags */
#define PF_SQUARE		0x00001
#define PF_LIT			0x00002
#define PF_ADD			0x00004
#define PF_DARKEN		0x00008
#define PF_SOLID		0x00010
#define PF_OLDLINEAR	0x00020
#define PF_FADETRAIL	0x00040
#define PF_SHRINKTRAIL	0x00080
#define PF_WORLDACCEL	0x00100
#define PF_FLICKER		0x00200
#define PF_MAYBEADD		0x00400
#define PF_TOPOINT		0x01000
#define PF_ONEFRAME		0x02000
#define PF_DIESONHIT	0x08000
#define PF_NOSCALE		0x10000
#define PF_STOPS		0x40000
#define PF_NODEPTH		0x80000

enum { LOOK_SPRITE, LOOK_LINE, LOOK_FLAT, LOOK_MODEL, LOOK_DEBRIS };

enum { PUFF_SMOKE, PUFF_DIRT, PUFF_POWDER, PUFFS };
enum { HOLE_NONE, HOLE_STONE, HOLE_METAL, HOLE_WOOD, HOLE_GLASS, HOLES };
enum { HIT_NONE, HIT_STONE, HIT_METAL, HIT_METAL2, HIT_METAL3, HIT_WATER, HIT_WOOD, HIT_GRASS, HIT_GRAVEL,
	HIT_SAND, HIT_SNOW, HIT_GLASS, HITS };
enum { DOES_CHIP, DOES_DUST, DOES_FLESH, DOES_GLASS, DOES_SPARK, DOES_SPLASH, DOES_GREEN, DOES_ORANGE,
	DOES_BROWN, DOES_RED, DOES_BLACK, DOES_WATER, DOES_OIL, DOES_CHEMICAL, DOES_COMPUTER, DOES_PANEL,
	DOES_STEAM, DOES };

/* what else is heard of a shot (NOISE_...), and how many there are of each */
#define NOISE_SOUNDS	24
static const struct { const char *name; int count; } fx_noises[NOISES] = {
	{ "flyby/flyby", 4 }, { "crack/crack", 3 }, { "rics/ric", 6 }, { "tink/gen", 2 }, { "tink/metal", 3 },
	{ "tink/shot", 3 }, { "tink/hvy", 3 }
};

typedef struct { float lo, hi; } range_t;

typedef struct
{
	int		type;
	range_t	after;				/* seconds from the effect's start */
	/* a sound: how loud and how soon it is not; a light: its radius, and
	 * its life and color as a particle's; a mark: its sizes in "low", how it
	 * grows in "high" and which way it lies in "style" */
	range_t	loud, fade;
	struct sfx_s	*sfx;

	int		style, elements, flags, targets;
	range_t	delay, duration;
	vec3_t	low, high;
	float	radius, element[2], time[2], spacing;

	range_t	velocity[3], accel[3];
	int		look, point2;
	range_t	height[2], width[2], length;
	struct image_s	*image;
	struct model_s	*model;
	range_t	life, color[3], alpha;
	float	alphaleast, traillife, trailevery;
	range_t	angle, turn;
	int		how;				/* PF_... */
	vec3_t	mins, maxs;
	float	bounce;
	int		onhit, trail;		/* effects, or -1 */
	range_t	angles[3], spin[3];
	int		alphastyle, colorstyle;
} fxpart_t;

typedef struct
{
	char	name[MAX_QPATH];
	int		numparts;			/* 0: there is nothing of it */
	fxpart_t	*parts;
	range_t	again;
} fxdef_t;

typedef struct
{
	int		def;				/* and one; 0: free */
	int		entity;				/* it goes along with, or 0 */
	int		particle;			/* the same, and one */
	unsigned	birth;			/* of that particle */
	int			held;				/* the weapon in the hand it is at, or 0 */
	char		bolt[16];			/* ...and what of it */
	qboolean	loose;			/* what it went along with is gone */
	double	start;
	vec3_t	origin, axis[3], to;
	float	scale;
	double	when[FX_PARTS], end[FX_PARTS];	/* the next time; -1: it is over */
	int		first[FX_PARTS], last[FX_PARTS];	/* its particles, and one */
} fx_t;

typedef struct
{
	int		next;				/* and one */
	unsigned	birth;			/* 0: free */
	const fxpart_t	*part;
	int		how;
	qboolean	attached, still, copy, seen;
	double	born, die, trailed;
	vec3_t	origin, velocity, accel;
	vec3_t	end, endvelocity, endaccel;
	vec3_t	at;					/* (attached) where from the effect */
	float	ahead;				/* a line's end is where it will be then */
	float	height, width, dheight, dwidth;
	float	angle, turn;
	float	color[3], alpha, dalpha;
	vec3_t	angles, spin;
} fxbit_t;

typedef struct
{
	struct image_s	*image;		/* NULL: free */
	vec3_t	origin, up, right;
	double	born;
	float	size, grown, accel, growth;
	byte	rgba[4];
} fxmark_t;

/* (all of it a level's, of a game that has effects) */
typedef struct
{
	fxdef_t	defs[FX_DEFS];
	int		numdefs;
	short	slots[SF_EFFECTS];	/* a configstring's effect, or -1 */
	fx_t	running[FX_RUNNING];
	fxbit_t	bits[FX_PARTICLES];
	int		freebit;			/* and one */
	unsigned	births;
	fxmark_t	marks[FX_MARKS];
	/* what shots do */
	fxpart_t	puffs[PUFFS];
	int			does[DOES], dust;	/* effects */
	struct image_s	*holes[HOLES], *blood[3];
	struct sfx_s	*hits[HITS];
	/* who walks on what: four steps, and both feet at once */
	struct sfx_s	*steps[HITS][5], *fall;
	struct sfx_s	*noises[NOISE_SOUNDS];
	struct image_s	*feet[2];			/* left, right */
	double		quiet[DOES], heard;	/* until then it does not again */
	int		nextmark;
	double	now;
	/* an entity's: which effect it had, and when it is begun again */
	short	entity[MAX_EDICTS];
	double	again[MAX_EDICTS];
} fxstate_t;

static fxstate_t	*fx;

/* what a wall is made of: the color of its dust, what a hole in it looks
 * like, how it sounds, and what comes of it besides */
typedef struct
{
	byte	r, g, b;
	byte	hole, hit, does;
} fxmaterial_t;

static const fxmaterial_t	fx_materials[IMPACT_MATERIALS] = {
	{ 96, 96, 96, HOLE_STONE, HIT_STONE, DOES_CHIP },
	{ 250, 250, 250, HOLE_METAL, HIT_METAL, DOES_SPARK },
	{ 180, 140, 100, HOLE_STONE, HIT_SAND, DOES_DUST },
	{ 200, 200, 200, HOLE_STONE, HIT_SAND, DOES_DUST },
	{ 180, 130, 70, HOLE_STONE, HIT_SAND, DOES_DUST },
	{ 120, 90, 20, HOLE_STONE, HIT_SAND, DOES_DUST },
	{ 160, 160, 160, HOLE_STONE, HIT_GRAVEL, DOES_DUST },
	{ 120, 90, 20, HOLE_STONE, HIT_GRAVEL, DOES_DUST },
	{ 180, 140, 30, HOLE_STONE, HIT_GRAVEL, DOES_DUST },
	{ 230, 230, 230, HOLE_STONE, HIT_SNOW, DOES_DUST },
	{ 0, 200, 200, HOLE_NONE, HIT_WATER, DOES_SPLASH },
	{ 0, 100, 50, HOLE_NONE, HIT_WATER, DOES_GREEN },
	{ 190, 100, 40, HOLE_NONE, HIT_WATER, DOES_ORANGE },
	{ 180, 140, 20, HOLE_NONE, HIT_WATER, DOES_BROWN },
	{ 180, 140, 60, HOLE_WOOD, HIT_WOOD, DOES_CHIP },
	{ 120, 90, 30, HOLE_WOOD, HIT_WOOD, DOES_CHIP },
	{ 80, 80, 80, HOLE_WOOD, HIT_WOOD, DOES_CHIP },
	{ 180, 180, 180, HOLE_STONE, HIT_STONE, DOES_CHIP },
	{ 90, 90, 90, HOLE_STONE, HIT_STONE, DOES_CHIP },
	{ 180, 140, 50, HOLE_STONE, HIT_STONE, DOES_CHIP },
	{ 130, 90, 30, HOLE_STONE, HIT_STONE, DOES_CHIP },
	{ 240, 240, 240, HOLE_STONE, HIT_STONE, DOES_CHIP },
	{ 80, 140, 80, HOLE_STONE, HIT_STONE, DOES_CHIP },
	{ 120, 20, 20, HOLE_STONE, HIT_STONE, DOES_CHIP },
	{ 10, 10, 10, HOLE_STONE, HIT_STONE, DOES_CHIP },
	{ 20, 120, 20, HOLE_STONE, HIT_GRASS, DOES_CHIP },
	{ 120, 120, 20, HOLE_STONE, HIT_GRASS, DOES_CHIP },
	{ 100, 25, 25, HOLE_NONE, HIT_WATER, DOES_RED },
	{ 250, 250, 250, HOLE_METAL, HIT_METAL, DOES_SPARK },
	{ 250, 250, 250, HOLE_METAL, HIT_METAL, DOES_WATER },
	{ 250, 250, 250, HOLE_METAL, HIT_METAL, DOES_OIL },
	{ 250, 250, 250, HOLE_METAL, HIT_METAL, DOES_CHEMICAL },
	{ 250, 250, 250, HOLE_METAL, HIT_METAL, DOES_COMPUTER },
	{ 180, 140, 50, HOLE_STONE, HIT_STONE, DOES_DUST },
	{ 180, 180, 180, HOLE_STONE, HIT_STONE, DOES_DUST },
	{ 105, 0, 0, HOLE_NONE, HIT_NONE, DOES_FLESH },
	{ 23, 25, 25, HOLE_NONE, HIT_WATER, DOES_BLACK },
	{ 250, 250, 250, HOLE_GLASS, HIT_GLASS, DOES_GLASS },
	{ 250, 250, 250, HOLE_GLASS, HIT_GLASS, DOES_PANEL },
	{ 250, 250, 250, HOLE_GLASS, HIT_METAL, DOES_SPARK },
	{ 240, 240, 240, HOLE_WOOD, HIT_WOOD, DOES_CHIP },
	{ 23, 25, 25, HOLE_STONE, HIT_WOOD, DOES_CHIP },
	{ 250, 250, 250, HOLE_METAL, HIT_METAL, DOES_STEAM }
};

/* (NULL: no effect of a file's) */
static const char	*fx_does[DOES] = {
	NULL, NULL, NULL, NULL, "environ/wallspark", "environ/bulletsplash", "environ/splatgreen", "environ/splatorange",
	"environ/splatbrown", "environ/splatred", "environ/splatblack", "environ/waterspurt", "environ/oilspurt",
	"environ/chemspurt", "environ/metal_computer", "environ/glass_computer", "environ/metal_steam"
};

static int FX_Find (const char *name);
static fx_t *FX_Start (int def, const vec3_t origin, const vec3_t forward);

static float FX_Rand (range_t r)
{
	return r.lo + frand ()*(r.hi - r.lo);
}

static int FX_Pick (int of)
{
	int		n = (int)(frand ()*of);

	return n < of ? n : of - 1;
}

static const vec3_t	vec3_up = { 0, 0, 1 };

/* --- the files --- */

typedef struct
{
	const byte	*data;
	int			at, size;
	qboolean	bad;
} fxread_t;

static float FX_Float (const fxread_t *r, int at)
{
	union { unsigned u; float f; } v;
	const byte	*p = r->data + r->at + at;

	v.u = p[0] | (p[1] << 8) | (p[2] << 16) | ((unsigned)p[3] << 24);
	return (v.f > -1e7f && v.f < 1e7f) ? v.f : 0;
}

static int FX_Int (const fxread_t *r, int at)
{
	const byte	*p = r->data + r->at + at;

	return (int)(p[0] | (p[1] << 8) | (p[2] << 16) | ((unsigned)p[3] << 24));
}

static range_t FX_Range (const fxread_t *r, int at)
{
	range_t	range;

	range.lo = FX_Float (r, at);
	range.hi = FX_Float (r, at + 4);
	return range;
}

/* a name of 64 letters, as a path has it and with no .m32 at its end */
static void FX_Name (const fxread_t *r, int at, char *out)
{
	const byte	*p = r->data + r->at + at;
	int			i;

	for (i=0 ; i<MAX_QPATH-1 && p[i] ; i++)
		out[i] = p[i] == '\\' ? '/' : (char)p[i];
	out[i] = 0;
	if (i > 4 && !Q_stricmp (out + i - 4, ".m32"))
		out[i-4] = 0;
}

static qboolean FX_Has (fxread_t *r, int size)
{
	if (r->size - r->at < size)
		r->bad = true;
	return !r->bad;
}

static struct image_s *FX_Image (const char *name, qboolean darkens)
{
	char	path[MAX_QPATH + 8];

	Com_sprintf (path, sizeof(path), "%c%s.m32", darkens ? '-' : '+', name);
	return (name[0] && strlen (path) < MAX_QPATH) ? re.RegisterSkin (path) : NULL;
}

/* an effect that another one makes: read once this one is */
static int FX_Named (const fxread_t *r, int at)
{
	char	name[MAX_QPATH];

	FX_Name (r, at, name);
	return name[0] ? FX_Find (name) : -1;
}

/* a part that sends out particles; how long its record is */
static int FX_ReadEmitter (fxread_t *r, fxpart_t *p, float version)
{
	char	name[MAX_QPATH];
	int		emitter, kind, more, at, i;

	if (!FX_Has (r, 0xc4))
		return 0;
	emitter = (int)FX_Float (r, 4);
	kind = (int)FX_Float (r, 0x60);
	if (emitter < 1 || emitter > 3 || kind < 1 || kind > 7)
	{
		r->bad = true;
		return 0;
	}
	more = kind < 5 ? 244 : 0;
	at = 0x148 + more + (kind >= 2 ? 92 : 0) + (kind >= 3 ? 68 : 0) + (kind >= 4 ? 48 : 0) + (kind >= 7 ? 8 : 0);
	if (!FX_Has (r, at + (emitter >= 2 ? 12 : 0) + (emitter >= 3 ? 8 : 0) + (version >= 3 ? 8 : 0)))
		return 0;

	p->delay = FX_Range (r, 8);
	p->duration = FX_Range (r, 0x10);
	p->style = FX_Int (r, 0x18);
	p->elements = FX_Int (r, 0x1c);
	p->elements = p->elements < 1 ? 1 : p->elements > 200 ? 200 : p->elements;
	p->flags = FX_Int (r, 0x20);
	p->targets = FX_Int (r, 0x24);
	for (i=0 ; i<3 ; i++)
	{
		p->low[i] = FX_Float (r, 0x28 + i*4);
		p->high[i] = FX_Float (r, 0x34 + i*4);
		p->velocity[i] = FX_Range (r, 0x64 + i*8);
		p->accel[i] = FX_Range (r, 0x7c + i*8);
		p->color[i] = FX_Range (r, 0x10c + more + i*8);
	}
	p->radius = FX_Float (r, 0x4c);
	p->element[0] = FX_Float (r, 0x50);
	p->element[1] = FX_Float (r, 0x54);
	p->time[0] = FX_Float (r, 0x58);
	p->time[1] = FX_Float (r, 0x5c);
	p->look = FX_Int (r, 0x94);
	p->height[0] = FX_Range (r, 0x98);
	p->height[1] = FX_Range (r, 0xa0);
	p->width[0] = FX_Range (r, 0xa8);
	p->width[1] = FX_Range (r, 0xb0);
	p->point2 = FX_Int (r, 0xb8);
	p->point2 = p->point2 < 0 || p->point2 > 3 ? 0 : p->point2;
	p->length = FX_Range (r, 0xbc);
	p->life = FX_Range (r, 0x104 + more);
	p->alpha = FX_Range (r, 0x124 + more);
	p->alphaleast = FX_Float (r, 0x12c + more);
	p->traillife = FX_Float (r, 0x130 + more);
	p->angle = FX_Range (r, 0x134 + more);
	p->turn = FX_Range (r, 0x13c + more);
	p->how = FX_Int (r, 0x144 + more);
	p->bounce = 0.7f;
	p->trailevery = 1.0f/60;
	p->onhit = p->trail = -1;
	if (kind >= 2)
	{
		for (i=0 ; i<3 ; i++)
		{
			p->mins[i] = FX_Float (r, 0x148 + more + i*4);
			p->maxs[i] = FX_Float (r, 0x154 + more + i*4);
			/* (a box that is none) */
			if (p->mins[i] > p->maxs[i] || p->mins[i] < -64 || p->maxs[i] > 64)
				p->mins[i] = p->maxs[i] = 0;
		}
		p->bounce = FX_Float (r, 0x160 + more);
		p->onhit = FX_Named (r, 0x164 + more);
	}
	if (kind >= 3)
	{
		float	often = FX_Float (r, 0x1a4 + more);

		p->trailevery = often > 1 ? 1/often : 1;
		p->trail = FX_Named (r, 0x1a8 + more);
	}
	if (kind >= 4)
		for (i=0 ; i<3 ; i++)
		{
			p->angles[i] = FX_Range (r, 0x1e8 + more + i*8);
			p->spin[i] = FX_Range (r, 0x200 + more + i*8);
		}
	else
		p->how &= 0x3fff;
	if (kind < 6)
		p->how &= ~0x38000;
	if (kind >= 7)
	{
		p->alphastyle = FX_Int (r, 0x218 + more);
		p->colorstyle = FX_Int (r, 0x21c + more);
	}
	else
	{
		p->colorstyle = (p->how & PF_OLDLINEAR) ? 0 : 1;
		p->how &= ~0xc0000;
	}
	if (emitter >= 2)
	{
		range_t	most = FX_Range (r, at);

		p->delay.lo = p->delay.lo > most.lo ? most.lo : p->delay.lo;
		p->delay.hi = p->delay.hi > most.hi ? most.hi : p->delay.hi;
		at += 12;
	}
	if (emitter >= 3)
	{
		p->spacing = FX_Float (r, at);
		at += 8;
	}
	else if (p->style != 1)
	{
		VectorClear (p->low);
		VectorClear (p->high);
	}

	FX_Name (r, 0xc4 + more, name);
	if (p->look >= LOOK_MODEL)
	{
		char	path[MAX_QPATH + 16];

		Com_sprintf (path, sizeof(path), "ghoul/%s.ghb", name);
		p->model = (name[0] && strlen (path) < MAX_QPATH) ? re.RegisterModel (path) : NULL;
	}
	else
		p->image = FX_Image (name, (p->how & (PF_DARKEN | PF_ADD)) == PF_DARKEN);
	return at;
}

static void FX_Read (fxread_t *r, fxdef_t *def)
{
	float	version, parts;
	char	name[MAX_QPATH];
	int		i, k, size;

	if (!FX_Has (r, 20))
		return;
	version = FX_Float (r, 0);
	parts = FX_Float (r, 16);
	if (version < 1 || version > 3 || parts < 1 || parts > FX_PARTS)
	{
		r->bad = true;
		return;
	}
	def->again = FX_Range (r, 8);
	r->at = 20;
	def->parts = (fxpart_t *)Z_Malloc ((int)parts*(int)sizeof(fxpart_t));

	for (i=0 ; i<(int)parts ; i++)
	{
		fxpart_t	*p = &def->parts[i];

		if (!FX_Has (r, 36))
			return;
		p->type = (int)FX_Float (r, 0);
		p->onhit = p->trail = -1;
		switch (p->type)
		{
		case PART_EMITTER:
			size = FX_ReadEmitter (r, p, version);
			break;
		case PART_SOUND:
			size = 84;
			if (!FX_Has (r, size))
				return;
			FX_Name (r, 4, name);
			p->loud = FX_Range (r, 0x44);
			p->fade = FX_Range (r, 0x4c);
			p->sfx = name[0] ? S_RegisterSound (name) : NULL;
			break;
		case PART_LIGHT:
			size = 44;
			if (!FX_Has (r, size))
				return;
			p->loud = FX_Range (r, 4);
			for (k=0 ; k<3 ; k++)
				p->color[k] = FX_Range (r, 0x0c + k*8);
			p->life = FX_Range (r, 0x24);
			break;
		case PART_MARK:
			size = 92;
			if (!FX_Has (r, size))
				return;
			FX_Name (r, 8, name);
			p->image = FX_Image (name, false);
			p->low[0] = FX_Float (r, 0x48);
			p->low[1] = FX_Float (r, 0x4c);
			p->high[0] = FX_Float (r, 0x50);
			p->high[1] = FX_Float (r, 0x54);
			p->style = FX_Int (r, 0x58);
			break;
		case PART_VIEW:
			size = version >= 3 ? 36 : 44;
			break;
		default:
			r->bad = true;
			return;
		}
		if (r->bad)
			return;
		r->at += size;
		/* (an emitter's has been seen to be there) */
		if (version >= 3)
		{
			if (p->type != PART_EMITTER && !FX_Has (r, 8))
				return;
			p->after = FX_Range (r, 0);
			r->at += 8;
		}
	}
	if (version >= 2 && FX_Has (r, 8))
	{
		range_t	most = FX_Range (r, 0);

		def->again.lo = def->again.lo > most.lo ? most.lo : def->again.lo;
		def->again.hi = def->again.hi > most.hi ? most.hi : def->again.hi;
	}
	def->numparts = (int)parts;
}

/* the effect of a name, read now if it has not been; -1: there is no room */
static int FX_Find (const char *name)
{
	char		path[MAX_QPATH + 16];
	fxread_t	r;
	fxdef_t		*def;
	int			i;

	if (!fx || strlen (name) >= MAX_QPATH)
		return -1;
	for (i=0 ; i<fx->numdefs ; i++)
		if (!Q_stricmp (fx->defs[i].name, (char *)name))
			return i;
	/* (as they are seen nothing is read) */
	if (fx->numdefs == FX_DEFS || cl.refresh_prepped)
		return -1;
	def = &fx->defs[fx->numdefs++];
	strcpy (def->name, name);

	memset (&r, 0, sizeof(r));
	Com_sprintf (path, sizeof(path), "effects/%s.eft", name);
	r.size = FS_LoadFile (path, (void **)&r.data);
	if (!r.data)
	{
		Com_DPrintf ("Couldn't load %s\n", path);
		return i;
	}
	FX_Read (&r, def);
	if (r.bad)
	{
		Com_Printf ("%s is not an effect\n", path);
		def->numparts = 0;
	}
	FS_FreeFile ((void *)r.data);
	return i;
}

void CL_FreeEffects (void)
{
	int		i;

	if (!fx)
		return;
	for (i=0 ; i<fx->numdefs ; i++)
		if (fx->defs[i].parts)
			Z_Free (fx->defs[i].parts);
	Z_Free (fx);
	fx = NULL;
}

/* what shots do, for any level */
static void FX_RegisterHits (void)
{
	static const char	*puffs[PUFFS] = { "smoke2", "dirt", "powder" };
	static const char	*holes[HOLES] = { "", "bhole2", "bhole_mtl", "bhole_wd", "bhole_glass3" };
	static const char	*hits[HITS] = { "", "surfs/stone", "surfs/metal1", "surfs/metal2", "surfs/metal3", "surfs/water",
		"surfs/wood", "surfs/grass", "surfs/gravel", "surfs/sand", "surfs/snow", "glassbreak/gbsmall" };
	static const char	*steps[HITS] = { NULL, "stone", "metal", NULL, NULL, "water", "wood", "grass", "gravel", "sand", "snow" };
	char	name[MAX_QPATH];
	int		i, j, n;

	for (i=0 ; i<PUFFS ; i++)
	{
		fxpart_t	*p = &fx->puffs[i];

		Com_sprintf (name, sizeof(name), "textures/sprites/%s", puffs[i]);
		p->image = FX_Image (name, false);
		p->onhit = p->trail = -1;
		p->trailevery = 1;
	}
	for (i=1 ; i<HOLES ; i++)
	{
		Com_sprintf (name, sizeof(name), "textures/sprites/%s", holes[i]);
		fx->holes[i] = FX_Image (name, false);
	}
	for (i=0 ; i<3 ; i++)
	{
		Com_sprintf (name, sizeof(name), "textures/sprites/bldglob%d", 4 + i);
		fx->blood[i] = FX_Image (name, false);
	}
	for (i=1 ; i<HITS ; i++)
	{
		Com_sprintf (name, sizeof(name), "impact/%s.wav", hits[i]);
		fx->hits[i] = S_RegisterSound (name);
	}
	for (i=1 ; i<HITS ; i++)
	{
		if (!steps[i])
			continue;
		for (j=0 ; j<5 ; j++)
		{
			if (j < 4)
				Com_sprintf (name, sizeof(name), "player/foot/%s/%s%d.wav", steps[i], steps[i], j + 1);
			else
				Com_sprintf (name, sizeof(name), "player/land/%s.wav", steps[i]);
			fx->steps[i][j] = S_RegisterSound (name);
		}
	}
	fx->fall = S_RegisterSound ("impact/gore/fall3.wav");
	for (i=n=0 ; i<NOISES ; i++)
		for (j=0 ; j<fx_noises[i].count ; j++)
		{
			Com_sprintf (name, sizeof(name), "weapons/fx/%s%d.wav", fx_noises[i].name, j + 1);
			fx->noises[n++] = S_RegisterSound (name);
		}
	fx->feet[0] = FX_Image ("textures/sprites/footstp2", false);
	fx->feet[1] = FX_Image ("textures/sprites/footstep", false);
	for (i=0 ; i<DOES ; i++)
		fx->does[i] = fx_does[i] ? FX_Find (fx_does[i]) : -1;
	/* (what the puffs of dust are kept in) */
	if (fx->numdefs < FX_DEFS)
	{
		fx->dust = fx->numdefs;
		strcpy (fx->defs[fx->numdefs].name, "?");
		fx->defs[fx->numdefs].parts = (fxpart_t *)Z_Malloc (sizeof(fxpart_t));
		fx->defs[fx->numdefs++].numparts = 1;
	}
}

/* A level's are read: after its sounds and before its pictures are done. */
void CL_RegisterEffects (void)
{
	const char	*name;
	int			i;

	CL_FreeEffects ();
	if (!cl.sof)
		return;
	fx = (fxstate_t *)Z_Malloc (sizeof(*fx));
	for (i=0 ; i<FX_PARTICLES ; i++)
		fx->bits[i].next = i + 1 < FX_PARTICLES ? i + 2 : 0;
	fx->freebit = 1;
	for (i=0 ; i<SF_EFFECTS ; i++)
	{
		name = cl.configstrings[CS_EFFECTS + i];
		fx->slots[i] = (short)((i && name[0]) ? FX_Find (name) : -1);
	}
	FX_RegisterHits ();
}

/* --- what is seen --- */

static void FX_FreeBit (int n)
{
	fx->bits[n-1].birth = 0;
	fx->bits[n-1].next = fx->freebit;
	fx->freebit = n;
}

static fxbit_t *FX_NewBit (fx_t *e, int part)
{
	int		n = fx->freebit;
	fxbit_t	*b;

	if (!n)
		return NULL;
	b = &fx->bits[n-1];
	fx->freebit = b->next;
	memset (b, 0, sizeof(*b));
	b->birth = ++fx->births ? fx->births : ++fx->births;
	if (e->last[part])
		fx->bits[e->last[part]-1].next = n;
	else
		e->first[part] = n;
	e->last[part] = n;
	return b;
}

static void FX_AxisOf (const vec3_t forward, vec3_t axis[3])
{
	vec3_t	v, angles;

	VectorCopy (forward, v);
	vectoangles2 (v, angles);
	AngleVectors (angles, axis[0], axis[1], axis[2]);
}

static fx_t *FX_Start (int def, const vec3_t origin, const vec3_t forward)
{
	fx_t	*e;
	int		i;

	if (!fx || def < 0 || def >= fx->numdefs || !fx->defs[def].numparts)
		return NULL;
	for (i=0, e=fx->running ; i<FX_RUNNING && e->def ; i++, e++)
		;
	if (i == FX_RUNNING)
		return NULL;
	memset (e, 0, sizeof(*e));
	e->def = def + 1;
	e->start = fx->now;
	VectorCopy (origin, e->origin);
	VectorCopy (origin, e->to);
	FX_AxisOf (forward, e->axis);
	e->scale = 1;
	for (i=0 ; i<fx->defs[def].numparts ; i++)
	{
		const fxpart_t	*p = &fx->defs[def].parts[i];

		e->when[i] = fx->now + FX_Rand (p->after);
		if (p->type == PART_EMITTER)
		{
			float	lasts = FX_Rand (p->duration);

			e->end[i] = e->when[i] + (lasts < 0.005f ? 0.005f : lasts > 99999 ? 99999 : lasts);
		}
	}
	return e;
}

static void FX_Along (const fx_t *e, const vec3_t v, vec3_t out)
{
	int		i;

	for (i=0 ; i<3 ; i++)
		out[i] = v[0]*e->axis[0][i] + v[1]*e->axis[1][i] + v[2]*e->axis[2][i];
}

static trace_t FX_Trace (const vec3_t from, const vec3_t to, const vec3_t mins, const vec3_t maxs)
{
	vec3_t	a, b, c, d;

	VectorCopy (from, a);
	VectorCopy (to, b);
	VectorCopy (mins, c);
	VectorCopy (maxs, d);
	return CM_BoxTrace (a, b, c, d, 0, MASK_SOLID);
}

/* a mark on what is there: NULL, there is no picture of it */
static fxmark_t *FX_Mark (struct image_s *image, vec3_t at, vec3_t normal, float size, float grown)
{
	fxmark_t	*m;
	vec3_t		edge, in;
	float		most, fits;
	int			i, k;

	if (!image)
		return NULL;
	m = &fx->marks[fx->nextmark];
	fx->nextmark = (fx->nextmark + 1) % FX_MARKS;
	memset (m, 0, sizeof(*m));
	m->image = image;
	m->born = fx->now;
	k = fabs (normal[0]) < fabs (normal[1]) ? 0 : 1;
	k = fabs (normal[2]) < fabs (normal[k]) ? 2 : k;
	VectorScale (normal, -normal[k], m->right);
	m->right[k] += 1;
	VectorNormalize (m->right);
	CrossProduct (normal, m->right, m->up);

	/* (it does not hang over an edge) */
	most = grown > size ? grown : size;
	fits = most;
	for (i=0 ; most > 3 && i<4 ; i++)
		while (fits > most*0.1f)
		{
			VectorMA (at, (i & 1) ? fits : -fits, (i & 2) ? m->up : m->right, edge);
			VectorMA (edge, -2, normal, in);
			VectorMA (edge, 1, normal, edge);
			if (FX_Trace (edge, in, vec3_origin, vec3_origin).fraction < 1)
				break;
			fits -= most*0.2f;
		}
	m->size = size > fits ? fits : size;
	m->grown = grown < 0 ? m->size : grown > fits ? fits : grown;
	/* (over what it is on, by a hair) */
	VectorMA (at, 0.2f, normal, m->origin);
	m->rgba[0] = m->rgba[1] = m->rgba[2] = 255;
	m->rgba[3] = 250;
	return m;
}

static void FX_AddMark (fx_t *e, const fxpart_t *p)
{
	fxmark_t	*m;
	trace_t		tr;
	vec3_t		to;

	if (p->style == 1)
		VectorSet (to, 0, 0, -1);
	else
		VectorCopy (e->axis[0], to);
	VectorMA (e->origin, p->style == 2 ? -512 : 512, to, to);
	tr = FX_Trace (e->origin, to, vec3_origin, vec3_origin);
	if (tr.fraction == 1 || tr.startsolid || (tr.surface && (tr.surface->flags & (SURF_SKY | SURF_WARP | SURF_FLOWING))))
		return;
	m = FX_Mark (p->image, tr.endpos, tr.plane.normal, p->low[0], p->low[1]);
	if (m)
	{
		m->growth = p->high[1];
		m->accel = p->high[0];
	}
}

static void FX_Once (fx_t *e, const fxpart_t *p)
{
	vec3_t	at;

	VectorCopy (e->origin, at);
	if (p->type == PART_SOUND && p->sfx)
		S_StartSound (at, 0, 0, p->sfx, FX_Rand (p->loud), FX_Rand (p->fade), 0);
	else if (p->type == PART_LIGHT)
	{
		cdlight_t	*dl = CL_AllocDlight (0);

		VectorCopy (at, dl->origin);
		dl->radius = FX_Rand (p->loud);
		dl->die = cl.time + (int)(1000*FX_Rand (p->life));
		dl->color[0] = FX_Rand (p->color[0])/255;
		dl->color[1] = FX_Rand (p->color[1])/255;
		dl->color[2] = FX_Rand (p->color[2])/255;
	}
	else if (p->type == PART_MARK)
		FX_AddMark (e, p);
}

/* one particle of an emitter, at "from" (or so far from the effect, if it
 * stays with it) */
static void FX_Emit (fx_t *e, int part, fx_t *as, const vec3_t from, float scale)
{
	const fxpart_t	*p = &fx->defs[e->def-1].parts[part];
	qboolean		attached = (p->flags & EMIT_ATTACHED) && (p->style == 0 || p->style == 1 || p->style == 4);
	float			life = FX_Rand (p->life), alpha, to[2], one;
	vec3_t			v, local;
	fxbit_t			*b;
	int				i;

	if (p->targets & SCALE_LIFE)
		life *= scale;
	if (life <= 0 || (p->look < LOOK_MODEL ? !p->image : !p->model))
		return;
	b = FX_NewBit (e, part);
	if (!b)
		return;
	b->part = p;
	b->how = p->how;
	b->attached = attached;
	b->born = b->trailed = fx->now;
	b->die = fx->now + ((p->how & PF_ONEFRAME) ? 5000 : life);
	VectorCopy (from, b->origin);
	if (attached)
	{
		VectorCopy (from, b->at);
		FX_Along (e, b->at, b->origin);
		VectorAdd (b->origin, e->origin, b->origin);
	}
	if ((p->how & PF_MAYBEADD) && frand () < 0.5f)
		b->how |= PF_ADD;

	if (p->how & PF_TOPOINT)
	{
		float	side = FX_Rand (p->velocity[1]), rise = FX_Rand (p->velocity[2]);

		for (i=0 ; i<3 ; i++)
		{
			b->velocity[i] = (e->to[i] - b->origin[i])/life + rise*as->axis[2][i] + side*as->axis[1][i];
			b->accel[i] = -1.9f*(rise*as->axis[2][i] + side*as->axis[1][i])/life;
		}
	}
	else
	{
		for (i=0 ; i<3 ; i++)
		{
			local[i] = FX_Rand (p->velocity[i]);
			v[i] = FX_Rand (p->accel[i]);
		}
		if (attached)
			VectorCopy (local, b->velocity);
		else
			FX_Along (as, local, b->velocity);
		if ((p->how & PF_WORLDACCEL) || attached)
			VectorCopy (v, b->accel);
		else
			FX_Along (as, v, b->accel);
		if (p->targets & SCALE_VELOCITY)
			VectorScale (b->velocity, scale, b->velocity);
		if (p->targets & SCALE_ACCEL)
			VectorScale (b->accel, scale, b->accel);
	}

	alpha = FX_Rand (p->alpha)*((p->targets & SCALE_ALPHA) ? scale : 1);
	alpha = alpha < 0 ? 0 : alpha > 255 ? 255 : alpha;
	if (p->alphastyle == 0)
	{
		b->alpha = alpha;
		b->dalpha = (alpha*p->alphaleast - alpha)/life;
	}
	else if (p->alphastyle == 1)
	{
		b->alpha = alpha*p->alphaleast;
		b->dalpha = (alpha - b->alpha)/life;
	}
	else
	{
		b->alpha = 2;
		b->dalpha = alpha;
	}
	if (p->look == LOOK_DEBRIS)
		b->dalpha = 0;

	one = frand ();
	for (i=0 ; i<3 ; i++)
	{
		if (p->colorstyle == 1)
			one = frand ();
		else if (p->colorstyle > 1)
			one = 0;
		b->color[i] = p->color[i].lo + one*(p->color[i].hi - p->color[i].lo);
	}

	b->height = FX_Rand (p->height[0]);
	to[0] = FX_Rand (p->height[1]);
	b->width = FX_Rand (p->width[0]);
	to[1] = FX_Rand (p->width[1]);
	if (p->targets & SCALE_HEIGHT)
	{
		b->height *= scale;
		to[0] *= scale;
	}
	if (p->targets & SCALE_WIDTH)
	{
		b->width *= scale;
		to[1] *= scale;
	}
	if (p->how & PF_SQUARE)
	{
		b->width = b->height;
		to[1] = to[0];
	}
	if (!(p->how & PF_NOSCALE))
	{
		b->dheight = (to[0] - b->height)/life;
		b->dwidth = (to[1] - b->width)/life;
	}
	b->angle = FX_Rand (p->angle);
	b->turn = FX_Rand (p->turn);

	if (p->look == LOOK_LINE)
	{
		float	speed;

		VectorCopy (b->velocity, b->endvelocity);
		VectorCopy (b->accel, b->endaccel);
		if (p->point2 == 1)
			VectorCopy (e->to, b->end);
		else
		{
			VectorCopy (b->velocity, v);
			if (attached)
				FX_Along (e, b->velocity, v);
			speed = VectorNormalize (v);
			if (speed < 0.1f)
			{
				VectorCopy (b->accel, v);
				VectorNormalize (v);
			}
			VectorMA (b->origin, FX_Rand (p->length), v, b->end);
			if (p->point2 == 3)
			{
				VectorClear (b->velocity);
				VectorClear (b->endvelocity);
			}
			else if (speed >= 0.1f && !attached)
				b->ahead = FX_Rand (p->length)/speed;
		}
	}
	else if (p->look == LOOK_FLAT)
	{
		/* (which way it lies) */
		VectorScale (as->axis[p->point2 % 3], p->point2 == 3 ? -1 : 1, b->end);
	}
	else if (p->look >= LOOK_MODEL)
	{
		vectoangles2 (as->axis[0], b->angles);
		for (i=0 ; i<3 ; i++)
		{
			b->angles[i] += FX_Rand (p->angles[i]);
			b->spin[i] = FX_Rand (p->spin[i]);
		}
	}
}

static void FX_Burst (fx_t *e, int part)
{
	const fxpart_t	*p = &fx->defs[e->def-1].parts[part];
	fx_t			*as = e;
	static fx_t		turned;		/* (whose axes are others: only those are read) */
	double			lasts = e->end[part] - e->start;
	float			t = lasts > 0 ? 1 - (float)((fx->now - e->start)/lasts) : 0;
	float			base = e->scale, scale, radius = p->radius, phase = frand ()*6.28f;
	int				n = p->elements, k, i;
	vec3_t			at, v;
	trace_t			tr;

	if (p->flags & EMIT_BYTIME)
	{
		t = t < 0 ? 0 : t > 1 ? 1 : t;
		base *= t*p->time[0] + (1 - t)*p->time[1];
		radius *= base;
	}
	if (p->flags & EMIT_FARLESS)
	{
		float	d;

		VectorSubtract (e->origin, cl.refdef.vieworg, v);
		d = DotProduct (v, v)/(512*512) - 1;
		if (d > 1)
			n = 1;
		else if (d > 0)
			n = (int)(n*(1 - d) + 1);
	}
	if (p->style == 2 && p->spacing > 0.1f)
	{
		VectorSubtract (e->to, e->origin, v);
		n = (int)(VectorLength (v)/p->spacing);
	}
	n = n < 1 ? 1 : n > 200 ? 200 : n;

	/* what is above, below or before it */
	VectorCopy (e->origin, at);
	if (p->style >= 6 && p->style <= 8)
	{
		if (p->style == 8)
			VectorMA (e->origin, 512, e->axis[0], v);
		else
		{
			VectorCopy (e->origin, v);
			v[2] += p->style == 6 ? -512 : 512;
		}
		tr = FX_Trace (e->origin, v, vec3_origin, vec3_origin);
		VectorCopy (tr.endpos, at);
		if (p->style == 8 && tr.fraction < 1)
		{
			FX_AxisOf (tr.plane.normal, turned.axis);
			as = &turned;
		}
	}
	else if (p->style == 5)
		VectorCopy (e->to, at);

	for (k=0 ; k<n ; k++)
	{
		float	f = (float)(k + 1)/n;
		vec3_t	region, from;

		scale = base;
		if (p->flags & EMIT_BYELEMENT)
			scale *= (1 - f)*p->element[0] + f*p->element[1];
		for (i=0 ; i<3 ; i++)
			region[i] = p->low[i] + frand ()*(p->high[i] - p->low[i]);
		if (p->style == 0)
			VectorClear (region);
		if (p->style == 4)
			region[0] += k*p->spacing;

		if ((p->flags & EMIT_ATTACHED) && (p->style == 0 || p->style == 1 || p->style == 4))
			VectorCopy (region, from);
		else
		{
			VectorCopy (at, from);
			if (p->style == 1 || p->style == 2 || p->style == 4)
			{
				FX_Along (e, region, v);
				VectorAdd (from, v, from);
			}
			if (p->style == 2)
				for (i=0 ; i<3 ; i++)
					from[i] += f*(e->to[i] - e->origin[i]);
			else if (p->style == 3)
			{
				from[0] += radius*(float)cos (6.2831853f*f + phase);
				from[1] += radius*(float)sin (6.2831853f*f + phase);
			}
			if (p->flags & EMIT_OUTWARD)
			{
				VectorSubtract (from, e->origin, v);
				if (VectorNormalize (v) > 0.01f)
				{
					FX_AxisOf (v, turned.axis);
					as = &turned;
				}
			}
		}
		FX_Emit (e, part, as, from, scale);
	}
}

/* Where the weapon in the hand is seen, or a part of it. It is drawn as it is
 * for one width of view, and what is at it has to be moved to where that is. */
static qboolean FX_AtHeld (fx_t *e)
{
	const char	*name = cl.configstrings[CS_GENERAL + e->held];
	float		now[4][3], old[4][3], narrow;
	vec3_t		axis[3], v;
	int			i, j;

	if (!cl_held.model || cl.frame.playerstate.gunindex != e->held
		|| !GhoulKit_Bolt (name, NULL, e->bolt, cl_held.frame, now))
		return false;
	if (cl_held.backlerp > 0 && cl_held.oldframe != cl_held.frame && GhoulKit_Bolt (name, NULL, e->bolt, cl_held.oldframe, old))
		for (j=0 ; j<3 ; j++)
			now[3][j] += (old[3][j] - now[3][j])*cl_held.backlerp;
	/* (its z is the way it points, and y and x are to the right and up) */
	AngleVectors (cl_held.angles, axis[0], axis[1], axis[2]);
	for (i=0 ; i<3 ; i++)
		for (j=0 ; j<3 ; j++)
			e->axis[2-i][j] = now[i][0]*axis[0][j] - now[i][1]*axis[1][j] + now[i][2]*axis[2][j];
	narrow = (float)tan (cl.refdef.fov_y*M_PI/360)/0.8185f;
	narrow = narrow > 0.05f && narrow < 1 ? narrow : 1;
	VectorCopy (cl_held.origin, e->origin);
	VectorMA (e->origin, now[3][0], axis[0], e->origin);
	VectorMA (e->origin, -now[3][1]*narrow, axis[1], e->origin);
	VectorMA (e->origin, now[3][2]*narrow, axis[2], e->origin);
	VectorMA (e->origin, 1024, e->axis[0], v);
	VectorCopy (v, e->to);
	return true;
}

/* what it goes along with */
static void FX_Follow (fx_t *e)
{
	if (e->held)
	{
		if (!FX_AtHeld (e))
			e->loose = true;
		return;
	}
	if (e->entity)
	{
		centity_t	*cent = &cl_entities[e->entity];
		int			i;
		vec3_t		angles;

		if (cent->serverframe != cl.frame.serverframe)
		{
			e->loose = true;
			return;
		}
		for (i=0 ; i<3 ; i++)
		{
			e->origin[i] = cent->prev.origin[i] + cl.lerpfrac*(cent->current.origin[i] - cent->prev.origin[i]);
			angles[i] = LerpAngle (cent->prev.angles[i], cent->current.angles[i], cl.lerpfrac);
		}
		AngleVectors (angles, e->axis[0], e->axis[1], e->axis[2]);
	}
	else if (e->particle)
	{
		const fxbit_t	*b = &fx->bits[e->particle-1];
		vec3_t			v;

		if (b->birth != e->birth)
		{
			e->loose = true;
			return;
		}
		VectorCopy (b->origin, e->origin);
		VectorCopy (b->velocity, v);
		if (VectorNormalize (v) > 1)
			FX_AxisOf (v, e->axis);
	}
}

/* where it goes in a step; false: it is no more */
static qboolean FX_MoveBit (fx_t *e, fxbit_t *b, float dt)
{
	const fxpart_t	*p = b->part;
	vec3_t			to;
	trace_t			tr;
	float			into;

	if (b->attached)
	{
		VectorMA (b->at, dt, b->velocity, b->at);
		return true;
	}
	VectorMA (b->origin, dt, b->velocity, to);
	if (!(b->how & PF_SOLID) || !DotProduct (b->velocity, b->velocity))
	{
		VectorCopy (to, b->origin);
		return true;
	}
	tr = FX_Trace (b->origin, to, p->mins, p->maxs);
	if (tr.startsolid || tr.fraction > 0.99f)
	{
		VectorCopy (to, b->origin);
		return true;
	}
	if (tr.surface && (tr.surface->flags & (SURF_SKY | SURF_NODRAW)))
		return false;
	if (p->onhit >= 0)
		FX_Start (p->onhit, b->origin, tr.plane.normal);
	if ((b->how & PF_DIESONHIT) || p->look == LOOK_LINE)
		return false;
	into = DotProduct (b->velocity, tr.plane.normal);
	VectorMA (b->velocity, -1.8f*into, tr.plane.normal, b->velocity);
	VectorScale (b->velocity, p->bounce, b->velocity);
	VectorScale (b->spin, 0.9f, b->spin);
	if (fabs (b->velocity[0]) < 30 && fabs (b->velocity[1]) < 30 && fabs (b->velocity[2]) < 30)
	{
		VectorClear (b->velocity);
		VectorClear (b->accel);
		VectorClear (b->spin);
		b->turn = 0;
	}
	return true;
}

/* a step of a particle's; false: it is no more */
static qboolean FX_StepBit (fx_t *e, int part, int n)
{
	fxbit_t			*b = &fx->bits[n-1];
	const fxpart_t	*p = b->part;
	const float		dt = (float)FX_STEP;
	float			t, before;
	int				i;

	if (fx->now >= b->die || ((b->how & PF_ONEFRAME) && b->seen))
		return false;
	if (b->copy)
	{
		b->alpha += b->dalpha*dt;
		b->height += b->dheight*dt;
		b->width += b->dwidth*dt;
		return b->alpha >= 2 && b->height > 0 && b->width > 0;
	}

	before = VectorLength (b->velocity);
	if (p->look == LOOK_SPRITE || p->look == LOOK_FLAT)
	{
		if (!FX_MoveBit (e, b, dt))
			return false;
		VectorMA (b->velocity, dt, b->accel, b->velocity);
	}
	else
	{
		VectorMA (b->velocity, dt, b->accel, b->velocity);
		VectorMA (b->endvelocity, dt, b->endaccel, b->endvelocity);
		if (!FX_MoveBit (e, b, dt))
			return false;
		VectorMA (b->end, dt, b->endvelocity, b->end);
	}
	if ((b->how & PF_STOPS) && VectorLength (b->velocity) > before)
	{
		VectorClear (b->velocity);
		VectorClear (b->accel);
		VectorClear (b->endvelocity);
		VectorClear (b->endaccel);
	}
	if (b->ahead)
		for (i=0 ; i<3 ; i++)
			b->end[i] = b->origin[i] + b->velocity[i]*b->ahead + b->accel[i]*b->ahead*b->ahead*0.5f;
	if (b->attached)
	{
		vec3_t	was;

		VectorCopy (b->origin, was);
		FX_Along (e, b->at, b->origin);
		VectorAdd (b->origin, e->origin, b->origin);
		if (p->look == LOOK_LINE && p->point2 != 1)
			for (i=0 ; i<3 ; i++)
				b->end[i] += b->origin[i] - was[i];
	}
	if (p->look == LOOK_LINE && p->point2 == 1)
		VectorCopy (e->to, b->end);

	VectorMA (b->angles, dt, b->spin, b->angles);
	b->angle += b->turn*dt;
	if (b->how & PF_FLICKER)
		b->angle = frand ()*6.28f;
	b->height += b->dheight*dt;
	b->width += b->dwidth*dt;
	if (p->look < LOOK_MODEL && (b->height <= 0 || b->width < 0))
		return false;

	t = (float)((fx->now - b->born)/(b->die - b->born)) + 0.01f;
	t = t < 0 ? 0 : t > 1 ? 1 : t;
	if (p->alphastyle < 2 || p->look == LOOK_DEBRIS)
		b->alpha += b->dalpha*dt;
	else
	{
		float	least = p->alphaleast*255, rise;

		rise = p->alphastyle == 2 ? (t < 0.5f ? 2*t : 2*(1 - t)) : (float)sin (M_PI*t);
		b->alpha = least + (b->dalpha - least)*rise;
	}
	/* (one that comes up from nothing is not gone for that) */
	if (b->alpha < 2 && (b->dalpha < 0 || t > 0.5f))
		return false;
	if (p->colorstyle >= 2)
	{
		t = p->colorstyle == 2 ? t : (float)sin (t*M_PI*0.5);
		for (i=0 ; i<3 ; i++)
			b->color[i] = p->color[i].lo + t*(p->color[i].hi - p->color[i].lo);
	}

	if (fx->now - b->trailed <= p->trailevery)
		return true;
	if (p->trail >= 0)
	{
		fx_t	*trail;
		vec3_t	v;

		b->trailed = fx->now;
		VectorCopy (b->velocity, v);
		if (VectorNormalize (v) < 1)
			VectorSet (v, 0, 0, 1);
		trail = FX_Start (p->trail, b->origin, v);
		if (trail)
		{
			trail->particle = n;
			trail->birth = b->birth;
		}
	}
	else if ((b->how & (PF_FADETRAIL | PF_SHRINKTRAIL)) && p->look < LOOK_MODEL)
	{
		fxbit_t	*copy = FX_NewBit (e, part);
		int		next;
		unsigned	birth;

		b->trailed = fx->now;
		if (copy)
		{
			float	life = p->traillife > 0.02f ? p->traillife : 0.02f;

			next = copy->next;
			birth = copy->birth;
			*copy = *b;
			copy->next = next;
			copy->birth = birth;
			copy->copy = true;
			copy->attached = false;
			copy->die = fx->now + life;
			copy->dheight = copy->dwidth = copy->dalpha = 0;
			if (b->how & PF_FADETRAIL)
				copy->dalpha = p->look == LOOK_LINE ? -b->alpha/life : -2*b->alpha;
			else
				copy->dheight = copy->dwidth = -b->width/life;
		}
	}
	return true;
}

static void FX_StepEffect (fx_t *e)
{
	const fxdef_t	*def = &fx->defs[e->def-1];
	qboolean		busy = false;
	int				i, n, next, before;

	if (!e->loose && (e->entity || e->particle || e->held))
		FX_Follow (e);

	for (i=0 ; i<def->numparts ; i++)
	{
		const fxpart_t	*p = &def->parts[i];

		if (e->loose)
			e->when[i] = -1;
		if (e->when[i] >= 0 && fx->now >= e->when[i])
		{
			if (p->type != PART_EMITTER)
			{
				FX_Once (e, p);
				e->when[i] = -1;
			}
			else if (e->when[i] > e->end[i])
				e->when[i] = -1;
			else
			{
				FX_Burst (e, i);
				e->when[i] = FX_Rand (p->delay) < 0.01f ? -1 : fx->now + FX_Rand (p->delay);
			}
		}
		if (e->when[i] >= 0)
			busy = true;

		for (n=e->first[i], before=0 ; n ; n=next)
		{
			qboolean	stays = FX_StepBit (e, i, n);

			/* (after it, for there may be one more by now) */
			next = fx->bits[n-1].next;
			if (stays)
			{
				before = n;
				busy = true;
				continue;
			}
			if (before)
				fx->bits[before-1].next = next;
			else
				e->first[i] = next;
			if (e->last[i] == n)
				e->last[i] = before;
			FX_FreeBit (n);
		}
	}
	if (!busy)
		e->def = 0;
}

/* --- drawn --- */

static byte FX_Byte (float v)
{
	return (byte)(v < 0 ? 0 : v > 255 ? 255 : v);
}

static void FX_AddBit (fxbit_t *b, qboolean *alike)
{
	const fxpart_t	*p = b->part;
	scenequad_t		*q;
	vec3_t			up, right, v;
	int				i;

	b->seen = true;
	if (b->alpha < 1)
		return;
	if (p->look >= LOOK_MODEL)
	{
		entity_t	ent;

		if (b->height < 0.01f)
			return;
		memset (&ent, 0, sizeof(ent));
		ent.model = p->model;
		VectorCopy (b->origin, ent.origin);
		VectorCopy (b->origin, ent.oldorigin);
		VectorCopy (b->angles, ent.angles);
		ent.scale = b->height;
		ent.alpha = b->alpha/255;
		if (b->alpha < 254)
			ent.flags = RF_TRANSLUCENT;
		V_AddEntity (&ent);
		return;
	}

	q = V_AddQuad ();
	if (!q)
		return;
	q->image = p->image;
	q->flags = ((b->how & PF_ADD) ? QUAD_ADD : 0)
		| ((b->how & PF_LIT) ? QUAD_LIT : 0) | ((b->how & PF_NODEPTH) ? QUAD_NODEPTH : 0) | (*alike ? QUAD_ALIKE : 0);
	*alike = true;
	for (i=0 ; i<3 ; i++)
		q->rgba[i] = FX_Byte (b->color[i]);
	q->rgba[3] = FX_Byte (b->alpha);

	if (p->look == LOOK_LINE)
	{
		vec3_t	along;

		VectorSubtract (b->end, b->origin, along);
		VectorSubtract (b->origin, cl.refdef.vieworg, v);
		CrossProduct (v, along, right);
		VectorNormalize (right);
		VectorMA (b->origin, b->height, right, q->xyz[0]);
		VectorMA (b->origin, -b->height, right, q->xyz[1]);
		VectorMA (b->end, -b->height, right, q->xyz[2]);
		VectorMA (b->end, b->height, right, q->xyz[3]);
		return;
	}

	if (p->look == LOOK_FLAT)
	{
		VectorCopy (b->end, v);
		i = fabs (v[0]) < fabs (v[1]) ? 0 : 1;
		i = fabs (v[2]) < fabs (v[i]) ? 2 : i;
		VectorScale (v, -v[i], right);
		right[i] += 1;
		VectorNormalize (right);
		CrossProduct (v, right, up);
	}
	else
	{
		VectorCopy (cl.v_up, up);
		VectorCopy (cl.v_right, right);
	}
	for (i=0 ; i<4 ; i++)
	{
		float	c = (float)cos (b->angle), s = (float)sin (b->angle);
		float	a = (i == 0 || i == 3) ? -b->height : b->height, w = i < 2 ? -b->width : b->width;

		VectorMA (b->origin, a*c + w*s, up, q->xyz[i]);
		VectorMA (q->xyz[i], w*c - a*s, right, q->xyz[i]);
	}
}

static void FX_AddMarks (void)
{
	int		i, k;

	for (i=0 ; i<FX_MARKS ; i++)
	{
		fxmark_t		*m = &fx->marks[i];
		scenequad_t		*q;
		vec3_t			v;
		float			size = m->size, t;

		if (!m->image)
			continue;
		VectorSubtract (m->origin, cl.refdef.vieworg, v);
		if (DotProduct (v, v) > 1500*1500 || DotProduct (v, cl.v_forward) < -64)
			continue;
		q = V_AddQuad ();
		if (!q)
			return;
		if (m->growth > 0)
		{
			t = (float)(fx->now - m->born);
			t = t > m->growth ? m->growth : t;
			size += t*(m->grown - m->growth*m->growth*m->accel/2 - m->size)/m->growth + m->accel*t*t/2;
		}
		q->image = m->image;
		q->flags = QUAD_LIT;
		memcpy (q->rgba, m->rgba, sizeof(q->rgba));
		for (k=0 ; k<4 ; k++)
		{
			VectorMA (m->origin, (k == 0 || k == 3) ? -size : size, m->up, q->xyz[k]);
			VectorMA (q->xyz[k], k < 2 ? -size : size, m->right, q->xyz[k]);
		}
	}
}

/* the entities that have one about them */
static void FX_Entities (void)
{
	int		i;

	for (i=0 ; i<cl.frame.num_entities ; i++)
	{
		const entity_state_t	*s = &cl_parse_entities[(cl.frame.parse_entities + i) & (MAX_PARSE_ENTITIES-1)];
		int						n = s->number & (MAX_EDICTS-1), def;
		qboolean				own = ((unsigned)s->renderfx & SF_MODEL_MASK) != 0;	/* a model */
		int						slot = own ? s->modelindex3 : s->frame;
		vec3_t					forward;
		fx_t					*e;

		if (s->modelindex4 != SF_EFFECT_ENTITY || slot < 1 || slot >= SF_EFFECTS)
		{
			fx->entity[n] = 0;
			continue;
		}
		if (fx->entity[n] == slot && fx->now < fx->again[n])
			continue;
		def = fx->slots[slot];
		fx->entity[n] = (short)slot;
		if (def < 0 || !fx->defs[def].numparts)
			continue;
		AngleVectors ((float *)s->angles, forward, NULL, NULL);
		e = FX_Start (def, s->origin, forward);
		if (e)
		{
			e->entity = n;
			e->scale = !own && s->skinnum > 0 ? s->skinnum/16.0f : 1;
		}
		fx->again[n] = fx->now + FX_Rand (fx->defs[def].again);
	}
}

/* Once for a picture: they come as far as the time is, and what there is of
 * them goes into it, the furthest first. */
void CL_AddEffects (void)
{
	typedef struct { float dist; short effect, part; } chain_t;
	static chain_t	chains[FX_RUNNING*FX_PARTS];
	double			time = cl.time*0.001;
	int				i, k, n, count = 0;
	vec3_t			v;

	if (!fx)
		return;
	if (time - fx->now > FX_BEHIND || fx->now > time)
		fx->now = time - FX_BEHIND;
	FX_Entities ();
	while (fx->now < time)
	{
		for (i=0 ; i<FX_RUNNING ; i++)
			if (fx->running[i].def)
				FX_StepEffect (&fx->running[i]);
		fx->now += FX_STEP;
	}
	if (fx->now > time)
		fx->now = time;

	FX_AddMarks ();
	for (i=0 ; i<FX_RUNNING ; i++)
	{
		const fx_t	*e = &fx->running[i];

		for (k=0 ; e->def && k<fx->defs[e->def-1].numparts ; k++)
		{
			if (!e->first[k])
				continue;
			VectorSubtract (fx->bits[e->first[k]-1].origin, cl.refdef.vieworg, v);
			chains[count].dist = DotProduct (v, v);
			chains[count].effect = (short)i;
			chains[count++].part = (short)k;
		}
	}
	/* (there are few, and as good as in order) */
	for (i=1 ; i<count ; i++)
	{
		chain_t	c = chains[i];

		for (k=i ; k>0 && chains[k-1].dist < c.dist ; k--)
			chains[k] = chains[k-1];
		chains[k] = c;
	}
	for (i=0 ; i<count ; i++)
	{
		qboolean	alike = false;

		for (n=fx->running[chains[i].effect].first[chains[i].part] ; n ; n=fx->bits[n-1].next)
			FX_AddBit (&fx->bits[n-1], &alike);
	}
}

/* what the server says is seen once (sf_effects.h) */
void CL_ParseEffect (void)
{
	int		slot = MSG_ReadByte (&net_message);
	vec3_t	origin, dir, to;
	fx_t	*e = NULL;

	MSG_ReadPos (&net_message, origin);
	MSG_ReadDir (&net_message, dir);
	if (fx && slot > 0 && slot < SF_EFFECTS)
		e = FX_Start (fx->slots[slot], origin, dir);
	if (MSG_ReadByte (&net_message))
	{
		MSG_ReadPos (&net_message, to);
		if (e)
		{
			/* (that is told better than the way it goes) */
			VectorCopy (to, e->to);
			VectorSubtract (to, origin, dir);
			if (VectorNormalize (dir) > 1)
				FX_AxisOf (dir, e->axis);
		}
	}
}

/* ...or on somebody */
void CL_ParseEffectOn (void)
{
	int		slot = MSG_ReadByte (&net_message), n = MSG_ReadShort (&net_message);
	fx_t	*e = NULL;

	if (n < 1 || n >= MAX_EDICTS)
		return;
	if (fx && slot > 0 && slot < SF_EFFECTS)
		e = FX_Start (fx->slots[slot], cl_entities[n].current.origin, vec3_up);
	if (e)
		e->entity = n;
}

/* a puff of what a shot knocks out: how many times its size it is after a
 * second it says in "grows" */
static void FX_Puff (fx_t *e, int puff, float size, float grows, float life, const vec3_t velocity, float rise, const byte *rgb, float alpha)
{
	fxbit_t	*b;
	int		i;

	if (!e || !fx->puffs[puff].image)
		return;
	b = FX_NewBit (e, 0);
	if (!b)
		return;
	b->part = &fx->puffs[puff];
	b->how = PF_LIT;
	b->born = b->trailed = fx->now;
	b->die = fx->now + life;
	VectorCopy (e->origin, b->origin);
	VectorCopy (velocity, b->velocity);
	b->accel[2] = rise;
	b->height = b->width = size;
	b->dheight = b->dwidth = grows;
	b->angle = frand ()*6.28f;
	b->alpha = alpha;
	b->dalpha = -alpha/life;
	for (i=0 ; i<3 ; i++)
		b->color[i] = rgb[i];
}

static void FX_Dust (fx_t *e, qboolean fine, int count, const vec3_t dir, const vec3_t normal, const byte *rgb)
{
	float	f1 = 0.8f + 0.4f*frand (), f2 = 0.8f + 0.4f*frand (), life = fine ? 0.5f : 0.6f;
	vec3_t	v;
	int		i, k;

	count = count > 4 ? (count - 4)/2 + 4 : count;
	for (i=1 ; i<=count ; i++)
	{
		for (k=0 ; k<3 ; k++)
			v[k] = dir[k]*10*i*f2 + normal[k]*(fine ? 20 : 30)*i*f1;
		v[2] += 8*i;
		FX_Puff (e, fine ? PUFF_POWDER : PUFF_DIRT, (float)count, (fine ? 2 : 3)*i/life, life, v,
			(fine ? -100.0f : -150.0f)*i, rgb, 250);
	}
}

/* a shot goes into something */
void CL_ParseImpact (void)
{
	static const byte	grey[3] = { 200, 200, 200 };
	const fxmaterial_t	*m;
	int		material = MSG_ReadByte (&net_message), power = MSG_ReadByte (&net_message), i, k, hit;
	vec3_t	at, normal, dir, up, v;
	fxmark_t	*mark;
	fx_t	*e;
	byte	rgb[3];

	MSG_ReadPos (&net_message, at);
	MSG_ReadDir (&net_message, normal);
	MSG_ReadDir (&net_message, dir);
	if (!fx)
		return;
	if (material == IMPACT_BLOOD)
	{
		mark = FX_Mark (fx->blood[FX_Pick (3)], at, normal, 8 + 8*frand (), -1);
		if (mark)
		{
			mark->rgba[0] = (byte)(80 + FX_Pick (81));
			mark->rgba[1] = mark->rgba[2] = 80;
			mark->rgba[3] = (byte)(175 + FX_Pick (76));
		}
		return;
	}
	if (material < 0 || material >= IMPACT_MATERIALS)
		return;
	m = &fx_materials[material];
	rgb[0] = m->r;
	rgb[1] = m->g;
	rgb[2] = m->b;
	mark = NULL;
	if (!(power & IMPACT_NOMARK))
	{
		k = power > 3 ? 3 : power;
		mark = FX_Mark (fx->holes[m->hole], at, normal, k*0.6f + 0.1f*frand (), -1);
	}
	power &= ~IMPACT_NOMARK;
	if (mark)
	{
		memcpy (mark->rgba, rgb, 3);
		mark->rgba[3] = (byte)(200 + FX_Pick (41));
	}
	hit = m->hit == HIT_METAL ? HIT_METAL + FX_Pick (3) : m->hit;
	/* (of the pellets of one shot, not each) */
	if (fx->hits[hit] && fx->now >= fx->heard)
	{
		float	loud = 0.4f + power*0.0533f;

		S_StartSound (at, 0, 0, fx->hits[hit], loud > 1 ? 1 : loud, ATTN_NORM, 0);
		fx->heard = fx->now + 0.05;
	}

	/* (some of it not each time) */
	k = m->does;
	if ((k >= DOES_WATER || k == DOES_GLASS) && k != DOES_PANEL)
	{
		if (fx->quiet[k] > fx->now)
			k = DOES_SPARK;
		else
		{
			fx->quiet[k] = fx->now + 0.3;
			if (k == DOES_GLASS)
				CL_GlassShards (at, normal);
			if (k != DOES_GLASS && k != DOES_COMPUTER)
				FX_Start (fx->does[DOES_SPARK], at, normal);
		}
	}
	VectorSet (up, 0, 0, 1);
	if (fx->does[k] >= 0)
	{
		FX_Start (fx->does[k], at, k == DOES_SPLASH ? up : normal);
		return;
	}
	if (k > DOES_GLASS)
		return;
	e = FX_Start (fx->dust, at, normal);
	if (!e)
		return;
	/* (its one part is over before it begins) */
	e->when[0] = -1;
	if (k == DOES_DUST)
		FX_Dust (e, false, power, dir, normal, rgb);
	else if (k == DOES_FLESH)
		for (i=0 ; i<5 ; i++)
		{
			VectorScale (normal, 15.0f*i, v);
			v[2] = 10.0f*i;
			FX_Puff (e, PUFF_SMOKE, 3, 1.6667f*i, 0.6f, v, -40.0f*i, rgb, 100);
		}
	else
	{
		for (i=0 ; k == DOES_CHIP && i<3 ; i++)
		{
			int		j, c = FX_Pick (32768);

			for (j=0 ; j<3 ; j++)
				v[j] = (normal[j] + 0.1f*crand ())*(c % 32 + 16) + c % 16 - 7;
			FX_Puff (e, PUFF_SMOKE, power*1.5f, power*1.6667f, 0.6f, v, 40, grey, 100);
		}
		FX_Dust (e, true, power <= 2 ? 1 : 2, dir, normal, rgb);
	}
}

/* Somebody walks, or comes down, on something: that is heard, the less the
 * farther off, and on what is soft it is seen where he was. */
void CL_ParseStep (void)
{
	static const byte	powers[] = { 0, 2, 3, 6, 9 };
	static const float	up[3] = { 0, 0, 1 };
	int		material = MSG_ReadByte (&net_message), how = MSG_ReadByte (&net_message), hit, i, kind = how >> 1;
	const fxmaterial_t	*m;
	float	yaw, loud, dist;
	qboolean	lands = kind >= STEP_LANDS >> 1;
	struct sfx_s	*sfx;
	fxmark_t	*mark;
	vec3_t	at, v, ahead, side, where;
	fx_t	*e;
	byte	rgb[3];

	MSG_ReadPos (&net_message, at);
	yaw = MSG_ReadAngle (&net_message);
	if (!fx || material < 0 || material >= IMPACT_MATERIALS || how < 0 || kind >= (int)sizeof(powers))
		return;
	m = &fx_materials[material];
	hit = m->hit == HIT_GLASS ? HIT_METAL : m->hit == HIT_NONE ? HIT_STONE : m->hit;
	VectorSubtract (at, cl.refdef.vieworg, v);
	dist = VectorLength (v);
	loud = (kind == STEP_WALKS || lands) ? 0.7f : 1;
	loud *= dist > 50 ? 50/dist : 1;
	sfx = fx->steps[hit][lands ? 4 : FX_Pick (4)];
	if (cl_footsteps->value && sfx)
	{
		S_StartSound (at, 0, 0, sfx, loud, ATTN_NORM, 0);
		if (kind > STEP_LANDS >> 1 && fx->fall)
			S_StartSound (at, 0, 0, fx->fall, loud, ATTN_NORM, 0);
	}
	if (m->does != DOES_DUST)
		return;
	rgb[0] = m->r;
	rgb[1] = m->g;
	rgb[2] = m->b;
	if (powers[kind] && dist < 1000)
	{
		e = FX_Start (fx->dust, at, up);
		if (e)
		{
			e->when[0] = -1;
			FX_Dust (e, false, powers[kind], vec3_origin, up, rgb);
		}
	}
	/* (gravel keeps nothing) */
	if (hit == HIT_GRAVEL)
		return;
	VectorSet (v, 0, yaw, 0);
	AngleVectors (v, ahead, side, NULL);
	for (i=0 ; i < (lands ? 2 : 1) ; i++)
	{
		VectorMA (at, lands ? (i ? 5 : -5) : 0, side, where);
		VectorSet (v, 0, 0, 1);
		mark = FX_Mark (fx->feet[lands ? i : (how & STEP_LEFT) ? 0 : 1], where, v, 8, -1);
		if (!mark)
			return;
		VectorCopy (ahead, mark->up);
		VectorNegate (side, mark->right);
		memcpy (mark->rgba, rgb, 3);
		mark->rgba[3] = (kind == STEP_RUNS >> 1) ? 204 : 76;
	}
}

/* a shot goes by, or bounces; or what it came in falls down */
void CL_ParseNoise (void)
{
	int		what = MSG_ReadByte (&net_message), i, first = 0;
	qboolean	falls = what >= NOISE_CASE;
	struct sfx_s	*sfx;
	vec3_t	at;

	MSG_ReadPos (&net_message, at);
	if (!fx || what < 0 || what >= NOISES)
		return;
	for (i=0 ; i<what ; i++)
		first += fx_noises[i].count;
	sfx = fx->noises[first + FX_Pick (fx_noises[what].count)];
	if (sfx)
		S_StartSound (at, 0, 0, sfx, 1, falls ? ATTN_IDLE : what == NOISE_CRACK ? ATTN_NONE : ATTN_NORM,
			falls ? 0.4f + 0.3f*frand () : 0);
}

/* what the weapon in the hand is seen to do: its model has it, "effect NAME
 * [WHERE]" */
void CL_ParseHeld (void)
{
	int			gun = MSG_ReadByte (&net_message);
	int			sequence = MSG_ReadShort (&net_message);
	int			n = MSG_ReadByte (&net_message), i;
	const char	*type, *what;
	char		name[MAX_QPATH];
	float		ms;
	fx_t		*e;

	if (!fx || gun < 1 || !GhoulKit_Event (cl.configstrings[CS_GENERAL + gun], sequence, n, &ms, &type, &what)
		|| strcmp (type, "effect"))
		return;
	for (i=0 ; what[i] && what[i] != ' ' && i<MAX_QPATH-1 ; i++)
		name[i] = what[i];
	name[i] = 0;
	e = FX_Start (FX_Find (name), cl.refdef.vieworg, cl.v_forward);
	if (!e)
		return;
	e->held = gun;
	while (what[i] == ' ')
		i++;
	Q_strlcpy (e->bolt, what[i] ? what + i : "flash", sizeof(e->bolt));
}

/* (which effects there are is a level's: it goes with them) */
void CL_EffectsVisitState (ss_visit_t visit, void *ctx)
{
	if (fx)
		visit (ctx, fx, (int)sizeof(*fx));
}
