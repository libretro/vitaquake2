/*
 * What burns, drips and smokes in Heretic II's levels.
 *
 * The game has each as an entity, or as part of one (game/heretic2/h2_fx.h),
 * and it is drawn here, in sprites and lights. All of it is worked out
 * from the time and the entity's number: a flame's or a drop's place is a
 * matter of how long ago it set out, so there is nothing to keep, to
 * allocate or to save.
 */

#include "client.h"
#include "../game/heretic2/h2_fx.h"

typedef enum
{
	SPR_FIRE, SPR_HALO, SPR_HALOBLUE, SPR_HALORED, SPR_HALOGREEN, SPR_DROP, SPR_WATER,
	SPR_STEAM, SPR_MIST, SPR_BUBBLE, SPR_PUFF, SPR_SPARK, SPR_PORTAL, SPR_SUN, SPR_BLUE,
	SPR_RED, SPR_GREEN, SPR_ROPE, SPR_VINE, SPR_CHAIN, SPR_TENDRIL, NUM_SPRITES
} h2fx_sprite_t;

static const char	*const h2fx_sprite_names[NUM_SPRITES] =
{
	"fx/fire", "fx/halo", "fx/haloblue", "fx/halored", "fx/halogreen", "fx/waterdrop", "fx/wfall",
	"fx/steam", "fx/mist", "fx/bubble", "fx/puff", "spells/spark_yellow", "fx/portal1",
	"lens/flare1", "spells/spark_blue", "spells/spark_red", "spells/spark_green",
	"fx/segment_rope", "fx/segment_vine", "fx/segment_chain", "fx/segment_tendril"
};

static struct model_s	*h2fx_sprites[NUM_SPRITES];
static struct sfx_s		*h2fx_drops[3];
static int				h2fx_seed;		/* (the entity being drawn) */
static float			h2fx_far;		/* (how far off it is) */

/* The level's sprites are loaded: only Heretic II has these. */
void CL_RegisterH2Effects (void)
{
	char	path[MAX_QPATH];
	int		i;

	memset (h2fx_sprites, 0, sizeof(h2fx_sprites));
	if (Q_stricmp (Cvar_VariableString ("game"), "base") || Cvar_VariableValue ("sof"))
		return;

	for (i=0 ; i<NUM_SPRITES ; i++)
	{
		Com_sprintf (path, sizeof(path), "sprites/%s.sp2", h2fx_sprite_names[i]);
		h2fx_sprites[i] = re.RegisterModel (path);
	}
	for (i=0 ; i<3 ; i++)
	{
		Com_sprintf (path, sizeof(path), "ambient/waterdrop%i.wav", i + 1);
		h2fx_drops[i] = S_RegisterSound (path);
	}
}

/* 0 to 1: always the same for the same "n" of the entity being drawn. */
static float FX_Chance (int n)
{
	unsigned	x = (unsigned)n * 2654435761u + (unsigned)h2fx_seed * 40503u;

	x ^= x >> 15;
	x *= 2246822519u;
	x ^= x >> 13;
	return (x & 0xffff) / 65536.0f;
}

/* (...and -1 to 1) */
static float FX_Either (int n)
{
	return FX_Chance (n) * 2 - 1;
}

static void FX_Sprite (int sprite, vec3_t org, int frame, float scale, float alpha)
{
	entity_t	ent;
	vec3_t		to;

	if (!h2fx_sprites[sprite] || alpha <= 0.02f || scale <= 0)
		return;
	/* (behind the view) */
	VectorSubtract (org, cl.refdef.vieworg, to);
	if (DotProduct (to, cl.v_forward) < -64 * scale)
		return;

	memset (&ent, 0, sizeof(ent));
	ent.model = h2fx_sprites[sprite];
	VectorCopy (org, ent.origin);
	VectorCopy (org, ent.oldorigin);
	ent.frame = frame;
	ent.scale = scale;
	/* (what is not seen through covers what is behind it) */
	ent.alpha = alpha;
	ent.flags = RF_FULLBRIGHT | (alpha < 1 ? RF_TRANSLUCENT : 0);
	V_AddEntity (&ent);
}

/* (fewer of what is far off) */
static int FX_Count (int count)
{
	if (h2fx_far > 1500)
		count /= 3;
	else if (h2fx_far > 750)
		count /= 2;
	return count > 1 ? count : 1;
}

/*
 * One of "count" things that set out one after the other and start again
 * when their life is over: how far into it number "i" is (0 to 1), and in
 * "round" a number of its own for each time it starts.
 */
static float FX_Phase (int i, int count, float life, int *round)
{
	float	t = cl.time * 0.001f / life + (float)i / count + (h2fx_seed & 63) * 0.37f;
	int		whole = (int)t;

	*round = whole * count + i;
	return t - whole;
}

static void FX_Fire (vec3_t at, float scale, qboolean light)
{
	int		i, n = FX_Count (7), round;
	float	p, flicker;
	vec3_t	org;

	for (i=0 ; i<n ; i++)
	{
		p = FX_Phase (i, n, 0.9f, &round);
		org[0] = at[0] + FX_Either (round * 3) * 5 * scale * (1 - p * 0.6f);
		org[1] = at[1] + FX_Either (round * 3 + 1) * 5 * scale * (1 - p * 0.6f);
		org[2] = at[2] + scale * (-10 + p * (26 + 10 * FX_Chance (round * 3 + 2)));
		FX_Sprite (SPR_FIRE, org, round, scale * (1.15f - 0.75f * p), (p < 0.15f ? p / 0.15f : 1 - (p - 0.15f) / 0.85f) * 0.9f);
	}
	if (light)
	{
		flicker = 170 + 30 * FX_Chance (cl.time / 100);
		V_AddLight (at, flicker * (scale < 1 ? 1 : scale > 2 ? 2 : scale), 1, 0.6f, 0.2f);
	}
}

static void FX_Halo (vec3_t at, int look)
{
	vec3_t	org, to;
	float	alpha = 0.6f - h2fx_far * 0.0004f;

	/* (a little to the front of what it is about) */
	VectorSubtract (cl.refdef.vieworg, at, to);
	VectorNormalize (to);
	VectorMA (at, h2fx_far > 32 ? 12 : 0, to, org);
	FX_Sprite (look ? SPR_HALOBLUE : SPR_HALO, org, look ? 0 : 1, 0.7f + h2fx_far * 0.0007f, alpha);
}

static void FX_Drip (vec3_t at, int fall, int look, centity_t *cent)
{
	int		i, yellow = look & 256, turn;
	float	every = 60.0f / ((look & 255) ? (look & 255) : 1);
	float	t, lasts = (float)sqrt (fall / 400.0f);
	vec3_t	org;

	t = cl.time * 0.001f + FX_Chance (0) * every;
	turn = (int)(t / every);
	t -= turn * every;

	VectorCopy (at, org);
	if (t < lasts)
	{
		org[2] -= 400 * t * t;
		FX_Sprite (SPR_DROP, org, 0, 0.1f, 0.8f);
		return;
	}
	t -= lasts;
	if (t > 0.4f)
		return;
	/* (it lands, and is heard to, once) */
	if (cent->fly_stoptime != turn + 1)
	{
		cent->fly_stoptime = turn + 1;
		org[2] -= fall;
		if (t < 0.15f && h2fx_far < 1000)
			S_StartSound (org, 0, CHAN_AUTO, h2fx_drops[(int)(FX_Chance (turn) * 3)], 0.4f, ATTN_STATIC, 0);
	}
	for (i=0 ; i<4 ; i++)
	{
		org[0] = at[0] + FX_Either (turn * 8 + i) * 30 * t;
		org[1] = at[1] + FX_Either (turn * 8 + i + 4) * 30 * t;
		org[2] = at[2] - fall + 1 + 60 * t - 300 * t * t;
		FX_Sprite (yellow ? SPR_SPARK : SPR_DROP, org, 0, 0.08f, 0.8f - t * 2);
	}
}

static void FX_Fountain (vec3_t at, int fall, int speed)
{
	int		i, n = FX_Count (24), round;
	float	p, t, lasts;
	vec3_t	vel, org;

	vel[0] = (speed & 1023) - 512;
	vel[1] = ((speed >> 10) & 1023) - 512;
	vel[2] = ((speed >> 20) & 1023) - 512;
	lasts = (vel[2] + (float)sqrt (vel[2] * vel[2] + 1600.0f * fall)) / 800;
	if (lasts < 0.05f)
		return;

	for (i=0 ; i<n ; i++)
	{
		p = FX_Phase (i, n, lasts, &round);
		t = p * lasts;
		org[0] = at[0] + FX_Either (round * 4) * 4 + (vel[0] + FX_Either (round * 4 + 1) * 16) * t;
		org[1] = at[1] + FX_Either (round * 4 + 2) * 4 + (vel[1] + FX_Either (round * 4 + 3) * 16) * t;
		org[2] = at[2] + (vel[2] - 400 * t) * t;
		FX_Sprite (SPR_WATER, org, round, 0.25f + 0.35f * p, 0.9f - 0.35f * p);
	}
	/* (and where it comes down) */
	n = FX_Count (4);
	for (i=0 ; i<n ; i++)
	{
		p = FX_Phase (i, n, 0.5f, &round);
		org[0] = at[0] + vel[0] * lasts + FX_Either (round * 2) * 20;
		org[1] = at[1] + vel[1] * lasts + FX_Either (round * 2 + 1) * 20;
		org[2] = at[2] - fall + 4;
		FX_Sprite (SPR_STEAM, org, 0, 0.6f + 0.5f * p, 0.35f * (1 - p));
	}
}

static void FX_Waterfall (vec3_t at, int size, float yaw)
{
	int		i, n, round;
	float	wide = (size & 127) * 2, deep = ((size >> 7) & 127) * 2;
	float	p, a, b;
	float	s = (float)sin (yaw * M_PI / 180), c = (float)cos (yaw * M_PI / 180);
	vec3_t	org;

	n = 4 + (int)(wide * deep / 500);
	n = FX_Count (n > 24 ? 24 : n);
	for (i=0 ; i<n ; i++)
	{
		p = FX_Phase (i, n, 0.7f, &round);
		a = FX_Either (round * 4) * (wide + 4) + FX_Either (round * 4 + 1) * 24 * p;
		b = FX_Either (round * 4 + 2) * (deep + 4) + FX_Either (round * 4 + 3) * 24 * p;
		org[0] = at[0] + a * c - b * s;
		org[1] = at[1] + a * s + b * c;
		org[2] = at[2] + 6 * p;
		FX_Sprite (SPR_STEAM, org, 0, 1 + 0.4f * p, 0.4f * (1 - p));
	}
}

static void FX_Mist (vec3_t at, float scale)
{
	/* (none of it where the view is in it) */
	float	alpha = (h2fx_far - 96) / 416;

	FX_Sprite (SPR_MIST, at, 0, scale * (1 + 0.05f * (float)sin (cl.time * 0.001f + h2fx_seed)),
		(alpha > 1 ? 1 : alpha) * 0.5f);
}

static void FX_Bubbles (vec3_t at, int rate, int height)
{
	int		i, n, round;
	float	p, wobble, lasts = height / 60.0f;
	vec3_t	org;

	if (lasts < 0.1f)
		lasts = 0.1f;
	n = (int)(rate * lasts / 60) + 1;
	n = FX_Count (n > 24 ? 24 : n);
	for (i=0 ; i<n ; i++)
	{
		p = FX_Phase (i, n, lasts, &round);
		wobble = cl.time * 0.004f + round;
		org[0] = at[0] + FX_Either (round * 2) * 4 + (float)sin (wobble) * 3;
		org[1] = at[1] + FX_Either (round * 2 + 1) * 4 + (float)cos (wobble) * 3;
		org[2] = at[2] + p * height;
		FX_Sprite (SPR_BUBBLE, org, 0, 0.08f + 0.1f * FX_Chance (round), 0.7f);
	}
}

static void FX_Smoke (vec3_t at, vec3_t way, int look, int speed)
{
	int		i, turn;
	float	range = look & 255, scale = ((look >> 8) & 127) / 8.0f;
	float	every = ((speed >> 12) & 4095) / 10.0f, fast = speed & 4095;
	float	t, lasts, p;
	vec3_t	org;

	if (fast < 1 || every < 0.05f)
		return;
	lasts = range / fast;
	/* (no less than a puff takes to thin out) */
	if (lasts < 0.8f)
		lasts = 0.8f;
	t = cl.time * 0.001f + FX_Chance (0) * every;
	turn = (int)(t / every);
	t -= turn * every;

	for (i=0 ; i<8 && t<lasts ; i++, t+=every)
	{
		p = t / lasts;
		VectorMA (at, range * p, way, org);
		org[0] += FX_Either ((turn - i) * 2) * 6 * p;
		org[1] += FX_Either ((turn - i) * 2 + 1) * 6 * p;
		FX_Sprite (SPR_STEAM, org, 0, scale * (0.5f + 1.2f * p), 0.6f * (1 - p));
	}
}

/* (trailcount is when it was first seen, and fly_stoptime when it was seen
 * to be fed no more: the client starts each new entity at 1024 and 0) */
static void FX_Jet (vec3_t at, vec3_t way, qboolean steam, qboolean over, int speed, centity_t *cent)
{
	int			i, born, birth;
	float		t, p, fast;
	const float	lasts = steam ? 0.9f : 0.5f;
	vec3_t		org;

	if (cent->trailcount == 1024)
	{
		cent->trailcount = cl.time ? -cl.time : -1;
		cent->fly_stoptime = 0;
	}
	if (!over)
		cent->fly_stoptime = 0;
	else if (!cent->fly_stoptime)
		cent->fly_stoptime = cl.time;

	born = cl.time / 25;
	for (i=0 ; i<36 ; i++)
	{
		birth = (born - i) * 25;
		t = (cl.time - birth) * 0.001f;
		if (t >= lasts || birth < -cent->trailcount)
			break;
		if (cent->fly_stoptime && birth > cent->fly_stoptime)
			continue;
		p = t / lasts;
		fast = speed * (0.75f + 0.25f * FX_Chance (born - i));
		VectorMA (at, fast * t, way, org);
		org[0] += FX_Either ((born - i) * 3) * (3 + 8 * p);
		org[1] += FX_Either ((born - i) * 3 + 1) * (3 + 8 * p);
		org[2] += FX_Chance ((born - i) * 3 + 2) * 40 * t + 32 * t * t;
		FX_Sprite (steam ? SPR_STEAM : SPR_FIRE, org, born - i, steam ? 0.6f + p : 1.6f - 0.5f * p,
			(steam ? 0.5f : 0.9f) * (1 - p));
	}
	if (!steam && !cent->fly_stoptime)
	{
		VectorMA (at, 60, way, org);
		V_AddLight (org, 150 + 20 * FX_Chance (cl.time / 100), 1, 0.5f, 0.2f);
	}
}

static void FX_Dust (vec3_t at, int count, int size, centity_t *cent)
{
	int		i, j;
	float	t, wait;
	vec3_t	half, start, org;

	if (cent->trailcount == 1024)
		cent->trailcount = cl.time ? -cl.time : -1;
	half[0] = (size & 255) * 4;
	half[1] = ((size >> 8) & 255) * 4;
	half[2] = ((size >> 16) & 255) * 4;

	for (i=0 ; i<count && i<32 ; i++)
	{
		wait = FX_Chance (i * 5) * 0.8f;
		t = (cl.time + cent->trailcount) * 0.001f - wait;
		if (t < 0)
			continue;
		for (j=0 ; j<3 ; j++)
			start[j] = at[j] + FX_Either (i * 5 + 1 + j) * half[j];
		VectorCopy (start, org);
		org[2] -= 20 * t;
		FX_Sprite (SPR_PUFF, org, (int)(t * 5) > 4 ? 4 : (int)(t * 5), 0.6f + 0.8f * t, 0.6f - 0.4f * t);
		/* (the rock, down to where the brush ends) */
		for (j=0 ; j<4 ; j++)
		{
			org[0] = start[0] + FX_Either (i * 20 + j) * 12;
			org[1] = start[1] + FX_Either (i * 20 + j + 8) * 12;
			org[2] = start[2] - 400 * t * t;
			if (org[2] > at[2] - half[2] - 256)
				V_AddParticle (org, 6, 1.0f);
		}
	}
}

static void FX_Sparks (vec3_t at)
{
	int		i, n = FX_Count (16), round;
	float	p, t;
	vec3_t	org;

	for (i=0 ; i<n ; i++)
	{
		p = FX_Phase (i, n, 0.7f, &round);
		t = p * 0.7f;
		org[0] = at[0] + FX_Either (round * 3) * 90 * t;
		org[1] = at[1] + FX_Either (round * 3 + 1) * 90 * t;
		org[2] = at[2] + (60 + 60 * FX_Chance (round * 3 + 2)) * t - 150 * t * t;
		FX_Sprite (SPR_SPARK, org, 0, 0.5f * (1 - 0.5f * p), 1 - p);
	}
	V_AddLight (at, 100 + 60 * FX_Chance (cl.time / 60), 1, 0.7f, 0.3f);
}

static void FX_Portal (vec3_t at, float yaw, int look)
{
	static const byte	halos[3] = { SPR_HALOBLUE, SPR_HALORED, SPR_HALOGREEN };
	static const byte	specks[3] = { SPR_BLUE, SPR_RED, SPR_GREEN };
	int		i, n = FX_Count (14), round;
	float	p, turn, wide, s, c;
	vec3_t	org;

	look = look < 0 || look > 2 ? 0 : look;
	FX_Sprite (halos[look], at, 0, 1.7f + 0.15f * (float)sin (cl.time * 0.003f), 0.7f);
	FX_Sprite (SPR_PORTAL, at, 0, 0.28f + 0.02f * (float)sin (cl.time * 0.004f), 0.8f);

	/* (specks drawn into it, round and round, in the plane it stands in) */
	s = (float)sin (yaw * M_PI / 180);
	c = (float)cos (yaw * M_PI / 180);
	for (i=0 ; i<n ; i++)
	{
		p = FX_Phase (i, n, 1.6f, &round);
		turn = FX_Chance (round) * 2 * (float)M_PI + p * 5;
		wide = 44 * (1 - p);
		org[0] = at[0] - (float)cos (turn) * wide * s;
		org[1] = at[1] + (float)cos (turn) * wide * c;
		org[2] = at[2] + (float)sin (turn) * wide;
		FX_Sprite (specks[look], org, 0, 0.5f, 0.3f + 0.7f * p);
	}
	V_AddLight (at, 200, look == 1 ? 1.0f : 0.3f, look == 2 ? 1.0f : 0.3f, look == 0 ? 1.0f : 0.3f);
}

static float LerpHeld (int was, int held, int shift)
{
	float	a = (was >> shift) & 1023, b = (held >> shift) & 1023;

	return a + (b - a) * cl.lerpfrac;
}

/* A rope from its top "at" by where it is held to its end below that, a
 * piece of it every few units. */
static void FX_Rope (vec3_t at, int sprite, int length, centity_t *cent)
{
	int		i, n, held = cent->current.skinnum, was = cent->prev.skinnum;
	float	down, along, rest;
	vec3_t	hold, org;

	/* (between where it was and is, as he who hangs on it is drawn) */
	if (!was)
		was = held;
	hold[0] = (LerpHeld (was, held, 0) - 512) * 2;
	hold[1] = (LerpHeld (was, held, 10) - 512) * 2;
	along = LerpHeld (was, held, 20) * 2;
	down = along * along - hold[0] * hold[0] - hold[1] * hold[1];
	hold[2] = -(float)sqrt (down > 0 ? down : 0);
	if (along < 1)
		return;

	n = length / 7;
	if (n > 160)
		n = 160;
	for (i=0 ; i<=n ; i++)
	{
		rest = (float)length * i / n;
		if (rest <= along)
			VectorMA (at, rest / along, hold, org);
		else
		{
			VectorAdd (at, hold, org);
			org[2] -= rest - along;
		}
		FX_Sprite (sprite, org, 0, 0.45f, 1);
	}
}

/* Where the sky is seen, the sun is: just this side of the sky's own wall. */
static void FX_Sun (void)
{
	static vec3_t	way = { 0.195f, -0.098f, 0.976f };
	vec3_t	end, org;
	trace_t	tr;
	float	off;

	if (DotProduct (way, cl.v_forward) < 0.2f)
		return;
	VectorMA (cl.refdef.vieworg, 8192, way, end);
	tr = CM_BoxTrace (cl.refdef.vieworg, end, vec3_origin, vec3_origin, 0, MASK_OPAQUE);
	if (!tr.surface || !(tr.surface->flags & SURF_SKY))
		return;
	off = 8192 * tr.fraction * 0.9f;
	VectorMA (cl.refdef.vieworg, off, way, org);
	FX_Sprite (SPR_SUN, org, 0, off / 400, 0.75f);
}

/*
 * Draws the effect that an entity has, if it has one, "origin" being where
 * the entity is this frame.
 */
void CL_AddH2Effect (entity_state_t *s, centity_t *cent, vec3_t origin)
{
	vec3_t	at, way, to;

	VectorCopy (origin, at);
	AngleVectors (s->angles, way, NULL, NULL);
	VectorSubtract (at, cl.refdef.vieworg, to);
	h2fx_far = VectorLength (to);
	h2fx_seed = s->number;

	/* (what is on a thing is above it, or before it) */
	switch ((s->renderfx & RF_H2FX) >> RF_H2FX_SHIFT)
	{
	case H2FX_FIRE:
		FX_Fire (at, s->frame / 16.0f, s->skinnum & 1);
		break;
	case H2FX_TORCH:
		at[2] += 28;
		FX_Fire (at, 0.75f, false);
		break;
	case H2FX_FLOORTORCH:
		at[2] += 33;
		FX_Fire (at, 1, false);
		break;
	case H2FX_GLOW:
		FX_Halo (at, 0);
		break;
	case H2FX_GLOWUNDER:
		at[2] -= 10;
		FX_Halo (at, 0);
		break;
	case H2FX_GLOWLOW:
		at[2] -= 2;
		FX_Halo (at, 0);
		break;
	case H2FX_GLOWBLUE:
		VectorMA (at, 2, way, at);
		at[2] += 16;
		FX_Halo (at, 1);
		break;
	case H2FX_GLOWGEM:
		VectorMA (at, 4, way, at);
		FX_Halo (at, 0);
		break;
	case H2FX_LIGHT:
		at[2] += 24;
		V_AddLight (at, 260, 1, 0.85f, 0.6f);
		break;
	case H2FX_DRIP:
		FX_Drip (at, s->frame, s->skinnum, cent);
		break;
	case H2FX_FOUNTAIN:
		FX_Fountain (at, s->frame, s->skinnum);
		break;
	case H2FX_WATERFALL:
		FX_Waterfall (at, s->frame, s->angles[1]);
		break;
	case H2FX_MIST:
		FX_Mist (at, s->frame / 16.0f);
		break;
	case H2FX_BUBBLES:
		FX_Bubbles (at, s->frame, s->skinnum);
		break;
	case H2FX_SMOKE:
		FX_Smoke (at, way, s->frame, s->skinnum);
		break;
	case H2FX_JET:
		FX_Jet (at, way, false, s->frame != 0, s->skinnum, cent);
		break;
	case H2FX_STEAM:
		FX_Jet (at, way, true, s->frame != 0, s->skinnum, cent);
		break;
	case H2FX_DUST:
		FX_Dust (at, s->frame, s->skinnum, cent);
		break;
	case H2FX_SPARKS:
		FX_Sparks (at);
		break;
	case H2FX_PORTAL:
		FX_Portal (at, s->angles[1], s->skinnum);
		break;
	case H2FX_SUN:
		FX_Sun ();
		break;
	case H2FX_ROPE:
		FX_Rope (at, SPR_ROPE, s->frame, cent);
		break;
	case H2FX_VINE:
		FX_Rope (at, SPR_VINE, s->frame, cent);
		break;
	case H2FX_CHAIN:
		FX_Rope (at, SPR_CHAIN, s->frame, cent);
		break;
	case H2FX_TENDRIL:
		FX_Rope (at, SPR_TENDRIL, s->frame, cent);
		break;
	default:
		break;
	}
}

/*
 * How loud (to 255) what an entity goes on sounding is, and how soon it
 * fades with distance, if the entity is a sound of the level's: unchanged
 * if it is not.
 */
void CL_H2EffectSound (const entity_state_t *s, float *volume, float *fade)
{
	if (((s->renderfx & RF_H2FX) >> RF_H2FX_SHIFT) != H2FX_SOUND)
		return;
	*volume = s->frame;
	*fade = (s->skinnum & 255) * (0.0005f / 64);
}
