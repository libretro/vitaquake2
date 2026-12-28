/*
 * This file is part of vitaQuakeII and is distributed under the terms of
 * the GNU General Public License, version 2 or later (see LICENSE).
 */

/* The fog of Soldier of Fortune's levels (see r_fog.h). */

#include <math.h>
#include <string.h>

#include "../qcommon/qcommon.h"
#include "r_fog.h"

#define FOG_PLANES	5		/* of its edges, what is outside of it is measured by */
#define FOG_WAVES	10

typedef struct
{
	bspfog_t	is;
	float		top, high;		/* of all that is in it */
	int			numplanes, passed;	/* (a bit for each: it is no edge in this view) */
	int			planes[FOG_PLANES];
	float		normal[FOG_PLANES][3], dist[FOG_PLANES];
	float		begin[FOG_WAVES], pace[FOG_WAVES], wave[FOG_WAVES];
} rfog_t;

struct rfogs_s
{
	int			numfogs, numfaces, numleafs;
	rfog_t		*fogs;
	short		*face;			/* the fog it is in, or -1 */
	signed char	*edge;			/* the plane of the fog's it is on, or -1 */
	int			*first, *count;	/* its pieces */
	int			*corner;		/* a piece's first */
	byte		*corners;		/* and how many it has */
	float		*xyz;
	short		*leaf;
	int			*queue, queued;
	float		eye[3];
	int			in;				/* the eye is in this one, or -1 */
	int			wall;
	float		walldist;
};

static float R_FogRandom (unsigned *seed)
{
	*seed = *seed*1664525u + 1013904223u;
	return (*seed >> 16)/65536.0f;
}

/* the plane of a face, as it is seen */
static void R_FogEdge (rfogs_t *f, rfog_t *fog, int face, const dface_t *in, const dplane_t *planes)
{
	const dplane_t	*p = &planes[LittleShort (in->planenum) & 0xffff];
	float			sign = LittleShort (in->side) ? -1 : 1;
	int				which = (LittleShort (in->planenum) & 0xffff)*2 + (sign < 0), i;

	for (i=0 ; i<fog->numplanes && fog->planes[i] != which ; i++)
		;
	if (i == FOG_PLANES)
		return;
	if (i == fog->numplanes)
	{
		fog->numplanes++;
		fog->planes[i] = which;
		fog->normal[i][0] = LittleFloat (p->normal[0])*sign;
		fog->normal[i][1] = LittleFloat (p->normal[1])*sign;
		fog->normal[i][2] = LittleFloat (p->normal[2])*sign;
		fog->dist[i] = LittleFloat (p->dist)*sign;
	}
	f->edge[face] = (signed char)i;
}

rfogs_t *R_FogLoad (const byte *base, const dheader_t *header, const bspmore_t *more, void *(*alloc)(int size))
{
	const dvertex_t	*vertexes = (const dvertex_t *)(const void *)(base + header->lumps[LUMP_VERTEXES].fileofs);
	const dedge_t	*edges = (const dedge_t *)(const void *)(base + header->lumps[LUMP_EDGES].fileofs);
	const int		*surfedges = (const int *)(const void *)(base + header->lumps[LUMP_SURFEDGES].fileofs);
	const dface_t	*faces = (const dface_t *)(const void *)(base + header->lumps[LUMP_FACES].fileofs);
	const dplane_t	*planes = (const dplane_t *)(const void *)(base + header->lumps[LUMP_PLANES].fileofs);
	const texinfo_t	*texinfo = (const texinfo_t *)(const void *)(base + header->lumps[LUMP_TEXINFO].fileofs);
	int				numvertexes = header->lumps[LUMP_VERTEXES].filelen / (int)sizeof(*vertexes);
	int				numedges = header->lumps[LUMP_EDGES].filelen / (int)sizeof(*edges);
	int				numsurfedges = header->lumps[LUMP_SURFEDGES].filelen / (int)sizeof(*surfedges);
	int				numfaces = header->lumps[LUMP_FACES].filelen / (int)sizeof(*faces);
	int				numplanes = header->lumps[LUMP_PLANES].filelen / (int)sizeof(*planes);
	int				numtexinfo = header->lumps[LUMP_TEXINFO].filelen / (int)sizeof(*texinfo);
	int				corners = 0, i, j, k;
	unsigned		seed = 1;
	rfogs_t			*f;

	if (more->numfogs < 1 || more->numfogs > 1024 || more->numfaces != numfaces)
		return NULL;
	for (i=0 ; i<more->numpieces ; i++)
	{
		int		first = more->pieces[i*2], count = more->pieces[i*2+1];

		if (count < 3 || count > 255 || first < 0 || first > numsurfedges - count)
			return NULL;
		for (j=0 ; j<count ; j++)
		{
			k = LittleLong (surfedges[first+j]);
			if (k <= -numedges || k >= numedges
				|| (LittleShort (edges[k<0 ? -k : k].v[k<0]) & 0xffff) >= numvertexes)
				return NULL;
		}
		corners += count;
	}

	f = (rfogs_t *)alloc (sizeof(*f));
	memset (f, 0, sizeof(*f));
	f->numfogs = more->numfogs;
	f->numfaces = numfaces;
	f->numleafs = more->numleafs;
	f->in = f->wall = -1;
	f->fogs = (rfog_t *)alloc (f->numfogs*sizeof(rfog_t));
	memset (f->fogs, 0, f->numfogs*sizeof(rfog_t));
	f->face = (short *)alloc (numfaces*sizeof(short));
	f->edge = (signed char *)alloc (numfaces);
	f->first = (int *)alloc (numfaces*sizeof(int));
	f->count = (int *)alloc (numfaces*sizeof(int));
	f->queue = (int *)alloc (numfaces*sizeof(int));
	f->leaf = (short *)alloc ((f->numleafs + 1)*sizeof(short));
	f->corner = (int *)alloc ((more->numpieces + 1)*sizeof(int));
	f->corners = (byte *)alloc (more->numpieces + 1);
	f->xyz = (float *)alloc ((corners + 1)*3*sizeof(float));

	for (i=corners=0 ; i<more->numpieces ; i++)
	{
		f->corner[i] = corners;
		f->corners[i] = (byte)more->pieces[i*2+1];
		for (j=0 ; j<f->corners[i] ; j++, corners++)
		{
			const dvertex_t	*v;

			k = LittleLong (surfedges[more->pieces[i*2]+j]);
			v = &vertexes[LittleShort (edges[k<0 ? -k : k].v[k<0]) & 0xffff];
			f->xyz[corners*3] = LittleFloat (v->point[0]);
			f->xyz[corners*3+1] = LittleFloat (v->point[1]);
			f->xyz[corners*3+2] = LittleFloat (v->point[2]);
		}
	}
	for (i=0 ; i<f->numleafs ; i++)
		f->leaf[i] = (short)more->leafs[i];

	for (i=0 ; i<f->numfogs ; i++)
	{
		rfog_t	*fog = &f->fogs[i];

		fog->is = more->fogs[i];
		/* (what is no number, or a far too large one) */
		if (!(fabs (fog->is.start) < 1e9))
			fog->is.start = 0;
		if (!(fabs (fog->is.stir) < 1e4))
			fog->is.stir = 0;
		if (!(fabs (fog->is.speed) < 1e4))
			fog->is.speed = 0;
		if (!(fog->is.thick >= 0))
			fog->is.thick = 0;
		if (fog->is.thick > 1)
			fog->is.thick = 1;
		if (!(fog->is.range > 0.01f && fog->is.range < 1e9))
			fog->is.range = 0.01f;
		fog->top = -999999;
		fog->high = 999999;		/* (its lowest, until all are seen) */
		for (j=0 ; j<FOG_WAVES ; j++)
		{
			fog->begin[j] = R_FogRandom (&seed)*20;
			fog->pace[j] = 0.05f + R_FogRandom (&seed)*0.25f;
		}
	}
	for (i=0 ; i<numfaces ; i++)
	{
		int		tex = LittleShort (faces[i].texinfo), n;
		rfog_t	*fog;

		f->face[i] = (short)more->faces[i*3];
		f->first[i] = more->faces[i*3+1];
		f->count[i] = more->faces[i*3+2];
		f->edge[i] = -1;
		if (f->face[i] < 0)
			continue;
		fog = &f->fogs[f->face[i]];
		n = f->count[i] ? f->corner[f->first[i]] : 0;
		k = f->count[i] ? f->corner[f->first[i]+f->count[i]-1] + f->corners[f->first[i]+f->count[i]-1] : 0;
		for ( ; n<k ; n++)
		{
			float	z = f->xyz[n*3+2];

			if (z > fog->top)
				fog->top = z;
			if (z < fog->high)
				fog->high = z;
		}
		if (tex >= 0 && tex < numtexinfo && (LittleLong (texinfo[tex].flags) & SURF_FOG_EDGE)
			&& (LittleShort (faces[i].planenum) & 0xffff) < numplanes)
			R_FogEdge (f, fog, i, &faces[i], planes);
	}
	for (i=0 ; i<f->numfogs ; i++)
		f->fogs[i].high = f->fogs[i].top - f->fogs[i].high;
	return f;
}

void R_FogView (rfogs_t *f, const float *eye, int leaf, float time)
{
	int		i, j;

	VectorCopy (eye, f->eye);
	f->queued = 0;
	f->in = R_FogOfLeaf (f, leaf);
	f->wall = f->in >= 0 && f->fogs[f->in].is.wall ? f->in : -1;
	f->walldist = f->wall >= 0 ? -1 : 0;
	for (i=0 ; i<f->numfogs ; i++)
	{
		rfog_t	*fog = &f->fogs[i];

		fog->passed = 0;
		if (!(fog->is.flags & FOG_STIRS))
			continue;
		for (j=0 ; j<FOG_WAVES ; j++)
		{
			float	c = (float)cos (fog->begin[j] + fog->pace[j]*fog->is.speed*time*30)*fog->is.stir;

			fog->wave[j] = c*(float)fabs (c);
		}
	}
}

void R_FogFace (rfogs_t *f, int face)
{
	if (face < 0 || face >= f->numfaces || f->face[face] < 0 || f->queued >= f->numfaces)
		return;
	if (f->edge[face] >= 0)
		f->fogs[f->face[face]].passed |= 1 << f->edge[face];
	f->queue[f->queued++] = face;
}

int R_FogFaces (rfogs_t *f, const int **faces)
{
	int		n = f->queued;

	*faces = f->queue;
	f->queued = 0;
	return n;
}

int R_FogOf (const rfogs_t *f, int face)
{
	return face < 0 || face >= f->numfaces ? -1 : f->face[face];
}

int R_FogOfLeaf (const rfogs_t *f, int leaf)
{
	return leaf < 0 || leaf >= f->numleafs ? -1 : f->leaf[leaf];
}

int R_FogPieces (const rfogs_t *f, int face, const float **first, const byte **counts)
{
	if (!f->count[face])
		return 0;
	*first = &f->xyz[f->corner[f->first[face]]*3];
	*counts = &f->corners[f->first[face]];
	return f->count[face];
}

const float *R_FogColor (const rfogs_t *f, int fog)
{
	return f->fogs[fog].is.color;
}

/* the distance times itself that there is of it to a place; from outside
 * only from where the way there comes into it */
static float R_FogWay (rfogs_t *f, int n, const float *at)
{
	rfog_t	*fog = &f->fogs[n];
	float	d[3], all, way;
	int		i;

	VectorSubtract (at, f->eye, d);
	all = way = DotProduct (d, d);
	if (f->in != n)
		for (i=0 ; i<fog->numplanes ; i++)
		{
			float	a, b;

			if (fog->passed & (1 << i))
				continue;
			a = DotProduct (fog->normal[i], f->eye) - fog->dist[i];
			b = fog->dist[i] - DotProduct (fog->normal[i], at);
			if ((a < 0 && b > 0) || (a > 0 && b < 0))
				fog->passed |= 1 << i;	/* (both are on the same side) */
			else if (a*a + b*b > 0 && all*b*b/(a*a + b*b) < way)
				way = all*b*b/(a*a + b*b);
		}
	if (fog->is.flags & FOG_STIRS)
		way += fog->wave[(int)fmod (fabs (at[0]) + fabs (at[1]) + fabs (at[2]), FOG_WAVES)];
	return way;
}

float R_FogSinks (const rfogs_t *f, int fog, float z)
{
	const rfog_t	*is = &f->fogs[fog];
	float			low;

	if (!(is->is.flags & FOG_SINKS) || is->high < 1)
		return 1;
	low = (is->top - z)/is->high;
	return low <= 0 ? 0 : low >= 1 ? 1 : low*low;
}

float R_FogPlace (rfogs_t *f, int fog, const float *at)
{
	const bspfog_t	*is = &f->fogs[fog].is;
	float			a = (R_FogWay (f, fog, at) - is->start)/(is->range*255);

	return a <= 0 ? 0 : a > is->thick ? is->thick : a;
}

float R_FogCorner (rfogs_t *f, int fog, const float *at)
{
	const bspfog_t	*is = &f->fogs[fog].is;
	float			way = R_FogWay (f, fog, at), a = (way - is->start)/(is->range*255);

	if (is->wall && f->walldist >= 0 && (f->wall < 0 || way < f->walldist))
	{
		f->wall = fog;
		f->walldist = way < 0 ? 0 : way;
	}
	if (a <= 0)
		return 0;
	return (a > is->thick ? is->thick : a)*R_FogSinks (f, fog, at[2]);
}

int R_FogWall (const rfogs_t *f)
{
	return f->wall;
}
