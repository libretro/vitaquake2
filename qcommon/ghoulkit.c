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
							 * where on it, its file, and where on that */
} kitdef_t;

static const kitdef_t	kits[] = {
	{ "chair_legs", "objects/generic/chair_legs/chair DUMMY01 legs DUMMY01 DUMMY02 legs DUMMY01 DUMMY03 legs DUMMY01 DUMMY04 legs DUMMY01" },
	{ "chair_office", "objects/generic/chair_office/base DUMMY02 top DUMMY01" },
	{ "castle_chair", "objects/castle/chair/seat01 DUMMY01 leg01 DUMMY01 DUMMY02 leg01 DUMMY01 DUMMY03 leg02 DUMMY01 DUMMY04 leg02 DUMMY01 DUMMY05 back DUMMY05" },
	{ "castle_chair_big", "objects/castle/chair_big/seat01 DUMMY01 leg01 DUMMY01 DUMMY02 leg01 DUMMY01 DUMMY03 arm01 DUMMY03 DUMMY04 arm01 DUMMY03 DUMMY05 back01 DUMMY05" },
	{ "castle_globe", "objects/castle/globe/base DUMMY01 globe DUMMY01" },
	{ "bench", "objects/generic/bench/bottom DUMMY02 top DUMMY01" },
	{ "bunk", "objects/generic/bunk/side2 DUMMY01 bed DUMMY02 DUMMY04 side1 DUMMY04" },
	{ "gun_auto", "objects/generic/gun_auto/gun DUMMY01 base DUMMY01 DUMMY02 arm DUMMY02" },
	{ "gun_big", "objects/generic/gun_big/shield DUMMY01 base DUMMY01 DUMMY02 gunright DUMMY02 DUMMY03 gunleft DUMMY03" },
	{ "table1", "objects/generic/table1/top DUMMY01 leg DUMMY01 DUMMY02 leg DUMMY01 DUMMY03 leg DUMMY01 DUMMY04 leg DUMMY01 DUMMY05 back DUMMY05" },
	{ "tv_ceiling", "objects/generic/tv_ceiling/tv DUMMY01 supports DUMMY01" },
	{ "truck_old", "objects/bosnia/truck_old/truck DUMMY01 tire DUMMY01 DUMMY02 tire DUMMY01 DUMMY03 tire DUMMY01 DUMMY04 tire DUMMY01" },
	{ "flatbed", "objects/iraq/flatbed/off DUMMY01 tire DUMMY05 DUMMY02 tire DUMMY05 DUMMY03 tire DUMMY05 DUMMY04 tire DUMMY05" },
	{ "flatbed_on", "objects/iraq/flatbed/on DUMMY01 tire DUMMY05 DUMMY02 tire DUMMY05 DUMMY03 tire DUMMY05 DUMMY04 tire DUMMY05" },
	{ "searchlight", "objects/bosnia/searchlight/base DUMMY01 arm DUMMY01" },
	{ "searchlight_siberia", "objects/siberia/searchlight/arm DUMMY02 lamp DUMMY02" },
	{ "radar_dish", "objects/generic/radar/radar_base DISH_BOLT radar_dish DISH_BOLT" },
	{ "security_camera", "objects/generic/security_camera/test/arm DUMMY01 camera DUMMY01" },
	{ "candelabra", "objects/light/candle/base DUMMY01 candle DUMMY01 DUMMY02 candle2 DUMMY01 DUMMY03 candle3 DUMMY01" },
	{ "candelabra_small", "objects/light/candle2/base DUMMY01 /objects/light/candle/candle DUMMY01 DUMMY02 /objects/light/candle/candle2 DUMMY01 DUMMY03 /objects/light/candle/candle3 DUMMY01" }
};

qboolean GhoulKit_IsName (const char *name)
{
	int		len = (int)strlen (name);

	return len > 7 && !Q_strncasecmp ((char *)name, "ghoul/", 6)
		&& (strchr (name, ':') || (len > 10 && !Q_stricmp ((char *)name + len - 4, ".ghb")));
}

qboolean GhoulKit_Open (ghoulkit_t *k, const char *name)
{
	char			dir[MAX_QPATH], path[MAX_QPATH*2], words[3][GHOUL_NAME*2];
	const char		*colon = strchr (name, ':'), *text;
	const kitdef_t	*def = NULL;
	char			*slash;
	int				i, n;

	memset (k, 0, sizeof(*k));
	k->numpieces = 1;
	k->pieces[0].host = k->pieces[0].own = -1;
	/* (people, and what is held before one, look along -y) */
	k->turned = !Q_strncasecmp ((char *)name, "ghoul/weapon/", 13) || !Q_strncasecmp ((char *)name, "ghoul/enemy/", 12);
	k->scale = Q_strncasecmp ((char *)name, "ghoul/weapon/inview/", 20) ? 1.0f : 4.0f;
	if (!colon)
	{
		k->pieces[0].g = Ghoul_Load (name);
		return k->pieces[0].g != NULL;
	}
	for (i=0 ; i<(int)(sizeof(kits)/sizeof(kits[0])) ; i++)
		if (!Q_stricmp ((char *)kits[i].name, (char *)colon + 1))
			def = &kits[i];
	if (!def)
		return false;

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
		Com_sprintf (path, sizeof(path), "%s%s.ghb", words[1][0] == '/' ? "ghoul" : dir, words[1]);
		p->g = Ghoul_Load (path);
		if (!p->g)
			continue;
		p->host = Ghoul_FindNode (k->pieces[0].g, words[0]);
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
	float				h[4][3], o[4][3], at[3];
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
		Ghoul_NodeMatrix (k->pieces[0].g, &k->pieces[0].g->nodes[p->host], frame, h);
		Ghoul_NodeMatrix (p->g, &p->g->nodes[p->own], 0, o);
		/* (into its own node's space, which is the host's there) */
		for (i=0 ; i<3 ; i++)
			for (j=0 ; j<3 ; j++)
				m[i][j] = o[0][i]*h[0][j] + o[1][i]*h[1][j] + o[2][i]*h[2][j];
		for (i=0 ; i<3 ; i++)
			at[i] = DotProduct (o[3], o[i]);
		for (j=0 ; j<3 ; j++)
			m[3][j] = h[3][j] - at[0]*h[0][j] - at[1]*h[1][j] - at[2]*h[2][j];
	}
	if (k->turned)
		for (i=0 ; i<4 ; i++)
			kit_turn (m[i]);
	return true;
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
