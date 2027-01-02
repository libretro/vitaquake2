/*
 * This file is part of vitaQuakeII and is distributed under the terms of
 * the GNU General Public License, version 2 or later (see LICENSE).
 */

/* The fog of Soldier of Fortune's levels, and Heretic II's (see r_fog.h). */

#include <math.h>
#include <string.h>

#include "../qcommon/qcommon.h"
#include "r_fog.h"

#define FOG_PLANES	5		/* of its edges, what is outside of it is measured by */
#define FOG_WAVES	10
#define FOG_CELL	128		/* (a fog over all: how large its pieces are) */
#define FOG_CORNERS	64		/* (of a face that is cut to those) */
#define FOG_GLASS	(-2)	/* (no edge: it is seen through) */
#define FOG_SKY		4096	/* (how far that is) */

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
	qboolean	all;			/* one, over all there is */
	float		density;		/* and that one's */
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

/* what is between two places on an axis, of a piece; its corners */
static int R_FogSlab (float (*in)[3], int count, float (*out)[3], int axis, float from, float to)
{
	float	half[FOG_CORNERS + 2][3];
	int		side, i, k, n = count;

	for (side=0 ; side<2 ; side++)
	{
		float	(*a)[3] = side ? half : in, (*b)[3] = side ? out : half;
		float	dist = side ? to : from, sign = side ? -1.0f : 1.0f;
		int		all = n;

		for (i=n=0 ; i<all ; i++)
		{
			const float	*p = a[i], *q = a[i+1 == all ? 0 : i+1];
			float		d = (p[axis] - dist)*sign, e = (q[axis] - dist)*sign;

			if (n > FOG_CORNERS)
				return 0;	/* (it is no face that is whole) */
			if (d >= 0)
			{
				VectorCopy (p, b[n]);
				n++;
			}
			if ((d < 0) != (e < 0) && d != 0 && e != 0)
			{
				/* (the same way from either face that has the edge) */
				const float	*low = d < e ? p : q, *high = d < e ? q : p;
				float		c = (dist - low[axis])/(high[axis] - low[axis]);

				for (k=0 ; k<3 ; k++)
					b[n][k] = low[k] + (high[k] - low[k])*c;
				b[n][axis] = dist;
				n++;
			}
		}
		if (n < 3)
			return 0;
	}
	return n;
}

/* The pieces of a face that lie in one cell each, in @f or, if there is none
 * yet, only counted */
static void R_FogCut (float (*in)[3], int count, int axis, rfogs_t *f, int *pieces, int *corners)
{
	float	low = in[0][axis], high = in[0][axis];
	int		from, to, i;

	for (i=1 ; i<count ; i++)
	{
		low = in[i][axis] < low ? in[i][axis] : low;
		high = in[i][axis] > high ? in[i][axis] : high;
	}
	/* (the level is checked to be in these) */
	from = (int)floor ((low + 0.1f)/FOG_CELL);
	to = (int)ceil ((high - 0.1f)/FOG_CELL);
	if (to <= from)
		to = from + 1;
	for (i=from ; i<to ; i++)
	{
		float	part[FOG_CORNERS + 4][3], (*p)[3] = in;
		int		n = count;

		if (to > from + 1)
		{
			p = part;
			n = R_FogSlab (in, count, part, axis, i == from ? low : (float)(i*FOG_CELL), i == to - 1 ? high : (float)((i + 1)*FOG_CELL));
			if (n < 3 || n > FOG_CORNERS)
				continue;
		}
		if (axis < 2)
			R_FogCut (p, n, axis + 1, f, pieces, corners);
		else
		{
			if (f)
			{
				f->corner[*pieces] = *corners;
				f->corners[*pieces] = (byte)n;
				memcpy (&f->xyz[*corners*3], p, n*3*sizeof(float));
			}
			(*pieces)++;
			*corners += n;
		}
	}
}

rfogs_t *R_FogLoadAll (const byte *base, const dheader_t *header, void *(*alloc)(int size))
{
	static const char	asks[] = "\"trigger_fogdensity\"";
	const dvertex_t	*vertexes = (const dvertex_t *)(const void *)(base + header->lumps[LUMP_VERTEXES].fileofs);
	const dedge_t	*edges = (const dedge_t *)(const void *)(base + header->lumps[LUMP_EDGES].fileofs);
	const int		*surfedges = (const int *)(const void *)(base + header->lumps[LUMP_SURFEDGES].fileofs);
	const dface_t	*faces = (const dface_t *)(const void *)(base + header->lumps[LUMP_FACES].fileofs);
	const texinfo_t	*texinfo = (const texinfo_t *)(const void *)(base + header->lumps[LUMP_TEXINFO].fileofs);
	const byte		*text = base + header->lumps[LUMP_ENTITIES].fileofs;
	int				numvertexes = header->lumps[LUMP_VERTEXES].filelen / (int)sizeof(*vertexes);
	int				numedges = header->lumps[LUMP_EDGES].filelen / (int)sizeof(*edges);
	int				numsurfedges = header->lumps[LUMP_SURFEDGES].filelen / (int)sizeof(*surfedges);
	int				numfaces = header->lumps[LUMP_FACES].filelen / (int)sizeof(*faces);
	int				numtexinfo = header->lumps[LUMP_TEXINFO].filelen / (int)sizeof(*texinfo);
	int				pieces, corners, i, j, k, pass;
	rfogs_t			*f = NULL;

	for (i=header->lumps[LUMP_ENTITIES].filelen - (int)sizeof(asks) ; i>=0 ; i--)
		if (text[i] == '"' && !memcmp (text + i, asks, sizeof(asks) - 1))
			break;
	if (i < 0 || numfaces < 1)
		return NULL;

	/* (counted, and then cut) */
	for (pass=0 ; pass<2 ; pass++)
	{
		for (i=pieces=corners=0 ; i<numfaces ; i++)
		{
			float	xyz[FOG_CORNERS][3];
			int		first = LittleLong (faces[i].firstedge), count = LittleShort (faces[i].numedges);
			int		tex = LittleShort (faces[i].texinfo), flags;

			if (f)
			{
				f->face[i] = -1;
				f->edge[i] = -1;
				f->first[i] = pieces;
				f->count[i] = 0;
			}
			if (tex < 0 || tex >= numtexinfo || count < 3 || count > FOG_CORNERS || first < 0 || first > numsurfedges - count)
				continue;
			flags = LittleLong (texinfo[tex].flags);
			if (flags & SURF_SKY)
				continue;
			for (j=0 ; j<count ; j++)
			{
				const dvertex_t	*v;

				k = LittleLong (surfedges[first+j]);
				if (k <= -numedges || k >= numedges
					|| (LittleShort (edges[k<0 ? -k : k].v[k<0]) & 0xffff) >= numvertexes)
					break;
				v = &vertexes[LittleShort (edges[k<0 ? -k : k].v[k<0]) & 0xffff];
				for (k=0 ; k<3 ; k++)
				{
					xyz[j][k] = LittleFloat (v->point[k]);
					if (!(fabs (xyz[j][k]) <= 8192))
						break;
				}
				if (k < 3)
					break;
			}
			if (j < count)
				continue;
			R_FogCut (xyz, count, 0, f, &pieces, &corners);
			if (corners > 400000)
				return NULL;	/* (no level is cut to so many) */
			if (f)
			{
				f->face[i] = 0;
				f->count[i] = pieces - f->first[i];
				if (flags & SURF_SEEN_THROUGH)
					f->edge[i] = FOG_GLASS;
			}
		}
		if (pass)
			break;
		if (!pieces)
			return NULL;
		f = (rfogs_t *)alloc (sizeof(*f));
		memset (f, 0, sizeof(*f));
		f->all = true;
		f->numfogs = 1;
		f->numfaces = numfaces;
		f->in = f->wall = -1;
		f->fogs = (rfog_t *)alloc (sizeof(rfog_t));
		memset (f->fogs, 0, sizeof(rfog_t));
		f->fogs->is.color[0] = f->fogs->is.color[1] = f->fogs->is.color[2] = 0.5f;
		f->face = (short *)alloc (numfaces*sizeof(short));
		f->edge = (signed char *)alloc (numfaces);
		f->first = (int *)alloc (numfaces*sizeof(int));
		f->count = (int *)alloc (numfaces*sizeof(int));
		f->queue = (int *)alloc (numfaces*sizeof(int));
		f->corner = (int *)alloc (pieces*sizeof(int));
		f->corners = (byte *)alloc (pieces);
		f->xyz = (float *)alloc (corners*3*sizeof(float));
	}
	return f;
}

qboolean R_FogNone (const rfogs_t *f)
{
	return f->all && f->density <= 0;
}

void R_FogView (rfogs_t *f, const float *eye, int leaf, float time, float density)
{
	int		i, j;

	VectorCopy (eye, f->eye);
	f->queued = 0;
	f->density = density > 0 && density < 1 ? density : 0;
	if (f->all)
	{
		f->in = 0;
		return;
	}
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
	if (face < 0 || face >= f->numfaces || f->face[face] < 0 || f->queued >= f->numfaces
		|| f->edge[face] == FOG_GLASS || R_FogNone (f))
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
	return f->all ? 0 : leaf < 0 || leaf >= f->numleafs ? -1 : f->leaf[leaf];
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

/* a fog over all: as OpenGL's GL_EXP2 has it */
static float R_FogFar (const rfogs_t *f, const float *at)
{
	float	d[3];

	VectorSubtract (at, f->eye, d);
	return 1 - (float)exp (-f->density*f->density*DotProduct (d, d));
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
	float			a;

	if (f->all)
		return R_FogFar (f, at);
	a = (R_FogWay (f, fog, at) - is->start)/(is->range*255);
	return a <= 0 ? 0 : a > is->thick ? is->thick : a;
}

float R_FogCorner (rfogs_t *f, int fog, const float *at)
{
	const bspfog_t	*is = &f->fogs[fog].is;
	float			way, a;

	if (f->all)
		return R_FogFar (f, at);
	way = R_FogWay (f, fog, at);
	a = (way - is->start)/(is->range*255);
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

float R_FogSky (const rfogs_t *f)
{
	return f->all ? 1 - (float)exp (-f->density*f->density*FOG_SKY*FOG_SKY) : 0;
}

qboolean R_FogOverGlass (const rfogs_t *f, int face)
{
	return face >= 0 && face < f->numfaces && f->edge[face] == FOG_GLASS && !R_FogNone (f);
}
