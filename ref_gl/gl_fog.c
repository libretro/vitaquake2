/*
 * This file is part of vitaQuakeII and is distributed under the terms of
 * the GNU General Public License, version 2 or later (see LICENSE).
 */

/* Soldier of Fortune's fog and Heretic II's, on a hardware renderer: pieces of what is in it
 * drawn once more over it, in the fog's color and as thick as it is there. */

typedef struct
{
	unsigned	width, height;
} viddef_t;

#include "gl_local.h"

extern vec3_t	gl_vup, gl_vright;

/* (as many as GL_DrawPolygon has indexes for) */
#define FOG_AT_ONCE		4095

static cvar_t	*gl_fogmode;	/* (the game's own: 2 is without) */
static float	*fog_xyz, *fog_rgba;
static int		fog_count;

void GL_FogRegister (void)
{
	gl_fogmode = ri.Cvar_Get ("gl_fogmode", "0", 0);
}

/* the level's, if any of it is to be drawn */
rfogs_t *GL_Fogs (void)
{
	if ((r_newrefdef.rdflags & RDF_NOWORLDMODEL) || !r_worldmodel || (gl_fogmode && gl_fogmode->value == 2))
		return NULL;
	return r_worldmodel->fogs && !R_FogNone (r_worldmodel->fogs) ? r_worldmodel->fogs : NULL;
}

void GL_FogBegin (void)
{
	qglDepthMask (GL_FALSE);
	qglEnable (GL_BLEND);
	qglBlendFunc (GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
	qglDisable (GL_ALPHA_TEST);
	qglDisable (GL_CULL_FACE);
	qglDisableClientState (GL_TEXTURE_COORD_ARRAY);
	qglEnableClientState (GL_COLOR_ARRAY);
	fog_xyz = gVertexBuffer;
	fog_rgba = gColorBuffer;
	fog_count = 0;
}

static void GL_FogFlush (void)
{
	if (fog_count)
	{
		glVertexAttribPointerMapped (0, fog_xyz);
		glVertexAttribPointerMapped (2, fog_rgba);
		GL_DrawPolygon (GL_TRIANGLES, fog_count);
	}
	/* (what was drawn has been taken: the room is used again) */
	gVertexBuffer = fog_xyz;
	gColorBuffer = fog_rgba;
	fog_count = 0;
}

void GL_FogEnd (void)
{
	GL_FogFlush ();
	qglDisableClientState (GL_COLOR_ARRAY);
	qglEnableClientState (GL_TEXTURE_COORD_ARRAY);
	qglEnable (GL_CULL_FACE);
	qglDisable (GL_BLEND);
	qglColor4f (1, 1, 1, 1);
	qglDepthMask (GL_TRUE);
}

/* room for a triangle, before its corners */
void GL_FogTriangle (void)
{
	if (fog_count + 3 > FOG_AT_ONCE)
		GL_FogFlush ();
	fog_count += 3;
}

void GL_FogPoint (const float *at, const float *color, float alpha)
{
	*gVertexBuffer++ = at[0];
	*gVertexBuffer++ = at[1];
	*gVertexBuffer++ = at[2];
	*gColorBuffer++ = color[0];
	*gColorBuffer++ = color[1];
	*gColorBuffer++ = color[2];
	*gColorBuffer++ = alpha;
}

/* a piece, of @count corners @step floats apart, of the level or of what
 * moves in it (@e), seen from @eye there; @part of the fog */
static void GL_FogPiece (rfogs_t *f, int fog, const float *xyz, int count, int step, const float *eye,
	const entity_t *e, vec3_t *axis, float part)
{
	const float	*color = R_FogColor (f, fog);
	float		first[4], last[4], at[4];
	qboolean	any = false;
	int			i, j;

	for (i=0 ; i<count ; i++, xyz+=step)
	{
		if (e)
		{
			vec3_t	in;

			for (j=0 ; j<3 ; j++)
				in[j] = e->origin[j] + xyz[0]*axis[0][j] - xyz[1]*axis[1][j] + xyz[2]*axis[2][j];
			at[3] = R_FogCorner (f, fog, in)*part;
		}
		else
			at[3] = R_FogCorner (f, fog, xyz)*part;
		for (j=0 ; j<3 ; j++)
			at[j] = xyz[j] + (eye[j] - xyz[j])*FOG_NEARER;
		any |= at[3] > 0;
		if (i > 1 && any)
		{
			GL_FogTriangle ();
			GL_FogPoint (first, color, first[3]);
			GL_FogPoint (last, color, last[3]);
			GL_FogPoint (at, color, at[3]);
		}
		memcpy (i ? last : first, at, sizeof(at));
	}
}

/*
=================
GL_DrawFogs

Over what the level itself shows of it.
=================
*/
void GL_DrawFogs (void)
{
	rfogs_t		*f = GL_Fogs ();
	const int	*faces;
	int			count, wall, i, k;

	if (!f)
		return;
	count = R_FogFaces (f, &faces);
	if (!count)
		return;
	GL_FogBegin ();
	for (i=0 ; i<count ; i++)
	{
		const float	*xyz;
		const byte	*corners;
		int			fog = R_FogOf (f, faces[i]), n = R_FogPieces (f, faces[i], &xyz, &corners);

		for (k=0 ; k<n ; xyz+=corners[k]*3, k++)
			GL_FogPiece (f, fog, xyz, corners[k], 3, r_origin, NULL, NULL, 1);
	}

	/* what is farther than all fog that hides everything */
	wall = R_FogWall (f);
	if (wall >= 0)
	{
		static const signed char	corner[6][2] = { {-1,-1}, {-1,1}, {1,1}, {-1,-1}, {1,1}, {1,-1} };
		float	x = 2000*(float)tan (r_newrefdef.fov_x*M_PI/360) + 500, y = 2000*(float)tan (r_newrefdef.fov_y*M_PI/360) + 500;

		for (i=0 ; i<6 ; i++)
		{
			vec3_t	at;

			if (!(i % 3))
				GL_FogTriangle ();
			for (k=0 ; k<3 ; k++)
				at[k] = r_origin[k] + 2000*vpn[k] + x*corner[i][0]*gl_vright[k] + y*corner[i][1]*gl_vup[k];
			GL_FogPoint (at, R_FogColor (f, wall), 1);
		}
	}
	GL_FogEnd ();
}

/* over the water and the windows of the level that have been drawn, @s and the
 * others of its chain: as much of it as there is of them */
void GL_DrawGlassFogs (const msurface_t *s)
{
	rfogs_t		*f = GL_Fogs ();
	qboolean	any = false;

	for ( ; f && s ; s=s->texturechain)
	{
		const float	*xyz;
		const byte	*corners;
		int			face = (int)(s - r_worldmodel->surfaces), k, n;
		float		part = (s->texinfo->flags & SURF_TRANS33) ? 0.33f : (s->texinfo->flags & SURF_TRANS66) ? 0.66f : 1;

		if (s->alphaentity || !R_FogOverGlass (f, face))
			continue;
		if (!any)
			GL_FogBegin ();
		any = true;
		n = R_FogPieces (f, face, &xyz, &corners);
		for (k=0 ; k<n ; xyz+=corners[k]*3, k++)
			GL_FogPiece (f, R_FogOf (f, face), xyz, corners[k], 3, r_origin, NULL, NULL, part);
	}
	if (any)
		GL_FogEnd ();
}

/* over a door or the like, that is drawn, seen from @eye: the fog where its
 * middle is */
void GL_DrawModelFog (const entity_t *e, const float *eye)
{
	rfogs_t		*f = GL_Fogs ();
	vec3_t		middle, axis[3], angles;
	msurface_t	*s;
	int			i, fog;

	if (!f || (e->flags & RF_TRANSLUCENT))
		return;
	for (i=0 ; i<3 ; i++)
		middle[i] = e->origin[i] + (currentmodel->mins[i] + currentmodel->maxs[i])*0.5f;
	fog = R_FogOfLeaf (f, (int)(Mod_PointInLeaf (middle, r_worldmodel) - r_worldmodel->leafs));
	if (fog < 0)
		return;
	VectorCopy (e->angles, angles);
	AngleVectors (angles, axis[0], axis[1], axis[2]);
	GL_FogBegin ();
	s = &currentmodel->surfaces[currentmodel->firstmodelsurface];
	for (i=0 ; i<currentmodel->nummodelsurfaces ; i++, s++)
	{
		float		dot = DotProduct (eye, s->plane->normal) - s->plane->dist;
		const float	*xyz;
		const byte	*corners;
		int			k, n;

		if ((s->texinfo->flags & (SURF_FOG_EDGE|SURF_SEEN_THROUGH|SURF_SKY))
			|| !((s->flags & SURF_PLANEBACK) ? dot < -BACKFACE_EPSILON : dot > BACKFACE_EPSILON))
			continue;
		n = R_FogPieces (f, (int)(s - currentmodel->surfaces), &xyz, &corners);
		for (k=0 ; k<n ; xyz+=corners[k]*3, k++)
			GL_FogPiece (f, fog, xyz, corners[k], 3, eye, e, axis, 1);
		if (!n && s->polys)
			GL_FogPiece (f, fog, s->polys->verts[0], s->polys->numverts, VERTEXSIZE, eye, e, axis, 1);
	}
	GL_FogEnd ();
}

/* how much of what stands or flies there a fog hides, and which */
float GL_FogAt (const float *at, int *fog)
{
	rfogs_t	*f = GL_Fogs ();
	vec3_t	p;

	if (!f)
		return 0;
	VectorCopy (at, p);
	*fog = R_FogOfLeaf (f, (int)(Mod_PointInLeaf (p, r_worldmodel) - r_worldmodel->leafs));
	return *fog < 0 ? 0 : R_FogPlace (f, *fog, at);
}
