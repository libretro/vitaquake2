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
/* gl_mesh.c: triangle model functions */

typedef struct
{
	unsigned		width, height;			/* coordinates from main game */
} viddef_t;


#include "gl_local.h"
#include "../ref_common/r_image_common.h"
#include "../ref_common/r_ghoul.h"

/*
=============================================================

  ALIAS MODELS

=============================================================
*/

extern float	r_avertexnormals[162][3];

typedef float vec4_t[4];

static	vec4_t	s_lerped[MAX_VERTS];
static qboolean	alias_holes;		/* the skin of the one that is drawn has some */
#if 0
static	vec3_t	lerped[MAX_VERTS];
#endif

vec3_t	shadevector;
float	shadelight[3];

/* precalculated dot products for quantized angles */
#define SHADEDOT_QUANT 16
float	r_avertexnormal_dots[SHADEDOT_QUANT][256] =
#include "anormtab.h"
;

float	*shadedots = r_avertexnormal_dots[0];

void GL_LerpVerts( int nverts, dtrivertx_t *v, dtrivertx_t *ov, dtrivertx_t *verts, float *lerp, float move[3], float frontv[3], float backv[3] )
{
	int i;

	/*PMM -- added RF_SHELL_DOUBLE, RF_SHELL_HALF_DAM */
	if ( currententity->flags & ( RF_SHELL_RED | RF_SHELL_GREEN | RF_SHELL_BLUE | RF_SHELL_DOUBLE | RF_SHELL_HALF_DAM) )
	{
		for (i=0 ; i < nverts; i++, v++, ov++, lerp+=4 )
		{
			float *normal = r_avertexnormals[verts[i].lightnormalindex];

			lerp[0] = move[0] + ov->v[0]*backv[0] + v->v[0]*frontv[0] + normal[0] * POWERSUIT_SCALE;
			lerp[1] = move[1] + ov->v[1]*backv[1] + v->v[1]*frontv[1] + normal[1] * POWERSUIT_SCALE;
			lerp[2] = move[2] + ov->v[2]*backv[2] + v->v[2]*frontv[2] + normal[2] * POWERSUIT_SCALE; 
		}
	}
	else
	{
		for (i=0 ; i < nverts; i++, v++, ov++, lerp+=4)
		{
			lerp[0] = move[0] + ov->v[0]*backv[0] + v->v[0]*frontv[0];
			lerp[1] = move[1] + ov->v[1]*backv[1] + v->v[1]*frontv[1];
			lerp[2] = move[2] + ov->v[2]*backv[2] + v->v[2]*frontv[2];
		}
	}

}

/* the fog it stands in, over what has been drawn of it */
static void GL_DrawAliasFog (const int *order, int fog, float thick)
{
	const float	*color = R_FogColor (GL_Fogs (), fog);
	vec3_t		delta, vectors[3], eye;
	int			count, k;

	VectorSubtract (r_origin, currententity->origin, delta);
	AngleVectors (currententity->angles, vectors[0], vectors[1], vectors[2]);
	eye[0] = DotProduct (delta, vectors[0]);
	eye[1] = -DotProduct (delta, vectors[1]);
	eye[2] = DotProduct (delta, vectors[2]);
	GL_FogBegin ();
	while ((count = *order++) != 0)
	{
		qboolean	fan = count < 0;
		int			i;

		count = fan ? -count : count;
		for (i=2 ; i<count ; i++)
		{
			GL_FogTriangle ();
			for (k=0 ; k<3 ; k++)
			{
				const float	*p = s_lerped[order[(k == 2 ? i : k ? i-1 : fan ? 0 : i-2)*3+2]];
				vec3_t		at;

				at[0] = p[0] + (eye[0] - p[0])*FOG_NEARER;
				at[1] = p[1] + (eye[1] - p[1])*FOG_NEARER;
				at[2] = p[2] + (eye[2] - p[2])*FOG_NEARER;
				GL_FogPoint (at, color, thick);
			}
		}
		order += count*3;
	}
	GL_FogEnd ();
}

/*
=============
GL_DrawAliasFrameLerp

interpolates between two frames and origins
FIXME: batch lerp all vertexes
=============
*/
void GL_DrawAliasFrameLerp (dmdl_t *paliashdr, float backlerp)
{
	float 	l;
	daliasframe_t	*frame, *oldframe;
	dtrivertx_t	*v, *ov, *verts;
	int		*order;
	int		count;
	float	frontlerp;
	float	alpha;
	vec3_t	move, delta, vectors[3];
	vec3_t	frontv, backv;
	int		i;
	int		index_xyz;
	float	*lerp;
	int		fog = -1;
	float	thick = 0;

	if (!(currententity->flags & RF_WEAPONMODEL) && !(r_newrefdef.rdflags & (RDF_OVER|RDF_NOWORLDMODEL)))
		thick = GL_FogAt (currententity->origin, &fog);
	if (thick < 1.0f/256)
		fog = -1;

	frame = (daliasframe_t *)((byte *)paliashdr + paliashdr->ofs_frames 
		+ currententity->frame * paliashdr->framesize);
	verts = v = frame->verts;

	oldframe = (daliasframe_t *)((byte *)paliashdr + paliashdr->ofs_frames 
		+ currententity->oldframe * paliashdr->framesize);
	ov = oldframe->verts;

	order = (int *)((byte *)paliashdr + paliashdr->ofs_glcmds);

#if 0
   qglTranslatef (frame->translate[0], frame->translate[1], frame->translate[2]);
   qglScalef (frame->scale[0], frame->scale[1], frame->scale[2]);
#endif

	if (currententity->flags & RF_TRANSLUCENT)
		alpha = currententity->alpha;
	else
		alpha = 1.0;
	/* (what is behind is in more of it) */
	if (alias_holes && fog >= 0)
		alpha *= 1 - thick;

	/* PMM - added double shell */
	if ( currententity->flags & ( RF_SHELL_RED | RF_SHELL_GREEN | RF_SHELL_BLUE | RF_SHELL_DOUBLE | RF_SHELL_HALF_DAM) ){
		qglDisableClientState(GL_TEXTURE_COORD_ARRAY);
	}

	frontlerp = 1.0 - backlerp;

	/* move should be the delta back to the previous frame * backlerp */
	VectorSubtract (currententity->oldorigin, currententity->origin, delta);
	AngleVectors (currententity->angles, vectors[0], vectors[1], vectors[2]);

	move[0] = DotProduct (delta, vectors[0]);	   /* forward */
	move[1] = -DotProduct (delta, vectors[1]);	/* left */
	move[2] = DotProduct (delta, vectors[2]);	   /* up */

	VectorAdd (move, oldframe->translate, move);

	for (i=0 ; i<3 ; i++)
	{
		move[i] = backlerp*move[i] + frontlerp*frame->translate[i];
	}

	for (i=0 ; i<3 ; i++)
	{
		frontv[i] = frontlerp*frame->scale[i];
		backv[i] = backlerp*oldframe->scale[i];
	}

	/* (a shell stands off along the normals: from the arrays; and a fog goes
	 * over just what they come to) */
	if ( (fog < 0 || alias_holes) && GL_GpuModel ((currententity->flags & ( RF_SHELL_RED | RF_SHELL_GREEN | RF_SHELL_BLUE | RF_SHELL_DOUBLE | RF_SHELL_HALF_DAM))
				? NULL : currentmodel, currententity->frame, currententity->oldframe, move, frontv, backv,
				shadedots, shadelight, alpha) )
		return;

	lerp = s_lerped[0];

	GL_LerpVerts( paliashdr->num_xyz, v, ov, verts, lerp, move, frontv, backv );
		
	int prim;
	float* pColor;
	float* pTexCoord;
	float* pPos;
	while (1)
	{
		/* get the vertex count and primitive type */
		count = *order++;
		if (!count)
			break;		/* done */
		if (count < 0)
		{
			count = -count;
			prim = GL_TRIANGLE_FAN;
		}
		else
		{
			prim = GL_TRIANGLE_STRIP;
		}

		int c = count;
		pColor = gColorBuffer;
		pPos = gVertexBuffer;
		pTexCoord = gTexCoordBuffer;
			
		if ( currententity->flags & ( RF_SHELL_RED | RF_SHELL_GREEN | RF_SHELL_BLUE ) )
		{
			do
			{
				index_xyz = order[2];
				order += 3;
				
				*gVertexBuffer++ = s_lerped[index_xyz][0];
				*gVertexBuffer++ = s_lerped[index_xyz][1];
				*gVertexBuffer++ = s_lerped[index_xyz][2];
				*gColorBuffer++ = shadelight[0];
				*gColorBuffer++ = shadelight[1];
				*gColorBuffer++ = shadelight[2];
				*gColorBuffer++ = alpha;
					
			} while (--count);
			qglDisableClientState(GL_TEXTURE_COORD_ARRAY);
			qglEnableClientState(GL_COLOR_ARRAY);
			glVertexAttribPointerMapped(0, pPos);
			glVertexAttribPointerMapped(2, pColor);
			GL_DrawPolygon(prim, c);
			qglDisableClientState(GL_COLOR_ARRAY);
			qglEnableClientState(GL_TEXTURE_COORD_ARRAY);
		}
		else
		{
			do
			{
				/* texture coordinates come from the draw list */
				*gTexCoordBuffer++ = ((float *)order)[0];
				*gTexCoordBuffer++ = ((float *)order)[1];
				index_xyz = order[2];
				order += 3;
            /* normals and vertexes come from the frame list */
				l = shadedots[verts[index_xyz].lightnormalindex];
				
				*gVertexBuffer++ = s_lerped[index_xyz][0];
				*gVertexBuffer++ = s_lerped[index_xyz][1];
				*gVertexBuffer++ = s_lerped[index_xyz][2];
				*gColorBuffer++ = l*shadelight[0];
				*gColorBuffer++ = l*shadelight[1];
				*gColorBuffer++ = l*shadelight[2];
				*gColorBuffer++ = alpha;
				
			} while (--count);
			qglEnableClientState(GL_COLOR_ARRAY);
			glVertexAttribPointerMapped(0, pPos);
			glVertexAttribPointerMapped(1, pTexCoord);
			glVertexAttribPointerMapped(2, pColor);
			GL_DrawPolygon(prim, c);
			qglDisableClientState(GL_COLOR_ARRAY);
		}

	}

#if 0
   if ( currententity->flags & ( RF_SHELL_RED | RF_SHELL_GREEN | RF_SHELL_BLUE ) )
#endif
	/* PMM - added double damage shell */
	if ( currententity->flags & ( RF_SHELL_RED | RF_SHELL_GREEN | RF_SHELL_BLUE | RF_SHELL_DOUBLE | RF_SHELL_HALF_DAM) ){
		qglEnableClientState(GL_TEXTURE_COORD_ARRAY);
	}
	if (fog >= 0 && !alias_holes)
		GL_DrawAliasFog ((int *)((byte *)paliashdr + paliashdr->ofs_glcmds), fog, thick*alpha);
}

/*
=============
GL_DrawAliasShadow
=============
*/
extern vec3_t gl_lightspot;

void GL_DrawAliasShadow (dmdl_t *paliashdr, int posenum)
{
   int prim;
   vec3_t point;
   float *pPos   = NULL;
   int *order    = NULL;
   int count     = 0;
   float height  = 0.0f;
   float lheight = 0.0f;

   lheight = currententity->origin[2] - gl_lightspot[2];
   order   = (int *)((byte *)paliashdr + paliashdr->ofs_glcmds);
   height  = -lheight + 1.0;

   /* Stencilbuffer shadows (force enabled in libretro.c) */
   qglEnable(GL_STENCIL_TEST);
   qglStencilFunc(GL_EQUAL, 1, 2);
   qglStencilOp(GL_KEEP, GL_KEEP, GL_INCR);

   qglDisableClientState(GL_TEXTURE_COORD_ARRAY);
   if (GL_GpuModelShadow (lheight, height))
      goto drawn;

   while (1)
   {
      int c;

      /* get the vertex count and primitive type */
      count = *order++;

      if (!count)
         break; /* done */

      if (count < 0)
      {
         count = -count;
         prim = GL_TRIANGLE_FAN;
      }
      else
         prim = GL_TRIANGLE_STRIP;

      c    = count;
      pPos = gVertexBuffer;

      do
      {
         /* Normals and vertexes come from the frame list */
         memcpy(point, s_lerped[order[2]], sizeof(point));

         point[0] -= shadevector[0] * (point[2] + lheight);
         point[1] -= shadevector[1] * (point[2] + lheight);
         point[2] = height;

         *gVertexBuffer++ = point[0];
         *gVertexBuffer++ = point[1];
         *gVertexBuffer++ = point[2];

         order += 3;
      }
      while (--count);

      glVertexAttribPointerMapped(0, pPos);
      GL_DrawPolygon(prim, c);
   }

drawn:
   qglEnableClientState(GL_TEXTURE_COORD_ARRAY);
   /* Stencilbuffer shadows (force enabled in libretro.c) */
   qglDisable(GL_STENCIL_TEST);
}

/*
** R_CullAliasModel
*/
static qboolean R_CullAliasModel( vec3_t bbox[8], entity_t *e )
{
	int i;
	vec3_t		mins, maxs;
	vec3_t		vectors[3];
	vec3_t		thismins, oldmins, thismaxs, oldmaxs;
	daliasframe_t *pframe, *poldframe;
	vec3_t angles;
	dmdl_t      *paliashdr = (dmdl_t *)currentmodel->extradata;

	if (currentmodel->type == mod_ghoul)
	{
		const rghoul_t	*r = (rghoul_t *)currentmodel->extradata;

		VectorScale (r->mins, e->scale > 0 ? e->scale : 1, mins);
		VectorScale (r->maxs, e->scale > 0 ? e->scale : 1, maxs);
		goto boxed;
	}

	if ( ( e->frame >= paliashdr->num_frames ) || ( e->frame < 0 ) )
	{
		ri.Con_Printf (PRINT_ALL, "R_CullAliasModel %s: no such frame %d\n", 
			currentmodel->name, e->frame);
		e->frame = 0;
	}
	if ( ( e->oldframe >= paliashdr->num_frames ) || ( e->oldframe < 0 ) )
	{
		ri.Con_Printf (PRINT_ALL, "R_CullAliasModel %s: no such oldframe %d\n", 
			currentmodel->name, e->oldframe);
		e->oldframe = 0;
	}

	pframe = ( daliasframe_t * ) ( ( byte * ) paliashdr + 
		                              paliashdr->ofs_frames +
									  e->frame * paliashdr->framesize);

	poldframe = ( daliasframe_t * ) ( ( byte * ) paliashdr + 
		                              paliashdr->ofs_frames +
									  e->oldframe * paliashdr->framesize);

	/*
	** compute axially aligned mins and maxs
	*/
	if ( pframe == poldframe )
	{
		for ( i = 0; i < 3; i++ )
		{
			mins[i] = pframe->translate[i];
			maxs[i] = mins[i] + pframe->scale[i]*255;
		}
	}
	else
	{
		for ( i = 0; i < 3; i++ )
		{
			thismins[i] = pframe->translate[i];
			thismaxs[i] = thismins[i] + pframe->scale[i]*255;

			oldmins[i]  = poldframe->translate[i];
			oldmaxs[i]  = oldmins[i] + poldframe->scale[i]*255;

			if ( thismins[i] < oldmins[i] )
				mins[i] = thismins[i];
			else
				mins[i] = oldmins[i];

			if ( thismaxs[i] > oldmaxs[i] )
				maxs[i] = thismaxs[i];
			else
				maxs[i] = oldmaxs[i];
		}
	}

boxed:
	/*
	** compute a full bounding box
	*/
	for ( i = 0; i < 8; i++ )
	{
		vec3_t   tmp;

		if ( i & 1 )
			tmp[0] = mins[0];
		else
			tmp[0] = maxs[0];

		if ( i & 2 )
			tmp[1] = mins[1];
		else
			tmp[1] = maxs[1];

		if ( i & 4 )
			tmp[2] = mins[2];
		else
			tmp[2] = maxs[2];

		VectorCopy( tmp, bbox[i] );
	}

	/*
	** rotate the bounding box
	*/
	VectorCopy( e->angles, angles );
	/* (below is right for what only turns; one of these leans as well, and
	 * its box may be all to one side of its origin) */
	if (currentmodel->type != mod_ghoul)
		angles[YAW] = -angles[YAW];
	AngleVectors( angles, vectors[0], vectors[1], vectors[2] );

	for ( i = 0; i < 8; i++ )
	{
		vec3_t tmp;

		VectorCopy( bbox[i], tmp );
		if (currentmodel->type == mod_ghoul)
		{
			int	j;

			for (j=0 ; j<3 ; j++)
				bbox[i][j] = e->origin[j] + vectors[0][j]*tmp[0] - vectors[1][j]*tmp[1] + vectors[2][j]*tmp[2];
			continue;
		}

		bbox[i][0] = DotProduct( vectors[0], tmp );
		bbox[i][1] = -DotProduct( vectors[1], tmp );
		bbox[i][2] = DotProduct( vectors[2], tmp );

		VectorAdd( e->origin, bbox[i], bbox[i] );
	}

	{
		int p, f, aggregatemask = ~0;

		for ( p = 0; p < 8; p++ )
		{
			int mask = 0;

			for ( f = 0; f < 4; f++ )
			{
				float dp = DotProduct( frustum[f].normal, bbox[p] );

				if ( ( dp - frustum[f].dist ) < 0 )
				{
					mask |= ( 1 << f );
				}
			}

			aggregatemask &= mask;
		}

		if ( aggregatemask )
			return true;

		return false;
	}
}

/*
=================
GL_DrawGhoul

A piece of a Soldier of Fortune model between two frames: each mesh that
is there in this one, in each of the pictures it wears.
=================
*/
static cvar_t	*ghl_shadows, *ghl_player_shadow, *ghl_specular;
static qboolean	shadow_texture;
static int		ghoul_casts;	/* the one that is drawn: 1, or -1: it does not, or 0 */

/* what the game's own pages set */
void GL_InitGhouls (void)
{
	int		keep = r_look == LOOK_SOF ? CVAR_ARCHIVE : 0;

	ghl_shadows = ri.Cvar_Get ("ghl_shadows", "2", keep);
	ghl_player_shadow = ri.Cvar_Get ("ghl_player_shadow", "1", keep);
	ghl_specular = ri.Cvar_Get ("ghl_specular", "1", keep);
	R_ShadowsClear ();
	GL_ShadowTexture ();
}

/* where the shadows go, a square each: again when the context was lost */
void GL_ShadowTexture (void)
{
	void	*none;

	shadow_texture = false;
	if (r_look != LOOK_SOF)
		return;
	none = calloc (RSHADOWS*RSHADOW_SIZE*RSHADOW_SIZE, 4);
	if (!none)
		return;
	GL_Bind (TEXNUM_SHADOWS);
	qglTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
	qglTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	qglTexImage2D (GL_TEXTURE_2D, 0, gl_tex_alpha_format, 4*RSHADOW_SIZE, RSHADOWS/4*RSHADOW_SIZE, 0,
		GL_RGBA, GL_UNSIGNED_BYTE, none);
	free (none);
	shadow_texture = true;
}

/* what of a surface shines, over it as it was drawn */
static void GL_DrawGhoulShine (const ghoul_t *g, const ghoulsurf_t *s, image_t *image, const float *viewer, const float *move)
{
	const ghoulmat_t		*m = &g->mats[s->material];
	const unsigned short	*index = g->indexes + s->firstindex;
	int						n, i, j, count;

	if (image)
		GL_Bind (image->texnum);
	else
		qglDisableClientState (GL_TEXTURE_COORD_ARRAY);
	qglEnable (GL_BLEND);
	qglBlendFunc (GL_ONE, GL_ONE);
	qglDepthMask (GL_FALSE);
	for (n=s->numindexes ; n>0 ; )
	{
		float	*pos = gVertexBuffer, *color = gColorBuffer, *tex = gTexCoordBuffer;

		for (count=0 ; n>0 && count<4095 ; n-=3, index+=3)
		{
			vec3_t		light[3];
			qboolean	any = false;

			for (i=0 ; i<3 ; i++)
				any |= R_GhoulShine (m, index[i], viewer, light[i]);
			if (!any)
				continue;
			for (i=0 ; i<3 ; i++)
			{
				for (j=0 ; j<3 ; j++)
				{
					*gVertexBuffer++ = r_ghoulxyz[index[i]][j] + move[j];
					*gColorBuffer++ = light[i][j];
				}
				*gColorBuffer++ = 1;
				if (image)
				{
					Ghoul_CornerUV (g, index[i], gTexCoordBuffer);
					gTexCoordBuffer += 2;
				}
			}
			count += 3;
		}
		if (!count)
			break;
		glVertexAttribPointerMapped (0, pos);
		if (image)
			glVertexAttribPointerMapped (1, tex);
		glVertexAttribPointerMapped (2, color);
		GL_DrawPolygon (GL_TRIANGLES, count);
	}
	qglBlendFunc (GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
	if (!(currententity->flags & RF_TRANSLUCENT))
	{
		qglDepthMask (GL_TRUE);
		qglDisable (GL_BLEND);
	}
	if (!image)
		qglEnableClientState (GL_TEXTURE_COORD_ARRAY);
}

#include "../ref_common/r_floors.h"

#define SHADOWS_AT_ONCE	4095		/* corners: as many as one GL_DrawPolygon takes */

/* the shadows of all that were drawn */
void GL_DrawGhoulShadows (void)
{
	static unsigned		pixels[RSHADOW_SIZE*RSHADOW_SIZE];
	float				*pos = gVertexBuffer, *color = gColorBuffer, *tex = gTexCoordBuffer;
	int					i, j, k, c, count = 0;

	if (!r_numshadows)
		return;
	GL_Bind (TEXNUM_SHADOWS);
	for (i=0 ; i<r_numshadows ; i++)
	{
		const rshadow_t	*s = &r_shadows[i];
		int				x = i%4, y = i/4;

		for (j=0 ; j<RSHADOW_SIZE*RSHADOW_SIZE ; j++)
			((byte *)&pixels[j])[3] = s->mask[j];
		qglTexSubImage2D (GL_TEXTURE_2D, 0, x*RSHADOW_SIZE, y*RSHADOW_SIZE, RSHADOW_SIZE, RSHADOW_SIZE,
			GL_RGBA, GL_UNSIGNED_BYTE, pixels);
		R_ShadowFloorBegin ();
		R_ShadowFloors (s, r_worldmodel, r_worldmodel->nodes);
		R_ShadowFloorEnd (s);
		for (j=0 ; j<r_shadowfloor.numfaces ; j++)
		{
			for (k=r_shadowfloor.first[j] + 2 ; k<r_shadowfloor.first[j + 1] && count + 3 <= SHADOWS_AT_ONCE ; k++)
			{
				for (c=0 ; c<3 ; c++)
				{
					const float	*p = r_shadowfloor.points[c ? k - 2 + c : r_shadowfloor.first[j]];

					*gVertexBuffer++ = p[0];
					*gVertexBuffer++ = p[1];
					*gVertexBuffer++ = p[2];
					*gTexCoordBuffer++ = (x + p[3])*0.25f;
					*gTexCoordBuffer++ = (y + p[4])*0.25f;
					*gColorBuffer++ = 0;
					*gColorBuffer++ = 0;
					*gColorBuffer++ = 0;
					*gColorBuffer++ = s->alpha;
					count++;
				}
			}
		}
	}
	qglDepthMask (GL_FALSE);
	qglEnable (GL_BLEND);
	qglDisable (GL_ALPHA_TEST);
	qglDisable (GL_CULL_FACE);
	GL_TexEnv (GL_MODULATE);
	qglEnableClientState (GL_COLOR_ARRAY);
	glVertexAttribPointerMapped (0, pos);
	glVertexAttribPointerMapped (1, tex);
	glVertexAttribPointerMapped (2, color);
	GL_DrawPolygon (GL_TRIANGLES, count);
	qglDisableClientState (GL_COLOR_ARRAY);
	qglEnable (GL_CULL_FACE);
	qglDisable (GL_BLEND);
	qglColor4f (1, 1, 1, 1);
	qglDepthMask (GL_TRUE);
	GL_TexEnv (GL_REPLACE);
	R_ShadowsClear ();
}

/* the fog it stands in, over what has been drawn of a piece */
static void GL_DrawGhoulFog (const rghoul_t *r, int piece, int frame, const float *move, vec3_t *axis, int fog, float thick)
{
	const ghoul_t	*g = r->kit.pieces[piece].g;
	rfogs_t			*f = GL_Fogs ();
	const float		*color = R_FogColor (f, fog);
	int				i, j, k;

	GL_FogBegin ();
	for (i=0 ; i<g->numsurfs ; i++)
	{
		const ghoulsurf_t		*s = &g->surfs[i];
		const ghoulmat_t		*m = &g->mats[s->material];
		const unsigned short	*index = g->indexes + s->firstindex;

		if (m->additive || m->opacity < 1 || (m->alpha && R_GhoulImage (r, piece, s->mesh, s->material, frame, currententity->skinnum)) || r->glass[r->firstmat[piece] + s->material]
			|| !R_GhoulSeen (r, piece, s->mesh, frame, currententity->skinnum))
			continue;
		for (j=0 ; j<s->numindexes ; j++)
		{
			vec3_t	at;

			for (k=0 ; k<3 ; k++)
				at[k] = r_ghoulxyz[index[j]][k] + move[k];
			if (!(j % 3))
				GL_FogTriangle ();
			GL_FogPoint (at, color, thick*R_FogSinks (f, fog, currententity->origin[2]
				+ at[0]*axis[0][2] - at[1]*axis[1][2] + at[2]*axis[2][2]));
		}
	}
	GL_FogEnd ();
}

static void GL_DrawGhoul (const rghoul_t *r, int piece, float backlerp)
{
	static const vec3_t	one = { 1, 1, 1 };
	const ghoul_t		*g = r->kit.pieces[piece].g;
	vec3_t				move, delta, viewer, vectors[3];
	int					frame, i, j, n, bound = -1, fog = -1;
	float				thick = 0;
	float				alpha = (currententity->flags & RF_TRANSLUCENT) ? currententity->alpha : 1.0f;
	qboolean			over = (r_newrefdef.rdflags & (RDF_OVER|RDF_NOWORLDMODEL)) != 0;
	qboolean			bright = (currententity->flags & RF_FULLBRIGHT) != 0;
	qboolean			unseen = (currententity->flags & RF_VIEWERMODEL) != 0;	/* but for its shadow */

	if (!R_GhoulAny (r, piece, currententity->skinnum) || (unseen && !R_ShadowUnderView (r_newrefdef)))
		return;
	if (!over && !(currententity->flags & RF_WEAPONMODEL))
		thick = GL_FogAt (currententity->origin, &fog);
	AngleVectors (currententity->angles, vectors[0], vectors[1], vectors[2]);
	VectorSubtract (r_newrefdef.vieworg, currententity->origin, delta);
	viewer[0] = DotProduct (delta, vectors[0]);
	viewer[1] = -DotProduct (delta, vectors[1]);
	viewer[2] = DotProduct (delta, vectors[2]);
	frame = R_GhoulPose (r, piece, currententity->frame, currententity->oldframe, backlerp, viewer, currententity->skinnum);
	R_GhoulScale (r, piece, currententity->scale);
	VectorSubtract (currententity->oldorigin, currententity->origin, delta);
	move[0] = DotProduct (delta, vectors[0]) * backlerp;
	move[1] = -DotProduct (delta, vectors[1]) * backlerp;
	move[2] = DotProduct (delta, vectors[2]) * backlerp;
	/* (but for a menu's, by the level's lamps) */
	if (!over && !unseen)
		R_GhoulLight (r, piece, r_worldmodel ? r_worldmodel->lamps : NULL, !r_worldmodel || bright ? 0 : r_worldmodel->numlamps,
			currententity->origin, vectors, move, shadelight);
	if (!ghoul_casts && !over && r_worldmodel && shadow_texture && ghl_shadows->value > 0 && (!unseen || ghl_player_shadow->value >= 0.5f) && !(currententity->flags & (RF_WEAPONMODEL | RF_NOSHADOW))
		&& R_ShadowBegin (r, currententity->origin, vectors, alpha*(1 - thick), unseen ? gl_vup : NULL))
		ghoul_casts = 1;
	if (!ghoul_casts)
		ghoul_casts = -1;
	if (ghoul_casts > 0)
		R_ShadowPiece (r, piece, frame, currententity->skinnum, move);
	if (unseen)
		return;

	qglEnableClientState (GL_COLOR_ARRAY);
	for (i=0 ; i<g->numsurfs ; i++)
	{
		const ghoulsurf_t		*s = &g->surfs[i];
		const ghoulmat_t		*m = &g->mats[s->material];
		const unsigned short	*index = g->indexes + s->firstindex;
		image_t					*image;
		vec3_t					light;
		float					a = alpha * m->opacity;
		qboolean				blend;

		if (!R_GhoulSeen (r, piece, s->mesh, frame, currententity->skinnum) || a <= 0)
			continue;
		image = R_GhoulImage (r, piece, s->mesh, s->material, frame, currententity->skinnum);
		/* (what is seen through is seen less in a fog) */
		if (thick > 0 && !m->additive && (a < 1 || (m->alpha && image) || r->glass[r->firstmat[piece] + s->material]))
			a *= 1 - thick;
		for (j=0 ; j<3 ; j++)
		{
			light[j] = over ? shadelight[j] + m->glow : m->additive ? 1 - thick : 1;
			if (!image)
				light[j] *= m->color[j];
		}
		if (!image)
			qglDisableClientState (GL_TEXTURE_COORD_ARRAY);
		else if (image->texnum != bound)
		{
			bound = image->texnum;
			GL_Bind (bound);
		}
		blend = m->additive || a < 1 || (m->alpha && image);
		if (blend)
			qglEnable (GL_BLEND);
		if (m->additive)
			qglBlendFunc (GL_ONE, GL_ONE);
		if (r->glass[r->firstmat[piece] + s->material])
			qglDepthMask (GL_FALSE);
		if (m->twosided)
			qglDisable (GL_CULL_FACE);

		for (n=s->numindexes ; n>0 ; )
		{
			/* (as many as GL_DrawPolygon has indexes for) */
			int		count = n > 4095 ? 4095 : n;
			float	*pos = gVertexBuffer, *color = gColorBuffer, *tex = gTexCoordBuffer;

			n -= count;
			for (j=0 ; j<count ; j++)
			{
				int		c = *index++;
				float	l, glow = 0;
				const float	*shade = one;

				if (over)
				{
					l = DotProduct (r_ghoulnormal[c], shadevector);
					l = l < 0 ? 1 + l*0.3f : 1 + l;
				}
				else
				{
					l = 1;
					shade = R_GhoulShade (c);
					glow = m->glow;
				}
				*gVertexBuffer++ = r_ghoulxyz[c][0] + move[0];
				*gVertexBuffer++ = r_ghoulxyz[c][1] + move[1];
				*gVertexBuffer++ = r_ghoulxyz[c][2] + move[2];
				*gColorBuffer++ = l*light[0]*(shade[0] + glow);
				*gColorBuffer++ = l*light[1]*(shade[1] + glow);
				*gColorBuffer++ = l*light[2]*(shade[2] + glow);
				*gColorBuffer++ = a;
				if (image)
				{
					Ghoul_CornerUV (g, c, gTexCoordBuffer);
					gTexCoordBuffer += 2;
				}
			}
			glVertexAttribPointerMapped (0, pos);
			if (image)
				glVertexAttribPointerMapped (1, tex);
			glVertexAttribPointerMapped (2, color);
			GL_DrawPolygon (GL_TRIANGLES, count);
		}

		if (m->twosided)
			qglEnable (GL_CULL_FACE);
		if (m->additive)
			qglBlendFunc (GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
		if (r->glass[r->firstmat[piece] + s->material])
			qglDepthMask (GL_TRUE);
		if (blend && !(currententity->flags & RF_TRANSLUCENT))
			qglDisable (GL_BLEND);
		if (!image)
			qglEnableClientState (GL_TEXTURE_COORD_ARRAY);
		if (m->gloss && !over && !bright && ghl_specular->value > 0)
		{
			GL_DrawGhoulShine (g, s, R_GhoulShineImage (r, piece, s->material), viewer, move);
			bound = -1;
		}
	}
	qglDisableClientState (GL_COLOR_ARRAY);
	if (thick >= 0.01f && !(currententity->flags & RF_TRANSLUCENT))
		GL_DrawGhoulFog (r, piece, frame, move, vectors, fog, thick);
}

/*
=================
R_DrawAliasModel

=================
*/
void R_DrawAliasModel (entity_t *e)
{
	int			i;
	dmdl_t		*paliashdr;
	float		an;
	vec3_t		bbox[8];
	image_t		*skin;

	/* (a menu's are on the screen, turned any way) */
	if ( !( e->flags & RF_WEAPONMODEL ) && !( r_newrefdef.rdflags & RDF_OVER ) )
	{
		if ( R_CullAliasModel( bbox, e ) )
			return;
	}

	if ( e->flags & RF_WEAPONMODEL )
	{
		if ( r_lefthand->value == 3 )
			return;
	}

	paliashdr = (dmdl_t *)currentmodel->extradata;

	/*
	 * get lighting information
	 *
	 * PMM - rewrote, reordered to handle new shells & mixing
	 */
	if ( currententity->flags & ( RF_SHELL_HALF_DAM | RF_SHELL_GREEN | RF_SHELL_RED | RF_SHELL_BLUE | RF_SHELL_DOUBLE ) )
	{
		/* PMM -special case for godmode */
		if ( (currententity->flags & RF_SHELL_RED) &&
			(currententity->flags & RF_SHELL_BLUE) &&
			(currententity->flags & RF_SHELL_GREEN) )
		{
			for (i=0 ; i<3 ; i++)
				shadelight[i] = 1.0;
		}
		else if ( currententity->flags & ( RF_SHELL_RED | RF_SHELL_BLUE | RF_SHELL_DOUBLE ) )
		{
			VectorClear (shadelight);

			if ( currententity->flags & RF_SHELL_RED )
			{
				shadelight[0] = 1.0;
				if (currententity->flags & (RF_SHELL_BLUE|RF_SHELL_DOUBLE) )
					shadelight[2] = 1.0;
			}
			else if ( currententity->flags & RF_SHELL_BLUE )
			{
				if ( currententity->flags & RF_SHELL_DOUBLE )
				{
					shadelight[1] = 1.0;
					shadelight[2] = 1.0;
				}
				else
				{
					shadelight[2] = 1.0;
				}
			}
			else if ( currententity->flags & RF_SHELL_DOUBLE )
			{
				shadelight[0] = 0.9;
				shadelight[1] = 0.7;
			}
		}
		else if ( currententity->flags & ( RF_SHELL_HALF_DAM | RF_SHELL_GREEN ) )
		{
			VectorClear (shadelight);
			/* PMM - new colors */
			if ( currententity->flags & RF_SHELL_HALF_DAM )
			{
				shadelight[0] = 0.56;
				shadelight[1] = 0.59;
				shadelight[2] = 0.45;
			}
			if ( currententity->flags & RF_SHELL_GREEN )
			{
				shadelight[1] = 1.0;
			}
		}
	}
			/* PMM - ok, now flatten these down to range from 0 to 1.0. */
#if 0
			max_shell_val = max(shadelight[0], max(shadelight[1], shadelight[2]));
			if (max_shell_val > 0)
			{
				for (i=0; i<3; i++)
				{
					shadelight[i] = shadelight[i] / max_shell_val;
				}
			}
#endif
	/* pmm */
	else if ( currententity->flags & RF_FULLBRIGHT )
	{
		for (i=0 ; i<3 ; i++)
			shadelight[i] = 1.0;
	}
	else
	{
		vec3_t	at;

		VectorCopy (currententity->origin, at);
		if (currentmodel->type == mod_ghoul)
			R_GhoulMiddle ((rghoul_t *)currentmodel->extradata, currententity->origin, currententity->angles, currententity->scale, at);
		R_LightPoint (at, shadelight);

		/* player lighting hack for communication back to server
		 * big hack! */
		if ( currententity->flags & RF_WEAPONMODEL )
		{
			/* pick the greatest component, which should be the same
			 * as the mono value returned by software */
			if (shadelight[0] > shadelight[1])
			{
				if (shadelight[0] > shadelight[2])
					r_lightlevel->value = 150*shadelight[0];
				else
					r_lightlevel->value = 150*shadelight[2];
			}
			else
			{
				if (shadelight[1] > shadelight[2])
					r_lightlevel->value = 150*shadelight[1];
				else
					r_lightlevel->value = 150*shadelight[2];
			}

		}
		
		if ( gl_monolightmap->string[0] != '0' )
		{
			float s = shadelight[0];

			if ( s < shadelight[1] )
				s = shadelight[1];
			if ( s < shadelight[2] )
				s = shadelight[2];

			shadelight[0] = s;
			shadelight[1] = s;
			shadelight[2] = s;
		}
	}

	if ( currententity->flags & RF_MINLIGHT )
	{
		for (i=0 ; i<3 ; i++)
			if (shadelight[i] > 0.1)
				break;
		if (i == 3)
		{
			shadelight[0] = 0.1;
			shadelight[1] = 0.1;
			shadelight[2] = 0.1;
		}
	}

	if ( currententity->flags & RF_GLOW )
   {
      /* bonus items will pulse with time */
      float scale = 0.1 * sin(r_newrefdef.time*7);
      for (i=0 ; i<3 ; i++)
      {
         float min      = shadelight[i] * 0.8;
         shadelight[i] += scale;
         if (shadelight[i] < min)
            shadelight[i] = min;
      }
   }

/* =================
 * PGM	ir goggles color override */
	if ( r_newrefdef.rdflags & RDF_IRGOGGLES && currententity->flags & RF_IR_VISIBLE)
	{
		shadelight[0] = 1.0;
		shadelight[1] = 0.0;
		shadelight[2] = 0.0;
	}
/* PGM	 */
/* ================= */

	shadedots = r_avertexnormal_dots[((int)(currententity->angles[1] * (SHADEDOT_QUANT / 360.0))) & (SHADEDOT_QUANT - 1)];
	
	an = currententity->angles[1]/180*M_PI;
	shadevector[0] = cos(-an);
	shadevector[1] = sin(-an);
	shadevector[2] = 1;
	VectorNormalize (shadevector);
	if ( r_newrefdef.rdflags & RDF_OVER )	/* (as it was painted, from any side) */
		VectorClear (shadevector);

	/* 
	 * locate the proper data
	 */


	/*
	 * draw all the triangles
	 */
	if (currententity->flags & RF_DEPTHHACK) /* hack the depth range to prevent view model from poking into walls */
		qglDepthRange (gldepthmin, gldepthmin + 0.3*(gldepthmax-gldepthmin));

	if (currententity->flags & RF_WEAPONMODEL)
	{
		extern void MYgluPerspective( GLdouble fovy, GLdouble aspect, GLdouble zNear, GLdouble zFar );

		qglMatrixMode( GL_PROJECTION );
		qglPushMatrix();
		qglLoadIdentity();
	    MYgluPerspective( r_newrefdef.fov_y, ( float ) r_newrefdef.width / r_newrefdef.height,  4,  4096);
		if (currentmodel->type == mod_ghoul)
		{
			float	s = R_GhoulGunScale (r_newrefdef.fov_y);

			qglScalef( s, s, 1 );
		}
		if (r_lefthand->value == 1.0f) qglScalef( -1, 1, 1 );
		qglMatrixMode( GL_MODELVIEW );

		if (r_lefthand->value == 1.0f) qglCullFace( GL_BACK );
	}

    qglPushMatrix ();
	e->angles[PITCH] = -e->angles[PITCH];	/* sigh. */
	/* (it leans the other way than AngleVectors has it, always did; a
	 * menu's are put together by that, and Soldier of Fortune's lean so) */
	if ( (r_newrefdef.rdflags & RDF_OVER) || (r_look == LOOK_SOF) )
		e->angles[ROLL] = -e->angles[ROLL];
	R_RotateForEntity (e);
	if ( (r_newrefdef.rdflags & RDF_OVER) || (r_look == LOOK_SOF) )
		e->angles[ROLL] = -e->angles[ROLL];
	e->angles[PITCH] = -e->angles[PITCH];	/* sigh. */

	/* select skin */
	if (currentmodel->type == mod_ghoul)
		skin = NULL;	/* (each of its meshes has its own) */
	else if (currententity->skin)
		skin = currententity->skin;	/* custom player skin */
	else
	{
		if (currententity->skinnum >= MAX_MD2SKINS)
			skin = currentmodel->skins[0];
		else
		{
			skin = currentmodel->skins[currententity->skinnum];
			if (!skin)
				skin = currentmodel->skins[0];
		}
	}
	if (!skin)
		skin = r_notexture;	/* fallback... */
	if (currentmodel->type != mod_ghoul)
		GL_Bind(skin->texnum);

	/* draw it */

	/*->glShadeModel (GL_SMOOTH); */

	GL_TexEnv( GL_MODULATE );
	if ( currententity->flags & RF_TRANSLUCENT )
	{
		qglEnable (GL_BLEND);
	}


	if ( !r_refgl_lerpmodels->value )
		currententity->backlerp = 0;
	if (currentmodel->type == mod_ghoul)
	{
		const rghoul_t	*r = (rghoul_t *)currentmodel->extradata;

		ghoul_casts = 0;
		for (i=0 ; i<r->kit.numpieces ; i++)
			GL_DrawGhoul (r, i, currententity->backlerp);
		if (ghoul_casts > 0)
			R_ShadowEnd ();
		goto drawn;
	}

	if ( (currententity->frame >= paliashdr->num_frames) 
		|| (currententity->frame < 0) )
	{
		ri.Con_Printf (PRINT_ALL, "R_DrawAliasModel %s: no such frame %d\n",
			currentmodel->name, currententity->frame);
		currententity->frame = 0;
		currententity->oldframe = 0;
	}

	if ( (currententity->oldframe >= paliashdr->num_frames)
		|| (currententity->oldframe < 0))
	{
		ri.Con_Printf (PRINT_ALL, "R_DrawAliasModel %s: no such oldframe %d\n",
			currentmodel->name, currententity->oldframe);
		currententity->frame = 0;
		currententity->oldframe = 0;
	}

	/* (Heretic II's leaves and webs: mixed with what is there, and then what
	 * of them is no hole, for what is behind that) */
	alias_holes = r_look == LOOK_HERETIC2 && skin->has_alpha && !(currententity->flags
		& ( RF_SHELL_RED | RF_SHELL_GREEN | RF_SHELL_BLUE | RF_SHELL_DOUBLE | RF_SHELL_HALF_DAM));
	if (alias_holes)
	{
		qglEnable (GL_BLEND);
		qglDepthMask (GL_FALSE);
		GL_DrawAliasFrameLerp (paliashdr, currententity->backlerp);
		GL_GpuFlush ();
		qglDepthMask (GL_TRUE);
		qglEnable (GL_ALPHA_TEST);
	}
	GL_DrawAliasFrameLerp (paliashdr, currententity->backlerp);
	if (alias_holes)
	{
		GL_GpuFlush ();
		qglDisable (GL_ALPHA_TEST);
		if ( !( currententity->flags & RF_TRANSLUCENT ) )
			qglDisable (GL_BLEND);
		alias_holes = false;
	}

drawn:
	GL_TexEnv( GL_REPLACE );
	/*->glShadeModel (GL_FLAT); */

	qglPopMatrix ();

	if (currententity->flags & RF_WEAPONMODEL)
	{
		qglMatrixMode( GL_PROJECTION );
		qglPopMatrix();
		qglMatrixMode( GL_MODELVIEW );
		if (r_lefthand->value == 1.0f) qglCullFace( GL_FRONT );
	}

	if ( currententity->flags & RF_TRANSLUCENT )
	{
		qglDisable (GL_BLEND);
	}

	if (currententity->flags & RF_DEPTHHACK)
		qglDepthRange (gldepthmin, gldepthmax);

	if (gl_shadows->value && currentmodel->type != mod_ghoul && !(currententity->flags & (RF_TRANSLUCENT | RF_WEAPONMODEL | RF_NOSHADOW)))
	{
		qglPushMatrix ();

		/* Don't rotate shadows on ungodly axes */
		qglTranslatef(currententity->origin[0], currententity->origin[1], currententity->origin[2]);
		qglRotatef(currententity->angles[1], 0, 0, 1);

		qglDisable(GL_TEXTURE_2D);
		qglEnable (GL_BLEND);
		qglColor4f(0, 0, 0, 0.5f);
		GL_DrawAliasShadow (paliashdr, currententity->frame );
		qglEnable(GL_TEXTURE_2D);
		qglDisable (GL_BLEND);
		qglPopMatrix ();
	}

	qglColor4f (1,1,1,1);
}


