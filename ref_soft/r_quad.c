/*
 * This file is part of vitaQuakeII and is distributed under the terms of
 * the GNU General Public License, version 2 or later (see LICENSE).
 */

/* The quads of a scene (client/ref.h): smoke, fire, marks. Each is cut off
 * where it is too near, and what is left drawn a triangle at a time, mixed
 * in its true colours with what is there: the picture's 8 bits a pixel, or
 * the overlay's 16 over them (sw_sky_overlay), which it goes into. The fog
 * of a level of Soldier of Fortune's (r_fog.h) is mixed with it alike. */

#include <retro_inline.h>

#include "r_local.h"
#include "../ref_common/r_ghoul.h"

#define QUAD_NEAREST	4.0f
#define QUAD_RUN		16
#define QUAD_ONFLOOR	0x10000	/* it lies on what is there: as near, or a little less */
#define QUAD_DEPTH		(1<<20)	/* where there is most of it, it is in the way */
#define QUAD_FOG		(1<<21)

/* what is lost of a color as it goes into 16 bits, or into the palette, is
 * spread over the pixels next to each other: with many layers of what is
 * barely there, all of it would be lost each time, and more of some colors
 * than of others */
const byte	r_spread[4][4] = { { 0, 4, 1, 5 }, { 6, 2, 7, 3 }, { 1, 5, 0, 4 }, { 7, 3, 6, 2 } };

typedef struct
{
	float	x, y;			/* on the screen */
	float	zi, szi, tzi;	/* 1 over how far off, and that times s and t */
	float	light;			/* how much of its color, 1: all */
} quadvert_t;

typedef struct
{
	const unsigned	*texels;
	int		width, height;
	int		r, g, b, a;		/* 0 to 256 */
	int		flags;
} quadpaint_t;

static void R_QuadRun (const quadpaint_t *p, int x, int y, int count, const quadvert_t *at, const quadvert_t *dx)
{
	pixel_t			*dest = d_viewbuffer + d_scantable[y] + x;
	short			*depth = d_pzbuffer + d_zwidth*y + x;
	unsigned short	*over = sw_sky_overlay && d_viewbuffer == vid.buffer ? sw_sky_overlay + (dest - vid.buffer) : NULL;
	const byte		*add = r_spread[y & 3];
	float			zi = at->zi, szi = at->szi, tzi = at->tzi, light = at->light;

	while (count > 0)
	{
		int		n = count < QUAD_RUN ? count : QUAD_RUN, i;
		float	z = 65536.0f/zi, z2;
		int		s = (int)(szi*z*p->width), t = (int)(tzi*z*p->height), ds, dt;
		int		izi = (int)(zi*0x8000*0x10000), dizi;
		int		la = (int)(light*p->a*65536), dla;

		zi += dx->zi*n;
		szi += dx->szi*n;
		tzi += dx->tzi*n;
		z2 = zi > 0.00001f ? 65536.0f/zi : z;
		ds = ((int)(szi*z2*p->width) - s)/n;
		dt = ((int)(tzi*z2*p->height) - t)/n;
		dizi = ((int)(zi*0x8000*0x10000) - izi)/n;
		light += dx->light*n;
		dla = ((int)(light*p->a*65536) - la)/n;
		if (p->flags & QUAD_ONFLOOR)
			izi += izi >> 7;

		for (i=0 ; i<n ; i++, s+=ds, t+=dt, izi+=dizi, la+=dla)
		{
			int			u = s >> 16, v = t >> 16, a, r, g, b, dr, dg, db, to;
			const byte	*c;

			if (!(p->flags & QUAD_NODEPTH) && depth[i] > (izi >> 16))
				continue;
			u = u < 0 ? 0 : u >= p->width ? p->width - 1 : u;
			v = v < 0 ? 0 : v >= p->height ? p->height - 1 : v;
			c = (const byte *)&p->texels[v*p->width + u];
			r = c[0]*p->r;
			g = c[1]*p->g;
			b = c[2]*p->b;
			if (over && dest[i] == SKY_SENTINEL_INDEX && over[i])
			{
				dr = over[i] >> 11;
				dg = (over[i] >> 5) & 63;
				db = over[i] & 31;
				dr = (dr << 3) | (dr >> 2);
				dg = (dg << 2) | (dg >> 4);
				db = (db << 3) | (db >> 2);
			}
			else
			{
				const byte	*d = (const byte *)&d_refsoft_8to24table[dest[i]];

				dr = d[0];
				dg = d[1];
				db = d[2];
			}
			if (p->flags & QUAD_ADD)
			{
				a = la >> 16;
				dr += (r*a) >> 16;
				dg += (g*a) >> 16;
				db += (b*a) >> 16;
				dr = dr > 255 ? 255 : dr;
				dg = dg > 255 ? 255 : dg;
				db = db > 255 ? 255 : db;
			}
			else
			{
				a = (c[3]*(la >> 16)) >> 8;
				if (a < 2)
					continue;
				if ((p->flags & QUAD_DEPTH) && c[3] > 127)
					depth[i] = (short)((izi - (izi >> 7)) >> 16);
				r = r > 65535 ? 255 : r >> 8;
				g = g > 65535 ? 255 : g >> 8;
				b = b > 65535 ? 255 : b >> 8;
				dr += ((r - dr)*a + 128) >> 8;
				dg += ((g - dg)*a + 128) >> 8;
				db += ((b - db)*a + 128) >> 8;
			}
			if (over)
			{
				a = add[(x + i) & 3];
				dr += a - (dr >> 5);
				dg += (a >> 1) - (dg >> 6);
				db += a - (db >> 5);
				to = ((dr >> 3) << 11) | ((dg >> 2) << 5) | (db >> 3);

				dest[i] = SKY_SENTINEL_INDEX;
				over[i] = (unsigned short)(to ? to : OVER_BLACK);
			}
			else
				dest[i] = palmap2[dr >> 2][dg >> 2][db >> 2];
		}
		dest += n;
		depth += n;
		if (over)
			over += n;
		x += n;
		count -= n;
	}
}

/* @a of 256 of a color is mixed with a pixel, of the overlay if there is one */
static INLINE void R_MixPixel (pixel_t *dest, unsigned short *over, int r, int g, int b, int a, int spill)
{
	int		dr, dg, db, to;

	if (a >= 256)
	{
		dr = r;
		dg = g;
		db = b;
	}
	else
	{
		if (over && *dest == SKY_SENTINEL_INDEX && *over)
		{
			dr = *over >> 11;
			dg = (*over >> 5) & 63;
			db = *over & 31;
			dr = (dr << 3) | (dr >> 2);
			dg = (dg << 2) | (dg >> 4);
			db = (db << 3) | (db >> 2);
		}
		else
		{
			const byte	*d = (const byte *)&d_refsoft_8to24table[*dest];

			dr = d[0];
			dg = d[1];
			db = d[2];
		}
		dr += ((r - dr)*a + 128) >> 8;
		dg += ((g - dg)*a + 128) >> 8;
		db += ((b - db)*a + 128) >> 8;
	}
	if (over)
	{
		dr += spill - (dr >> 5);
		dg += (spill >> 1) - (dg >> 6);
		db += spill - (db >> 5);
		to = ((dr >> 3) << 11) | ((dg >> 2) << 5) | (db >> 3);
		/* (0 is none of the overlay's: black is the palette's) */
		*dest = to ? SKY_SENTINEL_INDEX : palmap2[0][0][0];
		*over = (unsigned short)to;
	}
	else
		*dest = palmap2[dr >> 2][dg >> 2][db >> 2];
}

void SWR_MixPixel (pixel_t *dest, unsigned short *over, int r, int g, int b, int a, int spill)
{
	R_MixPixel (dest, over, r, g, b, a, spill);
}

/* a fog's color over what is there: as thick (to 1) at a place as szi says */
static void R_FogRun (const quadpaint_t *p, int x, int y, int count, const quadvert_t *at, const quadvert_t *dx)
{
	pixel_t			*dest = d_viewbuffer + d_scantable[y] + x;
	short			*depth = d_pzbuffer + d_zwidth*y + x;
	unsigned short	*over = sw_sky_overlay && d_viewbuffer == vid.buffer ? sw_sky_overlay + (dest - vid.buffer) : NULL;
	const byte		*add = r_spread[y & 3];
	float			zi = at->zi, szi = at->szi;
	unsigned short	all[4];			/* (where nothing else is seen) */
	int				i;

	for (i=0 ; i<4 && over ; i++)
	{
		pixel_t	none;

		R_MixPixel (&none, &all[i], p->r, p->g, p->b, 256, add[i]);
		all[i] = all[i] ? all[i] : OVER_BLACK;
	}
	while (count > 0)
	{
		int		n = count < QUAD_RUN ? count : QUAD_RUN;
		int		a = (int)(szi/zi*0x1000000), da;
		int		izi = (int)(zi*0x8000*0x10000), dizi;

		zi += dx->zi*n;
		szi += dx->szi*n;
		da = zi > 0.00001f ? ((int)(szi/zi*0x1000000) - a)/n : 0;
		dizi = ((int)(zi*0x8000*0x10000) - izi)/n;
		/* (a step nearer than what it lies on, which is as coarse) */
		izi += (izi >> 7) + 0x10000;

		if (over && a >= 0xff8000 && a + da*n >= 0xff8000)
		{
			for (i=0 ; i<n ; i++, izi+=dizi)
				if (depth[i] <= (izi >> 16))
				{
					dest[i] = SKY_SENTINEL_INDEX;
					over[i] = all[(x + i) & 3];
				}
		}
		else if (a > 0 || da > 0) for (i=0 ; i<n ; i++, a+=da, izi+=dizi)
		{
			int		much = (a + 0x8000) >> 16;

			if (much > 0 && depth[i] <= (izi >> 16))
				R_MixPixel (&dest[i], over ? &over[i] : NULL, p->r, p->g, p->b, much, add[(x + i) & 3]);
		}
		dest += n;
		depth += n;
		if (over)
			over += n;
		x += n;
		count -= n;
	}
}

static void R_QuadTriangle (const quadpaint_t *p, const quadvert_t *a, const quadvert_t *b, const quadvert_t *c)
{
	const quadvert_t	*swap;
	quadvert_t	dx, dy, at;
	float		area = (b->x - a->x)*(c->y - a->y) - (c->x - a->x)*(b->y - a->y), by;
	int			y, first, last;

	if (area > -0.01f && area < 0.01f)
		return;
	/* how each goes along x and along y */
	by = 1/area;
#define ALONG(f) \
	dx.f = ((b->f - a->f)*(c->y - a->y) - (c->f - a->f)*(b->y - a->y))*by; \
	dy.f = ((c->f - a->f)*(b->x - a->x) - (b->f - a->f)*(c->x - a->x))*by
	ALONG (zi);
	ALONG (szi);
	ALONG (tzi);
	ALONG (light);
#undef ALONG

	if (b->y < a->y) { swap = a; a = b; b = swap; }
	if (c->y < a->y) { swap = a; a = c; c = swap; }
	if (c->y < b->y) { swap = b; b = c; c = swap; }
	first = (int)ceil (a->y);
	last = (int)ceil (c->y);
	first = first < d_vrecty ? d_vrecty : first;
	last = last > r_refdef.vrectbottom ? r_refdef.vrectbottom : last;
	for (y=first ; y<last ; y++)
	{
		float	x1 = a->x + (c->x - a->x)*(y - a->y)/(c->y - a->y), x2;
		int		left, right;

		if (y < b->y)
			x2 = a->x + (b->x - a->x)*(y - a->y)/(b->y - a->y);
		else if (c->y > b->y)
			x2 = b->x + (c->x - b->x)*(y - b->y)/(c->y - b->y);
		else
			x2 = b->x;
		if (x2 < x1)
		{
			float	x = x1;
			x1 = x2;
			x2 = x;
		}
		x1 = x1 < d_vrectx ? d_vrectx : x1;
		x2 = x2 > r_refdef.vrectright ? r_refdef.vrectright : x2;
		if (x2 <= x1)
			continue;
		left = (int)ceil (x1);
		right = (int)ceil (x2);
		if (right <= left)
			continue;
		at.zi = a->zi + (left - a->x)*dx.zi + (y - a->y)*dy.zi;
		at.szi = a->szi + (left - a->x)*dx.szi + (y - a->y)*dy.szi;
		at.tzi = a->tzi + (left - a->x)*dx.tzi + (y - a->y)*dy.tzi;
		at.light = a->light + (left - a->x)*dx.light + (y - a->y)*dy.light;
		if (at.zi <= 0.00001f)
			continue;
		if (p->flags & QUAD_FOG)
			R_FogRun (p, left, y, right - left, &at, &dx);
		else
			R_QuadRun (p, left, y, right - left, &at, &dx);
	}
}

/* a flat shape of so many corners, each a place and where that is on the
 * picture, cut off where it is nearer than that */
static void R_QuadShape (const quadpaint_t *paint, const float (*points)[5], int numpoints)
{
	quadvert_t	first, last, now;
	float		in[2][5];
	vec3_t		local;
	int			i, j, count = 0;

	memset (&first, 0, sizeof(first));
	last = first;
	for (i=0 ; i<=numpoints ; i++)
	{
		const float	*p = points[i < numpoints ? i : 0], *a = in[0], *b = in[1];
		float		v[5], f;
		int			k, both;

		memcpy (in[0], in[1], sizeof(in[0]));
		VectorSubtract (p, r_refsoft_origin, local);
		TransformVector (local, in[1]);
		in[1][3] = p[3];
		in[1][4] = p[4];
		if (!i)
			continue;
		both = (a[2] >= QUAD_NEAREST) != (b[2] >= QUAD_NEAREST);
		for (k=(a[2] >= QUAD_NEAREST ? 0 : 1) ; k<=both ; k++)
		{
			f = k ? (QUAD_NEAREST - a[2])/(b[2] - a[2]) : 0;
			for (j=0 ; j<5 ; j++)
				v[j] = a[j] + (b[j] - a[j])*f;
			now.zi = 1/v[2];
			now.x = xcenter + xscale*v[0]*now.zi;
			now.y = ycenter - yscale*v[1]*now.zi;
			now.szi = v[3]*now.zi;
			now.tzi = v[4]*now.zi;
			now.light = 1;
			if (!count++)
				first = now;
			else if (count > 2)
				R_QuadTriangle (paint, &first, &last, &now);
			last = now;
		}
	}
}

/* one, and which part of the picture is on it */
static void R_Quad (const quadpaint_t *paint, const float (*xyz)[3], const float *part)
{
	static const byte	corner_s[4] = { 0, 0, 1, 1 }, corner_t[4] = { 0, 1, 1, 0 };
	float	points[4][5];
	int		i;

	for (i=0 ; i<4 ; i++)
	{
		VectorCopy (xyz[i], points[i]);
		points[i][3] = part ? part[corner_s[i]*2] : corner_s[i];
		points[i][4] = part ? part[corner_t[i]*2 + 1] : corner_t[i];
	}
	R_QuadShape (paint, (const float (*)[5])points, 4);
}

/* A triangle of a figure that is mixed with what is there, as much as its
 * picture and @opacity say, or added to it (@opacity is 0). With an @opacity
 * under 0 it is in the way of what is drawn after it. @at has where
 * each corner is on the screen and 1 over how far off, @uv where on the
 * picture (NULL: it is white), @light how much there is of @color when it is
 * added. Seen from behind there is none of it, but with @twosided. */
void SWR_AddTriangle (const image_t *image, float at[3][3], float uv[3][2], const float *light, const float *color, float opacity, qboolean twosided)
{
	static const unsigned	white = 0xffffffff;
	quadpaint_t		paint;
	quadvert_t		v[3];
	float			low[2];
	int				i;

	if (!twosided && (at[1][0] - at[0][0])*(at[2][1] - at[0][1]) - (at[2][0] - at[0][0])*(at[1][1] - at[0][1]) <= 0)
		return;
	memset (&paint, 0, sizeof(paint));
	paint.texels = image ? image->rgb : &white;
	paint.width = image ? image->width : 1;
	paint.height = image ? image->height : 1;
	paint.r = (int)(color[0]*256);
	paint.g = (int)(color[1]*256);
	paint.b = (int)(color[2]*256);
	paint.a = 256;
	paint.flags = opacity < 0 ? QUAD_ONFLOOR | QUAD_DEPTH : opacity ? QUAD_ONFLOOR : QUAD_ADD | QUAD_ONFLOOR;
	opacity = (float)fabs (opacity);
	/* (a picture that is laid out more than once is drawn from where the
	 * triangle begins on it) */
	for (i=0 ; i<2 ; i++)
	{
		low[i] = uv[0][i] < uv[1][i] ? uv[0][i] : uv[1][i];
		low[i] = (float)floor ((uv[2][i] < low[i] ? uv[2][i] : low[i]) + 0.001f);
	}
	for (i=0 ; i<3 ; i++)
	{
		v[i].x = at[i][0];
		v[i].y = at[i][1];
		v[i].zi = at[i][2];
		v[i].szi = (uv[i][0] - low[0])*v[i].zi;
		v[i].tzi = (uv[i][1] - low[1])*v[i].zi;
		v[i].light = opacity ? opacity : light[i];
	}
	R_QuadTriangle (&paint, &v[0], &v[1], &v[2]);
}

#include "../ref_common/r_floors.h"

/* the shadows of all the figures that were drawn (r_ghoul.h) */
void SWR_DrawGhoulShadows (void)
{
	static unsigned	texels[RSHADOW_SIZE*RSHADOW_SIZE];
	quadpaint_t		paint;
	int				i, j;

	memset (&paint, 0, sizeof(paint));
	paint.texels = texels;
	paint.width = paint.height = RSHADOW_SIZE;
	paint.flags = QUAD_ONFLOOR;
	for (i=0 ; i<r_numshadows ; i++)
	{
		for (j=0 ; j<RSHADOW_SIZE*RSHADOW_SIZE ; j++)
			((byte *)&texels[j])[3] = r_shadows[i].mask[j];
		paint.a = (int)(r_shadows[i].alpha*256);
		R_ShadowFloorBegin ();
		R_ShadowFloors (&r_shadows[i], r_refsoft_worldmodel, r_refsoft_worldmodel->nodes);
		R_ShadowFloorEnd (&r_shadows[i]);
		for (j=0 ; j<r_shadowfloor.numfaces ; j++)
			R_QuadShape (&paint, (const float (*)[5])r_shadowfloor.points[r_shadowfloor.first[j]],
				r_shadowfloor.first[j + 1] - r_shadowfloor.first[j]);
	}
	R_ShadowsClear ();
}

void SWR_DrawQuads (void)
{
	const scenequad_t		*q = r_refsoft_newrefdef.quads;
	vec3_t				light = { 1, 1, 1 };
	int					n, i;

	for (n=r_refsoft_newrefdef.num_quads ; n>0 ; n--, q++)
	{
		quadpaint_t	paint;
		vec3_t		local;

		if (!q->image || !q->image->rgb)
			continue;
		if (!(q->flags & QUAD_LIT))
			VectorSet (light, 1, 1, 1);
		else if (!(q->flags & QUAD_ALIKE))
		{
			VectorAdd (q->xyz[0], q->xyz[2], local);
			VectorScale (local, 0.5f, local);
			SWR_LightPoint (local, light);
			/* (brighter than a wall is, as what stands in a level) */
			for (i=0 ; i<3 ; i++)
				light[i] = light[i]*3 > 1 ? 1 : light[i]*3;
		}
		paint.texels = q->image->rgb;
		paint.width = q->image->width;
		paint.height = q->image->height;
		paint.r = (int)((q->rgba[0] + 1)*light[0]);
		paint.g = (int)((q->rgba[1] + 1)*light[1]);
		paint.b = (int)((q->rgba[2] + 1)*light[2]);
		paint.a = q->rgba[3] + 1;
		if (r_refsoft_worldmodel && r_refsoft_worldmodel->fogs && !(q->flags & QUAD_NODEPTH))
		{
			int		fog;

			paint.a = (int)(paint.a*(1 - SWR_FogAt (q->xyz[0], &fog)));
		}
		paint.flags = q->flags;
		R_Quad (&paint, (const float (*)[3])q->xyz, q->flags & QUAD_PART ? q->part : NULL);
	}
}

/*
=============================================================================

SOLDIER OF FORTUNE'S FOG

=============================================================================
*/

static cvar_t	*gl_fogmode;	/* (the game's own: 2 is without) */
static struct
{
	int			x, y, width, height;	/* what of the screen was kept, or 0 */
	int			fog;
	float		thick;
} fog_kept;

void SWR_FogRegister (void)
{
	gl_fogmode = ri.Cvar_Get ("gl_fogmode", "0", 0);
}

/* the level's, if any of it is to be drawn */
static rfogs_t *SWR_Fogs (void)
{
	if ((r_refsoft_newrefdef.rdflags & RDF_NOWORLDMODEL) || !r_refsoft_worldmodel || (gl_fogmode && gl_fogmode->value == 2))
		return NULL;
	return r_refsoft_worldmodel->fogs;
}

static void R_FogPaint (const rfogs_t *f, int fog, quadpaint_t *paint)
{
	const float	*color = R_FogColor (f, fog);

	memset (paint, 0, sizeof(*paint));
	paint->r = (int)(color[0]*255);
	paint->g = (int)(color[1]*255);
	paint->b = (int)(color[2]*255);
	paint->flags = QUAD_FOG;
}

/* @in: where each corner is from the eye, and how thick the fog is there */
static void R_FogTriangle (const quadpaint_t *paint, float (*in)[4])
{
	quadvert_t	out[4];
	int			i, j, count = 0;

	if (in[0][3] <= 0 && in[1][3] <= 0 && in[2][3] <= 0)
		return;
	for (i=0 ; i<3 ; i++)
	{
		const float	*a = in[i], *b = in[i == 2 ? 0 : i+1];
		int			both = (a[2] >= QUAD_NEAREST) != (b[2] >= QUAD_NEAREST), k;

		for (k=(a[2] >= QUAD_NEAREST ? 0 : 1) ; k<=both ; k++)
		{
			float	f = k ? (QUAD_NEAREST - a[2])/(b[2] - a[2]) : 0, v[4];

			for (j=0 ; j<4 ; j++)
				v[j] = a[j] + (b[j] - a[j])*f;
			memset (&out[count], 0, sizeof(out[0]));
			out[count].zi = 1/v[2];
			out[count].x = xcenter + xscale*v[0]*out[count].zi;
			out[count].y = ycenter - yscale*v[1]*out[count].zi;
			out[count].szi = v[3]*out[count].zi;
			/* (no level is that large) */
			if (!(fabs (out[count].x) < 1e8 && fabs (out[count].y) < 1e8))
				return;
			count++;
		}
	}
	for (i=2 ; i<count ; i++)
		R_QuadTriangle (paint, &out[0], &out[i-1], &out[i]);
}

/* a corner of a piece, the @i-th: with the third there is a triangle */
static void R_FogCornerTo (rfogs_t *f, int fog, const quadpaint_t *paint, const vec3_t at, int i, float (*v)[4])
{
	vec3_t	local, seen;

	VectorSubtract (at, r_refsoft_origin, local);
	TransformVector (local, seen);
	if (i > 2)
		memcpy (v[1], v[2], sizeof(v[1]));
	i = i > 2 ? 2 : i;
	VectorCopy (seen, v[i]);
	v[i][3] = R_FogCorner (f, fog, at);
	if (i == 2)
		R_FogTriangle (paint, v);
}

/* over a door or the like: the fog where its middle is */
static void R_DrawModelFog (rfogs_t *f, const entity_t *e)
{
	const model_t		*m = e->model;
	const msurface_t	*s = &m->surfaces[m->firstmodelsurface];
	vec3_t			middle, axis[3], angles, delta, eye;
	quadpaint_t		paint;
	int				i, j, k, fog;

	for (i=0 ; i<3 ; i++)
		middle[i] = e->origin[i] + (m->mins[i] + m->maxs[i])*0.5f;
	fog = R_FogOfLeaf (f, (int)(SWR_Mod_PointInLeaf (middle, r_refsoft_worldmodel) - r_refsoft_worldmodel->leafs));
	if (fog < 0)
		return;
	R_FogPaint (f, fog, &paint);
	VectorCopy (e->angles, angles);
	AngleVectors (angles, axis[0], axis[1], axis[2]);
	VectorSubtract (r_refsoft_origin, e->origin, delta);
	eye[0] = DotProduct (delta, axis[0]);
	eye[1] = -DotProduct (delta, axis[1]);
	eye[2] = DotProduct (delta, axis[2]);
	for (i=0 ; i<m->nummodelsurfaces ; i++, s++)
	{
		float		dot = DotProduct (eye, s->plane->normal) - s->plane->dist;
		float		v[3][4];

		if ((s->texinfo->flags & (SURF_FOG_EDGE|SURF_SEEN_THROUGH|SURF_SKY))
			|| !((s->flags & SURF_PLANEBACK) ? dot < -BACKFACE_EPSILON : dot > BACKFACE_EPSILON))
			continue;
		for (j=0 ; j<s->numedges ; j++)
		{
			int			edge = m->surfedges[s->firstedge+j];
			const float	*p = m->vertexes[edge > 0 ? m->edges[edge].v[0] : m->edges[-edge].v[1]].position;
			vec3_t		at;

			for (k=0 ; k<3 ; k++)
				at[k] = e->origin[k] + p[0]*axis[0][k] - p[1]*axis[1][k] + p[2]*axis[2][k];
			R_FogCornerTo (f, fog, &paint, at, j, v);
		}
	}
}

/*
=================
SWR_DrawFogs

Over what there is of the level and, with @things, of what moves in it.
=================
*/
void SWR_DrawFogs (qboolean things)
{
	rfogs_t		*f = SWR_Fogs ();
	quadpaint_t	paint;
	const int	*faces;
	int			count, i, j, k, wall, last = -1;

	if (!f)
		return;
	count = R_FogFaces (f, &faces);
	for (i=0 ; i<count ; i++)
	{
		const float	*xyz;
		const byte	*corners;
		int			fog = R_FogOf (f, faces[i]), n = R_FogPieces (f, faces[i], &xyz, &corners);

		if (fog != last)
			R_FogPaint (f, fog, &paint);
		last = fog;
		for (k=0 ; k<n ; k++)
		{
			float	v[3][4];

			for (j=0 ; j<corners[k] ; j++, xyz+=3)
				R_FogCornerTo (f, fog, &paint, xyz, j, v);
		}
	}
	if (things)
		for (i=0 ; i<r_refsoft_newrefdef.num_entities ; i++)
		{
			const entity_t	*e = &r_refsoft_newrefdef.entities[i];

			if (e->model && e->model->type == mod_brush && e->model->nummodelsurfaces && !(e->flags & (RF_BEAM|RF_TRANSLUCENT)))
				R_DrawModelFog (f, e);
		}

	/* what is farther than all fog that hides everything */
	wall = R_FogWall (f);
	if (count && wall >= 0)
	{
		quadvert_t	at, dx;

		R_FogPaint (f, wall, &paint);
		memset (&at, 0, sizeof(at));
		memset (&dx, 0, sizeof(dx));
		at.zi = at.szi = 1.0f/2000;
		for (i=d_vrecty ; i<r_refdef.vrectbottom ; i++)
			R_FogRun (&paint, d_vrectx, i, r_refdef.vrectright - d_vrectx, &at, &dx);
	}
}

/* how much of what stands or flies there a fog hides, and which */
float SWR_FogAt (const float *at, int *fog)
{
	rfogs_t	*f = SWR_Fogs ();
	vec3_t	p;

	if (!f)
		return 0;
	VectorCopy (at, p);
	*fog = R_FogOfLeaf (f, (int)(SWR_Mod_PointInLeaf (p, r_refsoft_worldmodel) - r_refsoft_worldmodel->leafs));
	return *fog < 0 ? 0 : R_FogPlace (f, *fog, at);
}

/* A figure in a fog that hides @thick of it is drawn next, inside of these:
 * what is there is kept, and what it was drawn over is known by that. (Its
 * triangles again would not cover the same pixels.) */
void SWR_FogKeep (int fog, float thick, float left, float up, float right, float down)
{
	int		x1, y1, x2, y2, y;

	fog_kept.width = 0;
	if (!d_fogbuffer || thick < 0.01f)
		return;
	x1 = left > d_vrectx ? (int)left : d_vrectx;
	y1 = up > d_vrecty ? (int)up : d_vrecty;
	x2 = right < r_refdef.vrectright ? (int)right + 1 : r_refdef.vrectright;
	y2 = down < r_refdef.vrectbottom ? (int)down + 1 : r_refdef.vrectbottom;
	x2 = x2 > r_refdef.vrectright ? r_refdef.vrectright : x2;
	y2 = y2 > r_refdef.vrectbottom ? r_refdef.vrectbottom : y2;
	if (x2 <= x1 || y2 <= y1)
		return;
	fog_kept.x = x1;
	fog_kept.y = y1;
	fog_kept.width = x2 - x1;
	fog_kept.height = y2 - y1;
	fog_kept.fog = fog;
	fog_kept.thick = thick;
	for (y=0 ; y<fog_kept.height ; y++)
	{
		byte	*to = d_fogbuffer + y*fog_kept.width*3;

		memcpy (to, d_pzbuffer + d_zwidth*(y1 + y) + x1, fog_kept.width*2);
		memcpy (to + fog_kept.width*2, d_viewbuffer + d_scantable[y1 + y] + x1, fog_kept.width);
	}
}

/* it has been: the fog over it. (@at is where it stands) */
void SWR_FogKept (const float *at)
{
	rfogs_t		*f = SWR_Fogs ();
	quadpaint_t	paint;
	vec3_t		local;
	float		away;
	int			x, y;

	if (!fog_kept.width || !f)
		return;
	R_FogPaint (f, fog_kept.fog, &paint);
	VectorSubtract (at, r_refsoft_origin, local);
	away = DotProduct (local, refsoft_vpn);
	for (y=0 ; y<fog_kept.height ; y++)
	{
		const byte		*was = d_fogbuffer + y*fog_kept.width*3, *pixel = was + fog_kept.width*2;
		int				row = fog_kept.y + y, x1 = fog_kept.x;
		const short		*depth = d_pzbuffer + d_zwidth*row + x1;
		pixel_t			*dest = d_viewbuffer + d_scantable[row] + x1;
		unsigned short	*over = sw_sky_overlay && d_viewbuffer == vid.buffer ? sw_sky_overlay + (dest - vid.buffer) : NULL;
		int				a = (int)(fog_kept.thick*256*R_FogSinks (f, fog_kept.fog, r_refsoft_origin[2]
							+ away*(refsoft_vpn[2] + vup[2]*(ycenter - row)/yscale)));

		if (a < 1)
			continue;
		for (x=0 ; x<fog_kept.width ; x++)
		{
			short	z;

			memcpy (&z, was + x*2, 2);
			if (z != depth[x] || pixel[x] != dest[x])
				R_MixPixel (&dest[x], over ? &over[x] : NULL, paint.r, paint.g, paint.b, a, r_spread[row & 3][(x1 + x) & 3]);
		}
	}
	fog_kept.width = 0;
}

/* a place in a picture and how far on the next pixels' are, in 65536ths */
typedef struct { int s, t, sx, tx, sy, ty; } quadstep_t;

/* what a pixel of a quad that is smaller than its picture has of it: the
 * middle of four places */
static qboolean R_QuadTexel (const image_t *image, int s, int t, const quadstep_t *step, int *c)
{
	int		i, a = 0;

	c[0] = c[1] = c[2] = 0;
	s -= (step->sx + step->sy) >> 2;
	t -= (step->tx + step->ty) >> 2;
	for (i=0 ; i<4 ; i++)
	{
		int			x = (s + (i & 1 ? step->sx >> 1 : 0) + (i & 2 ? step->sy >> 1 : 0)) >> 16;
		int			y = (t + (i & 1 ? step->tx >> 1 : 0) + (i & 2 ? step->ty >> 1 : 0)) >> 16;
		const byte	*from;

		x = x < 0 ? 0 : x >= image->width ? image->width - 1 : x;
		y = y < 0 ? 0 : y >= image->height ? image->height - 1 : y;
		from = (const byte *)&image->rgb[y*image->width + x];
		c[0] += from[0]*from[3];
		c[1] += from[1]*from[3];
		c[2] += from[2]*from[3];
		a += from[3];
	}
	if (!a)
		return false;
	c[0] /= a;
	c[1] /= a;
	c[2] /= a;
	c[3] = a/4;
	return true;
}

/* Upright quads on the screen, each a part of a picture, tinted. */
void SWR_Draw_Quads (const scenequad_t *q, int count)
{
	for ( ; count>0 ; count--, q++)
	{
		const image_t	*image = q->image;
		int		x0 = (int)q->xyz[0][0], y0 = (int)q->xyz[0][1], x1 = (int)q->xyz[2][0], y1 = (int)q->xyz[2][1], x, y;
		int		tint[4], left = x0 < 0 ? 0 : x0, right = x1 > vid.width ? vid.width : x1, bottom = y1 > vid.height ? vid.height : y1;
		int		s0, t0;
		float	ds, dt;
		qboolean	turned = (q->flags & QUAD_TURNED) != 0, smaller;
		quadstep_t	step;

		if (!image || !image->rgb || x1 <= x0 || y1 <= y0)
			continue;
		memset (&step, 0, sizeof(step));
		ds = (q->part[2] - q->part[0])*image->width/(turned ? y1 - y0 : x1 - x0);
		dt = (q->part[3] - q->part[1])*image->height/(turned ? x1 - x0 : y1 - y0);
		smaller = ds > 1 || ds < -1 || dt > 1 || dt < -1;
		*(turned ? &step.sy : &step.sx) = (int)(ds*65536);
		*(turned ? &step.tx : &step.ty) = (int)(dt*65536);
		s0 = (int)((q->part[0]*image->width + ds*0.5f)*65536) + (left - x0)*step.sx;
		t0 = (int)((q->part[1]*image->height + dt*0.5f)*65536) + (left - x0)*step.tx;
		for (x=0 ; x<4 ; x++)
			tint[x] = q->rgba[x] + (q->rgba[x] >> 7);	/* (256: all of it) */
		for (y=y0 < 0 ? 0 : y0 ; y<bottom ; y++)
		{
			pixel_t			*dest = vid.buffer + y*vid.rowbytes;
			unsigned short	*over = sw_sky_overlay ? sw_sky_overlay + y*vid.rowbytes : NULL;
			const byte		*spread = r_spread[y & 3];
			int				s = s0 + (y - y0)*step.sy, t = t0 + (y - y0)*step.ty;

			for (x=left ; x<right ; x++, s += step.sx, t += step.tx)
			{
				const byte	*c;

				if (smaller)
				{
					int		m[4];

					if (R_QuadTexel (image, s, t, &step, m))
						R_MixPixel (&dest[x], over ? &over[x] : NULL, (m[0]*tint[0]) >> 8, (m[1]*tint[1]) >> 8,
							(m[2]*tint[2]) >> 8, ((m[3] + (m[3] >> 7))*tint[3]) >> 8, spread[x & 3]);
					continue;
				}
				if ((unsigned)(s >> 16) >= (unsigned)image->width || (unsigned)(t >> 16) >= (unsigned)image->height)
					continue;
				c = (const byte *)&image->rgb[(t >> 16)*image->width + (s >> 16)];
				if (c[3])
					R_MixPixel (&dest[x], over ? &over[x] : NULL, (c[0]*tint[0]) >> 8, (c[1]*tint[1]) >> 8,
						(c[2]*tint[2]) >> 8, ((c[3] + (c[3] >> 7))*tint[3]) >> 8, spread[x & 3]);
			}
		}
	}
}
