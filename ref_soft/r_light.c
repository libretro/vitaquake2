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
#include "../ref_common/r_image_common.h"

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

extern unsigned	d_refsoft_8to24table[256];

static msurface_t	*lightunder;	/* the face it found, */
static int			lightsample;	/* and which of its samples */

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
		lightunder = surf;
		lightsample = dt * ((surf->extents[0]>>4)+1) + ds;
		VectorCopy (vec3_origin, pointcolor);
		/* (as a level is loaded there are no styles yet) */
		if (lightmap && r_refsoft_newrefdef.lightstyles)
		{
			lightmap += dt * ((surf->extents[0]>>4)+1) + ds;

			for (maps = 0 ; maps < MAXLIGHTMAPS && surf->styles[maps] != 255 ;
					maps++)
			{
				samp = *lightmap * /* 0.5 * */ (1.0/255);	/* adjust for gl scale */
				scales = r_refsoft_newrefdef.lightstyles[surf->styles[maps]].rgb;
				if (r_look == LOOK_SOF && sw_colored_lighting_enabled && surf->samples_rgb)
				{
					const byte	*rgb = surf->samples_rgb + (lightmap - surf->samples)*3;

					/* (its figures are drawn in the colors of it) */
					pointcolor[0] += rgb[0]*scales[0]/255;
					pointcolor[1] += rgb[1]*scales[1]/255;
					pointcolor[2] += rgb[2]*scales[2]/255;
				}
				else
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
SWR_FindWaterLight

Soldier of Fortune's water has no light samples: it is as light as what is
under the middle of it.
===============
*/
void SWR_FindWaterLight (void)
{
	model_t		*world = r_refsoft_worldmodel;
	msurface_t	*surf;
	vec3_t		mid, end;
	int			i, j, e;

	if (r_look != LOOK_SOF || !world || !world->lightdata)
		return;
	for (i=0, surf=world->surfaces ; i<world->numsurfaces ; i++, surf++)
	{
		surf->under = NULL;
		if (!(surf->flags & SURF_DRAWTURB) || surf->numedges < 1)
			continue;
		VectorClear (mid);
		for (j=0 ; j<surf->numedges ; j++)
		{
			e = world->surfedges[surf->firstedge + j];
			VectorAdd (mid, world->vertexes[e > 0 ? world->edges[e].v[0] : world->edges[-e].v[1]].position, mid);
		}
		VectorScale (mid, 1.0f/surf->numedges, mid);
		VectorCopy (mid, end);
		end[2] -= 2048;
		if (RecursiveLightPoint (world->nodes, mid, end) != 1)
			continue;
		surf->under = lightunder;
		surf->undersample = lightsample;
	}
}

byte *SWR_LitWater (const msurface_t *surf, byte *pixels, int count)
{
	static byte			lit[256*256];
	const msurface_t	*under = surf->under;
	const byte			*c;
	byte				to[256];
	float				light[3] = { 0.1f, 0.1f, 0.1f };
	int					i, k, m, size, scale[3];

	if (r_look != LOOK_SOF || !r_refsoft_worldmodel->lightdata || r_fullbright->value || count > (int)sizeof(lit))
		return pixels;
	if (under)
	{
		size = ((under->extents[0]>>4)+1) * ((under->extents[1]>>4)+1);
		VectorClear (light);
		for (m=0 ; m<MAXLIGHTMAPS && under->styles[m] != 255 ; m++)
			for (k=0 ; k<3 ; k++)
				light[k] += under->samples_rgb[(m*size + surf->undersample)*3 + k] *
					r_refsoft_newrefdef.lightstyles[under->styles[m]].rgb[k] / 255;
	}
	for (k=0 ; k<3 ; k++)
		scale[k] = light[k] > 1 ? 256 : (int)(light[k]*256);
	for (i=0 ; i<255 ; i++)
	{
		c = (const byte *)&d_refsoft_8to24table[i];
		to[i] = palmap2[c[0]*scale[0] >> 10][c[1]*scale[1] >> 10][c[2]*scale[2] >> 10];
	}
	to[255] = 255;
	for (i=0 ; i<count ; i++)
		lit[i] = to[pixels[i]];
	return lit;
}

/* the most of a light's colors: how light the game is told that it is, by
 * both renderers */
float SWR_MostLight (const float *color)
{
	float	most = color[0] > color[1] ? color[0] : color[1];

	return color[2] > most ? color[2] : most;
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
		VectorSubtract (p,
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


unsigned		blocklights[MAX_BLOCKLIGHTS*3];	/* RGB-wide: mono path uses the first size entries, colored uses size*3 */

/* Inverse-palette colour cube: maps a 6-6-6 (RGB>>2) lit colour back to the
 * nearest palette index, so the colored-lighting path can fold an RGB
 * multiply into the existing 8-bit surface cache. Built once from the palette
 * (d_refsoft_8to24table). Index 255 is excluded so colored light never snaps
 * onto the sky-overlay sentinel. */
byte	palmap2[64][64][64];

/* The palette's colour nearest each of 64 x 64 x 64: the lowest index of
 * the nearest, 255 left out. The cube is taken a block of 8 x 8 x 8 at a
 * time: a colour that is nearest to some cell of a block is no further
 * from the block's middle than the colour nearest the middle, by more
 * than the block is across. Those few are all a block's cells are tried
 * against, where every cell was tried against the whole palette - which
 * took a tenth of a second of the core's start. */
void SWR_BuildPalmap (void)
{
	static unsigned	built_for;
	unsigned	sum = 1;
	byte		closest[255];
	int			br, bg, bb, r, g, b, i, count;

	/* (the map is the palette's, and the next game may have another) */
	for (i=0 ; i<256 ; i++)
		sum = sum*31 + d_refsoft_8to24table[i];
	if (sum == built_for)
		return;
	built_for = sum;

	for (br=0 ; br<64 ; br+=8)
		for (bg=0 ; bg<64 ; bg+=8)
			for (bb=0 ; bb<64 ; bb+=8)
			{
				/* cells are 4 apart: a block spans 28 a side, its middle
				 * 14 in; twice the 24.25 from there to a corner, squared
				 * with the root's rounding allowed for, bounds the rest */
				int		dist[255];
				int		least = 0x7fffffff;
				int		reach, bound;

				for (i=0 ; i<255 ; i++)
				{
					const byte	*pal = (const byte *)&d_refsoft_8to24table[i];
					int			dr = (br<<2) + 14 - pal[0];
					int			dg = (bg<<2) + 14 - pal[1];
					int			db = (bb<<2) + 14 - pal[2];
					dist[i] = dr*dr + dg*dg + db*db;
					if (dist[i] < least)
						least = dist[i];
				}
				for (reach=0 ; reach*reach<least ; reach++)
					;
				bound = (reach + 50) * (reach + 50);
				count = 0;
				for (i=0 ; i<255 ; i++)
					if (dist[i] <= bound)
						closest[count++] = (byte)i;

				for (r=br ; r<br+8 ; r++)
					for (g=bg ; g<bg+8 ; g++)
						for (b=bb ; b<bb+8 ; b++)
						{
							int		bestdist = 0x7fffffff, bestcolor = 0;

							/* (in order of index: of equals the first stays) */
							for (i=0 ; i<count ; i++)
							{
								const byte	*pal = (const byte *)&d_refsoft_8to24table[closest[i]];
								int			dr = (r<<2) - pal[0], dg = (g<<2) - pal[1], db = (b<<2) - pal[2];
								int			d = dr*dr + dg*dg + db*db;
								if (d < bestdist)
								{
									bestdist = d;
									bestcolor = closest[i];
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

/* Light as Raven's games have it, of so many channels (256 is one of a
 * sample's 255 here: SWR_LightAdjust): none makes a texture brighter than it
 * is, one that would keeps its colour, and Soldier of Fortune's is on its
 * curve. A texture as it is, is 32768. */
static void SWR_LookOfLight (int samples, int channels)
{
	int		i, j, most, light[3];

	for (i=0 ; i<samples*channels ; i+=channels)
	{
		for (j=most=0 ; j<channels ; j++)
		{
			light[j] = (int)blocklights[i+j] / 256;
			if (light[j] < 0)
				light[j] = 0;
			if (light[j] > most)
				most = light[j];
		}
		for (j=0 ; j<channels ; j++)
		{
			if (most > 255)
				light[j] = light[j] * 255 / most;
			if (r_look == LOOK_SOF)
				light[j] = r_look_curve[light[j]];
			blocklights[i+j] = light[j] * 32768 / 255;
		}
	}
}

/* what a light sample is multiplied by for its style */
unsigned SWR_LightAdjust (float white)
{
	/* (@white is all three channels together) */
	return (unsigned)(white * (r_look == LOOK_QUAKE2 ? 128 : 256.0f/3));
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

	/* (a Heretic II tall wall has no samples: the texture as it is) */
	if (!surf->samples && (surf->texinfo->flags & SURF_TALL_WALL))
	{
		for (i=0 ; i<size ; i++)
			blocklights[i] = 32 << 8;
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

	if (r_look != LOOK_QUAKE2)
		SWR_LookOfLight (size, 1);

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

	if (!surf->samples_rgb && (surf->texinfo->flags & SURF_TALL_WALL)
		&& !r_fullbright->value && r_refsoft_worldmodel->lightdata)
	{
		for (i=0 ; i<size3 ; i++)
			blocklights[i] = 32768;
		return;
	}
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

	if (r_look != LOOK_QUAKE2 && surf->samples_rgb)
		SWR_LookOfLight (size, 3);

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


