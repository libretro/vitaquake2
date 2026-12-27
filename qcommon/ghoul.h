/*
 * This file is part of vitaQuakeII and is distributed under the terms of
 * the GNU General Public License, version 2 or later (see LICENSE).
 */

/* Soldier of Fortune's models (.ghb): one copy, which the game, the client
 * and both renderers read. */

#ifndef GHOUL_H
#define GHOUL_H

/* (after q_shared.h, whichever way that came) */

#define GHOUL_NAME		40

typedef struct
{
	char		name[GHOUL_NAME];
	int			first, count;		/* its frames, of the model's */
	float		ms;					/* how long one of them is */
	int			firstevent, numevents;
} ghoulseq_t;

typedef struct
{
	float		ms;					/* from the sequence's start */
	char		type[16];
	char		what[GHOUL_NAME];
} ghoulevent_t;

typedef struct
{
	char		name[GHOUL_NAME];
	char		texture[GHOUL_NAME];	/* "": none, the colour */
	qboolean	twosided, alpha, additive, environment;
	float		color[3];
	float		glow;				/* light of its own */
	float		opacity;
	const byte	*images;			/* a texture of its list for every frame, or NULL */
	int			image;				/* ...the one for all */
	char		shine[GHOUL_NAME];	/* what of it shines, "": all of it */
	float		gloss;				/* how narrow what shines is, 0: none does */
	float		shinecolor[3];		/* and how much */
} ghoulmat_t;

/* a place on the model (a bolt), or a mesh, which is one too */
typedef struct
{
	char		name[GHOUL_NAME];
	qboolean	visible;			/* where seen is NULL */
	const byte	*seen;				/* a bit for every frame */
	const byte	*matrix;			/* 64 bytes, or as many for every frame */
	qboolean	animated;
	const byte	*track;				/* or 8 bytes for every frame */
	float		scale[3], base[3];
	int			sprite;				/* 1: a mesh that turns to who looks at it,
									 * 2: that leans to him as well */
} ghoulnode_t;

typedef struct
{
	int			mesh, material;
	int			firstindex, numindexes;	/* of the model's index list: triangles */
} ghoulsurf_t;

typedef struct ghoul_s
{
	char		name[MAX_QPATH];
	struct ghoul_s	*next;
	int			used;				/* the registration it was last asked for in */

	byte		*file;
	const byte	*bulk;
	int			bulksize;

	int			numframes;
	int			numseqs, numevents, nummats, numnodes, nummeshes, numsurfs, numindexes;
	ghoulseq_t	*seqs;
	ghoulevent_t *events;
	ghoulmat_t	*mats;
	ghoulnode_t	*nodes;
	ghoulnode_t	*meshes;
	ghoulsurf_t	*surfs;
	unsigned short	*indexes;		/* three corners a triangle */
	float		mins[3], maxs[3];

	/* corners: a position, a normal and a place on the texture */
	int			numcorners;
	const byte	*corners;			/* three shorts each */
	const byte	*positions, *normals, *uvs;
	int			numpositions, numnormals, numuvs;

	/* what moves: numapos positions and numanorm normals in every frame */
	int			numapos, numanorm;
	float		unquant[3], center[3];
	const byte	*apositions, *anormals;	/* as they are, or */
	const byte	*framechunk;			/* in chunks of up to eight frames */
	const byte	*chunks, *chunkdata;
	int			numchunks, chunkdatasize;
} ghoul_t;

/* the model of that name ("ghoul/..."), loaded if it is not yet; NULL: there
 * is none, or it is broken */
ghoul_t	*Ghoul_Load (const char *name);

int		Ghoul_FindSequence (const ghoul_t *g, const char *name);	/* -1: none */
int		Ghoul_FindNode (const ghoul_t *g, const char *name);
int		Ghoul_FindMesh (const ghoul_t *g, const char *name);
int		Ghoul_FindMaterial (const ghoul_t *g, const char *name);

/* is a mesh, or a node, there in a frame */
qboolean Ghoul_Seen (const ghoul_t *g, const ghoulnode_t *node, int frame);

/* where a node is: three axes and an origin, a point p of the node's own
 * space being p[0]*m[0] + p[1]*m[1] + p[2]*m[2] + m[3] of the model's */
void	Ghoul_NodeMatrix (const ghoul_t *g, const ghoulnode_t *node, int frame, float m[4][3]);

/* every corner's position and normal between two frames */
void	Ghoul_Corners (const ghoul_t *g, int frame, int oldframe, float backlerp,
			float (*xyz)[3], float (*normal)[3]);
void	Ghoul_CornerUV (const ghoul_t *g, int corner, float *uv);

/* (the largest of a model's corners any caller has to have room for) */
#define GHOUL_MAX_CORNERS	8192

#endif
