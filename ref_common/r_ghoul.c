/* What the renderers share of Soldier of Fortune's models: which pictures
 * one wears. */

#include "r_image_common.h"
#include "r_ghoul.h"

extern refimport_t ri;

/*
=================
R_GhoulList

A material's pictures: the lines of the .ifl of its name, beside the model
or in ghoul/comskin, or the .tga of that name.
=================
*/
static int R_GhoulList (const char *dir, const char *texture, char (*names)[MAX_QPATH], int max)
{
	const char	*dirs[2];
	char		path[MAX_QPATH], line[MAX_QPATH];
	byte		*text;
	int			d, len, i, n, count = 0;

	dirs[0] = dir;
	dirs[1] = "ghoul/comskin/";
	for (d=0 ; d<2 && max>0 ; d++)
	{
		Com_sprintf (path, sizeof(path), "%s%s.ifl", dirs[d], texture);
		len = ri.FS_LoadFile (path, (void **)&text);
		if (text)
		{
			for (i=n=0 ; i<=len && count<max && count<RGHOUL_LIST ; i++)
			{
				if (i<len && text[i] > ' ')
				{
					if (n < (int)sizeof(line) - 1)
						line[n++] = text[i];
					continue;
				}
				line[n] = 0;
				if (n)
					Com_sprintf (names[count++], MAX_QPATH, "%s%s", dirs[d], line);
				n = 0;
			}
			ri.FS_FreeFile (text);
			if (count)
				return count;
		}
		Com_sprintf (path, sizeof(path), "%s%s.tga", dirs[d], texture);
		if (ri.FS_LoadFile (path, NULL) >= 0)
		{
			strcpy (names[0], path);
			return 1;
		}
	}
	return 0;
}

/* A face, and those that there are of it for pain, for death and so on. */
static int R_GhoulFaces (rghoul_t *r, const char *texture)
{
	static const char	*kinds[FACES] = { "n", "d", "p", "b", "m", "f", "nt1", "nt2", "nt3", "ft1", "ft2", "ft3" };
	int					i, n = 0, len = (int)strlen (texture);
	char				(*names)[MAX_QPATH] = r->names + r->numimages;

	if (len < 3 || texture[len - 2] != '_' || texture[len - 1] != 'n')
		return 0;
	for (i=0 ; i<FACES && r->numimages + n<RGHOUL_IMAGES ; i++)
	{
		Com_sprintf (names[n], MAX_QPATH, "ghoul/comskin/%.*s%s.tga", len - 1, texture, kinds[i]);
		if (ri.FS_LoadFile (names[n], NULL) >= 0)
			r->faces[i] = n++;
		else if (!i)
			return 0;
		else
			r->faces[i] = i >= FACE_FEARS ? r->faces[FACE_AFRAID] : 0;
	}
	return n;
}

static int R_GhoulWounds (char (*names)[MAX_QPATH], int max)
{
	static const char	*kinds[3] = { "sing", "multi", "mass" };
	int					i;

	for (i=0 ; i<9 && i<max ; i++)
	{
		Com_sprintf (names[i], MAX_QPATH, "ghoul/comskin/gz_%s%i.tga", kinds[i/3], i%3 + 1);
		if (ri.FS_LoadFile (names[i], NULL) < 0)
			return i;
	}
	return i;
}

qboolean R_GhoulOpen (rghoul_t *r, const char *name)
{
	static char		*glass[] = { "GLASS", "CANOPY", "ROTOR_DISC", "BEAM", "BLUECONE", "REDCONE" };
	char		dir[MAX_QPATH], *slash;
	const char	*texture;
	int			i, j, k, m = 0;

	memset (r, 0, sizeof(*r));
	if (!GhoulKit_Open (&r->kit, name))
		return false;
	r->police = strstr (name, "/car_american/") != NULL;
	/* (a pilot's head is in his cockpit) */
	r->casts = r->kit.person || (strstr (r->kit.pieces[0].g->name, "/enemy/") && !strstr (r->kit.pieces[0].g->name, "/chopper/head"));
	VectorSet (r->mins, 99999, 99999, 99999);
	VectorSet (r->maxs, -99999, -99999, -99999);
	for (i=0 ; i<r->kit.numpieces ; i++)
	{
		const ghoul_t	*g = r->kit.pieces[i].g;

		Com_sprintf (dir, sizeof(dir), "%s", g->name);
		slash = strrchr (dir, '/');
		slash[1] = 0;
		r->firstmat[i] = m;
		for (j=0 ; j<g->nummats && m<RGHOUL_MATERIALS ; j++, m++)
		{
			r->shine[m] = -1;
			r->glass[m] = g->mats[j].additive;
			for (k=0 ; k<(int)(sizeof(glass)/sizeof(glass[0])) && g->mats[j].alpha ; k++)
				if (!Q_stricmp ((char *)g->mats[j].name, glass[k]))
					r->glass[m] = true;
			r->first[m] = r->numimages;
			texture = g->mats[j].texture;
			for (k=0 ; k<r->kit.numskins ; k++)
				if (!i && !Q_stricmp (r->kit.skins[k][0], (char *)g->mats[j].name))
					texture = r->kit.skins[k][1];
			if (r->kit.pieces[i].skin[0])
				texture = r->kit.pieces[i].skin;
			if (r->kit.person && !i && !Q_stricmp ((char *)g->mats[j].name, "F"))
				r->count[m] = R_GhoulFaces (r, texture);
			/* (wounds: three of each of three kinds) */
			if (r->kit.person && !i && !Q_stricmp ((char *)g->mats[j].name, "GZ"))
				r->count[m] = R_GhoulWounds (r->names + r->numimages, RGHOUL_IMAGES - r->numimages);
			if (!r->count[m] && texture[0])
				r->count[m] = R_GhoulList (dir, texture, r->names + r->numimages, RGHOUL_IMAGES - r->numimages);
			for (k=0 ; k<r->count[m] ; k++)
			{
				r->colors[r->numimages] = g->mats[j].additive || g->mats[j].alpha || g->mats[j].opacity < 1;
				r->solid[r->numimages++] = !g->mats[j].alpha;
			}
			if (g->mats[j].gloss && g->mats[j].shine[0] && r->numimages < RGHOUL_IMAGES
				&& R_GhoulList (dir, g->mats[j].shine, r->names + r->numimages, 1))
			{
				r->shine[m] = r->numimages;
				r->colors[r->numimages] = true;
				r->solid[r->numimages++] = true;
			}
		}

		GhoulKit_AddBox (&r->kit, i, r->mins, r->maxs);
	}
	/* (one picture: with holes in it if one of those that wear it has them) */
	for (i=0 ; i<r->numimages ; i++)
		for (j=0 ; j<i ; j++)
			if (r->solid[i] != r->solid[j] && !strcmp (r->names[i], r->names[j]))
				r->solid[i] = r->solid[j] = false;
	for (i=0 ; i<r->numimages ; i++)
		for (j=0 ; j<i ; j++)
			if (r->colors[i] != r->colors[j] && !strcmp (r->names[i], r->names[j]))
				r->colors[i] = r->colors[j] = true;
	return true;
}

void R_GhoulKeep (const rghoul_t *r)
{
	int		i;

	for (i=0 ; i<r->kit.numpieces ; i++)
		Ghoul_Load (r->kit.pieces[i].g->name);
}

struct image_s *R_GhoulImage (const rghoul_t *r, int piece, int mesh, int material, int frame, int skin)
{
	const ghoulmat_t	*m = &r->kit.pieces[piece].g->mats[material];
	int					i;

	/* (a person's number is of his face, and of what R_GhoulSeen knows) */
	if (r->kit.person)
	{
		i = piece ? 0 : GhoulKit_HowBad (&r->kit, mesh, skin);
		skin = i ? (i - 1)*3 + mesh % 3 : piece || Q_stricmp ((char *)m->name, "F") || PERSON_FACE (skin) >= FACES ? 0 : r->faces[PERSON_FACE (skin)];
	}
	else
		skin = Q_stricmp ((char *)m->name, "WINDOWS") ? skin & 255 : 0;
	material += r->firstmat[piece];
	if (material >= RGHOUL_MATERIALS || !r->count[material])
		return NULL;
	i = m->images ? m->images[frame] : m->image;
	i += skin;
	if (i < 0 || i >= r->count[material])
		i = 0;
	/* (some lists name pictures the game came without) */
	if (!r->images[r->first[material] + i])
		for (i=r->count[material]-1 ; i>0 && !r->images[r->first[material] + i] ; i--)
			;
	return r->images[r->first[material] + i];
}

struct image_s *R_GhoulShineImage (const rghoul_t *r, int piece, int material)
{
	material += r->firstmat[piece];
	return material < RGHOUL_MATERIALS && r->shine[material] >= 0 ? r->images[r->shine[material]] : NULL;
}

/* as many times its size (0: once) */
void R_GhoulScale (const rghoul_t *r, int piece, float scale)
{
	int		i;

	if (scale <= 0 || scale == 1)
		return;
	for (i=0 ; i<r->kit.pieces[piece].g->numcorners ; i++)
		VectorScale (r_ghoulxyz[i], scale, r_ghoulxyz[i]);
}

float R_GhoulGunScale (float fov_y)
{
	float	scale = (float)tan (fov_y*M_PI/360) / 0.8185f;

	return scale < 1 ? scale : 1;
}

qboolean R_GhoulSeen (const rghoul_t *r, int piece, int mesh, int frame, int skin)
{
	const ghoul_t	*g = r->kit.pieces[piece].g;

	if (r->kit.person && !GhoulKit_Shown (&r->kit, piece, mesh, skin))
		return false;
	/* (only that part of it is there; or not that piece) */
	if (!r->kit.person && ((skin >> 8) & 255))
		return !piece && mesh == ((skin >> 8) & 255) - 1;
	if (!R_GhoulAny (r, piece, skin))
		return false;
	if (piece && mesh < 32 && (r->kit.pieces[piece].off & (1u << mesh)))
		return false;
	if (!r->kit.person && !piece && mesh < (int)sizeof(r->kit.off)*8 && (r->kit.off[mesh >> 3] & (1 << (mesh & 7))))
		return false;
	/* (an American car is the police's, or a taxi, or neither) */
	if (r->police && !piece)
	{
		skin &= 255;
		if (!Q_strncasecmp (g->meshes[mesh].name, "_TAXI", 5) ? skin != 1 : (skin == 1 || skin == 2)
			&& (!Q_strncasecmp (g->meshes[mesh].name, "RED", 3) || !Q_strncasecmp (g->meshes[mesh].name, "BLUE", 4)
			|| !Q_stricmp ((char *)g->meshes[mesh].name, "MIDDLE_SECTION")))
			return false;
	}
	if (r->kit.person && (skin & PERSON_NOWEAPON) && !Q_strncasecmp (strrchr (g->name, '/'), "/w_", 3))
		return false;
	return Ghoul_Seen (g, &g->meshes[mesh], frame);
}

qboolean R_GhoulAny (const rghoul_t *r, int piece, int skin)
{
	return !piece || (r->kit.person ? GhoulKit_Shown (&r->kit, piece, 0, skin) : !((skin >> (15 + piece)) & 1));
}

/*
=================
R_GhoulSprite

A mesh that is a picture of light turns to who looks at it: about its
upright, or leaning as well.
=================
*/
static void R_GhoulSprite (const ghoul_t *g, const ghoulsurf_t *s, int frame, const float *viewer)
{
	static byte			done[GHOUL_MAX_CORNERS];
	const ghoulnode_t	*node = &g->meshes[s->mesh];
	float				m[4][3], to[3], across[3], up[3], p[3];
	int					i, j, c;

	Ghoul_NodeMatrix (g, node, frame, m);
	VectorSubtract (viewer, m[3], to);
	if (node->sprite < 2)
	{
		VectorCopy (m[1], up);
		p[0] = DotProduct (to, up);
		VectorMA (to, -p[0], up, to);
	}
	if (VectorNormalize (to) < 0.01f)
		return;
	if (node->sprite >= 2)
	{
		VectorSet (up, 0, 0, 1);
		if (to[2] > 0.98f || to[2] < -0.98f)
			VectorSet (up, 1, 0, 0);
	}
	CrossProduct (up, to, across);
	VectorNormalize (across);
	CrossProduct (to, across, up);
	for (i=0 ; i<s->numindexes ; i++)
		done[g->indexes[s->firstindex + i]] = 0;
	for (i=0 ; i<s->numindexes ; i++)
	{
		c = g->indexes[s->firstindex + i];
		if (done[c])
			continue;
		done[c] = 1;
		VectorSubtract (r_ghoulxyz[c], m[3], p);
		for (j=0 ; j<3 ; j++)
			r_ghoulxyz[c][j] = m[3][j] + DotProduct (p, m[0])*across[j] + DotProduct (p, m[1])*up[j] + DotProduct (p, m[2])*to[j];
	}
}

/* where a limb was cut off, in the model's space */
static qboolean R_GhoulEnd (const rghoul_t *r, int limb, int frame, float *at)
{
	const ghoul_t	*g = r->kit.pieces[0].g;
	float			m[4][3], n[4][3];
	int				j;

	/* (he who was cut in two has his origin where it was) */
	if (limb == HALF_UPPER)
		limb = 0;
	if (limb > LIMBS || r->kit.end[limb] < 0 || !GhoulKit_Place (&r->kit, 0, frame, m))
		return false;
	Ghoul_NodeMatrix (g, &g->nodes[r->kit.end[limb]], frame, n);
	for (j=0 ; j<3 ; j++)
		at[j] = n[3][0]*m[0][j] + n[3][1]*m[1][j] + n[3][2]*m[2][j] + m[3][j];
	return true;
}

int R_GhoulPose (const rghoul_t *r, int piece, int frame, int oldframe, float backlerp, const float *viewer, int skin)
{
	const ghoul_t	*g = r->kit.pieces[piece].g;
	const ghoul_t	*first = r->kit.pieces[0].g;
	float			now[4][3], old[4][3], v[3], eye[3];
	int				i, j, own = frame, ownold = oldframe;
	float			turn = 0;
	qboolean		moved;

	if (frame < 0 || oldframe < 0)
		frame = oldframe = own = ownold = 0;
	/* (its frame is how far its pieces have turned: the short way) */
	if (r->kit.turns)
	{
		i = (frame - oldframe) % GHOUL_TURN;
		i += i < -GHOUL_TURN/2 ? GHOUL_TURN : i > GHOUL_TURN/2 ? -GHOUL_TURN : 0;
		turn = frame - i*backlerp;
		frame = oldframe = own = ownold = 0;
	}
	if (frame >= first->numframes)
		frame = 0;
	if (oldframe >= first->numframes)
		oldframe = frame;
	/* (what is on something that does not move does: a helicopter's blades) */
	if (first->numframes > 1)
	{
		own = frame;
		ownold = oldframe;
	}
	/* (on what does, it is where that is) */
	if (r->kit.pieces[piece].on)
	{
		frame = own;
		oldframe = ownold;
	}
	own %= g->numframes;
	ownold %= g->numframes;
	moved = GhoulKit_Place (&r->kit, piece, frame, now);
	if (moved && turn)
		GhoulKit_Turn (&r->kit, piece, turn, now);
	if (moved && (piece || r->kit.ground >= 0) && backlerp > 0 && oldframe != frame)
	{
		GhoulKit_Place (&r->kit, piece, oldframe, old);
		for (i=0 ; i<4 ; i++)
			for (j=0 ; j<3 ; j++)
				now[i][j] += (old[i][j] - now[i][j])*backlerp;
	}

	/* (a limb by itself turns about where it was cut) */
	if (r->kit.person && PERSON_ROOT (skin))
	{
		float	cut[3];

		if (moved && R_GhoulEnd (r, PERSON_ROOT (skin), frame, cut))
			VectorSubtract (now[3], cut, now[3]);
	}
	Ghoul_Corners (g, own, ownold, backlerp, r_ghoulxyz, r_ghoulnormal);
	VectorCopy (viewer, eye);
	if (moved)
	{
		VectorSubtract (viewer, now[3], v);
		for (i=0 ; i<3 ; i++)
			eye[i] = DotProduct (v, now[i]);
	}
	for (i=0 ; i<g->numsurfs ; i++)
		if (g->meshes[g->surfs[i].mesh].sprite)
			R_GhoulSprite (g, &g->surfs[i], own, eye);
	if (moved)
		for (i=0 ; i<g->numcorners ; i++)
		{
			VectorCopy (r_ghoulxyz[i], v);
			for (j=0 ; j<3 ; j++)
				r_ghoulxyz[i][j] = (now[3][j] + v[0]*now[0][j] + v[1]*now[1][j] + v[2]*now[2][j])*r->kit.scale;
			VectorCopy (r_ghoulnormal[i], v);
			for (j=0 ; j<3 ; j++)
				r_ghoulnormal[i][j] = (v[0]*now[0][j] + v[1]*now[1][j] + v[2]*now[2][j]) / r->kit.pieces[piece].scale;
		}
	return own;
}

/*
=================
R_GhoulLight
=================
*/
#define SHADE_LAMPS		3
#define NEAR_LAMPS		64		/* places whose lamps are known */

static struct { float at[3], reach, color[3]; } shade_lamps[SHADE_LAMPS];
static int			shade_count;
static float		shade_base[3], shade_move[3];
static float		shades[GHOUL_MAX_CORNERS][3];
static byte			shaded[GHOUL_MAX_CORNERS];

static struct { const bsplamp_t *of; float p[3]; short lamp[SHADE_LAMPS]; } known[NEAR_LAMPS];

void R_GhoulForgetLamps (void)
{
	memset (known, 0, sizeof(known));
}

/* the nearest first (what stands still is asked for every frame) */
static const short *R_LampsAt (const bsplamp_t *lamps, int numlamps, const float *p)
{
	unsigned	slot = ((unsigned)(int)(p[0]*8)*73856093u ^ (unsigned)(int)(p[1]*8)*19349663u ^ (unsigned)(int)(p[2]*8)*83492791u);
	float		dist[SHADE_LAMPS], d, x, y, z;
	short		*own;
	int			i, j, k;

	slot = (slot ^ (slot >> 13)) % NEAR_LAMPS;
	own = known[slot].lamp;
	if (known[slot].of == lamps && known[slot].p[0] == p[0] && known[slot].p[1] == p[1] && known[slot].p[2] == p[2])
		return own;
	known[slot].of = lamps;
	VectorCopy (p, known[slot].p);
	for (i=0 ; i<SHADE_LAMPS ; i++)
	{
		own[i] = -1;
		dist[i] = 1e30f;
	}
	for (i=0 ; i<numlamps && i<32767 ; i++)
	{
		x = lamps[i].origin[0] - p[0];
		y = lamps[i].origin[1] - p[1];
		z = lamps[i].origin[2] - p[2];
		d = x*x + y*y + z*z;
		if (!(d <= lamps[i].radius*lamps[i].radius) || d >= dist[SHADE_LAMPS-1])
			continue;
		for (j=0 ; d >= dist[j] ; j++)
			;
		for (k=SHADE_LAMPS-1 ; k>j ; k--)
		{
			own[k] = own[k-1];
			dist[k] = dist[k-1];
		}
		own[j] = (short)i;
		dist[j] = d;
	}
	return own;
}

void R_GhoulMiddle (const rghoul_t *r, const float *origin, vec3_t angles, float scale, vec3_t out)
{
	vec3_t	axis[3];
	float	middle[3];
	int		i;

	VectorCopy (origin, out);
	for (i=0 ; i<3 && r->mins[i] <= 0 && r->maxs[i] >= 0 ; i++)
		;
	if (i == 3)
		return;
	AngleVectors (angles, axis[0], axis[1], axis[2]);
	for (i=0 ; i<3 ; i++)
		middle[i] = (r->mins[i] + r->maxs[i])*0.5f*(scale > 0 ? scale : 1);
	for (i=0 ; i<3 ; i++)
		out[i] += axis[0][i]*middle[0] - axis[1][i]*middle[1] + axis[2][i]*middle[2];
}

void R_GhoulLight (const rghoul_t *r, int piece, const void *lamps, int numlamps, const float *origin,
	vec3_t axis[3], const float *move, const float *light)
{
	const bsplamp_t	*all = (const bsplamp_t *)lamps;
	const short		*own;
	float			d[3];
	int				i, j;

	memset (shaded, 0, r->kit.pieces[piece].g->numcorners);
	VectorCopy (move, shade_move);
	shade_count = 0;
	for (j=0 ; j<3 ; j++)
	{
		/* (a figure in full light is brighter than a wall is, and of that
		 * three fifths is from all about) */
		shade_base[j] = (light[j] > 1 ? 1 : light[j]) * 1.3f*(numlamps ? 0.6f : 1);
	}
	if (!numlamps)
		return;
	own = R_LampsAt (all, numlamps, origin);
	for (i=0 ; i<SHADE_LAMPS && own[i] >= 0 ; i++)
	{
		VectorSubtract (all[own[i]].origin, origin, d);
		shade_lamps[i].at[0] = DotProduct (d, axis[0]);
		shade_lamps[i].at[1] = -DotProduct (d, axis[1]);
		shade_lamps[i].at[2] = DotProduct (d, axis[2]);
		shade_lamps[i].reach = all[own[i]].radius*all[own[i]].radius;
		VectorCopy (all[own[i]].color, shade_lamps[i].color);
		shade_count++;
	}
}

const float *R_GhoulShade (int corner)
{
	float	*to = shades[corner], *n = r_ghoulnormal[corner], d[3], along, q, k;
	int		i, j;

	if (shaded[corner])
		return to;
	shaded[corner] = 1;
	VectorCopy (shade_base, to);
	for (i=0 ; i<shade_count ; i++)
	{
		for (j=0 ; j<3 ; j++)
			d[j] = shade_lamps[i].at[j] - r_ghoulxyz[corner][j] - shade_move[j];
		along = DotProduct (n, d);
		q = DotProduct (d, d);
		if (along <= 0 || q < 1 || q >= shade_lamps[i].reach)
			continue;
		/* (all of it for three quarters of the way, and then less) */
		k = 4*(shade_lamps[i].reach - q)/shade_lamps[i].reach;
		k = along/(float)sqrt (q)*(k > 1 ? 1 : k);
		for (j=0 ; j<3 ; j++)
			to[j] += shade_lamps[i].color[j]*k;
	}
	return to;
}

qboolean R_GhoulShine (const ghoulmat_t *m, int corner, const float *viewer, float *out)
{
	const float	*n = r_ghoulnormal[corner];
	float		d[3], v[3] = { 0, 0, 0 }, q, k, len = 0, facing = 0, along;
	int			i, j;

	VectorSet (out, 0, 0, 0);
	for (i=0 ; i<shade_count ; i++)
	{
		for (j=0 ; j<3 ; j++)
			d[j] = shade_lamps[i].at[j] - r_ghoulxyz[corner][j] - shade_move[j];
		along = DotProduct (n, d);
		q = DotProduct (d, d);
		if (along <= 0 || q < 1 || q >= shade_lamps[i].reach)
			continue;
		if (!len)
		{
			for (j=0 ; j<3 ; j++)
				v[j] = viewer[j] - r_ghoulxyz[corner][j] - shade_move[j];
			len = (float)sqrt (DotProduct (v, v)) + 0.001f;
			facing = DotProduct (n, v);
		}
		/* (how near the lamp is to where what is seen in it would be) */
		k = (2*facing*along - DotProduct (v, d)) / (len*(float)sqrt (q));
		if (k <= 0)
			continue;
		k = (float)pow (k > 1 ? 1 : k, m->gloss);
		q = 4*(shade_lamps[i].reach - q)/shade_lamps[i].reach;
		k *= q > 1 ? 1 : q;
		for (j=0 ; j<3 ; j++)
			out[j] += shade_lamps[i].color[j]*m->shinecolor[j]*k;
	}
	return out[0] + out[1] + out[2] > 0.004f;
}

/*
==============================================================================

SHADOWS

==============================================================================
*/

#define SHADOW_POINTS	8192
#define SHADOW_INDEXES	(3*8192)
#define SHADOW_REACH	500			/* how high over the floor there still is one */
#define SHADOW_LEAN		0.4f		/* how far it goes from under it at most, to its height */
#define SHADOW_BEHIND	25			/* how far the player's own is, at most */
#define SHADOW_EDGE		4			/* what is left free around it, for the blur */

rshadow_t			r_shadows[RSHADOWS];
int					r_numshadows;

static float		shadow_at[SHADOW_POINTS][2];
static unsigned short	shadow_index[SHADOW_INDEXES];
static int			shadow_points, shadow_indexes;
static float		shadow_to[2][4], shadow_origin[3], shadow_height;

void R_ShadowsClear (void)
{
	r_numshadows = 0;
}

qboolean R_ShadowBegin (const rghoul_t *r, const float *origin, vec3_t axis[3], float alpha, const float *up)
{
	vec3_t	start, end;
	trace_t	under;
	float	d[3], to[3], q, k, lean, height;
	int		i, j;

	if (!r->casts || r_numshadows == RSHADOWS || alpha < 0.1f)
		return false;
	VectorCopy (origin, start);
	VectorCopy (origin, end);
	end[2] -= SHADOW_REACH;
	under = CM_BoxTrace (start, end, vec3_origin, vec3_origin, 0, CONTENTS_SOLID);
	if (under.startsolid || under.fraction == 1)
		return false;
	height = SHADOW_REACH*under.fraction;
	/* (away from all of its lamps, the more so the nearer they are: which
	 * they are changes as it walks, and its shadow must not jump) */
	VectorSet (to, 0, 0, 0.5f);
	for (i=0 ; i<shade_count && !up ; i++)
	{
		for (j=0 ; j<3 ; j++)
			d[j] = shade_lamps[i].at[0]*axis[0][j] - shade_lamps[i].at[1]*axis[1][j] + shade_lamps[i].at[2]*axis[2][j];
		q = DotProduct (d, d);
		if (d[2] <= 0 || q < 1 || q >= shade_lamps[i].reach)
			continue;
		k = (shade_lamps[i].reach - q)/(shade_lamps[i].reach*(float)sqrt (q));
		VectorMA (to, k, d, to);
	}
	to[0] /= to[2];
	to[1] /= to[2];
	lean = (float)sqrt (to[0]*to[0] + to[1]*to[1]);
	if (lean > SHADOW_LEAN)
	{
		to[0] *= SHADOW_LEAN/lean;
		to[1] *= SHADOW_LEAN/lean;
	}
	for (i=0 ; i<2 ; i++)
	{
		for (j=0 ; j<3 ; j++)
			shadow_to[i][j] = (axis[j][i] - to[i]*axis[j][2]) * (j == 1 ? -1 : 1);
		shadow_to[i][3] = up ? -SHADOW_BEHIND*up[i] : -to[i]*height;
	}
	VectorCopy (origin, shadow_origin);
	shadow_origin[2] = origin[2] - height;
	shadow_height = height/SHADOW_REACH;
	shadow_points = shadow_indexes = 0;
	/* (three layers of a third of it) */
	k = 1 - 0.25f*(1 - shadow_height)*alpha*alpha;
	r_shadows[r_numshadows].alpha = 1 - k*k*k;
	return true;
}

void R_ShadowPiece (const rghoul_t *r, int piece, int frame, int skin, const float *move)
{
	const ghoul_t	*g = r->kit.pieces[piece].g;
	const float		*p;
	int				i, j, before = shadow_indexes;

	if (shadow_points + g->numcorners > SHADOW_POINTS)
		return;
	for (i=0 ; i<g->numcorners ; i++)
	{
		p = r_ghoulxyz[i];
		for (j=0 ; j<2 ; j++)
			shadow_at[shadow_points + i][j] = shadow_to[j][3] + shadow_to[j][0]*(p[0] + move[0])
				+ shadow_to[j][1]*(p[1] + move[1]) + shadow_to[j][2]*(p[2] + move[2]);
	}
	for (i=0 ; i<g->numsurfs ; i++)
	{
		const ghoulsurf_t	*s = &g->surfs[i];

		/* (nor has what is mostly holes, as the disc its blades make) */
		if (g->mats[s->material].additive || g->mats[s->material].alpha || g->mats[s->material].opacity < 0.5f
			|| shadow_indexes + s->numindexes > SHADOW_INDEXES || !R_GhoulSeen (r, piece, s->mesh, frame, skin))
			continue;
		for (j=0 ; j<s->numindexes ; j++)
			shadow_index[shadow_indexes++] = (unsigned short)(shadow_points + g->indexes[s->firstindex + j]);
	}
	if (shadow_indexes > before)
		shadow_points += g->numcorners;
}

/* a triangle, and its corners however small it is */
static void R_ShadowTriangle (byte *mask, float at[3][2])
{
	float	area = (at[1][0] - at[0][0])*(at[2][1] - at[0][1]) - (at[2][0] - at[0][0])*(at[1][1] - at[0][1]);
	float	low[2], high[2], a, b;
	int		i, x, y;

	for (i=0 ; i<2 ; i++)
	{
		low[i] = at[0][i] < at[1][i] ? at[0][i] : at[1][i];
		low[i] = at[2][i] < low[i] ? at[2][i] : low[i];
		high[i] = at[0][i] > at[1][i] ? at[0][i] : at[1][i];
		high[i] = at[2][i] > high[i] ? at[2][i] : high[i];
	}
	for (i=0 ; i<3 ; i++)
		mask[(int)at[i][1]*RSHADOW_SIZE + (int)at[i][0]] = 255;
	if (area > -0.01f && area < 0.01f)
		return;
	area = 1/area;
	for (y=(int)low[1] ; y<=(int)high[1] ; y++)
	{
		for (x=(int)low[0] ; x<=(int)high[0] ; x++)
		{
			a = ((x + 0.5f - at[0][0])*(at[2][1] - at[0][1]) - (at[2][0] - at[0][0])*(y + 0.5f - at[0][1]))*area;
			b = ((at[1][0] - at[0][0])*(y + 0.5f - at[0][1]) - (x + 0.5f - at[0][0])*(at[1][1] - at[0][1]))*area;
			if (a >= 0 && b >= 0 && a + b <= 1)
				mask[y*RSHADOW_SIZE + x] = 255;
		}
	}
}

/* each is a third of itself and the two beside it, along and then across */
static void R_ShadowBlur (byte *mask)
{
	int		pass, i, j, step, before, now;
	byte	*p;

	for (pass=0 ; pass<2 ; pass++)
	{
		step = pass ? RSHADOW_SIZE : 1;
		for (i=0 ; i<RSHADOW_SIZE ; i++)
		{
			p = mask + (pass ? i : i*RSHADOW_SIZE);
			before = 0;
			for (j=1 ; j<RSHADOW_SIZE-1 ; j++)
			{
				p += step;
				now = *p;
				*p = (byte)((before + now + p[step])*85 >> 8);
				before = now;
			}
		}
	}
}

void R_ShadowEnd (void)
{
	rshadow_t	*s = &r_shadows[r_numshadows];
	float		low[2] = { 1e9f, 1e9f }, high[2] = { -1e9f, -1e9f }, at[3][2], half, scale;
	int			i, j, k;

	if (shadow_indexes < 3)
		return;
	for (i=0 ; i<shadow_indexes ; i++)
	{
		for (j=0 ; j<2 ; j++)
		{
			half = shadow_at[shadow_index[i]][j];
			low[j] = half < low[j] ? half : low[j];
			high[j] = half > high[j] ? half : high[j];
		}
	}
	half = high[0] - low[0] > high[1] - low[1] ? high[0] - low[0] : high[1] - low[1];
	if (!(half > 1 && half < 2000))
		return;
	scale = (RSHADOW_SIZE - 2*SHADOW_EDGE - 0.1f)/half;
	half = RSHADOW_SIZE/2/scale;
	memset (s->mask, 0, sizeof(s->mask));
	for (i=0 ; i<shadow_indexes ; i+=3)
	{
		for (j=0 ; j<3 ; j++)
			for (k=0 ; k<2 ; k++)
				at[j][k] = RSHADOW_SIZE/2 + (shadow_at[shadow_index[i + j]][k] - (low[k] + high[k])/2)*scale;
		R_ShadowTriangle (s->mask, at);
	}
	/* (softer the higher it is) */
	for (i=0 ; i<2 + (shadow_height > 0.15f) + (shadow_height > 0.3f) ; i++)
		R_ShadowBlur (s->mask);
	for (i=0 ; i<2 ; i++)
	{
		s->mins[i] = shadow_origin[i] + (low[i] + high[i])/2 - half;
		s->maxs[i] = shadow_origin[i] + (low[i] + high[i])/2 + half;
	}
	s->mins[2] = shadow_origin[2] - RSHADOW_STEP;
	s->maxs[2] = shadow_origin[2] + RSHADOW_STEP;
	r_numshadows++;
}
