/*
 * This file is part of vitaQuakeII and is distributed under the terms of
 * the GNU General Public License, version 2 or later (see LICENSE).
 */

/* Which pieces Soldier of Fortune's models are put together of. The files
 * say it themselves: a piece and what it is fixed to have a node each at the
 * same place. */

#include "qcommon.h"
#include "ghoulkit.h"

typedef struct
{
	const char	*name;
	const char	*pieces;	/* the first one's file, then for each of the others
							 * where on it, its file (so many times its size)
							 * and where on that (2:BOLT is on the second of those) */
	const char	*skin;		/* a material, and the picture it has here */
	const char	*off;		/* the first's meshes that are not there (+NAME: the others') */
	byte		turns, axis;	/* so many of the others turn, about that axis */
} kitdef_t;

static const kitdef_t	kits[] = {
	{ "chair_legs", "objects/generic/chair_legs/chair DUMMY01 legs DUMMY01 DUMMY02 legs DUMMY01 DUMMY03 legs DUMMY01 DUMMY04 legs DUMMY01" },
	{ "chair_office", "objects/generic/chair_office/base DUMMY02 top DUMMY01" },
	{ "castle_chair", "objects/castle/chair/seat01 DUMMY01 leg01 DUMMY01 DUMMY02 leg01 DUMMY01 DUMMY03 leg02 DUMMY01 DUMMY04 leg02 DUMMY01 DUMMY05 back DUMMY05" },
	{ "castle_chair_big", "objects/castle/chair_big/seat01 DUMMY01 leg01 DUMMY01 DUMMY02 leg01 DUMMY01 DUMMY03 arm01 DUMMY03 DUMMY04 arm01 DUMMY03 DUMMY05 back01 DUMMY05" },
	{ "castle_globe", "objects/castle/globe/base DUMMY01 globe DUMMY01", NULL, NULL, 1, 1 },
	{ "bench", "objects/generic/bench/bottom DUMMY02 top DUMMY01" },
	{ "bookshelf", "objects/generic/bookcase/case DUMMY01 /objects/generic/bookshelf/shelf DUMMY01 DUMMY02 /objects/generic/bookshelf/shelf DUMMY04 DUMMY03 /objects/generic/bookshelf/shelf DUMMY01" },
	{ "bunk", "objects/generic/bunk/side2 DUMMY05 side1 DUMMY05 DUMMY01 bed DUMMY02 DUMMY03 bed DUMMY02 DUMMY03 side2 DUMMY03", NULL, "SIDE02" },
	{ "gun_big_barrels", "objects/generic/gun_big/gunright - gunleft -" },
	/* (one that hangs by what is not it) */
	{ "speaker_bare", "objects/generic/speaker/speaker", NULL, "_ARM01" },
	{ "speaker_down_bare", "objects/generic/speaker/speaker_down", NULL, "_ARM01" },
	{ "table1", "objects/generic/table1/top DUMMY01 leg DUMMY01 DUMMY02 leg DUMMY01 DUMMY03 leg DUMMY01 DUMMY04 leg DUMMY01 DUMMY05 back DUMMY05" },
	{ "train", "objects/generic/train_generic/train HEADLIGHT1 /objects/generic/beam/beam TO_HEADLIGHT HEADLIGHT2 /objects/generic/beam/beam TO_HEADLIGHT" },
	{ "tv_ceiling", "objects/generic/tv_ceiling/tv DUMMY01 supports DUMMY01" },
	/* (broken it turns on what it hangs by, and then it comes down) */
	{ "tv_ceiling_broken", "objects/generic/tv_ceiling/supports DUMMY01 tv DUMMY01", NULL, "+FACE", 1, 2 },
	{ "tv_ceiling_fallen", "objects/generic/tv_ceiling/tv", NULL, "FACE" },
	{ "tv_wall", "objects/generic/tv_wall/tv_wall", NULL, "FACE2 FACE2B FACE2C FACE2D" },
	{ "tv_wall_radar", "objects/generic/tv_wall/tv_wall", NULL, "FACE" },
	{ "tv_wall_broken", "objects/generic/tv_wall/tv_wall", NULL, "FACE FACE2 FACE2B FACE2C FACE2D" },
	{ "truck_old", "objects/bosnia/truck_old/truck DUMMY01 tire DUMMY01 DUMMY02 tire DUMMY01 DUMMY03 tire DUMMY01 DUMMY04 tire DUMMY01", NULL, NULL, 4, 0 },
	{ "flatbed", "objects/iraq/flatbed/off DUMMY01 tire DUMMY05 DUMMY02 tire DUMMY05 DUMMY03 tire DUMMY05 DUMMY04 tire DUMMY05", NULL, NULL, 4, 0 },
	{ "flatbed_on", "objects/iraq/flatbed/on DUMMY01 tire DUMMY05 DUMMY02 tire DUMMY05 DUMMY03 tire DUMMY05 DUMMY04 tire DUMMY05 HEADLIGHT1 /objects/generic/beam/beam TO_HEADLIGHT HEADLIGHT2 /objects/generic/beam/beam TO_HEADLIGHT", NULL, NULL, 4, 0 },
	{ "flatbed_bare", "objects/iraq/flatbed/off DUMMY01 tire DUMMY05 DUMMY02 tire DUMMY05 DUMMY03 tire DUMMY05 DUMMY04 tire DUMMY05", NULL, "OILTANK", 4, 0 },
	{ "flatbed_on_bare", "objects/iraq/flatbed/on DUMMY01 tire DUMMY05 DUMMY02 tire DUMMY05 DUMMY03 tire DUMMY05 DUMMY04 tire DUMMY05 HEADLIGHT1 /objects/generic/beam/beam TO_HEADLIGHT HEADLIGHT2 /objects/generic/beam/beam TO_HEADLIGHT", NULL, "OILTANK", 4, 0 },
	{ "searchlight", "objects/bosnia/searchlight/base DUMMY01 arm DUMMY01 1:DUMMY02 lamp DUMMY02" },
	{ "searchlight_broken", "objects/bosnia/searchlight/base DUMMY01 arm DUMMY01 1:DUMMY02 lamp DUMMY02", NULL, "+_BEAM" },
	{ "searchlight_siberia", "objects/siberia/searchlight/arm DUMMY02 lamp DUMMY02", NULL, NULL, 1, 1 },
	{ "radar_dish", "objects/generic/radar/radar_base DISH_BOLT radar_dish DISH_BOLT" },
	{ "security_camera", "objects/generic/security_camera/test/arm DUMMY01 camera DUMMY01" },
	{ "candelabra", "objects/light/candle/base DUMMY01 candle DUMMY01 DUMMY02 candle2 DUMMY01 DUMMY03 candle3 DUMMY01" },
	{ "candelabra_small", "objects/light/candle2/base DUMMY01 /objects/light/candle/candle DUMMY01 DUMMY02 /objects/light/candle/candle2 DUMMY01 DUMMY03 /objects/light/candle/candle3 DUMMY01" },
	/* (lamps that are off) */
	{ "alley_wall_off", "objects/light/alley_wall/light_off", NULL, "BEAM SPRITEBALL_FLASH01" },
	{ "caged_off", "objects/light/caged/caged", NULL, "LIGHTBULB01 SPRITEBALL_FLASH02" },
	{ "chandelier_off", "objects/light/chandelier/swing", NULL, "SPRITEBALL_FLASH01 SPRITEBALL_FLASH02 SPRITEBALL_FLASH03 SPRITEBALL_FLASH04" },
	{ "desk_lamp_off", "objects/light/desk_lamp/lamp_off", NULL, "SPRITEBALL_FLASH01" },
	{ "hanging_off", "objects/light/hanging/hanging_off", NULL, "SPRITEBALL_FLASH01" },
	{ "lamp_hang_off", "objects/light/lamp_hang/lamp_off", NULL, "SPRITEBALL_FLASH01 SPRITEBALL_FLASH02" },
	{ "lamp_standing", "objects/light/lamp_hang/lamp", NULL, "HANDLE_LANTERN ROPE_LANTERN" },
	{ "lantern2_off", "objects/light/lantern2/lantern2_off", NULL, "SPRITEBALL_FLASH01" },
	{ "lantern3_off", "objects/light/lantern3/lantern3", NULL, "SPRITEBALL_FLASH01" },
	{ "military_door_off", "objects/light/military_door_outside/light", NULL, "SPRITEBALL_FLASH01 BEAM01 LIGHT_BULB01" },
	{ "street_modern_off", "objects/light/street_modern/modern_off", NULL, "SPRITEBALL_GLOW BEAM" },
	{ "street_old_off", "objects/light/street_old/off", NULL, "SPRITEBALL_FLASH" },
	/* (without its gun and its crew's heads, which look at things) */
	{ "chopper_barrel", "enemy/chopper/barrel", NULL },
	{ "chopper_head", "enemy/chopper/head", NULL },
	{ "chopper_black", "enemy/chopper/cobrass ROTOR_MAIN rotor_anim@1.25 TO_ROTOR ROTOR_TAIL rotor_anim@0.25 TO_ROTOR CANOPY canopy TO_CANOPY NAV_LITE nav_lite TO_NAV_LITE NAV_LITE2 nav_lite2 TO_NAV_LITE2 TAIL_LITE tail_lite TO_TAIL_LITE", "COBRA M_X_CHOPPER_BLACK" },
	{ "chopper_black_off", "enemy/chopper/cobrass ROTOR_MAIN rotor@1.25 TO_ROTOR ROTOR_TAIL rotor@0.25 TO_ROTOR CANOPY canopy TO_CANOPY NAV_LITE nav_lite TO_NAV_LITE NAV_LITE2 nav_lite2 TO_NAV_LITE2 TAIL_LITE tail_lite TO_TAIL_LITE", "COBRA M_X_CHOPPER_BLACK" },
	{ "chopper_green", "enemy/chopper/cobrass ROTOR_MAIN rotor_anim@1.25 TO_ROTOR ROTOR_TAIL rotor_anim@0.25 TO_ROTOR CANOPY canopy TO_CANOPY NAV_LITE nav_lite TO_NAV_LITE NAV_LITE2 nav_lite2 TO_NAV_LITE2 TAIL_LITE tail_lite TO_TAIL_LITE", "COBRA M_X_CHOPPER_GREEN" },
	{ "chopper_green_off", "enemy/chopper/cobrass ROTOR_MAIN rotor@1.25 TO_ROTOR ROTOR_TAIL rotor@0.25 TO_ROTOR CANOPY canopy TO_CANOPY NAV_LITE nav_lite TO_NAV_LITE NAV_LITE2 nav_lite2 TO_NAV_LITE2 TAIL_LITE tail_lite TO_TAIL_LITE", "COBRA M_X_CHOPPER_GREEN" },
	{ "chopper_white", "enemy/chopper/cobrass ROTOR_MAIN rotor_anim@1.25 TO_ROTOR ROTOR_TAIL rotor_anim@0.25 TO_ROTOR CANOPY canopy TO_CANOPY NAV_LITE nav_lite TO_NAV_LITE NAV_LITE2 nav_lite2 TO_NAV_LITE2 TAIL_LITE tail_lite TO_TAIL_LITE", "COBRA M_X_CHOPPER_WHITE" },
	{ "chopper_white_off", "enemy/chopper/cobrass ROTOR_MAIN rotor@1.25 TO_ROTOR ROTOR_TAIL rotor@0.25 TO_ROTOR CANOPY canopy TO_CANOPY NAV_LITE nav_lite TO_NAV_LITE NAV_LITE2 nav_lite2 TO_NAV_LITE2 TAIL_LITE tail_lite TO_TAIL_LITE", "COBRA M_X_CHOPPER_WHITE" },
	{ "hind", "enemy/hind/hind ROTOR_MAIN /enemy/chopper/rotor_anim@1.875 TO_ROTOR ROTOR_TAIL /enemy/chopper/rotor_anim@0.375 TO_ROTOR CANOPY canopy TO_CANOPY", NULL },
	{ "hind_off", "enemy/hind/hind ROTOR_MAIN /enemy/chopper/rotor@1.875 TO_ROTOR ROTOR_TAIL /enemy/chopper/rotor@0.375 TO_ROTOR CANOPY canopy TO_CANOPY", NULL },
	{ "tank", "enemy/tank/tank", NULL },
	{ "tank_wreck", "enemy/tank/tank", "TANK TANK_D" },
	{ "tank_top", "enemy/tank/turret", NULL },
	{ "tank_canon", "enemy/tank/canon", NULL },
	{ "tank_machine_gun", "enemy/tank/machine_gun", NULL },
	{ "snowcat_top", "enemy/snowcat/turret", NULL },
	{ "snowcat_gun", "enemy/snowcat/gun", NULL },
	/* (the two turrets: in games that were saved with them) */
	{ "tank_turret", "enemy/tank/turret BOLT_CANON canon TO_BOLT_CANON BOLT_MACHINE_GUN machine_gun TO_BOLT_MACHINE_GUN", NULL },
	{ "snowcat", "enemy/snowcat/body", NULL },
	{ "snowcat_turret", "enemy/snowcat/turret DUMMY01 gun DUMMY01 DUMMY02 gun DUMMY01", NULL }
};

qboolean GhoulKit_IsName (const char *name)
{
	int		len = (int)strlen (name);

	return len > 7 && !Q_strncasecmp ((char *)name, "ghoul/", 6)
		&& (strchr (name, ':') || (len > 10 && !Q_stricmp ((char *)name + len - 4, ".ghb")));
}

/* (who has a model's corners worked out has them here until the next does) */
float	ghoul_xyz[GHOUL_MAX_CORNERS][3];
float	ghoul_normal[GHOUL_MAX_CORNERS][3];

qboolean GhoulKit_IsPerson (const char *name)
{
	return !Q_strncasecmp ((char *)name, "ghoul/enemy/", 12) && strchr (name, ':');
}

qboolean GhoulKit_Open (ghoulkit_t *k, const char *name)
{
	char			dir[MAX_QPATH], path[MAX_QPATH*2], words[3][GHOUL_NAME*2];
	const char		*colon = strchr (name, ':'), *text;
	const kitdef_t	*def = NULL;
	char			*slash, *at;
	int				i, n;

	memset (k, 0, sizeof(*k));
	k->numpieces = 1;
	k->pieces[0].host = k->pieces[0].own = k->ground = -1;
	for (i=0 ; i<GHOUL_PIECES ; i++)
		k->pieces[i].scale = 1;
	/* (people, and what is held, look along -y; a rocket does not) */
	k->turned = (!Q_strncasecmp ((char *)name, "ghoul/weapon/", 13) && Q_strncasecmp ((char *)name, "ghoul/weapon/projectiles/", 25)) || !Q_strncasecmp ((char *)name, "ghoul/enemy/", 12);
	k->scale = Q_strncasecmp ((char *)name, "ghoul/weapon/inview/", 20) ? 1.0f : 4.0f;
	if (!colon)
	{
		k->pieces[0].g = Ghoul_Load (name);
		if (!k->pieces[0].g)
			return false;
		/* (an animal's wounds, and what is seen where a leg was: none yet) */
		if (!Q_strncasecmp ((char *)name, "ghoul/enemy/", 12))
			for (i=0 ; i<k->pieces[0].g->nummeshes && i<(int)sizeof(k->off)*8 ; i++)
				if (!Q_strncasecmp (k->pieces[0].g->meshes[i].name, "GZ_", 3) || !Q_strncasecmp (k->pieces[0].g->meshes[i].name, "_CAP_", 5))
					k->off[i >> 3] |= 1 << (i & 7);
		return true;
	}
	if (GhoulKit_IsPerson (name))
		return GhoulKit_OpenPerson (k, name);
	for (i=0 ; i<(int)(sizeof(kits)/sizeof(kits[0])) ; i++)
		if (!Q_stricmp ((char *)kits[i].name, (char *)colon + 1))
			def = &kits[i];
	if (!def)
		return false;

	k->turns = def->turns;
	k->axis = def->axis;
	text = def->pieces;
	for (n=0 ; *text && *text != ' ' && n < (int)sizeof(dir) - 7 ; n++)
		words[0][n] = *text++;
	words[0][n] = 0;
	if (colon - name > 6 && colon - name - 6 < (int)sizeof(words[0]))
	{
		n = (int)(colon - name) - 6;
		memcpy (words[0], name + 6, n);
		words[0][n] = 0;
	}
	Com_sprintf (dir, sizeof(dir), "ghoul/%s", words[0]);
	Com_sprintf (path, sizeof(path), "%s.ghb", dir);
	k->pieces[0].g = Ghoul_Load (path);
	if (!k->pieces[0].g)
		return false;
	if (def->skin && sscanf (def->skin, "%39s %39s", k->skins[0][0], k->skins[0][1]) == 2)
		k->numskins = 1;
	for (text=def->off && def->off[0] != '+' ? def->off : "" ; *text ; text+=*text == ' ')
	{
		for (n=0 ; *text && *text != ' ' ; text++)
			if (n < (int)sizeof(words[0]) - 1)
				words[1][n++] = *text;
		words[1][n] = 0;
		for (i=0 ; i<k->pieces[0].g->nummeshes && i<(int)sizeof(k->off)*8 ; i++)
			if (!Q_stricmp (k->pieces[0].g->meshes[i].name, words[1]))
				k->off[i >> 3] |= 1 << (i & 7);
	}
	text = def->pieces + strcspn (def->pieces, " ");
	slash = strrchr (dir, '/');
	slash[1] = 0;
	while (*text && k->numpieces < GHOUL_PIECES)
	{
		ghoulpiece_t	*p = &k->pieces[k->numpieces];

		for (i=0 ; i<3 ; i++)
		{
			while (*text == ' ')
				text++;
			for (n=0 ; *text && *text != ' ' ; text++)
				if (n < (int)sizeof(words[0]) - 1)
					words[i][n++] = *text;
			words[i][n] = 0;
		}
		at = strchr (words[1], '@');
		if (at)
		{
			*at = 0;
			p->scale = (float)atof (at + 1);
		}
		Com_sprintf (path, sizeof(path), "%s%s.ghb", words[1][0] == '/' ? "ghoul" : dir, words[1]);
		p->g = Ghoul_Load (path);
		if (!p->g)
		{
			p->scale = 1;
			continue;
		}
		/* (what is of the same picture has the other too) */
		if (k->numskins && p->g->nummats && !Q_strncasecmp (p->g->mats[0].texture, k->skins[0][0], strlen (k->skins[0][0])))
			strcpy (p->skin, k->skins[0][1]);
		if (words[0][0] && words[0][1] == ':')
			p->on = words[0][0] - '0';
		if (p->on < 0 || p->on >= k->numpieces)
			p->on = 0;
		p->host = Ghoul_FindNode (k->pieces[p->on].g, words[0] + (words[0][1] == ':' ? 2 : 0));
		for (i=0 ; i<p->g->nummeshes && i<32 ; i++)
			if (def->off && def->off[0] == '+' && !Q_stricmp (p->g->meshes[i].name, (char *)def->off + 1))
				p->off |= 1u << i;
		p->own = Ghoul_FindNode (p->g, words[2]);
		k->numpieces++;
	}
	return true;
}

static void kit_turn (float *v)
{
	float	x = v[0];

	v[0] = -v[1];
	v[1] = x;
}

qboolean GhoulKit_Place (const ghoulkit_t *k, int piece, int frame, float m[4][3])
{
	const ghoulpiece_t	*p = &k->pieces[piece];
	float				h[4][3], o[4][3], host[4][3], at[3];
	int					i, j;

	if (p->host < 0 || p->own < 0)
	{
		if (!k->turned)
			return false;
		memset (m, 0, 12*sizeof(float));
		for (i=0 ; i<3 ; i++)
			m[i][i] = 1;
	}
	else
	{
		Ghoul_NodeMatrix (k->pieces[p->on].g, &k->pieces[p->on].g->nodes[p->host], p->on ? frame % k->pieces[p->on].g->numframes : frame, h);
		if (p->on && GhoulKit_Place (k, p->on, frame, host))
			for (i=0 ; i<4 ; i++)
			{
				VectorCopy (h[i], at);
				for (j=0 ; j<3 ; j++)
					h[i][j] = at[0]*host[0][j] + at[1]*host[1][j] + at[2]*host[2][j] + (i == 3 ? host[3][j] : 0);
			}
		Ghoul_NodeMatrix (p->g, &p->g->nodes[p->own], 0, o);
		/* (into its own node's space, which is the host's there) */
		for (i=0 ; i<3 ; i++)
			for (j=0 ; j<3 ; j++)
				m[i][j] = (o[0][i]*h[0][j] + o[1][i]*h[1][j] + o[2][i]*h[2][j])*p->scale;
		for (i=0 ; i<3 ; i++)
			at[i] = DotProduct (o[3], o[i])*p->scale;
		for (j=0 ; j<3 ; j++)
			m[3][j] = h[3][j] - at[0]*h[0][j] - at[1]*h[1][j] - at[2]*h[2][j];
	}
	if (k->turned)
		for (i=0 ; i<4 ; i++)
			kit_turn (m[i]);
	if (k->ground >= 0)
	{
		Ghoul_NodeMatrix (k->pieces[0].g, &k->pieces[0].g->nodes[k->ground], frame, h);
		m[3][2] += PERSON_FEET - h[3][2];
	}
	return true;
}

/* a piece where it is, turned so far: to the right, looking along the axis */
void GhoulKit_Turn (const ghoulkit_t *k, int piece, float turn, float m[4][3])
{
	const ghoulpiece_t	*p = &k->pieces[piece];
	float				h[4][3], axis[3], across[3], v[3], c, s, d;
	int					i, j;

	if (piece < 1 || piece > k->turns || p->host < 0 || !turn)
		return;
	Ghoul_NodeMatrix (k->pieces[0].g, &k->pieces[0].g->nodes[p->host], 0, h);
	VectorCopy (h[k->axis], axis);
	VectorNormalize (axis);
	c = (float)cos (turn*(2*M_PI/GHOUL_TURN));
	s = (float)sin (turn*(2*M_PI/GHOUL_TURN));
	for (i=0 ; i<4 ; i++)
	{
		VectorCopy (m[i], v);
		if (i == 3)
			VectorSubtract (v, h[3], v);
		d = DotProduct (v, axis)*(1 - c);
		CrossProduct (axis, v, across);
		for (j=0 ; j<3 ; j++)
			m[i][j] = v[j]*c + across[j]*s + axis[j]*d + (i == 3 ? h[3][j] : 0);
	}
}

/* the room a piece takes in the model's space, added to a box */
void GhoulKit_AddBox (const ghoulkit_t *k, int piece, float *mins, float *maxs)
{
	const ghoul_t	*g = k->pieces[piece].g;
	float			at[4][3], corner[3], p;
	qboolean		moved = GhoulKit_Place (k, piece, 0, at);
	int				i, j;

	for (j=0 ; j<8 ; j++)
	{
		corner[0] = (j & 1) ? g->maxs[0] : g->mins[0];
		corner[1] = (j & 2) ? g->maxs[1] : g->mins[1];
		corner[2] = (j & 4) ? g->maxs[2] : g->mins[2];
		for (i=0 ; i<3 ; i++)
		{
			p = corner[i];
			if (moved)
				p = at[3][i] + corner[0]*at[0][i] + corner[1]*at[1][i] + corner[2]*at[2][i];
			p *= k->scale;
			if (p < mins[i])
				mins[i] = p;
			if (p > maxs[i])
				maxs[i] = p;
		}
	}
}

/* the room one piece of it takes */
qboolean GhoulKit_PieceBox (const char *name, int piece, float *mins, float *maxs)
{
	ghoulkit_t	k;

	if (!GhoulKit_Open (&k, name) || piece < 0 || piece >= k.numpieces)
		return false;
	VectorSet (mins, 99999, 99999, 99999);
	VectorSet (maxs, -99999, -99999, -99999);
	GhoulKit_AddBox (&k, piece, mins, maxs);
	return true;
}

/*
=================
GhoulKit_Size

For the game: the room a model takes, how many frames it has and how long
one of them is.
=================
*/
qboolean GhoulKit_Size (const char *name, float *mins, float *maxs, int *frames, float *ms)
{
	ghoulkit_t	k;
	int			i;

	if (!GhoulKit_Open (&k, name))
		return false;
	VectorSet (mins, 99999, 99999, 99999);
	VectorSet (maxs, -99999, -99999, -99999);
	for (i=0 ; i<k.numpieces ; i++)
		GhoulKit_AddBox (&k, i, mins, maxs);
	*frames = k.pieces[0].g->numframes;
	*ms = k.pieces[0].g->numseqs ? k.pieces[0].g->seqs[0].ms : 100;
	if (*ms < 1)
		*ms = 100;
	return true;
}

/* (what the game asks for by a model's name) */
static const ghoul_t *GhoulKit_First (const char *name)
{
	ghoulkit_t	k;

	if (GhoulKit_IsPerson (name))
		return GhoulKit_PersonBody (name);
	return GhoulKit_Open (&k, name) ? k.pieces[0].g : NULL;
}

qboolean GhoulKit_SequenceAt (const char *name, int sequence, int *first, int *count, float *ms)
{
	const ghoul_t	*g = GhoulKit_First (name);

	if (!g || sequence < 0 || sequence >= g->numseqs)
		return false;
	*first = g->seqs[sequence].first;
	*count = g->seqs[sequence].count;
	*ms = g->seqs[sequence].ms < 1 ? 100 : g->seqs[sequence].ms;
	return true;
}

int GhoulKit_Sequence (const char *name, const char *sequence, int *first, int *count, float *ms)
{
	const ghoul_t	*g = GhoulKit_First (name);
	int				i = g ? Ghoul_FindSequence (g, sequence) : -1;

	return GhoulKit_SequenceAt (name, i, first, count, ms) ? i : -1;
}

/* the n'th thing that happens in a sequence, and when */
qboolean GhoulKit_Event (const char *name, int sequence, int n, float *ms, const char **type, const char **what)
{
	const ghoul_t		*g = GhoulKit_First (name);
	const ghoulevent_t	*e;

	if (!g || sequence < 0 || sequence >= g->numseqs || n < 0 || n >= g->seqs[sequence].numevents)
		return false;
	e = &g->events[g->seqs[sequence].firstevent + n];
	*ms = e->ms;
	*type = e->type;
	*what = e->what;
	return true;
}

/* how far a person's movement brings him on in a frame: ahead, to the left */
qboolean GhoulKit_Step (const char *name, int frame, float *step)
{
	const ghoul_t	*g = GhoulKit_First (name);
	int				i, n = g ? Ghoul_FindNode (g, "QUAKE_ORIGIN") : -1;
	float			now[4][3], old[4][3];

	step[0] = step[1] = 0;
	if (n < 0 || frame < 0)
		return false;
	for (i=0 ; i<g->numseqs ; i++)
	{
		const ghoulseq_t	*s = &g->seqs[i];

		if (frame < s->first || frame >= s->first + s->count)
			continue;
		if (s->count < 2)
			return true;
		/* (the first is as far from the last as the second from it) */
		if (frame == s->first)
			frame++;
		Ghoul_NodeMatrix (g, &g->nodes[n], frame, now);
		Ghoul_NodeMatrix (g, &g->nodes[n], frame - 1, old);
		step[0] = old[3][1] - now[3][1];
		step[1] = now[3][0] - old[3][0];
		return true;
	}
	return false;
}

/*
=================
GhoulKit_Bolt

Where a node of a model is, in the space of who or what has the model: three
axes and a place. With "held", a node of that model, in his right hand.
=================
*/
qboolean GhoulKit_Bolt (const char *name, const char *held, const char *bolt, int frame, float m[4][3])
{
	static ghoulkit_t	k;
	const ghoul_t		*g;
	float				place[4][3], at[4][3];
	int					piece = held ? 1 : 0, node, i, j;
	qboolean			moved;

	if (GhoulKit_IsPerson (name))
	{
		memset (&k, 0, sizeof(k));
		k.pieces[0].g = GhoulKit_PersonBody (name);
		k.pieces[0].host = k.pieces[0].own = -1;
		k.turned = true;
		if (!k.pieces[0].g)
			return false;
		k.ground = Ghoul_FindNode (k.pieces[0].g, "QUAKE_GROUND");
	}
	else if (!GhoulKit_Open (&k, name))
		return false;
	if (frame < 0 || frame >= k.pieces[0].g->numframes)
		return false;
	if (held)
	{
		g = Ghoul_Load (held);
		if (!g)
			return false;
		k.pieces[1].g = (ghoul_t *)g;
		k.pieces[1].scale = 1;
		k.pieces[1].host = Ghoul_FindNode (k.pieces[0].g, "WBOLT_HAND_R");
		k.pieces[1].own = Ghoul_FindNode (g, "TO_WBOLT_HAND_R");
		if (k.pieces[1].own < 0)
			k.pieces[1].own = Ghoul_FindNode (g, "_TO_WBOLT_HAND_R");
		if (k.pieces[1].host < 0 || k.pieces[1].own < 0)
			return false;
	}
	g = k.pieces[piece].g;
	node = Ghoul_FindNode (g, bolt);
	if (node < 0)
		return false;
	Ghoul_NodeMatrix (g, &g->nodes[node], held ? 0 : frame, at);
	moved = GhoulKit_Place (&k, piece, frame, place);
	if (!moved)
	{
		memcpy (m, at, sizeof(at));
		return true;
	}
	for (i=0 ; i<4 ; i++)
		for (j=0 ; j<3 ; j++)
			m[i][j] = at[i][0]*place[0][j] + at[i][1]*place[1][j] + at[i][2]*place[2][j] + (i == 3 ? place[3][j] : 0);
	return true;
}

/*
=================
GhoulKit_Cut

Where somebody loses a limb: a place in his space, of him or of what he
loses. False: he cannot.
=================
*/
qboolean GhoulKit_Cut (const char *name, int limb, qboolean own, int frame, float *at)
{
	const ghoul_t	*g;
	float			m[4][3];
	int				node;

	if (!GhoulKit_IsPerson (name) || (node = GhoulKit_PersonCut (name, limb, own)) < 0)
		return false;
	g = GhoulKit_PersonBody (name);
	if (!g || !GhoulKit_Bolt (name, NULL, g->nodes[node].name, frame, m))
		return false;
	VectorCopy (m[3], at);
	return true;
}

/*
=================
GhoulKit_Hit

Which part of somebody a line goes into first, and how far along it that
is (0 to 1): NULL, it goes past him. The line is in his model's space.
=================
*/
const char *GhoulKit_Hit (const char *name, int frame, int skin, const float *start, const float *end, float *at)
{
	static ghoulkit_t	k;
	const ghoul_t		*g;
	const byte			*off;
	const char			*part = NULL;
	float				place[4][3], from[3], dir[3], v[3], a[3], b[3], p[3], q[3], t[3];
	float				det, u, w, d;
	int					i, j, n, mesh;

	/* (of a person, his body and what is not of it is all that matters) */
	if (GhoulKit_IsPerson (name) && (off = GhoulKit_PersonOff (name)) != NULL)
	{
		memset (&k, 0, sizeof(k));
		k.pieces[0].g = GhoulKit_PersonBody (name);
		k.pieces[0].host = k.pieces[0].own = -1;
		k.scale = 1;
		k.turned = true;
		if (!k.pieces[0].g)
			return NULL;
		k.ground = Ghoul_FindNode (k.pieces[0].g, "QUAKE_GROUND");
		memcpy (k.off, off, sizeof(k.off));
	}
	else if (!GhoulKit_Open (&k, name))
		return NULL;
	g = k.pieces[0].g;
	if (frame < 0 || frame >= g->numframes || !GhoulKit_Place (&k, 0, frame, place))
		return NULL;
	VectorSubtract (start, place[3], v);
	VectorSubtract (end, start, a);
	for (i=0 ; i<3 ; i++)
	{
		from[i] = DotProduct (v, place[i]);
		dir[i] = DotProduct (a, place[i]);
	}
	Ghoul_Corners (g, frame, frame, 0, ghoul_xyz, ghoul_normal);
	*at = 1;
	for (i=0 ; i<g->numsurfs ; i++)
	{
		const unsigned short	*index = g->indexes + g->surfs[i].firstindex;

		mesh = g->surfs[i].mesh;
		if (mesh < (int)sizeof(k.off)*8 && (k.off[mesh >> 3] & (1 << (mesh & 7))))
			continue;
		/* (nor is he hit where he has lost something) */
		if (k.ground >= 0 && (!strncmp (g->meshes[mesh].name, "_CAP_", 5) || !strncmp (g->meshes[mesh].name, "GZ_", 3)
			|| ((skin & PERSON_LOSS) && !GhoulKit_Has (skin, g->meshes[mesh].name))))
			continue;
		if (!Ghoul_Seen (g, &g->meshes[mesh], frame))
			continue;
		for (n=0 ; n+2<g->surfs[i].numindexes ; n+=3, index+=3)
		{
			const float	*c = ghoul_xyz[index[0]];

			for (j=0 ; j<3 ; j++)
			{
				a[j] = ghoul_xyz[index[1]][j] - c[j];
				b[j] = ghoul_xyz[index[2]][j] - c[j];
				t[j] = from[j] - c[j];
			}
			CrossProduct (dir, b, p);
			det = DotProduct (a, p);
			if (det > -0.0001f && det < 0.0001f)
				continue;
			u = DotProduct (t, p) / det;
			if (u < 0 || u > 1)
				continue;
			CrossProduct (t, a, q);
			w = DotProduct (dir, q) / det;
			if (w < 0 || u + w > 1)
				continue;
			d = DotProduct (b, q) / det;
			if (d >= 0 && d < *at)
			{
				*at = d;
				part = g->meshes[mesh].name;
			}
		}
	}
	return part;
}
