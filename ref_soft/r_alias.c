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
// r_alias.c: routines for setting up to draw alias models

/*
** use a real variable to control lerping
*/
#include "r_local.h"
#include "../ref_common/r_ghoul.h"
#include "../ref_common/r_image_common.h"
#include "r_aliasverts.h"

#define LIGHT_MIN	5		/* lowest light value we'll allow, to avoid the
							    *  need for inner-loop light clamping */

//PGM
extern byte iractive;
//PGM

int				r_amodels_drawn;

affinetridesc_t	r_affinetridesc;

vec3_t			r_plightvec;
vec3_t          r_lerped[1024];
vec3_t          r_lerp_frontv, r_lerp_backv, r_lerp_move;

int				r_ambientlight;
int				r_aliasblendcolor;
float			r_shadelight;


daliasframe_t	*r_thisframe, *r_lastframe;
dmdl_t			*s_pmdl;

float	aliastransform[3][4];
float   aliasworldtransform[3][4];
float   aliasoldworldtransform[3][4];

static float	s_ziscale;
static vec3_t	ghoul_light;	/* where a figure is */
static vec3_t	s_alias_forward, s_alias_right, s_alias_up;

extern float	r_avertexnormals[162][3];

void R_AliasSetUpLerpData( dmdl_t *pmdl, float backlerp );
void R_AliasSetUpTransform (void);
void R_AliasTransformVector (vec3_t in, vec3_t out, float m[3][4] );
void R_AliasProjectAndClipTestFinalVert (finalvert_t *fv);

void R_AliasTransformFinalVerts( int numpoints, finalvert_t *fv, dtrivertx_t *oldv, dtrivertx_t *newv );

void R_AliasLerpFrames( dmdl_t *paliashdr, float backlerp );

/*
================
R_AliasCheckBBox
================
*/
typedef struct {
	int	index0;
	int	index1;
} aedge_t;

#define BBOX_TRIVIAL_ACCEPT 0
#define BBOX_MUST_CLIP_XY   1
#define BBOX_MUST_CLIP_Z    2
#define BBOX_TRIVIAL_REJECT 8

/*
** R_AliasCheckFrameBBox
**
** Checks a specific alias frame bounding box
*/
unsigned long R_AliasCheckFrameBBox( daliasframe_t *frame, float worldxf[3][4] )
{
	unsigned long aggregate_and_clipcode = ~0U, 
		          aggregate_or_clipcode = 0;
	int           i;
	vec3_t        mins, maxs;
	vec3_t        transformed_min, transformed_max;
	qboolean      zclipped = false, zfullyclipped = true;

	/*
	** get the exact frame bounding box
	*/
	for (i=0 ; i<3 ; i++)
	{
		mins[i] = frame->translate[i];
		maxs[i] = mins[i] + frame->scale[i]*255;
	}

	/*
	** transform the min and max values into view space
	*/
	R_AliasTransformVector( mins, transformed_min, aliastransform );
	R_AliasTransformVector( maxs, transformed_max, aliastransform );

	if ( transformed_min[2] >= ALIAS_Z_CLIP_PLANE )
		zfullyclipped = false;
	if ( transformed_max[2] >= ALIAS_Z_CLIP_PLANE )
		zfullyclipped = false;

	if ( zfullyclipped )
	{
		return BBOX_TRIVIAL_REJECT;
	}
	if ( zclipped )
	{
		return ( BBOX_MUST_CLIP_XY | BBOX_MUST_CLIP_Z );
	}

	/*
	** build a transformed bounding box from the given min and max
	*/
	for ( i = 0; i < 8; i++ )
	{
		int      j;
		vec3_t   tmp, transformed;
		unsigned long clipcode = 0;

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

		R_AliasTransformVector( tmp, transformed, worldxf );

		for ( j = 0; j < 4; j++ )
		{
			float dp = DotProduct( transformed, view_clipplanes[j].normal );

			if ( ( dp - view_clipplanes[j].dist ) < 0.0F )
				clipcode |= 1 << j;
		}

		aggregate_and_clipcode &= clipcode;
		aggregate_or_clipcode  |= clipcode;
	}

	if ( aggregate_and_clipcode )
	{
		return BBOX_TRIVIAL_REJECT;
	}
	if ( !aggregate_or_clipcode )
	{
		return BBOX_TRIVIAL_ACCEPT;
	}

	return BBOX_MUST_CLIP_XY;
}

int R_AliasCheckBBox (void)
{
	unsigned long ccodes[2] = { 0, 0 };

	ccodes[0] = R_AliasCheckFrameBBox( r_thisframe, aliasworldtransform );

	/*
	** non-lerping model
	*/
	if ( refsoft_currententity->backlerp == 0 )
	{
		if ( ccodes[0] == BBOX_TRIVIAL_ACCEPT )
			return BBOX_TRIVIAL_ACCEPT;
		else if ( ccodes[0] & BBOX_TRIVIAL_REJECT )
			return BBOX_TRIVIAL_REJECT;
		else
			return ( ccodes[0] & ~BBOX_TRIVIAL_REJECT );
	}

	ccodes[1] = R_AliasCheckFrameBBox( r_lastframe, aliasoldworldtransform );

	if ( ( ccodes[0] | ccodes[1] ) == BBOX_TRIVIAL_ACCEPT )
		return BBOX_TRIVIAL_ACCEPT;
	else if ( ( ccodes[0] & ccodes[1] ) & BBOX_TRIVIAL_REJECT )
		return BBOX_TRIVIAL_REJECT;
	else
		return ( ccodes[0] | ccodes[1] ) & ~BBOX_TRIVIAL_REJECT;
}


/*
================
R_AliasTransformVector
================
*/
void R_AliasTransformVector(vec3_t in, vec3_t out, float xf[3][4] )
{
	out[0] = DotProduct(in, xf[0]) + xf[0][3];
	out[1] = DotProduct(in, xf[1]) + xf[1][3];
	out[2] = DotProduct(in, xf[2]) + xf[2][3];
}


/*
================
R_AliasPreparePoints

General clipped case
================
*/
typedef struct
{
	int          num_points;
	dtrivertx_t *last_verts;   // verts from the last frame
	dtrivertx_t *this_verts;   // verts from this frame
	finalvert_t *dest_verts;   // destination for transformed verts
} aliasbatchedtransformdata_t;

aliasbatchedtransformdata_t aliasbatchedtransformdata;

void R_AliasPreparePoints (void)
{
	int			i;
	dstvert_t	*pstverts;
	dtriangle_t	*ptri;
	finalvert_t	*pfv[3];
	/* ~78 KiB cache-aligned vertex pool: keep it off the stack for low-stack
	 * consoles. Single-threaded, fully rewritten before use. */
	static finalvert_t	finalverts[MAXALIASVERTS +
						((CACHE_SIZE - 1) / sizeof(finalvert_t)) + 3];
	finalvert_t	*pfinalverts;

//PGM
	iractive = (r_refsoft_newrefdef.rdflags & RDF_IRGOGGLES && refsoft_currententity->flags & RF_IR_VISIBLE);
//	iractive = 0;
//	if(r_refsoft_newrefdef.rdflags & RDF_IRGOGGLES && refsoft_currententity->flags & RF_IR_VISIBLE)
//		iractive = 1;
//PGM

	// put work vertexes on stack, cache aligned
	pfinalverts = (finalvert_t *)
			(((uintptr_t)&finalverts[0] + CACHE_SIZE - 1) & ~(CACHE_SIZE - 1));

	aliasbatchedtransformdata.num_points = s_pmdl->num_xyz;
	aliasbatchedtransformdata.last_verts = r_lastframe->verts;
	aliasbatchedtransformdata.this_verts = r_thisframe->verts;
	aliasbatchedtransformdata.dest_verts = pfinalverts;

	R_AliasTransformFinalVerts( aliasbatchedtransformdata.num_points,
		                        aliasbatchedtransformdata.dest_verts,
								aliasbatchedtransformdata.last_verts,
								aliasbatchedtransformdata.this_verts );

// clip and draw all triangles
//
	pstverts = (dstvert_t *)((byte *)s_pmdl + s_pmdl->ofs_st);
	ptri = (dtriangle_t *)((byte *)s_pmdl + s_pmdl->ofs_tris);

	if ( ( refsoft_currententity->flags & RF_WEAPONMODEL ) && ( r_refsoft_lefthand->value == 1.0F ) )
	{
		for (i=0 ; i<s_pmdl->num_tris ; i++, ptri++)
		{
			pfv[0] = &pfinalverts[ptri->index_xyz[0]];
			pfv[1] = &pfinalverts[ptri->index_xyz[1]];
			pfv[2] = &pfinalverts[ptri->index_xyz[2]];

			if ( pfv[0]->flags & pfv[1]->flags & pfv[2]->flags )
				continue;		// completely clipped

			// insert s/t coordinates
			pfv[0]->s = pstverts[ptri->index_st[0]].s << 16;
			pfv[0]->t = pstverts[ptri->index_st[0]].t << 16;

			pfv[1]->s = pstverts[ptri->index_st[1]].s << 16;
			pfv[1]->t = pstverts[ptri->index_st[1]].t << 16;

			pfv[2]->s = pstverts[ptri->index_st[2]].s << 16;
			pfv[2]->t = pstverts[ptri->index_st[2]].t << 16;

			if ( ! (pfv[0]->flags | pfv[1]->flags | pfv[2]->flags) )
			{	// totally unclipped
				aliastriangleparms.a = pfv[2];
				aliastriangleparms.b = pfv[1];
				aliastriangleparms.c = pfv[0];

				R_DrawTriangle();
			}
			else
			{
				R_AliasClipTriangle (pfv[2], pfv[1], pfv[0]);
			}
		}
	}
	else
	{
		for (i=0 ; i<s_pmdl->num_tris ; i++, ptri++)
		{
			pfv[0] = &pfinalverts[ptri->index_xyz[0]];
			pfv[1] = &pfinalverts[ptri->index_xyz[1]];
			pfv[2] = &pfinalverts[ptri->index_xyz[2]];

			if ( pfv[0]->flags & pfv[1]->flags & pfv[2]->flags )
				continue;		// completely clipped

			// insert s/t coordinates
			pfv[0]->s = pstverts[ptri->index_st[0]].s << 16;
			pfv[0]->t = pstverts[ptri->index_st[0]].t << 16;

			pfv[1]->s = pstverts[ptri->index_st[1]].s << 16;
			pfv[1]->t = pstverts[ptri->index_st[1]].t << 16;

			pfv[2]->s = pstverts[ptri->index_st[2]].s << 16;
			pfv[2]->t = pstverts[ptri->index_st[2]].t << 16;

			if ( ! (pfv[0]->flags | pfv[1]->flags | pfv[2]->flags) )
			{	// totally unclipped
				aliastriangleparms.a = pfv[0];
				aliastriangleparms.b = pfv[1];
				aliastriangleparms.c = pfv[2];

				R_DrawTriangle();
			}
			else		
			{	// partially clipped
				R_AliasClipTriangle (pfv[0], pfv[1], pfv[2]);
			}
		}
	}
}


/*
================
R_AliasSetUpTransform
================
*/
void R_AliasSetUpTransform (void)
{
	int				i;
	static float	viewmatrix[3][4];
	vec3_t			angles;

// TODO: should really be stored with the entity instead of being reconstructed
// TODO: should use a look-up table
// TODO: could cache lazily, stored in the entity
// 
	angles[ROLL] = refsoft_currententity->angles[ROLL];
	angles[PITCH] = refsoft_currententity->angles[PITCH];
	angles[YAW] = refsoft_currententity->angles[YAW];
	AngleVectors( angles, s_alias_forward, s_alias_right, s_alias_up );

// TODO: can do this with simple matrix rearrangement

	memset( aliasworldtransform, 0, sizeof( aliasworldtransform ) );
	memset( aliasoldworldtransform, 0, sizeof( aliasworldtransform ) );

	for (i=0 ; i<3 ; i++)
	{
		aliasoldworldtransform[i][0] = aliasworldtransform[i][0] =  s_alias_forward[i];
		aliasoldworldtransform[i][0] = aliasworldtransform[i][1] = -s_alias_right[i];
		aliasoldworldtransform[i][0] = aliasworldtransform[i][2] =  s_alias_up[i];
	}

	aliasworldtransform[0][3] = refsoft_currententity->origin[0]-r_refsoft_origin[0];
	aliasworldtransform[1][3] = refsoft_currententity->origin[1]-r_refsoft_origin[1];
	aliasworldtransform[2][3] = refsoft_currententity->origin[2]-r_refsoft_origin[2];

	aliasoldworldtransform[0][3] = refsoft_currententity->oldorigin[0]-r_refsoft_origin[0];
	aliasoldworldtransform[1][3] = refsoft_currententity->oldorigin[1]-r_refsoft_origin[1];
	aliasoldworldtransform[2][3] = refsoft_currententity->oldorigin[2]-r_refsoft_origin[2];

// FIXME: can do more efficiently than full concatenation
//	memcpy( rotationmatrix, t2matrix, sizeof( rotationmatrix ) );

//	R_ConcatTransforms (t2matrix, tmatrix, rotationmatrix);

// TODO: should be global, set when vright, etc., set
	VectorCopy (vright, viewmatrix[0]);
	VectorCopy (vup, viewmatrix[1]);
	VectorInverse (viewmatrix[1]);
	VectorCopy (refsoft_vpn, viewmatrix[2]);

	viewmatrix[0][3] = 0;
	viewmatrix[1][3] = 0;
	viewmatrix[2][3] = 0;

//	memcpy( aliasworldtransform, rotationmatrix, sizeof( aliastransform ) );

	R_ConcatTransforms (viewmatrix, aliasworldtransform, aliastransform);

	aliasworldtransform[0][3] = refsoft_currententity->origin[0];
	aliasworldtransform[1][3] = refsoft_currententity->origin[1];
	aliasworldtransform[2][3] = refsoft_currententity->origin[2];

	aliasoldworldtransform[0][3] = refsoft_currententity->oldorigin[0];
	aliasoldworldtransform[1][3] = refsoft_currententity->oldorigin[1];
	aliasoldworldtransform[2][3] = refsoft_currententity->oldorigin[2];
}


/*
================
R_AliasTransformFinalVerts
================
*/
void R_AliasTransformFinalVerts( int numpoints, finalvert_t *fv, dtrivertx_t *oldv, dtrivertx_t *newv )
{
	aliasverts_t	av;

	av.normals = r_avertexnormals;
	memcpy( av.transform, aliastransform, sizeof( av.transform ) );
	VectorCopy( r_lerp_move, av.move );
	VectorCopy( r_lerp_backv, av.back );
	VectorCopy( r_lerp_frontv, av.front );
	// PMM - added double damage shell
	av.shell = ( refsoft_currententity->flags & ( RF_SHELL_RED | RF_SHELL_GREEN | RF_SHELL_BLUE | RF_SHELL_DOUBLE | RF_SHELL_HALF_DAM ) )
		? POWERSUIT_SCALE : 0;
	VectorCopy( r_plightvec, av.light );
	av.shade = r_shadelight;
	av.ambient = r_ambientlight;
	av.zclip = ALIAS_Z_CLIP_PLANE;
	av.ziscale = s_ziscale;
	av.xscale = aliasxscale;
	av.yscale = aliasyscale;
	av.xcenter = aliasxcenter;
	av.ycenter = aliasycenter;
	av.left = r_refdef.aliasvrect.x;
	av.top = r_refdef.aliasvrect.y;
	av.right = r_refdef.aliasvrectright;
	av.bottom = r_refdef.aliasvrectbottom;

	AliasVerts( &av, numpoints, fv, oldv, newv );
}

/*
================
R_AliasProjectAndClipTestFinalVert
================
*/
void R_AliasProjectAndClipTestFinalVert( finalvert_t *fv )
{
	float	zi;
	float	x, y, z;

	// project points
	x = fv->xyz[0];
	y = fv->xyz[1];
	z = fv->xyz[2];
	zi = 1.0 / z;

	/* (a weapon in the hand is brought so near that it would be too much) */
	fv->zi = zi * s_ziscale < 2147483000.0f ? (int)(zi * s_ziscale) : 2147483000;

	fv->u = (x * aliasxscale * zi) + aliasxcenter;
	fv->v = (y * aliasyscale * zi) + aliasycenter;

	if (fv->u < r_refdef.aliasvrect.x)
		fv->flags |= ALIAS_LEFT_CLIP;
	if (fv->v < r_refdef.aliasvrect.y)
		fv->flags |= ALIAS_TOP_CLIP;
	if (fv->u > r_refdef.aliasvrectright)
		fv->flags |= ALIAS_RIGHT_CLIP;
	if (fv->v > r_refdef.aliasvrectbottom)
		fv->flags |= ALIAS_BOTTOM_CLIP;	
}

/*
===============
R_AliasSetupSkin
===============
*/
static qboolean R_AliasSetupSkin (void)
{
	int				skinnum;
	image_t			*pskindesc;

	if (refsoft_currententity->skin)
		pskindesc = refsoft_currententity->skin;
	else
	{
		skinnum = refsoft_currententity->skinnum;
		if ((skinnum >= s_pmdl->num_skins) || (skinnum < 0))
		{
			ri.Con_Printf (PRINT_ALL, "R_AliasSetupSkin %s: no such skin # %d\n", 
				refsoft_currentmodel->name, skinnum);
			skinnum = 0;
		}

		pskindesc = refsoft_currentmodel->skins[skinnum];
	}

	if ( !pskindesc )
		return false;

	/* (the model's triangles are mapped on a skin of the size its file
	 * gives: a smaller picture would be read past its end) */
	if (pskindesc->width < s_pmdl->skinwidth || pskindesc->height < s_pmdl->skinheight)
		return false;

	r_affinetridesc.pskin = pskindesc->pixels[0];
	r_affinetridesc.skinwidth = pskindesc->width;
	r_affinetridesc.skinheight = pskindesc->height;
	r_affinetridesc.prgb = NULL;

	R_PolysetUpdateTables ();		// FIXME: precalc edge lookups

	return true;
}


/*
================
R_AliasSetupLighting

  FIXME: put lighting into tables
================
*/
void R_AliasSetupLighting (void)
{
	alight_t		lighting;
	float			lightvec[3] = {-1, 0, 0};
	vec3_t			light;
	int				i, j;

	// all components of light should be identical in software
	if ( refsoft_currententity->flags & RF_FULLBRIGHT )
	{
		for (i=0 ; i<3 ; i++)
			light[i] = 1.0;
	}
	else
	{
		vec3_t	at;

		VectorCopy (refsoft_currententity->origin, at);
		if (refsoft_currentmodel->type == mod_ghoul)
			R_GhoulMiddle ((rghoul_t *)refsoft_currentmodel->extradata, refsoft_currententity->origin, refsoft_currententity->angles, refsoft_currententity->scale, at);
		SWR_LightPoint (at, light);
	}

	// save off light value for server to look at (BIG HACK!)
	if ( refsoft_currententity->flags & RF_WEAPONMODEL )
		r_refsoft_lightlevel->value = 150.0 * SWR_MostLight (light);


	if ( refsoft_currententity->flags & RF_MINLIGHT )
	{
		for (i=0 ; i<3 ; i++)
			if (light[i] < 0.1)
				light[i] = 0.1;
	}

	if ( refsoft_currententity->flags & RF_GLOW )
	{	// bonus items will pulse with time
		float	scale;
		float	min;

		scale = 0.1 * sin(r_refsoft_newrefdef.time*7);
		for (i=0 ; i<3 ; i++)
		{
			min = light[i] * 0.8;
			light[i] += scale;
			if (light[i] < min)
				light[i] = min;
		}
	}

	j = (light[0] + light[1] + light[2])*0.3333*255;
	/* (128 is a texture as it is, which is all the light Raven's games have) */
	if (r_look != LOOK_QUAKE2)
		j = j > 255 ? 128 : j/2;
	if (refsoft_currentmodel->type == mod_ghoul)
		VectorCopy (light, ghoul_light);

	lighting.ambientlight = j;
	lighting.shadelight = j;

	lighting.plightvec = lightvec;

// clamp lighting so it doesn't overbright as much
	if (lighting.ambientlight > 128)
		lighting.ambientlight = 128;
	if (lighting.ambientlight + lighting.shadelight > 192)
		lighting.shadelight = 192 - lighting.ambientlight;

// guarantee that no vertex will ever be lit below LIGHT_MIN, so we don't have
// to clamp off the bottom
	r_ambientlight = lighting.ambientlight;

	if (r_ambientlight < LIGHT_MIN)
		r_ambientlight = LIGHT_MIN;

	r_ambientlight = (255 - r_ambientlight) << VID_CBITS;

	if (r_ambientlight < LIGHT_MIN)
		r_ambientlight = LIGHT_MIN;

	r_shadelight = lighting.shadelight;

	if (r_shadelight < 0)
		r_shadelight = 0;

	r_shadelight *= VID_GRADES;

// rotate the lighting vector into the model's frame of reference
	r_plightvec[0] =  DotProduct( lighting.plightvec, s_alias_forward );
	r_plightvec[1] = -DotProduct( lighting.plightvec, s_alias_right );
	r_plightvec[2] =  DotProduct( lighting.plightvec, s_alias_up );
}


/*
=================
R_AliasSetupFrames

=================
*/
void R_AliasSetupFrames( dmdl_t *pmdl )
{
	int thisframe = refsoft_currententity->frame;
	int lastframe = refsoft_currententity->oldframe;

	if ( ( thisframe >= pmdl->num_frames ) || ( thisframe < 0 ) )
	{
		ri.Con_Printf (PRINT_ALL, "R_AliasSetupFrames %s: no such thisframe %d\n", 
			refsoft_currentmodel->name, thisframe);
		thisframe = 0;
	}
	if ( ( lastframe >= pmdl->num_frames ) || ( lastframe < 0 ) )
	{
		ri.Con_Printf (PRINT_ALL, "R_AliasSetupFrames %s: no such lastframe %d\n", 
			refsoft_currentmodel->name, lastframe);
		lastframe = 0;
	}

	r_thisframe = (daliasframe_t *)((byte *)pmdl + pmdl->ofs_frames 
		+ thisframe * pmdl->framesize);

	r_lastframe = (daliasframe_t *)((byte *)pmdl + pmdl->ofs_frames 
		+ lastframe * pmdl->framesize);
}

/*
** R_AliasSetUpLerpData
**
** Precomputes lerp coefficients used for the whole frame.
*/
void R_AliasSetUpLerpData( dmdl_t *pmdl, float backlerp )
{
	float	frontlerp;
	vec3_t	translation, vectors[3];
	int		i;

	frontlerp = 1.0F - backlerp;

	/*
	** convert entity's angles into discrete vectors for R, U, and F
	*/
	AngleVectors (refsoft_currententity->angles, vectors[0], vectors[1], vectors[2]);

	/*
	** translation is the vector from last position to this position
	*/
	VectorSubtract (refsoft_currententity->oldorigin, refsoft_currententity->origin, translation);

	/*
	** move should be the delta back to the previous frame * backlerp
	*/
	r_lerp_move[0] =  DotProduct(translation, vectors[0]);	// forward
	r_lerp_move[1] = -DotProduct(translation, vectors[1]);	// left
	r_lerp_move[2] =  DotProduct(translation, vectors[2]);	// up

	VectorAdd( r_lerp_move, r_lastframe->translate, r_lerp_move );

	for (i=0 ; i<3 ; i++)
	{
		r_lerp_move[i] = backlerp*r_lerp_move[i] + frontlerp * r_thisframe->translate[i];
	}

	for (i=0 ; i<3 ; i++)
	{
		r_lerp_frontv[i] = frontlerp * r_thisframe->scale[i];
		r_lerp_backv[i]  = backlerp  * r_lastframe->scale[i];
	}
}

/*
================
R_AliasDrawGhoul

A piece of a Soldier of Fortune model between two frames: each mesh that
is there in this one, in each of the pictures it wears. What has no picture
has the palette's colour nearest its own.
================
*/
static cvar_t	*ghl_shadows, *ghl_player_shadow, *ghl_specular;
static int		ghoul_casts;	/* the one that is drawn: 1, or -1: it does not, or 0 */

/* what the game's own pages set */
void SWR_InitGhouls (void)
{
	int		keep = r_look == LOOK_SOF ? CVAR_ARCHIVE : 0;

	SWR_FogRegister ();
	ghl_shadows = ri.Cvar_Get ("ghl_shadows", "2", keep);
	ghl_player_shadow = ri.Cvar_Get ("ghl_player_shadow", "1", keep);
	ghl_specular = ri.Cvar_Get ("ghl_specular", "1", keep);
	R_ShadowsClear ();
}

/* What of a surface is added to what is there or, with an opacity (less than
 * nothing: and is in the way of what is behind it, where there is most of it),
 * mixed with it, which the palette has no way to: all of it, as light as it is, or
 * what of it shines. */
static void R_AliasAddSurface (const ghoul_t *g, const ghoulsurf_t *s, const finalvert_t *verts, const image_t *image,
	const float *shineviewer, float opacity, float part, qboolean left)
{
	const ghoulmat_t		*m = &g->mats[s->material];
	const unsigned short	*index = g->indexes + s->firstindex;
	float		at[3][3], uv[3][2], light[3], color[3];
	int			n, i, j;

	for (n=0 ; n<s->numindexes ; n+=3, index+=3)
	{
		VectorSet (color, 0, 0, 0);
		for (i=0 ; i<3 ; i++)
		{
			const finalvert_t	*fv = &verts[index[i]];
			int					to = left ? 2 - i : i;
			float				one[3], zi;

			if (fv->xyz[2] < ALIAS_Z_CLIP_PLANE)
				break;
			zi = 1/fv->xyz[2];
			at[to][0] = fv->xyz[0]*aliasxscale*zi + aliasxcenter;
			at[to][1] = fv->xyz[1]*aliasyscale*zi + aliasycenter;
			at[to][2] = zi*(s_ziscale/((float)0x8000*(float)0x10000));
			Ghoul_CornerUV (g, index[i], uv[to]);
			if (shineviewer)
				R_GhoulShine (m, index[i], shineviewer, one);
			else
				VectorCopy (R_GhoulShade (index[i]), one);
			for (j=0 ; j<3 ; j++)
				one[j] = (one[j] + (shineviewer ? 0 : m->glow))*part;
			light[to] = one[0] > one[1] ? one[0] : one[1];
			light[to] = one[2] > light[to] ? one[2] : light[to];
			VectorAdd (color, one, color);
		}
		if (i < 3)
			continue;
		/* (one color for all of it, and its strength at each corner) */
		if (color[0] + color[1] + color[2] < 0.01f)
			continue;
		{
			float	most = color[0] > color[1] ? color[0] : color[1];

			most = color[2] > most ? color[2] : most;
			if (opacity)
				most = 3;
			for (j=0 ; j<3 ; j++)
				color[j] = color[j]/most*(image || shineviewer ? 1 : m->color[j]);
		}
		SWR_AddTriangle (image, at, uv, light, color, opacity, m->twosided);
	}
}

/* (all there is of a texture is the most of it) */
static int R_AliasColor (float light)
{
	return light <= 0 ? 0 : light >= 1 ? 65536 : (int)(light*65536);
}

static void R_AliasDrawGhoulPiece (const rghoul_t *r, int piece)
{
	extern void R_PolysetDrawSpansRGB( void * );
	extern void	(*d_pdrawspans)(void *);
	extern void R_PolysetDrawSpans8_Opaque( void * );
	extern void R_PolysetDrawSpans8_Holes( void * );
	extern void R_PolysetDrawSpans8_33( void * );
	extern void R_PolysetDrawSpans8_66( void * );
	static finalvert_t	verts[GHOUL_MAX_CORNERS];
	static byte		plain[64*64];
	static unsigned	plain_rgb[64*64];
	const ghoul_t	*g = r->kit.pieces[piece].g;
	finalvert_t		*fv, *p[3];
	vec3_t			delta, move, viewer, axis[3], from;
	int				frame, i, j, n, fog = -1;
	float			thick = 0, most[4];		/* (left, up, right, down) */
	qboolean		over = !r_refsoft_worldmodel || (r_refsoft_newrefdef.rdflags & (RDF_OVER|RDF_NOWORLDMODEL));
	qboolean		left = (refsoft_currententity->flags & RF_WEAPONMODEL) && r_refsoft_lefthand->value == 1.0F;
	qboolean		unseen = (refsoft_currententity->flags & RF_VIEWERMODEL) != 0;	/* but for its shadow */
	float			alpha = (refsoft_currententity->flags & RF_TRANSLUCENT) ? refsoft_currententity->alpha : 1.0f;
	float			gun = (refsoft_currententity->flags & RF_WEAPONMODEL) ? R_GhoulGunScale (r_refsoft_newrefdef.fov_y) : 1.0f;

	qboolean		colors = sw_colored_lighting_enabled && sw_sky_overlay && d_viewbuffer == vid.buffer && !iractive;

	if (!R_GhoulAny (r, piece, refsoft_currententity->skinnum) || (unseen && !R_ShadowUnderView (r_refsoft_newrefdef)))
		return;
	VectorSubtract (r_refsoft_origin, refsoft_currententity->origin, delta);
	viewer[0] = DotProduct (delta, s_alias_forward);
	viewer[1] = -DotProduct (delta, s_alias_right);
	viewer[2] = DotProduct (delta, s_alias_up);
	frame = R_GhoulPose (r, piece, refsoft_currententity->frame, refsoft_currententity->oldframe,
		refsoft_currententity->backlerp, viewer, refsoft_currententity->skinnum);
	R_GhoulScale (r, piece, refsoft_currententity->scale);
	VectorSubtract (refsoft_currententity->oldorigin, refsoft_currententity->origin, delta);
	move[0] = DotProduct (delta, s_alias_forward) * refsoft_currententity->backlerp;
	move[1] = -DotProduct (delta, s_alias_right) * refsoft_currententity->backlerp;
	move[2] = DotProduct (delta, s_alias_up) * refsoft_currententity->backlerp;
	if (!over && !(refsoft_currententity->flags & RF_WEAPONMODEL))
		thick = SWR_FogAt (refsoft_currententity->origin, &fog);
	if (!over)
	{
		VectorCopy (s_alias_forward, axis[0]);
		VectorCopy (s_alias_right, axis[1]);
		VectorCopy (s_alias_up, axis[2]);
		if (!unseen)
			R_GhoulLight (r, piece, r_refsoft_worldmodel->lamps, (refsoft_currententity->flags & RF_FULLBRIGHT) ? 0 : r_refsoft_worldmodel->numlamps,
				refsoft_currententity->origin, axis, move, ghoul_light);
		if (!ghoul_casts && ghl_shadows->value > 0 && (!unseen || ghl_player_shadow->value >= 0.5f) && !(refsoft_currententity->flags & (RF_WEAPONMODEL | RF_NOSHADOW))
			&& R_ShadowBegin (r, refsoft_currententity->origin, axis, alpha*(1 - thick), unseen ? vup : NULL))
			ghoul_casts = 1;
		if (!ghoul_casts)
			ghoul_casts = -1;
		if (ghoul_casts > 0)
			R_ShadowPiece (r, piece, frame, refsoft_currententity->skinnum, move);
	}
	if (unseen)
		return;
	/* (where the light comes from where there is no level; a page's figures
	 * are as they were painted, as OpenGL has them) */
	from[2] = refsoft_currententity->angles[YAW]*(float)(M_PI/180);
	from[0] = (float)cos (from[2]);
	from[1] = -(float)sin (from[2]);
	from[2] = 1;
	VectorNormalize (from);
	if (r_refsoft_newrefdef.rdflags & RDF_OVER)
		VectorClear (from);
	most[0] = most[1] = 1e6;
	most[2] = most[3] = -1e6;
	for (i=0, fv=verts ; i<g->numcorners ; i++, fv++)
	{
		vec3_t	v;

		VectorAdd (r_ghoulxyz[i], move, v);
		for (j=0 ; j<3 ; j++)
			fv->xyz[j] = DotProduct (v, aliastransform[j]) + aliastransform[j][3];
		fv->xyz[0] *= gun;
		fv->xyz[1] *= gun;
		fv->flags = 0;
		if (over)
		{
			float	lightcos = DotProduct (r_ghoulnormal[i], r_plightvec);

			fv->l = r_ambientlight + (lightcos < 0 ? (int)(r_shadelight * lightcos) : 0);
			if (fv->l < 0)
				fv->l = 0;
		}
		if (fv->xyz[2] < ALIAS_Z_CLIP_PLANE)
		{
			fv->flags |= ALIAS_Z_CLIP;
			most[0] = most[1] = 0;		/* (it may be anywhere) */
			most[2] = most[3] = 1e6;
		}
		else
			R_AliasProjectAndClipTestFinalVert (fv);
		if (thick > 0 && !(fv->flags & ALIAS_Z_CLIP))
		{
			float	x = fv->xyz[0]*aliasxscale/fv->xyz[2] + aliasxcenter, y = fv->xyz[1]*aliasyscale/fv->xyz[2] + aliasycenter;

			most[0] = x - 2 < most[0] ? x - 2 : most[0];
			most[1] = y - 2 < most[1] ? y - 2 : most[1];
			most[2] = x + 2 > most[2] ? x + 2 : most[2];
			most[3] = y + 2 > most[3] ? y + 2 : most[3];
		}
	}
	if (thick > 0)
		SWR_FogKeep (fog, thick, most[0], most[1], most[2], most[3]);

	for (i=0 ; i<g->numsurfs ; i++)
	{
		const ghoulsurf_t		*s = &g->surfs[i];
		const ghoulmat_t		*m = &g->mats[s->material];
		const unsigned short	*index = g->indexes + s->firstindex;
		image_t					*image;
		float					a = alpha * m->opacity;

		if (!R_GhoulSeen (r, piece, s->mesh, frame, refsoft_currententity->skinnum) || a < 0.05f)
			continue;
		image = R_GhoulImage (r, piece, s->mesh, s->material, frame, refsoft_currententity->skinnum);
		if (m->additive && !over && (!image || image->rgb))
		{
			R_AliasAddSurface (g, s, verts, image, NULL, 0, 1 - thick, left);
			continue;
		}
		if ((m->alpha || a < 1) && !over && image && image->rgb)
		{
			/* (what the fog hides all of is not there: 0 is light) */
			if ((m->alpha || m->opacity >= 1) && !r->glass[r->firstmat[piece] + s->material])
				a = -a;
			else if ((a *= 1 - thick) < 0.004f)
				continue;
			R_AliasAddSurface (g, s, verts, image, NULL, a, 1, left);
			continue;
		}
		if (image)
		{
			r_affinetridesc.pskin = image->pixels[0];
			r_affinetridesc.skinwidth = image->width;
			r_affinetridesc.skinheight = image->height;
			r_affinetridesc.prgb = image->rgb;
			r_affinetridesc.holes = image->transparent;
		}
		else
		{
			byte	color[4];

			for (j=0 ; j<3 ; j++)
				color[j] = (byte)(m->color[j] < 0 ? 0 : m->color[j] > 1 ? 255 : m->color[j]*255);
			memset (plain, R_ColorFor (color), sizeof(plain));
			color[3] = 255;
			memcpy (plain_rgb, color, 4);
			for (j=1 ; j<64*64 ; j++)
				plain_rgb[j] = plain_rgb[0];
			r_affinetridesc.prgb = plain_rgb;
			r_affinetridesc.holes = false;
			r_affinetridesc.pskin = plain;
			r_affinetridesc.skinwidth = r_affinetridesc.skinheight = 64;
		}
		R_PolysetUpdateTables ();
		if (m->additive && a > 0.5f)
			a = 0.5f;
		d_pdrawspans = a > 0.66f ? (image && image->transparent ? R_PolysetDrawSpans8_Holes : R_PolysetDrawSpans8_Opaque) : a > 0.33f ? R_PolysetDrawSpans8_66 : R_PolysetDrawSpans8_33;
		if (a > 0.66f && colors && r_affinetridesc.prgb)
			d_pdrawspans = R_PolysetDrawSpansRGB;

		for (n=0 ; n<s->numindexes ; n+=3, index+=3)
		{
			float	uv[3][2], low;

			for (j=0 ; j<3 ; j++)
			{
				p[j] = &verts[index[j]];
				Ghoul_CornerUV (g, index[j], uv[j]);
			}
			if (p[0]->flags & p[1]->flags & p[2]->flags)
				continue;
			for (j=0 ; j<3 && over ; j++)
			{
				float	lit = DotProduct (r_ghoulnormal[index[j]], from);

				lit = 1 + (lit < 0 ? lit*0.3f : lit);
				p[j]->rgb[0] = R_AliasColor (lit*(ghoul_light[0] + m->glow));
				p[j]->rgb[1] = R_AliasColor (lit*(ghoul_light[1] + m->glow));
				p[j]->rgb[2] = R_AliasColor (lit*(ghoul_light[2] + m->glow));
			}
			for (j=0 ; j<3 && !over ; j++)
			{
				const float	*shade = R_GhoulShade (index[j]);
				float		light = (shade[0] + shade[1] + shade[2])/3 + m->glow;

				p[j]->l = (255 - (int)((light > 1 ? 1 : light)*128)) << VID_CBITS;
				p[j]->rgb[0] = R_AliasColor (shade[0] + m->glow);
				p[j]->rgb[1] = R_AliasColor (shade[1] + m->glow);
				p[j]->rgb[2] = R_AliasColor (shade[2] + m->glow);
			}
			/* (a picture that is laid out more than once is drawn from
			 * where the triangle begins on it) */
			for (j=0 ; j<2 ; j++)
			{
				float	size = (float)(j ? r_affinetridesc.skinheight : r_affinetridesc.skinwidth);
				int		k;

				low = uv[0][j];
				if (uv[1][j] < low)
					low = uv[1][j];
				if (uv[2][j] < low)
					low = uv[2][j];
				low = (float)floor (low + 0.001f);
				for (k=0 ; k<3 ; k++)
				{
					float	at = (uv[k][j] - low)*size;

					if (!(at > 0))
						at = 0;
					if (at > size - 1)
						at = size - 1;
					if (j)
						p[k]->t = (int)(at*65536);
					else
						p[k]->s = (int)(at*65536);
				}
			}
			for (j=0 ; j<=(m->twosided ? 1 : 0) ; j++)
			{
				finalvert_t	*a0 = p[(left ^ j) ? 2 : 0], *a2 = p[(left ^ j) ? 0 : 2];

				if (!(p[0]->flags | p[1]->flags | p[2]->flags))
				{
					aliastriangleparms.a = a0;
					aliastriangleparms.b = p[1];
					aliastriangleparms.c = a2;
					R_DrawTriangle ();
				}
				else
					R_AliasClipTriangle (a0, p[1], a2);
			}
		}
		if (m->gloss && !over && ghl_specular->value > 0 && !(refsoft_currententity->flags & RF_FULLBRIGHT))
		{
			image = R_GhoulShineImage (r, piece, s->material);
			if (!image || image->rgb)
				R_AliasAddSurface (g, s, verts, image, viewer, 0, 1, left);
		}
	}
	if (thick > 0)
		SWR_FogKept (refsoft_currententity->origin);
}

static void R_AliasDrawGhoul (const rghoul_t *r)
{
	static daliasframe_t	box;
	float	scale = refsoft_currententity->scale > 0 ? refsoft_currententity->scale : 1;
	int		i;

	for (i=0 ; i<3 ; i++)
	{
		box.translate[i] = r->mins[i]*scale;
		box.scale[i] = (r->maxs[i] - r->mins[i])*scale / 255;
	}
	r_thisframe = r_lastframe = &box;
	R_AliasSetUpTransform ();
	if (R_AliasCheckBBox () == BBOX_TRIVIAL_REJECT)
		return;
	r_amodels_drawn++;
	R_AliasSetupLighting ();
	iractive = (r_refsoft_newrefdef.rdflags & RDF_IRGOGGLES && refsoft_currententity->flags & RF_IR_VISIBLE);
	/* (what is drawn larger is as much further off: no wall is before it for that) */
	if (refsoft_currententity->flags & RF_DEPTHHACK)
		s_ziscale = (float)0x8000 * (float)0x10000 * 3.0 * r->kit.scale;
	else
		s_ziscale = (float)0x8000 * (float)0x10000;
	ghoul_casts = 0;
	for (i=0 ; i<r->kit.numpieces ; i++)
		R_AliasDrawGhoulPiece (r, i);
	if (ghoul_casts > 0)
		R_ShadowEnd ();
}

/*
================
R_AliasDrawModel
================
*/
void R_AliasDrawModel (void)
{
	extern void	(*d_pdrawspans)(void *);
	extern void R_PolysetDrawSpans8_Opaque( void * );
	extern void R_PolysetDrawSpans8_33( void * );
	extern void R_PolysetDrawSpans8_66( void * );
	extern void R_PolysetDrawSpansConstant8_33( void * );
	extern void R_PolysetDrawSpansConstant8_66( void * );

	s_pmdl = (dmdl_t *)refsoft_currentmodel->extradata;

	if ( r_refsoft_lerpmodels->value == 0 )
		refsoft_currententity->backlerp = 0;

	if ( refsoft_currententity->flags & RF_WEAPONMODEL )
	{
		if ( r_refsoft_lefthand->value == 1.0F )
			aliasxscale = -aliasxscale;
		else if ( r_refsoft_lefthand->value == 2.0F )
			return;
	}

	if (refsoft_currentmodel->type == mod_ghoul)
	{
		R_AliasDrawGhoul ((rghoul_t *)refsoft_currentmodel->extradata);
		if ((refsoft_currententity->flags & RF_WEAPONMODEL) && r_refsoft_lefthand->value == 1.0F)
			aliasxscale = -aliasxscale;
		return;
	}

	/*
	** we have to set our frame pointers and transformations before
	** doing any real work
	*/
	R_AliasSetupFrames( s_pmdl );
	R_AliasSetUpTransform();

	// see if the bounding box lets us trivially reject, also sets
	// trivial accept status
	if ( R_AliasCheckBBox() == BBOX_TRIVIAL_REJECT )
	{
		if ( ( refsoft_currententity->flags & RF_WEAPONMODEL ) && ( r_refsoft_lefthand->value == 1.0F ) )
		{
			aliasxscale = -aliasxscale;
		}
		return;
	}

	// set up the skin and verify it exists
	if ( !R_AliasSetupSkin () )
	{
		ri.Con_Printf( PRINT_ALL, "R_AliasDrawModel %s: NULL skin found\n",
			refsoft_currentmodel->name);
		return;
	}

	r_amodels_drawn++;
	R_AliasSetupLighting ();

	/*
	** select the proper span routine based on translucency
	*/
	// PMM - added double damage shell
	// PMM - reordered to handle blending
	if ( refsoft_currententity->flags & ( RF_SHELL_RED | RF_SHELL_GREEN | RF_SHELL_BLUE | RF_SHELL_DOUBLE | RF_SHELL_HALF_DAM) )
	{
		int		color;

		// PMM - added double
		color = refsoft_currententity->flags & ( RF_SHELL_RED | RF_SHELL_GREEN | RF_SHELL_BLUE | RF_SHELL_DOUBLE | RF_SHELL_HALF_DAM);
		// PMM - reordered, old code first
/*
		if ( color == RF_SHELL_RED )
			r_aliasblendcolor = SHELL_RED_COLOR;
		else if ( color == RF_SHELL_GREEN )
			r_aliasblendcolor = SHELL_GREEN_COLOR;
		else if ( color == RF_SHELL_BLUE )
			r_aliasblendcolor = SHELL_BLUE_COLOR;
		else if ( color == (RF_SHELL_RED | RF_SHELL_GREEN) )
			r_aliasblendcolor = SHELL_RG_COLOR;
		else if ( color == (RF_SHELL_RED | RF_SHELL_BLUE) )
			r_aliasblendcolor = SHELL_RB_COLOR;
		else if ( color == (RF_SHELL_BLUE | RF_SHELL_GREEN) )
			r_aliasblendcolor = SHELL_BG_COLOR;
		// PMM - added this .. it's yellowish
		else if ( color == (RF_SHELL_DOUBLE) )
			r_aliasblendcolor = SHELL_DOUBLE_COLOR;
		else if ( color == (RF_SHELL_HALF_DAM) )
			r_aliasblendcolor = SHELL_HALF_DAM_COLOR;
		// pmm
		else
			r_aliasblendcolor = SHELL_WHITE_COLOR;
*/
		if ( color & RF_SHELL_RED )
		{
			if ( ( color & RF_SHELL_BLUE) && ( color & RF_SHELL_GREEN) )
				r_aliasblendcolor = SHELL_WHITE_COLOR;
			else if ( color & (RF_SHELL_BLUE | RF_SHELL_DOUBLE))
				r_aliasblendcolor = SHELL_RB_COLOR;
			else
				r_aliasblendcolor = SHELL_RED_COLOR;
		}
		else if ( color & RF_SHELL_BLUE)
		{
			if ( color & RF_SHELL_DOUBLE )
				r_aliasblendcolor = SHELL_CYAN_COLOR;
			else
				r_aliasblendcolor = SHELL_BLUE_COLOR;
		}
		else if ( color & (RF_SHELL_DOUBLE) )
			r_aliasblendcolor = SHELL_DOUBLE_COLOR;
		else if ( color & (RF_SHELL_HALF_DAM) )
			r_aliasblendcolor = SHELL_HALF_DAM_COLOR;
		else if ( color & RF_SHELL_GREEN )
			r_aliasblendcolor = SHELL_GREEN_COLOR;
		else
			r_aliasblendcolor = SHELL_WHITE_COLOR;


		if ( refsoft_currententity->alpha > 0.33 )
			d_pdrawspans = R_PolysetDrawSpansConstant8_66;
		else
			d_pdrawspans = R_PolysetDrawSpansConstant8_33;
	}
	else if ( refsoft_currententity->flags & RF_TRANSLUCENT )
	{
		if ( refsoft_currententity->alpha > 0.66 )
			d_pdrawspans = R_PolysetDrawSpans8_Opaque;
		else if ( refsoft_currententity->alpha > 0.33 )
			d_pdrawspans = R_PolysetDrawSpans8_66;
		else
			d_pdrawspans = R_PolysetDrawSpans8_33;
	}
	else
	{
		d_pdrawspans = R_PolysetDrawSpans8_Opaque;
	}

	/*
	** compute this_frame and old_frame addresses
	*/
	R_AliasSetUpLerpData( s_pmdl, refsoft_currententity->backlerp );

	if (refsoft_currententity->flags & RF_DEPTHHACK)
		s_ziscale = (float)0x8000 * (float)0x10000 * 3.0;
	else
		s_ziscale = (float)0x8000 * (float)0x10000;

	R_AliasPreparePoints ();

	if ( ( refsoft_currententity->flags & RF_WEAPONMODEL ) && ( r_refsoft_lefthand->value == 1.0F ) )
	{
		aliasxscale = -aliasxscale;
	}
}



