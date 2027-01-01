/*
 * This file is part of vitaQuakeII and is distributed under the terms of
 * the GNU General Public License, version 2 or later (see LICENSE).
 */

/* What Soldier of Fortune's glass, crates and walls come apart into: models
 * of a few chunks each, of which one is seen, that fly, fall and lie there
 * until others need their place. (The server says what broke, how much of it
 * there is and how large it is: sf_effects.h.) */

#include "client.h"
#include "../qcommon/savestate.h"
#include "../game/soldier/sf_effects.h"

#define CHUNKS			64

enum { OF_BRICK, OF_GLASS, OF_METAL = 4, OF_ROCK = 7, OF_WALL = 11, OF_WOOD = 15, OF_PAPER = 18, OF_CAN, CHUNK_MODELS };
enum { BREAKS_STONE, BREAKS_WOOD, BREAKS_METAL, BREAKS_GLASS1, BREAKS_GLASS2, BREAKS_GLASS3, BREAKS_FLESH, BREAKS };

#define KIND_GLASS		7
#define KIND_FLESH		32
#define KINDS			35

static const struct { const char *name; int parts; } models[CHUNK_MODELS] = {
	{ "brick/brick", 3 },
	{ "glass/glass_sm", 3 }, { "glass/glass_med", 3 }, { "glass/glass_lrg", 3 },
	{ "metal/metal_sm", 4 }, { "metal/metal_med", 4 }, { "metal/metal_lg", 4 },
	{ "rock/rock_sm", 4 }, { "rock/rock_med", 4 }, { "rock/rock_lg", 4 }, { "rock/rock_tiny", 4 },
	{ "wall/wall_sm", 4 }, { "wall/wall_med", 4 }, { "wall/wall_lrg", 4 }, { "wall/wall_tiny", 4 },
	{ "wood/wood_sm", 3 }, { "wood/wood_med", 3 }, { "wood/wood_large", 3 },
	{ "/paper_blowing/paper", 1 }, { "/soda_can/can", 1 }
};

static const char	*noises[BREAKS] = { "impact/break/stone.wav", "impact/break/wood.wav", "impact/break/metal.wav",
	"impact/glassbreak/gbsmall.wav", "impact/glassbreak/gbmed.wav", "impact/glassbreak/gbbig.wav", "impact/gore/impact1.wav" };

/* a kind: its smallest model, and which of the pictures its list has */
static const byte	kinds[KINDS][2] = {
	{ OF_METAL, 1 },
	{ OF_BRICK, 1 }, { OF_BRICK, 0 }, { OF_BRICK, 1 }, { OF_BRICK, 3 }, { OF_BRICK, 2 }, { OF_BRICK, 4 },
	{ OF_GLASS, 0 },
	{ OF_METAL, 1 }, { OF_METAL, 0 }, { OF_METAL, 3 }, { OF_METAL, 2 },
	{ OF_ROCK, 1 }, { OF_ROCK, 1 }, { OF_ROCK, 0 }, { OF_ROCK, 2 }, { OF_ROCK, 2 },
	{ OF_WOOD, 2 }, { OF_WOOD, 0 }, { OF_WOOD, 1 }, { OF_WOOD, 3 },
	{ OF_WALL, 0 }, { OF_WALL, 1 }, { OF_WALL, 2 }, { OF_WALL, 6 }, { OF_WALL, 5 }, { OF_WALL, 3 }, { OF_WALL, 7 },
	{ OF_WALL, 4 }, { OF_WALL, 8 }, { OF_WALL, 9 }, { OF_WALL, 11 },
	{ OF_ROCK, 4 }, { OF_WALL, 10 }, { OF_ROCK, 5 }
};

typedef struct
{
	struct model_s	*model;		/* NULL: free */
	int			skin;
	vec3_t		origin, velocity, angles, spin;
	float		gravity;
	qboolean	lies;
} chunk_t;

static chunk_t			chunks[CHUNKS];
static int				next_chunk, last_time;
static struct model_s	*registered[CHUNK_MODELS];
static struct sfx_s		*sounds[BREAKS];

/* a level begins: nothing lies about, and what may is there */
void CL_RegisterChunks (void)
{
	char	path[MAX_QPATH];
	int		i;

	memset (chunks, 0, sizeof(chunks));
	memset (registered, 0, sizeof(registered));
	memset (sounds, 0, sizeof(sounds));
	next_chunk = 0;
	if (!cl.sof)
		return;
	for (i=0 ; i<CHUNK_MODELS ; i++)
	{
		Com_sprintf (path, sizeof(path), "ghoul/objects/generic/%s%s.ghb", models[i].name[0] == '/' ? "" : "chunks_", models[i].name + (models[i].name[0] == '/'));
		if (FS_LoadFile (path, NULL) > 0)
			registered[i] = re.RegisterModel (path);
	}
	for (i=0 ; i<BREAKS ; i++)
	{
		Com_sprintf (path, sizeof(path), "sound/%s", noises[i]);
		if (FS_LoadFile (path, NULL) > 0)
			sounds[i] = S_RegisterSound ((char *)noises[i]);
	}
}

static float between (float low, float high)
{
	return low + (high - low)*frand ();
}

/* One more: small ones are 1, large ones 3, 4 is less than any. NULL, there is no such model. */
static chunk_t *NewChunk (int kind, int size, const vec3_t at)
{
	chunk_t	*c = &chunks[next_chunk];
	qboolean	trash = kind == CHUNKS_PAPERS || kind == CHUNKS_CANS;
	int		n, i;

	if (kind < 0 || (kind >= KINDS && !trash))
		return NULL;
	if (trash)
		n = kind == CHUNKS_CANS ? OF_CAN : OF_PAPER;
	else
	{
		/* (of rock and walls there are tiny ones, after the large) */
		n = kinds[kind][0] == OF_ROCK || kinds[kind][0] == OF_WALL ? 4 : 3;
		size = size < 1 ? 1 : size > n ? n : size;
		n = kinds[kind][0] == OF_BRICK ? OF_BRICK : kinds[kind][0] + size - 1;
	}
	if (!registered[n])
		return NULL;
	next_chunk = (next_chunk + 1) % CHUNKS;
	memset (c, 0, sizeof(*c));
	c->model = registered[n];
	c->skin = (trash ? 0 : kinds[kind][1]) | (1 + (int)(frand ()*0.999f*models[n].parts)) << 8;
	VectorCopy (at, c->origin);
	c->gravity = 800;
	for (i=0 ; i<3 ; i++)
	{
		c->angles[i] = frand ()*360;
		c->spin[i] = crand ()*700;
	}
	return c;
}

/* glass that is shot at: a few splinters come out of it */
void CL_GlassShards (const vec3_t at, const vec3_t normal)
{
	int		i, k, count = 4 + (int)(frand ()*2.99f);
	vec3_t	from;
	chunk_t	*c;

	VectorMA ((float *)at, 2, (float *)normal, from);
	for (i=0 ; i<count ; i++)
	{
		c = NewChunk (KIND_GLASS, 1, from);
		if (!c)
			return;
		for (k=0 ; k<3 ; k++)
			c->velocity[k] = normal[k]*between (10, 80) + crand ()*30;
		c->velocity[2] += between (30, 120);
	}
}

void CL_ParseChunks (void)
{
	vec3_t	at, dir, room, from;
	int		count, size, kind, surface, noise, i, k;
	qboolean	flesh, glass;
	chunk_t	*c;

	MSG_ReadPos (&net_message, at);
	MSG_ReadDir (&net_message, dir);
	count = MSG_ReadByte (&net_message);
	size = MSG_ReadByte (&net_message);
	kind = MSG_ReadByte (&net_message);
	surface = MSG_ReadByte (&net_message);
	for (i=0 ; i<3 ; i++)
		room[i] = MSG_ReadByte (&net_message)*0.85f;
	flesh = kind == KIND_FLESH;
	glass = kind == KIND_GLASS;
	count = count > CHUNKS/2 ? CHUNKS/2 : count;
	for (i=0 ; i<count ; i++)
	{
		for (k=0 ; k<3 ; k++)
			from[k] = at[k] + crand ()*room[k];
		c = NewChunk (kind, size, from);
		if (!c)
			break;
		if (kind == CHUNKS_PAPERS)
		{
			c->velocity[0] = crand ()*50;
			c->velocity[1] = crand ()*50;
			c->velocity[2] = between (180, 240);
			VectorClear (c->spin);
		}
		else if (kind == CHUNKS_CANS)
		{
			c->gravity = 300;
			for (k=0 ; k<3 ; k++)
				c->velocity[k] = crand ()*32 + (dir[k] + crand ()*0.1f)*between (32, 160);
			VectorClear (c->angles);
			VectorSet (c->spin, 0, crand ()*900, 0);
		}
		else if (flesh || glass)
		{
			c->gravity = 400;
			if (glass && DotProduct (dir, dir) > 0)
				for (k=0 ; k<3 ; k++)
					c->velocity[k] = (dir[k] + crand ()*0.1f)*between (50, 100) + (k == 2 ? between (50, 200) : 0);
			else
			{
				c->velocity[0] = crand ()*100;
				c->velocity[1] = crand ()*100;
				c->velocity[2] = between (-10, 150);
			}
		}
		else
			for (k=0 ; k<3 ; k++)
				c->velocity[k] = crand ()*220 + (k == 2 ? 60 : 0);
	}

	if (kind == CHUNKS_PAPERS || kind == CHUNKS_CANS)
		return;
	noise = flesh ? BREAKS_FLESH : glass || surface == 37 || surface == 38 ? BREAKS_GLASS1 + (size > 3 || size < 1 ? 0 : size - 1) :
		(kind >= 17 && kind <= 20) || (surface >= 14 && surface <= 16) ? BREAKS_WOOD :
		kind == 0 || (kind >= 8 && kind <= 11) || (surface >= 28 && surface <= 32) || surface == 42 ? BREAKS_METAL : BREAKS_STONE;
	if (sounds[noise])
		S_StartSound (at, 0, 0, sounds[noise], 0.8f, ATTN_NORM, 0);
}

/* what is in the way: false, it is out of the world */
static qboolean MoveChunk (chunk_t *c, float dt)
{
	vec3_t	to, none = { 0, 0, 0 };
	trace_t	tr;
	float	into, speed;
	int		i;

	c->velocity[2] -= c->gravity*dt;
	/* (a sheet of paper sails down, to and fro) */
	if (c->model == registered[OF_PAPER] && c->velocity[2] < -30)
	{
		c->velocity[2] = -30;
		c->velocity[0] *= 1 - dt;
		c->velocity[1] *= 1 - dt;
		c->angles[PITCH] = 70*(float)sin (c->origin[2]*0.15f);
	}
	VectorMA (c->origin, dt, c->velocity, to);
	tr = CM_BoxTrace (c->origin, to, none, none, 0, MASK_SOLID);
	if (tr.allsolid || tr.startsolid)
	{
		/* (it began in a wall, and is let out of it) */
		VectorCopy (to, c->origin);
		return to[2] > -5000;
	}
	VectorCopy (tr.endpos, c->origin);
	for (i=0 ; i<3 ; i++)
		c->angles[i] += c->spin[i]*dt;
	if (tr.fraction == 1)
		return true;
	if (tr.surface && (tr.surface->flags & SURF_SKY))
		return false;
	into = DotProduct (c->velocity, tr.plane.normal);
	VectorMA (c->velocity, -1.5f*into, tr.plane.normal, c->velocity);
	VectorScale (c->velocity, 0.65f, c->velocity);
	VectorScale (c->spin, 0.6f, c->spin);
	VectorMA (c->origin, 0.1f, tr.plane.normal, c->origin);
	speed = VectorLength (c->velocity);
	if (tr.plane.normal[2] > 0.7f && speed < 50)
	{
		/* (it lies flat, and stays) */
		c->lies = true;
		c->angles[PITCH] = c->angles[ROLL] = 0;
		c->origin[2] += 0.5f;
	}
	return true;
}

void CL_AddChunks (void)
{
	float	dt = (cl.time - last_time)*0.001f;
	int		i;

	last_time = cl.time;
	dt = dt < 0 ? 0 : dt > 0.1f ? 0.1f : dt;
	for (i=0 ; i<CHUNKS ; i++)
	{
		chunk_t		*c = &chunks[i];
		entity_t	ent;

		if (!c->model)
			continue;
		if (!c->lies && dt > 0 && !MoveChunk (c, dt))
		{
			c->model = NULL;
			continue;
		}
		memset (&ent, 0, sizeof(ent));
		ent.model = c->model;
		ent.skinnum = c->skin;
		VectorCopy (c->origin, ent.origin);
		VectorCopy (c->origin, ent.oldorigin);
		VectorCopy (c->angles, ent.angles);
		V_AddEntity (&ent);
	}
}

void CL_ChunksVisitState (ss_visit_t visit, void *ctx)
{
	SS_VAR (chunks);
	SS_VAR (next_chunk);
	SS_VAR (last_time);
}
