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

typedef struct
{
	unsigned		width, height;			/* coordinates from main game */
} viddef_t;

#include "gl_local.h"
#include "../ref_common/r_image_common.h"

static int	r_dlightframecount;

#define	DLIGHT_CUTOFF	64

#undef Q_ftol
#define Q_ftol (int)

/*
=============================================================================

DYNAMIC LIGHTS BLEND RENDERING

=============================================================================
*/

void R_RenderDlight (dlight_t *light)
{
	int		i, j;
	float	a;
	float rad = light->intensity * 0.35;

	qglEnableClientState(GL_COLOR_ARRAY);
	qglDisableClientState(GL_TEXTURE_COORD_ARRAY);
	float* pPos = gVertexBuffer;
	float* pColor = gColorBuffer;
	
	*gColorBuffer++ = light->color[0]*0.2;
	*gColorBuffer++ = light->color[1]*0.2;
	*gColorBuffer++ = light->color[2]*0.2;
	*gColorBuffer++ = 1.0f;
	
	for (i=0 ; i<3 ; i++)
		*gVertexBuffer++ = light->origin[i] - vpn[i]*rad;
	
	for (i=16 ; i>=0 ; i--)
	{
		a = i/16.0 * M_PI*2;
		for (j=0 ; j<3 ; j++)
			*gVertexBuffer++ = light->origin[j] + gl_vright[j]*cos(a)*rad
				+ gl_vup[j]*sin(a)*rad;

		*gColorBuffer++ = 0.0f;
		*gColorBuffer++ = 0.0f;
		*gColorBuffer++ = 0.0f;
		*gColorBuffer++ = 1.0f;
	}
	
	qglColor4f(0,0,0,1);
	glVertexAttribPointerMapped(0, pPos);
	glVertexAttribPointerMapped(2, pColor);
	GL_DrawPolygon(GL_TRIANGLE_FAN, 18);
	qglDisableClientState(GL_COLOR_ARRAY);
	qglEnableClientState(GL_TEXTURE_COORD_ARRAY);
}

/*
=============
R_RenderDlights
=============
*/
void R_RenderDlights (void)
{
	int		i;
	dlight_t	*l;

	if (!gl_flashblend->value)
		return;

	r_dlightframecount = r_refgl_framecount + 1;	/* because the count hasn't */
											/*  advanced yet for this frame */
	qglDepthMask (GL_FALSE);
	qglDisableClientState(GL_TEXTURE_COORD_ARRAY);
   /*->	glShadeModel (GL_SMOOTH); */
	qglEnable (GL_BLEND);
	qglBlendFunc (GL_ONE, GL_ONE);

	l = r_newrefdef.dlights;
	for (i=0 ; i<r_newrefdef.num_dlights ; i++, l++)
		R_RenderDlight (l);

	qglColor4f (1,1,1,1);
	qglDisable (GL_BLEND);
	qglEnableClientState(GL_TEXTURE_COORD_ARRAY);
	qglBlendFunc (GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
	qglDepthMask (GL_TRUE);
}


/*
=============================================================================

DYNAMIC LIGHTS

=============================================================================
*/

/*
=============
R_MarkLights
=============
*/
void R_MarkLights (dlight_t *light, int bit, mnode_t *node)
{
   cplane_t	*splitplane;
   float		dist;
   msurface_t	*surf;
   int			i, sidebit;

   if (node->contents != -1)
      return;

   splitplane = node->plane;
   dist = DotProduct (light->origin, splitplane->normal) - splitplane->dist;

   if (dist > light->intensity-DLIGHT_CUTOFF)
   {
      R_MarkLights (light, bit, node->children[0]);
      return;
   }
   if (dist < -light->intensity+DLIGHT_CUTOFF)
   {
      R_MarkLights (light, bit, node->children[1]);
      return;
   }

   /* mark the polygons */
   surf = r_worldmodel->surfaces + node->firstsurface;
   for (i=0 ; i<node->numsurfaces ; i++, surf++)
   {
      dist = DotProduct (light->origin, surf->plane->normal) - surf->plane->dist;	/*Discoloda */
      if (dist >= 0) /*Discoloda */
         sidebit = 0; /*Discoloda */
      else /*Discoloda */
         sidebit = SURF_PLANEBACK;	 /*Discoloda */

      if ( (surf->flags & SURF_PLANEBACK) != sidebit ) /*Discoloda */
         continue;	 /*Discoloda */

      if (surf->dlightframe != r_dlightframecount)
      {
         surf->dlightbits = 0;
         surf->dlightframe = r_dlightframecount;
      }
      surf->dlightbits |= bit;
   }

   R_MarkLights (light, bit, node->children[0]);
   R_MarkLights (light, bit, node->children[1]);
}


/*
=============
R_PushDlights
=============
*/
void R_PushDlights (void)
{
	int		i;
	dlight_t	*l;

	if (gl_flashblend->value)
		return;

	r_dlightframecount = r_refgl_framecount + 1;	/* because the count hasn't */
											/*  advanced yet for this frame */
	l = r_newrefdef.dlights;
	for (i=0 ; i<r_newrefdef.num_dlights ; i++, l++)
		R_MarkLights ( l, 1<<i, r_worldmodel->nodes );
}


/*
=============================================================================

LIGHT SAMPLING

=============================================================================
*/

static vec3_t			pointcolor;
vec3_t			     gl_lightspot;

/* What RecursiveLightPoint found: the face under the point and which of
 * its samples; whether it set gl_lightspot */
static const msurface_t	*lightsurf;
static int			lightsample;
static qboolean		lightspot_set;

/* What is under a point does not change while the level does not, and most
 * of what is lit stands still: it is remembered by the point. How it is lit
 * is looked up each time. */
#define	LIGHTPOINTS		256
static struct
{
	vec3_t				point, spot;
	const msurface_t	*surf;
	int					sample;
	int					found;		/* 2 + what RecursiveLightPoint said, 0 when empty */
	qboolean			spot_set;
} lightpoints[LIGHTPOINTS];

void R_ForgetLightPoints (void)
{
	memset (lightpoints, 0, sizeof(lightpoints));
}

static int RecursiveLightPoint (mnode_t *node, vec3_t start, vec3_t end)
{
   float		front, back, frac;
   int			side;
   cplane_t	*plane;
   vec3_t		mid;
   msurface_t	*surf;
   int			s, t, ds, dt;
   int			i;
   mtexinfo_t	*tex;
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

   /* go down front side	 */
   r = RecursiveLightPoint (node->children[side], start, mid);
   if (r >= 0)
      return r;		/* hit something */

   if ( (back < 0) == side )
      return -1;		/* didn't hit anything */

   /* check for impact on this node */
   VectorCopy (mid, gl_lightspot);
   lightspot_set = true;

   surf = r_worldmodel->surfaces + node->firstsurface;
   for (i=0 ; i<node->numsurfaces ; i++, surf++)
   {
      if (surf->flags&(SURF_DRAWTURB|SURF_DRAWSKY)) 
         continue;	/* no lightmaps */

      tex = surf->texinfo;

      s = DotProduct (mid, tex->vecs[0]) + tex->vecs[0][3];
      t = DotProduct (mid, tex->vecs[1]) + tex->vecs[1][3];;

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

      lightsurf = surf;
      lightsample = 3*(dt * ((surf->extents[0]>>4)+1) + ds);
      return 1;
   }

   /* go down back side */
   return RecursiveLightPoint (node->children[!side], mid, end);
}

/* The light of the styles there are now, at the sample found */
static void R_LightSample (const msurface_t *surf, int sample)
{
   const byte	*lightmap = surf->samples + sample;
   vec3_t		scale;
   int			maps, i;

   VectorCopy (vec3_origin, pointcolor);
   for (maps = 0 ; maps < MAXLIGHTMAPS && surf->styles[maps] != 255 ;
         maps++)
   {
      for (i=0 ; i<3 ; i++)
         scale[i] = gl_modulate->value*r_newrefdef.lightstyles[surf->styles[maps]].rgb[i];

      pointcolor[0] += lightmap[0] * scale[0] * (1.0/255);
      pointcolor[1] += lightmap[1] * scale[1] * (1.0/255);
      pointcolor[2] += lightmap[2] * scale[2] * (1.0/255);
      lightmap += 3*((surf->extents[0]>>4)+1) *
         ((surf->extents[1]>>4)+1);
   }
}

/*
===============
R_FindWaterLight

The level is there: what lights each corner of Soldier of Fortune's water,
which has no light samples of its own and is as light as what is under it. In
place of a corner's lightmap coordinates: the face, from 1, and the sample.
===============
*/
void R_FindWaterLight (void)
{
	msurface_t	*fa;
	glpoly_t	*p;
	vec3_t		at, to;
	int			i, j, k, found[2];

	if (r_look != LOOK_SOF || !r_worldmodel || !r_worldmodel->lightdata)
		return;
	for (i=0, fa=r_worldmodel->surfaces ; i<r_worldmodel->numsurfaces ; i++, fa++)
	{
		if (!(fa->flags & SURF_DRAWTURB))
			continue;
		for (p=fa->polys ; p ; p=p->next)
			for (j=0 ; j<p->numverts ; j++)
			{
				float	*v = p->verts[j];

				/* (a corner is at a wall: a little out of it) */
				VectorSubtract (p->verts[0], v, to);
				VectorNormalize (to);
				for (k=0 ; k<3 ; k++)
					at[k] = to[k] = v[k] + to[k];
				to[2] -= 2048;
				found[0] = found[1] = 0;
				if (RecursiveLightPoint (r_worldmodel->nodes, at, to) == 1)
				{
					found[0] = (int)(lightsurf - r_worldmodel->surfaces) + 1;
					found[1] = lightsample;
				}
				memcpy (&v[5], found, sizeof(found));
			}
	}
}

/* ...and what that light is now */
void R_WaterLight (const float *v, vec3_t color)
{
	const dlight_t	*dl = r_newrefdef.dlights;
	vec3_t			dist;
	float			add;
	int				found[2], i;

	memcpy (found, &v[5], sizeof(found));
	if (found[0])
	{
		R_LightSample (r_worldmodel->surfaces + found[0] - 1, found[1]);
		VectorCopy (pointcolor, color);
	}
	else
		color[0] = color[1] = color[2] = 0.1f;
	for (i=0 ; i<r_newrefdef.num_dlights ; i++, dl++)
	{
		VectorSubtract (v, dl->origin, dist);
		add = (dl->intensity - VectorLength (dist))/256;
		if (add > 0)
			VectorMA (color, add, (float *)dl->color, color);
	}
	for (i=0 ; i<3 ; i++)
		color[i] = color[i] > 1 ? 1 : color[i] < 0 ? 0 : color[i];
}

/*
===============
R_LightPoint
===============
*/
void R_LightPoint (vec3_t p, vec3_t color)
{
	vec3_t		end;
	int			r;
	int			lnum;
	dlight_t	*dl;
	vec3_t		dist;
	float		add;
	unsigned	bits[3], slot;
	
	if (!r_worldmodel->lightdata)
	{
		color[0] = color[1] = color[2] = 1.0;
		return;
	}
	
	end[0] = p[0];
	end[1] = p[1];
	end[2] = p[2] - 2048;
	
	memcpy (bits, p, sizeof(bits));
	/* (coordinates are mostly whole numbers: all that differs is high up) */
	slot = (bits[0] >> 8) * 73856093u ^ (bits[1] >> 8) * 19349663u ^ (bits[2] >> 8) * 83492791u;
	slot = ((slot ^ (slot >> 15)) * 2654435761u >> 24) % LIGHTPOINTS;
	if (!lightpoints[slot].found || memcmp (lightpoints[slot].point, p, sizeof(vec3_t)))
	{
		lightspot_set = false;
		lightsurf = NULL;
		lightpoints[slot].found = RecursiveLightPoint (r_worldmodel->nodes, p, end) + 2;
		VectorCopy (p, lightpoints[slot].point);
		VectorCopy (gl_lightspot, lightpoints[slot].spot);
		lightpoints[slot].spot_set = lightspot_set;
		lightpoints[slot].surf = lightsurf;
		lightpoints[slot].sample = lightsample;
	}
	else if (lightpoints[slot].spot_set)
		VectorCopy (lightpoints[slot].spot, gl_lightspot);
	r = lightpoints[slot].found - 2;
	if (r == 1)
		R_LightSample (lightpoints[slot].surf, lightpoints[slot].sample);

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
	dl = r_newrefdef.dlights;
	for (lnum=0 ; lnum<r_newrefdef.num_dlights ; lnum++, dl++)
	{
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

	VectorScale (color, gl_modulate->value, color);
}


/*=================================================================== */

/* (a page of light samples: no face has more) */
static float s_blocklights[128*128*3];
/*
===============
R_AddDynamicLights
===============
*/
void R_AddDynamicLights (msurface_t *surf)
{
	int			lnum;
	int			sd, td;
	float		fdist, frad, fminlight;
	vec3_t		impact, local;
	int			s, t;
	int			i;
	int			smax, tmax;
	mtexinfo_t	*tex;
	dlight_t	*dl;
	float		*pfBL;
	float		fsacc, ftacc;

	smax = (surf->extents[0]>>4)+1;
	tmax = (surf->extents[1]>>4)+1;
	tex = surf->texinfo;

	for (lnum=0 ; lnum<r_newrefdef.num_dlights ; lnum++)
	{
		if ( !(surf->dlightbits & (1<<lnum) ) )
			continue;		/* not lit by this light */

		dl = &r_newrefdef.dlights[lnum];
		frad = dl->intensity;
		fdist = DotProduct (dl->origin, surf->plane->normal) -
				surf->plane->dist;
		frad -= fabs(fdist);
		/* rad is now the highest intensity on the plane */

		fminlight = DLIGHT_CUTOFF;	/* FIXME: make configurable? */
		if (frad < fminlight)
			continue;
		fminlight = frad - fminlight;

		for (i=0 ; i<3 ; i++)
		{
			impact[i] = dl->origin[i] -
					surf->plane->normal[i]*fdist;
		}

		local[0] = DotProduct (impact, tex->vecs[0]) + tex->vecs[0][3] - surf->texturemins[0];
		local[1] = DotProduct (impact, tex->vecs[1]) + tex->vecs[1][3] - surf->texturemins[1];

		pfBL = s_blocklights;
		for (t = 0, ftacc = 0 ; t<tmax ; t++, ftacc += 16)
		{
			td = local[1] - ftacc;
			if ( td < 0 )
				td = -td;

			for ( s=0, fsacc = 0 ; s<smax ; s++, fsacc += 16, pfBL += 3)
			{
				sd = Q_ftol( local[0] - fsacc );

				if ( sd < 0 )
					sd = -sd;

				if (sd > td)
					fdist = sd + (td>>1);
				else
					fdist = td + (sd>>1);

				if ( fdist < fminlight )
				{
					pfBL[0] += ( frad - fdist ) * dl->color[0];
					pfBL[1] += ( frad - fdist ) * dl->color[1];
					pfBL[2] += ( frad - fdist ) * dl->color[2];
				}
			}
		}
	}
}


/*
** R_SetCacheState
*/
void R_SetCacheState( msurface_t *surf )
{
	int maps;

	for (maps = 0 ; maps < MAXLIGHTMAPS && surf->styles[maps] != 255 ;
		 maps++)
	{
		surf->cached_light[maps] = r_newrefdef.lightstyles[surf->styles[maps]].white;
	}
}

/*
===============
R_BuildLightMap

Combine and scale multiple lightmaps into the floating format in blocklights
===============
*/
void R_BuildLightMap (msurface_t *surf, byte *dest, int stride)
{
   int			smax, tmax;
   int			r, g, b, a, max;
   int			i, j, size;
   byte		*lightmap;
   float		scale[4];
   int			nummaps;
   float		*bl;
   int monolightmap;

   if ( surf->texinfo->flags & (SURF_SKY|SURF_TRANS33|SURF_TRANS66|SURF_WARP) )
      ri.Sys_Error (ERR_DROP, "R_BuildLightMap called for non-lit surface");

   smax = (surf->extents[0]>>4)+1;
   tmax = (surf->extents[1]>>4)+1;
   size = smax*tmax;
   if (size > (int)(sizeof(s_blocklights) / sizeof(s_blocklights[0]) / 3))
      ri.Sys_Error (ERR_DROP, "Bad s_blocklights size");

   /* set to full bright if no light data */
   if (!surf->samples)
   {
      for (i=0 ; i<size*3 ; i++)
         s_blocklights[i] = 255;
      goto store;
   }

   /* count the # of maps */
   for ( nummaps = 0 ; nummaps < MAXLIGHTMAPS && surf->styles[nummaps] != 255 ;
         nummaps++)
      ;

   lightmap = surf->samples;

   /* add all the lightmaps */
   if ( nummaps == 1 )
   {
      int maps;

      for (maps = 0 ; maps < MAXLIGHTMAPS && surf->styles[maps] != 255 ;
            maps++)
      {
         bl = s_blocklights;

         for (i=0 ; i<3 ; i++)
            scale[i] = gl_modulate->value*r_newrefdef.lightstyles[surf->styles[maps]].rgb[i];

         if ( scale[0] == 1.0F &&
               scale[1] == 1.0F &&
               scale[2] == 1.0F )
         {
            for (i=0 ; i<size ; i++, bl+=3)
            {
               bl[0] = lightmap[i*3+0];
               bl[1] = lightmap[i*3+1];
               bl[2] = lightmap[i*3+2];
            }
         }
         else
         {
            for (i=0 ; i<size ; i++, bl+=3)
            {
               bl[0] = lightmap[i*3+0] * scale[0];
               bl[1] = lightmap[i*3+1] * scale[1];
               bl[2] = lightmap[i*3+2] * scale[2];
            }
         }
         lightmap += size*3;		/* skip to next lightmap */
      }
   }
   else
   {
      int maps;

      memset( s_blocklights, 0, sizeof( s_blocklights[0] ) * size * 3 );

      for (maps = 0 ; maps < MAXLIGHTMAPS && surf->styles[maps] != 255 ;
            maps++)
      {
         bl = s_blocklights;

         for (i=0 ; i<3 ; i++)
            scale[i] = gl_modulate->value*r_newrefdef.lightstyles[surf->styles[maps]].rgb[i];

         if ( scale[0] == 1.0F &&
               scale[1] == 1.0F &&
               scale[2] == 1.0F )
         {
            for (i=0 ; i<size ; i++, bl+=3 )
            {
               bl[0] += lightmap[i*3+0];
               bl[1] += lightmap[i*3+1];
               bl[2] += lightmap[i*3+2];
            }
         }
         else
         {
            for (i=0 ; i<size ; i++, bl+=3)
            {
               bl[0] += lightmap[i*3+0] * scale[0];
               bl[1] += lightmap[i*3+1] * scale[1];
               bl[2] += lightmap[i*3+2] * scale[2];
            }
         }
         lightmap += size*3;		/* skip to next lightmap */
      }
   }

   /* add all the dynamic lights */
   if (surf->dlightframe == r_refgl_framecount)
      R_AddDynamicLights (surf);

   /* put into texture format */
store:
   stride -= (smax<<2);
   bl = s_blocklights;

   monolightmap = gl_monolightmap->string[0];

   if ( monolightmap == '0' )
   {
      for (i=0 ; i<tmax ; i++, dest += stride)
      {
         for (j=0 ; j<smax ; j++)
         {

            r = Q_ftol( bl[0] );
            g = Q_ftol( bl[1] );
            b = Q_ftol( bl[2] );

            /* catch negative lights */
            if (r < 0)
               r = 0;
            if (g < 0)
               g = 0;
            if (b < 0)
               b = 0;

            /*
             ** determine the brightest of the three color components
             */
            if (r > g)
               max = r;
            else
               max = g;
            if (b > max)
               max = b;

            /*
             ** alpha is ONLY used for the mono lightmap case.  For this reason
             ** we set it to the brightest of the color components so that 
             ** things don't get too dim.
             */
            a = max;

            /*
             ** rescale all the color components if the intensity of the greatest
             ** channel exceeds 1.0
             */
            if (max > 255)
            {
               float t = 255.0F / max;

               r = r*t;
               g = g*t;
               b = b*t;
               a = a*t;
            }

            /* (Soldier of Fortune's light is on its curve too) */
            if (r_look == LOOK_SOF)
            {
               r = r_look_curve[r];
               g = r_look_curve[g];
               b = r_look_curve[b];
            }

            dest[0] = r;
            dest[1] = g;
            dest[2] = b;
            dest[3] = a;

            bl += 3;
            dest += 4;
         }
      }
   }
   else
   {
      for (i=0 ; i<tmax ; i++, dest += stride)
      {
         for (j=0 ; j<smax ; j++)
         {

            r = Q_ftol( bl[0] );
            g = Q_ftol( bl[1] );
            b = Q_ftol( bl[2] );

            /* catch negative lights */
            if (r < 0)
               r = 0;
            if (g < 0)
               g = 0;
            if (b < 0)
               b = 0;

            /*
             ** determine the brightest of the three color components
             */
            if (r > g)
               max = r;
            else
               max = g;
            if (b > max)
               max = b;

            /*
             ** alpha is ONLY used for the mono lightmap case.  For this reason
             ** we set it to the brightest of the color components so that 
             ** things don't get too dim.
             */
            a = max;

            /*
             ** rescale all the color components if the intensity of the greatest
             ** channel exceeds 1.0
             */
            if (max > 255)
            {
               float t = 255.0F / max;

               r = r*t;
               g = g*t;
               b = b*t;
               a = a*t;
            }

            /*
             ** So if we are doing alpha lightmaps we need to set the R, G, and B
             ** components to 0 and we need to set alpha to 1-alpha.
             */
            switch ( monolightmap )
            {
               case 'L':
               case 'I':
                  r = a;
                  g = b = 0;
                  break;
               case 'C':
                  /* try faking colored lighting */
                  a = 255 - ((r+g+b)/3);
                  r *= a/255.0;
                  g *= a/255.0;
                  b *= a/255.0;
                  break;
               case 'A':
               default:
                  r = g = b = 0;
                  a = 255 - a;
                  break;
            }

            dest[0] = r;
            dest[1] = g;
            dest[2] = b;
            dest[3] = a;

            bl += 3;
            dest += 4;
         }
      }
   }
}
