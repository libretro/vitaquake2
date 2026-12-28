/*
 * This file is part of vitaQuakeII and is distributed under the terms of
 * the GNU General Public License, version 2 or later (see LICENSE).
 */

/* The quads of a scene (client/ref.h): smoke, fire, marks. Each is cut off
 * where it is too near, and what is left drawn a triangle at a time, mixed
 * in its true colours with what is there: the picture's 8 bits a pixel, or
 * the overlay's 16 over them (sw_sky_overlay), which it goes into. */

#include "r_local.h"
#include "../ref_common/r_ghoul.h"

#define QUAD_NEAREST	4.0f
#define QUAD_RUN		16
#define QUAD_ONFLOOR	0x10000	/* it lies on what is there: as near, or a little less */
#define QUAD_DEPTH		(1<<20)	/* where there is most of it, it is in the way */

/* what is lost of a color as it goes into 16 bits, or into the palette, is
 * spread over the pixels next to each other: with many layers of what is
 * barely there, all of it would be lost each time, and more of some colors
 * than of others */
static const byte	spread[4][4] = { { 0, 4, 1, 5 }, { 6, 2, 7, 3 }, { 1, 5, 0, 4 }, { 7, 3, 6, 2 } };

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
	const byte		*add = spread[y & 3];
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
				over[i] = (unsigned short)(to ? to : 1);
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
		if (at.zi > 0.00001f)
			R_QuadRun (p, left, y, right - left, &at, &dx);
	}
}

/* one, cut off where it is nearer than that */
static void R_Quad (const quadpaint_t *paint, const float (*xyz)[3], const float *part)
{
	static const byte	corner_s[4] = { 0, 0, 1, 1 }, corner_t[4] = { 0, 1, 1, 0 };
	quadvert_t	out[6];
	float		in[4][5];
	vec3_t		local;
	int			i, count = 0;

	for (i=0 ; i<4 ; i++)
	{
		VectorSubtract (xyz[i], r_refsoft_origin, local);
		TransformVector (local, in[i]);
		in[i][3] = part ? part[corner_s[i]*2] : corner_s[i];
		in[i][4] = part ? part[corner_t[i]*2 + 1] : corner_t[i];
	}
	for (i=0 ; i<4 ; i++)
	{
		const float	*a = in[i], *b = in[(i+1) & 3];
		float		v[5], f;
		int			k, both;

		both = (a[2] >= QUAD_NEAREST) != (b[2] >= QUAD_NEAREST);
		for (k=(a[2] >= QUAD_NEAREST ? 0 : 1) ; k<=both ; k++)
		{
			f = k ? (QUAD_NEAREST - a[2])/(b[2] - a[2]) : 0;
			v[0] = a[0] + (b[0] - a[0])*f;
			v[1] = a[1] + (b[1] - a[1])*f;
			v[2] = a[2] + (b[2] - a[2])*f;
			v[3] = a[3] + (b[3] - a[3])*f;
			v[4] = a[4] + (b[4] - a[4])*f;
			out[count].zi = 1/v[2];
			out[count].x = xcenter + xscale*v[0]*out[count].zi;
			out[count].y = ycenter - yscale*v[1]*out[count].zi;
			out[count].szi = v[3]*out[count].zi;
			out[count].tzi = v[4]*out[count].zi;
			out[count].light = 1;
			count++;
		}
	}
	for (i=2 ; i<count ; i++)
		R_QuadTriangle (paint, &out[0], &out[i-1], &out[i]);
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
		R_Quad (&paint, (const float (*)[3])r_shadows[i].xyz, NULL);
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
		paint.flags = q->flags;
		R_Quad (&paint, (const float (*)[3])q->xyz, q->flags & QUAD_PART ? q->part : NULL);
	}
}
