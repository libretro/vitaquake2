/*
Copyright (C) 1997-2001 Id Software, Inc.

This program is free software; you can redistribute it and/or
modify it under the terms of the GNU General Public License
as published by the Free Software Foundation; either version 2
of the License, or (at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  

See the GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program; if not, write to the Free Software
Foundation, Inc., 59 Temple Place - Suite 330, Boston, MA  02111-1307, USA.

*/
/* r_light.c */

#include "r_local.h"

int	r_refsoft_dlightframecount;


/*
=============================================================================

DYNAMIC LIGHTS

=============================================================================
*/

/*
=============
SWR_MarkLights
=============
*/
static void SWR_MarkLights (dlight_t *light, int bit, mnode_t *node)
{
	mplane_t	*splitplane;
	float		dist;
	msurface_t	*surf;
	int			i;
	
	if (node->contents != -1)
		return;

	splitplane = node->plane;
	dist = DotProduct (light->origin, splitplane->normal) - splitplane->dist;
	
   /*=====
    *PGM */
	i=light->intensity;
	if(i<0)
		i=-i;
   /*PGM
    *=====*/

	if (dist > i)	/* PGM (dist > light->intensity) */
	{
		SWR_MarkLights (light, bit, node->children[0]);
		return;
	}
	if (dist < -i)	/* PGM (dist < -light->intensity) */
	{
		SWR_MarkLights (light, bit, node->children[1]);
		return;
	}
		
   /* mark the polygons */
	surf = r_refsoft_worldmodel->surfaces + node->firstsurface;
	for (i=0 ; i<node->numsurfaces ; i++, surf++)
	{
		if (surf->dlightframe != r_refsoft_dlightframecount)
		{
			surf->dlightbits = 0;
			surf->dlightframe = r_refsoft_dlightframecount;
		}
		surf->dlightbits |= bit;
	}

	SWR_MarkLights (light, bit, node->children[0]);
	SWR_MarkLights (light, bit, node->children[1]);
}


/*
=============
SWR_PushDlights
=============
*/
void SWR_PushDlights (model_t *model)
{
	int		i;
	dlight_t	*l;

	r_refsoft_dlightframecount = r_framecount;
	for (i=0, l = r_refsoft_newrefdef.dlights ; i<r_refsoft_newrefdef.num_dlights ; i++, l++)
	{
		SWR_MarkLights ( l, 1<<i, 
            model->nodes + model->firstnode);
	}
}


/*
=============================================================================

LIGHT SAMPLING

=============================================================================
*/

static vec3_t	pointcolor;
static mplane_t		*lightplane;		/* used as shadow plane */
static vec3_t			lightspot;

int RecursiveLightPoint (mnode_t *node, vec3_t start, vec3_t end)
{
	float		front, back, frac;
	int			side;
	mplane_t	*plane;
	vec3_t		mid;
	msurface_t	*surf;
	int			s, t, ds, dt;
	int			i;
	mtexinfo_t	*tex;
	byte		*lightmap;
	float		*scales;
	int			maps;
	float		samp;
	int			r;

	if (node->contents != -1)
		return -1;		/* didn't hit anything */
	
   /* calculate mid point */

   /* FIXME: optimize for axial */
	plane = node->plane;
	front = DotProduct (start, plane->normal) - plane->dist;
	back = DotProduct (end, plane->normal) - plane->dist;
	side = front < 0;
	
	if ( (back < 0) == side)
		return RecursiveLightPoint (node->children[side], start, end);
	
	frac = front / (front-back);
	mid[0] = start[0] + (end[0] - start[0])*frac;
	mid[1] = start[1] + (end[1] - start[1])*frac;
	mid[2] = start[2] + (end[2] - start[2])*frac;
	if (plane->type < 3)	/* axial planes */
		mid[plane->type] = plane->dist;

   /* go down front side	 */
	r = RecursiveLightPoint (node->children[side], start, mid);
	if (r >= 0)
		return r;		/* hit something */
		
	if ( (back < 0) == side )
		return -1;		/* didn't hit anything */
		
   /* check for impact on this node */
	VectorCopy (mid, lightspot);
	lightplane = plane;

	surf = r_refsoft_worldmodel->surfaces + node->firstsurface;
	for (i=0 ; i<node->numsurfaces ; i++, surf++)
	{
		if (surf->flags&(SURF_DRAWTURB|SURF_DRAWSKY)) 
			continue;	/* no lightmaps */

		tex = surf->texinfo;
		
		s = DotProduct (mid, tex->vecs[0]) + tex->vecs[0][3];
		t = DotProduct (mid, tex->vecs[1]) + tex->vecs[1][3];
		if (s < surf->texturemins[0] ||
		t < surf->texturemins[1])
			continue;
		
		ds = s - surf->texturemins[0];
		dt = t - surf->texturemins[1];
		
		if ( ds > surf->extents[0] || dt > surf->extents[1] )
			continue;

		if (!surf->samples)
			return 0;

		ds >>= 4;
		dt >>= 4;

		lightmap = surf->samples;
		VectorCopy (vec3_origin, pointcolor);
		if (lightmap)
		{
			lightmap += dt * ((surf->extents[0]>>4)+1) + ds;

			for (maps = 0 ; maps < MAXLIGHTMAPS && surf->styles[maps] != 255 ;
					maps++)
			{
				samp = *lightmap * /* 0.5 * */ (1.0/255);	/* adjust for gl scale */
				scales = r_refsoft_newrefdef.lightstyles[surf->styles[maps]].rgb;
				VectorMA (pointcolor, samp, scales, pointcolor);
				lightmap += ((surf->extents[0]>>4)+1) *
						((surf->extents[1]>>4)+1);
			}
		}
		
		return 1;
	}

   /* go down back side */
	return RecursiveLightPoint (node->children[!side], mid, end);
}

/*
===============
SWR_LightPoint
===============
*/
void SWR_LightPoint (vec3_t p, vec3_t color)
{
	vec3_t		end;
	float		r;
	int			lnum;
	dlight_t	*dl;
	vec3_t		dist;
	float		add;
	
	if (!r_refsoft_worldmodel->lightdata)
	{
		color[0] = color[1] = color[2] = 1.0;
		return;
	}
	
	end[0] = p[0];
	end[1] = p[1];
	end[2] = p[2] - 2048;
	
	r = RecursiveLightPoint (r_refsoft_worldmodel->nodes, p, end);
	
	if (r == -1)
	{
		VectorCopy (vec3_origin, color);
	}
	else
	{
		VectorCopy (pointcolor, color);
	}

	/*
	 * add dynamic lights
	 */
	for (lnum=0 ; lnum<r_refsoft_newrefdef.num_dlights ; lnum++)
	{
		dl = &r_refsoft_newrefdef.dlights[lnum];
		VectorSubtract (refsoft_currententity->origin,
						dl->origin,
						dist);
		add = dl->intensity - VectorLength(dist);
		add *= (1.0/256);
		if (add > 0)
		{
			VectorMA (color, add, dl->color, color);
		}
	}
}

/*=================================================================== */


unsigned		blocklights[1024*3];	/* RGB-wide: mono path uses the first size entries, colored uses size*3 */

/* Inverse-palette colour cube: maps a 6-6-6 (RGB>>2) lit colour back to the
 * nearest palette index, so the colored-lighting path can fold an RGB
 * multiply into the existing 8-bit surface cache. Built once from the palette
 * (d_refsoft_8to24table). Index 255 is excluded so colored light never snaps
 * onto the sky-overlay sentinel. */
byte	palmap2[64][64][64];
extern unsigned	d_refsoft_8to24table[256];

/* The palette's colour nearest each of 64 x 64 x 64: the lowest index of
 * the nearest, 255 left out. The palette is walked outward from the
 * cell's blue, in order of blue, and no further than a colour can still
 * be nearer by its blue alone - a few dozen colours a cell where every
 * one was tried, which took a tenth of a second of the core's start. */
void SWR_BuildPalmap (void)
{
	static int	built = 0;
	byte		order[255];		/* the palette's indices by their blue */
	int			blue[255];		/* ...and that blue */
	int			first[64];		/* where in the order a cell's blue comes */
	int			rg[255];		/* red and green's share of the distance, by place in the order */
	int			r, g, b, i, j;

	if (built)
		return;
	built = 1;

	for (i=0 ; i<255 ; i++)
	{
		int		at = ((byte *)&d_refsoft_8to24table[i])[2];
		for (j=i ; j>0 && blue[j-1] > at ; j--)
		{
			blue[j] = blue[j-1];
			order[j] = order[j-1];
		}
		blue[j] = at;
		order[j] = (byte)i;
	}
	for (b=0 ; b<64 ; b++)
	{
		for (i=0 ; i<255 && blue[i] < (b<<2) ; i++)
			;
		first[b] = i;
	}

	for (r=0 ; r<64 ; r++)
		for (g=0 ; g<64 ; g++)
		{
			for (i=0 ; i<255 ; i++)
			{
				const byte	*pal = (const byte *)&d_refsoft_8to24table[order[i]];
				int			dr = (r<<2) - pal[0], dg = (g<<2) - pal[1];
				rg[i] = dr*dr + dg*dg;
			}
			for (b=0 ; b<64 ; b++)
			{
				int		lo = first[b] - 1, hi = first[b];
				int		bestdist = 0x7fffffff, bestcolor = 0;

				for (;;)
				{
					int		dlo = lo >= 0 ? (b<<2) - blue[lo] : 0x7fff;
					int		dhi = hi < 255 ? blue[hi] - (b<<2) : 0x7fff;
					int		at, db, dist;

					if (dlo <= dhi)
					{
						at = lo--;
						db = dlo;
					}
					else
					{
						at = hi++;
						db = dhi;
					}
					if (db == 0x7fff || db*db > bestdist)
						break;
					dist = rg[at] + db*db;
					if (dist < bestdist || (dist == bestdist && order[at] < bestcolor))
					{
						bestdist = dist;
						bestcolor = order[at];
					}
				}
				palmap2[r][g][b] = (byte)bestcolor;
			}
		}
}

/*
===============
SWR_AddDynamicLights
===============
*/
static void SWR_AddDynamicLights (void)
{
	msurface_t *surf;
	int			lnum;
	int			sd, td;
	float		dist, rad, minlight;
	vec3_t		impact, local;
	int			s, t;
	int			i;
	int			smax, tmax;
	mtexinfo_t	*tex;
	dlight_t	*dl;
	int			negativeLight;	/*PGM */

	surf = r_drawsurf.surf;
	smax = (surf->extents[0]>>4)+1;
	tmax = (surf->extents[1]>>4)+1;
	tex = surf->texinfo;

	for (lnum=0 ; lnum<r_refsoft_newrefdef.num_dlights ; lnum++)
	{
		if ( !(surf->dlightbits & (1<<lnum) ) )
			continue;		/* not lit by this light */

		dl = &r_refsoft_newrefdef.dlights[lnum];
		rad = dl->intensity;

      /*=====
       *PGM
       */
		negativeLight = 0;
		if(rad < 0)
		{
			negativeLight = 1;
			rad = -rad;
		}
      /*PGM
       *=====
       */

		dist = DotProduct (dl->origin, surf->plane->normal) -
				surf->plane->dist;
		rad -= fabs(dist);
		minlight = 32;		/* dl->minlight; */
		if (rad < minlight)
			continue;
		minlight = rad - minlight;

		for (i=0 ; i<3 ; i++)
		{
			impact[i] = dl->origin[i] -
					surf->plane->normal[i]*dist;
		}

		local[0] = DotProduct (impact, tex->vecs[0]) + tex->vecs[0][3];
		local[1] = DotProduct (impact, tex->vecs[1]) + tex->vecs[1][3];

		local[0] -= surf->texturemins[0];
		local[1] -= surf->texturemins[1];
		
		for (t = 0 ; t<tmax ; t++)
		{
			td = local[1] - t*16;
			if (td < 0)
				td = -td;
			for (s=0 ; s<smax ; s++)
			{
				sd = local[0] - s*16;
				if (sd < 0)
					sd = -sd;
				if (sd > td)
					dist = sd + (td>>1);
				else
					dist = td + (sd>>1);
            /*====
             *PGM
             */
				if(!negativeLight)
				{
					if (dist < minlight)
						blocklights[t*smax + s] += (rad - dist)*256;
				}
				else
				{
					if (dist < minlight)
						blocklights[t*smax + s] -= (rad - dist)*256;
					if(blocklights[t*smax + s] < minlight)
						blocklights[t*smax + s] = minlight;
				}
            /*PGM
             *====
             */
			}
		}
	}
}

/*
===============
SWR_BuildLightMap

Combine and scale multiple lightmaps into the 8.8 format in blocklights
===============
*/
void SWR_BuildLightMap (void)
{
	int			smax, tmax;
	int			t;
	int			i, size;
	byte		*lightmap;
	unsigned	scale;
	int			maps;
	msurface_t	*surf;

	surf = r_drawsurf.surf;

	smax = (surf->extents[0]>>4)+1;
	tmax = (surf->extents[1]>>4)+1;
	size = smax*tmax;

	if (r_fullbright->value || !r_refsoft_worldmodel->lightdata)
	{
		for (i=0 ; i<size ; i++)
			blocklights[i] = 0;
		return;
	}

   /* clear to no light */
	for (i=0 ; i<size ; i++)
		blocklights[i] = 0;


   /* add all the lightmaps */
	lightmap = surf->samples;
	if (lightmap)
		for (maps = 0 ; maps < MAXLIGHTMAPS && surf->styles[maps] != 255 ;
			 maps++)
		{
			scale = r_drawsurf.lightadj[maps];	/* 8.8 fraction */
			for (i=0 ; i<size ; i++)
				blocklights[i] += lightmap[i] * scale;
			lightmap += size;	/* skip to next lightmap */
		}

   /* add all the dynamic lights */
	if (surf->dlightframe == r_framecount)
		SWR_AddDynamicLights ();

   /* bound, invert, and shift */
	for (i=0 ; i<size ; i++)
	{
		t = (int)blocklights[i];
		if (t < 0)
			t = 0;
		t = (255*256 - t) >> (8 - VID_CBITS);

		if (t < (1 << 6))
			t = (1 << 6);

		blocklights[i] = t;
	}
}


/*
===============
SWR_AddDynamicLightsRGB

Colored counterpart of SWR_AddDynamicLights: accumulates each dynamic light
into the three interleaved channels of blocklights[], scaled by the light's
RGB colour.
===============
*/
static void SWR_AddDynamicLightsRGB (void)
{
	msurface_t	*surf;
	int			lnum;
	int			sd, td;
	float		dist, rad, minlight;
	vec3_t		impact, local;
	int			s, t;
	int			i, idx, add;
	int			smax, tmax;
	mtexinfo_t	*tex;
	dlight_t	*dl;

	surf = r_drawsurf.surf;
	smax = (surf->extents[0]>>4)+1;
	tmax = (surf->extents[1]>>4)+1;
	tex = surf->texinfo;

	for (lnum=0 ; lnum<r_refsoft_newrefdef.num_dlights ; lnum++)
	{
		if ( !(surf->dlightbits & (1<<lnum) ) )
			continue;

		dl = &r_refsoft_newrefdef.dlights[lnum];
		rad = dl->intensity;
		if (rad < 0)
			rad = -rad;	/* negative lights just darken; treat as positive magnitude here */

		dist = DotProduct (dl->origin, surf->plane->normal) - surf->plane->dist;
		rad -= fabs(dist);
		minlight = 32;
		if (rad < minlight)
			continue;
		minlight = rad - minlight;

		for (i=0 ; i<3 ; i++)
			impact[i] = dl->origin[i] - surf->plane->normal[i]*dist;

		local[0] = DotProduct (impact, tex->vecs[0]) + tex->vecs[0][3];
		local[1] = DotProduct (impact, tex->vecs[1]) + tex->vecs[1][3];
		local[0] -= surf->texturemins[0];
		local[1] -= surf->texturemins[1];

		for (t = 0 ; t<tmax ; t++)
		{
			td = local[1] - t*16;
			if (td < 0)
				td = -td;
			for (s=0 ; s<smax ; s++)
			{
				sd = local[0] - s*16;
				if (sd < 0)
					sd = -sd;
				if (sd > td)
					dist = sd + (td>>1);
				else
					dist = td + (sd>>1);
				if (dist < minlight)
				{
					add = (int)((rad - dist)*256);
					idx = (t*smax + s)*3;
					blocklights[idx+0] += (int)(add * dl->color[0]);
					blocklights[idx+1] += (int)(add * dl->color[1]);
					blocklights[idx+2] += (int)(add * dl->color[2]);
				}
			}
		}
	}
}


/*
===============
SWR_BuildLightMapRGB

Colored counterpart of SWR_BuildLightMap. Accumulates the 24bit RGB lightmap
(surf->samples_rgb) plus colored dynamic lights into three interleaved
channels of blocklights[], then clamps each channel to [256, 65536] WITHOUT
the colormap inversion -- the RGB surface-block builder uses these directly as
per-channel multipliers (base_rgb * light >> 17).
===============
*/
void SWR_BuildLightMapRGB (void)
{
	int			smax, tmax;
	int			t;
	int			i, size, size3;
	byte		*lightmap;
	unsigned	scale;
	int			maps;
	msurface_t	*surf;

	surf = r_drawsurf.surf;

	smax = (surf->extents[0]>>4)+1;
	tmax = (surf->extents[1]>>4)+1;
	size = smax*tmax;
	size3 = size*3;

	if (r_fullbright->value || !r_refsoft_worldmodel->lightdata || !surf->samples_rgb)
	{
		for (i=0 ; i<size3 ; i++)
			blocklights[i] = 0;
	}
	else
	{
		for (i=0 ; i<size3 ; i++)
			blocklights[i] = 0;

		/* add all the lightmaps */
		lightmap = surf->samples_rgb;
		for (maps = 0 ; maps < MAXLIGHTMAPS && surf->styles[maps] != 255 ; maps++)
		{
			scale = r_drawsurf.lightadj[maps];	/* 8.8 fraction */
			for (i=0 ; i<size3 ; i++)
				blocklights[i] += lightmap[i] * scale;
			lightmap += size3;	/* skip to next lightmap */
		}

		/* add all the dynamic lights */
		if (surf->dlightframe == r_framecount)
			SWR_AddDynamicLightsRGB ();
	}

	/* clamp each channel to [256, 65536]; no inversion (used as a multiplier) */
	for (i=0 ; i<size3 ; i++)
	{
		t = (int)blocklights[i];
		if (t < 256)
			t = 256;
		else if (t > 65536)
			t = 65536;
		blocklights[i] = t;
	}

}


