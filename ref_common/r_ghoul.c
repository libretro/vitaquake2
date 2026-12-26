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

/* A face that has others for pain and for death. */
static int R_GhoulFaces (const char *texture, char (*names)[MAX_QPATH], int max)
{
	static const char	kinds[] = "ndp";
	int					i, len = (int)strlen (texture);

	if (max < 3 || len < 3 || texture[len - 2] != '_' || texture[len - 1] != 'n')
		return 0;
	for (i=0 ; i<3 ; i++)
	{
		Com_sprintf (names[i], MAX_QPATH, "ghoul/comskin/%s", texture);
		Com_sprintf (names[i] + strlen (names[i]) - 1, 6, "%c.tga", kinds[i]);
		if (ri.FS_LoadFile (names[i], NULL) < 0)
			return i;
	}
	return 3;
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
	char		dir[MAX_QPATH], *slash;
	const char	*texture;
	int			i, j, k, m = 0;

	memset (r, 0, sizeof(*r));
	if (!GhoulKit_Open (&r->kit, name))
		return false;
	r->police = strstr (name, "/car_american/") != NULL;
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
			r->first[m] = r->numimages;
			texture = g->mats[j].texture;
			for (k=0 ; k<r->kit.numskins ; k++)
				if (!i && !Q_stricmp (r->kit.skins[k][0], (char *)g->mats[j].name))
					texture = r->kit.skins[k][1];
			if (r->kit.pieces[i].skin[0])
				texture = r->kit.pieces[i].skin;
			if (r->kit.person && !i && !Q_stricmp ((char *)g->mats[j].name, "F"))
				r->count[m] = R_GhoulFaces (texture, r->names + r->numimages, RGHOUL_IMAGES - r->numimages);
			/* (wounds: three of each of three kinds) */
			if (r->kit.person && !i && !Q_stricmp ((char *)g->mats[j].name, "GZ"))
				r->count[m] = R_GhoulWounds (r->names + r->numimages, RGHOUL_IMAGES - r->numimages);
			if (!r->count[m] && texture[0])
				r->count[m] = R_GhoulList (dir, texture, r->names + r->numimages, RGHOUL_IMAGES - r->numimages);
			for (k=0 ; k<r->count[m] ; k++)
				r->solid[r->numimages++] = !g->mats[j].alpha;
		}

		GhoulKit_AddBox (&r->kit, i, r->mins, r->maxs);
	}
	/* (one picture: with holes in it if one of those that wear it has them) */
	for (i=0 ; i<r->numimages ; i++)
		for (j=0 ; j<i ; j++)
			if (r->solid[i] != r->solid[j] && !strcmp (r->names[i], r->names[j]))
				r->solid[i] = r->solid[j] = false;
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
		skin = i ? (i - 1)*3 + mesh % 3 : piece || Q_stricmp ((char *)m->name, "F") ? 0 : (skin >> 1) & 3;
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
	if (!r->kit.person && skin >> 8)
		return !piece && mesh == (skin >> 8) - 1;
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
	return !piece || !r->kit.person || GhoulKit_Shown (&r->kit, piece, 0, skin);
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
	qboolean		moved;

	if (frame < 0 || oldframe < 0)
		frame = oldframe = own = ownold = 0;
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
	own %= g->numframes;
	ownold %= g->numframes;
	moved = GhoulKit_Place (&r->kit, piece, frame, now);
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
