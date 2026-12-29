/* What of a level's floors a shadow is laid on (ref_common/r_floors.h and
 * .c): a staircase, a slope, a wall and a sky under a square, a face of more
 * corners than there is room for, and nothing at all. Prints what is wrong. */
#include <stdio.h>
#include <string.h>
#include <math.h>
#include "client/ref.h"
#include "ref_common/r_ghoul.h"

#define SURF_PLANEBACK	2
#define SURF_DRAWSKY	4
#define SURF_DRAWTURB	0x10

typedef struct { int flags; } mtexinfo_t;
typedef struct { cplane_t *plane; int flags, firstedge, numedges; mtexinfo_t *texinfo; } msurface_t;
typedef struct mnode_s
{
	int				contents;
	cplane_t		*plane;
	struct mnode_s	*children[2];
	unsigned short	firstsurface, numsurfaces;
} mnode_t;
typedef struct { vec3_t position; } mvertex_t;
typedef struct { unsigned short v[2]; } medge_t;
typedef struct { msurface_t *surfaces; int *surfedges; medge_t *edges; mvertex_t *vertexes; } model_t;

#include "ref_common/r_floors.h"

#define FACES	12
static msurface_t	surfaces[FACES];
static cplane_t		planes[FACES];
static mtexinfo_t	texinfos[FACES];
static mnode_t		nodes[4], leaf;
static cplane_t		splits[4];
static mvertex_t	vertexes[256];
static medge_t		edges[256];
static int			surfedges[256];
static int			numfaces, numpoints, wrong;
static model_t		model;
static rshadow_t	shadow;

#define CHECK(what)	do { if (!(what)) { printf ("floors: %d: not %s\n", __LINE__, #what); wrong++; } } while (0)

static void level (void)
{
	numfaces = 0;
	numpoints = 1;		/* (edge 0 is none) */
	leaf.contents = 0;
}

static void split (int n, float x, float z, mnode_t *front, mnode_t *back, int first, int count)
{
	VectorSet (splits[n].normal, x ? 1 : 0, 0, x ? 0 : 1);
	splits[n].dist = x + z;
	nodes[n].contents = -1;
	nodes[n].plane = &splits[n];
	nodes[n].children[0] = front;
	nodes[n].children[1] = back;
	nodes[n].firstsurface = (unsigned short)first;
	nodes[n].numsurfaces = (unsigned short)count;
}

static void face (float nx, float ny, float nz, int count, float (*at)[3], int flags, int back)
{
	msurface_t	*f = &surfaces[numfaces];
	cplane_t	*p = &planes[numfaces];
	int			i, sign = back ? -1 : 1;

	VectorSet (p->normal, nx*sign, ny*sign, nz*sign);
	p->dist = DotProduct (p->normal, at[0]);
	texinfos[numfaces].flags = flags;
	f->plane = p;
	f->flags = back ? SURF_PLANEBACK : 0;
	f->texinfo = &texinfos[numfaces];
	f->firstedge = numpoints;
	f->numedges = count;
	for (i=0 ; i<count ; i++, numpoints++)
	{
		VectorCopy (at[i], vertexes[numpoints].position);
		/* (every other one is another face's, gone along backwards) */
		edges[numpoints].v[(i & 1)] = (unsigned short)numpoints;
		edges[numpoints].v[!(i & 1)] = 0;
		surfedges[numpoints] = (i & 1) ? -numpoints : numpoints;
	}
	numfaces++;
}

static void flat (float x0, float x1, float y0, float y1, float z, int flags, int back)
{
	float	at[4][3];

	VectorSet (at[0], x0, y0, z);
	VectorSet (at[1], x0, y1, z);
	VectorSet (at[2], x1, y1, z);
	VectorSet (at[3], x1, y0, z);
	face (0, 0, 1, 4, at, flags, back);
}

static void lay (void)
{
	model.surfaces = surfaces;
	model.surfedges = surfedges;
	model.edges = edges;
	model.vertexes = vertexes;
	/* (half of the faces at a node that parts the square, the others at one
	 * under it; and two nodes on the way there that are not near it, whose
	 * other sides have all of them again) */
	split (0, 1000, 0, &nodes[2], &nodes[1], 0, numfaces);
	split (1, -1000, 0, &nodes[2], &nodes[3], 0, numfaces);
	split (2, 5, 0, &nodes[3], &leaf, 0, numfaces/2);
	split (3, 0, 0, &leaf, &leaf, numfaces/2, numfaces - numfaces/2);
	R_ShadowFloorBegin ();
	R_ShadowFloors (&shadow, &model, nodes);
	R_ShadowFloorEnd (&shadow);
}

/* how much of the square is covered, seen from above; and that each point is
 * where the mask says and in the box */
static float covered (void)
{
	float	all = 0;
	int		i, j;

	for (i=0 ; i<r_shadowfloor.numfaces ; i++)
	{
		int		first = r_shadowfloor.first[i], end = r_shadowfloor.first[i + 1];
		float	area = 0;

		for (j=first ; j<end ; j++)
		{
			const float	*p = r_shadowfloor.points[j], *q = r_shadowfloor.points[j + 1 < end ? j + 1 : first];

			area += (p[3]*q[4] - q[3]*p[4])/2;
			CHECK (p[3] > -0.001f && p[3] < 1.001f && p[4] > -0.001f && p[4] < 1.001f);
			CHECK (p[2] > shadow.mins[2] - 0.01f && p[2] < shadow.maxs[2] + 0.41f);
			/* (off by no more than it was raised) */
			CHECK (fabs (shadow.mins[0] + p[3]*(shadow.maxs[0] - shadow.mins[0]) - p[0]) < 0.41f);
			CHECK (fabs (shadow.mins[1] + p[4]*(shadow.maxs[1] - shadow.mins[1]) - p[1]) < 0.41f);
		}
		all += (float)fabs (area);
	}
	return all;
}

int main (void)
{
	float	at[40][3], a;
	int		i;

	VectorSet (shadow.mins, -30, -30, -RSHADOW_STEP);
	VectorSet (shadow.maxs, 30, 30, RSHADOW_STEP);

	/* steps of 20, each 10 higher, some of them told the other way round */
	level ();
	for (i=0 ; i<9 ; i++)
		flat (-87 + i*20.0f, -67 + i*20.0f, -200, 200, -40 + i*10.0f, 0, i & 1);
	lay ();
	CHECK (r_shadowfloor.numfaces == 4);
	a = covered ();
	CHECK (a > 0.999f && a < 1.001f);
	for (i=0 ; i<r_shadowfloor.numfaces ; i++)
	{
		float	x = (r_shadowfloor.points[r_shadowfloor.first[i]][0] + r_shadowfloor.points[r_shadowfloor.first[i] + 2][0])/2;

		/* (each as high as its step is) */
		CHECK (fabs (r_shadowfloor.points[r_shadowfloor.first[i]][2] - 0.4f - (-40 + 10*floor ((x + 87)/20))) < 0.01f);
	}

	/* a slope that covers all of it, a wall, a ceiling, and a sky, water
	 * and glass lying there; a floor too far down */
	level ();
	VectorSet (at[0], -100, -100, -50);
	VectorSet (at[1], -100, 100, -50);
	VectorSet (at[2], 100, 100, 50);
	VectorSet (at[3], 100, -100, 50);
	face (-0.4472136f, 0, 0.8944272f, 4, at, 0, 0);
	VectorSet (at[0], 0, -100, -100);
	VectorSet (at[1], 0, 100, -100);
	VectorSet (at[2], 0, 100, 100);
	VectorSet (at[3], 0, -100, 100);
	face (1, 0, 0, 4, at, 0, 0);
	VectorSet (at[0], -100, -100, 20);
	VectorSet (at[1], 100, -100, 20);
	VectorSet (at[2], 100, 100, 20);
	VectorSet (at[3], -100, 100, 20);
	face (0, 0, -1, 4, at, 0, 0);
	flat (-100, 100, -100, 100, 5, SURF_SKY, 0);
	flat (-100, 100, -100, 100, 6, SURF_WARP, 0);
	flat (-100, 100, -100, 100, 7, SURF_TRANS33, 0);
	flat (-100, 100, -100, 100, -45, 0, 0);
	lay ();
	CHECK (r_shadowfloor.numfaces == 1);
	a = covered ();
	CHECK (a > 0.999f && a < 1.001f);

	/* a round floor of too many corners, and nothing else: it is laid flat,
	 * as it is over no floor at all */
	level ();
	for (i=0 ; i<40 ; i++)
		VectorSet (at[i], 100*(float)cos (i*M_PI/20), -100*(float)sin (i*M_PI/20), -3);
	face (0, 0, 1, 40, at, 0, 0);
	for (i=0 ; i<2 ; i++)
	{
		lay ();
		CHECK (r_shadowfloor.numfaces == 1 && r_shadowfloor.first[1] == 4);
		a = covered ();
		CHECK (a > 0.999f && a < 1.001f);
		CHECK (fabs (r_shadowfloor.points[0][2] - 0.4f) < 0.01f);
		level ();
	}
	/* (as many as there may be) */
	for (i=0 ; i<RSHADOW_CORNERS ; i++)
		VectorSet (at[i], 38*(float)cos (i*2*M_PI/RSHADOW_CORNERS), -38*(float)sin (i*2*M_PI/RSHADOW_CORNERS), -3);
	face (0, 0, 1, RSHADOW_CORNERS, at, 0, 0);
	lay ();
	CHECK (r_shadowfloor.numfaces == 1);
	a = covered ();
	CHECK (a > 0.93f && a < 0.999f);

	/* more floors than are kept */
	level ();
	flat (-100, 100, -100, 100, 0, 0, 0);
	lay ();
	CHECK (r_shadowfloor.numfaces == 1);
	for (i=0 ; i<1000 ; i++)
		R_ShadowFloors (&shadow, &model, nodes);
	CHECK (r_shadowfloor.numfaces == RSHADOW_FACES && r_shadowfloor.first[RSHADOW_FACES] <= RSHADOW_POINTS);

	if (!wrong)
		printf ("floors: all as they should be\n");
	return wrong != 0;
}
