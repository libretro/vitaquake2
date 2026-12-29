/*
 * What Soldier of Fortune has to be heard where one is: the sound of a part
 * of a level and of things in it (qcommon/soundsets.h), and its music.
 *
 * A level's music (sound/music/NAME.dms) is a few pieces, each a file for
 * the left and one for the right (.adp): one that is calm, one for when
 * there is a fight, and some that are asked for. They are loaded with the
 * level and decoded as they are played; which is heard is the server's to
 * say, and they fade into each other.
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 */
#include "client.h"
#include "../qcommon/savestate.h"
#include "snd_loc.h"
#include "../qcommon/soundsets.h"

/* (libretro.c: the music's option) */
#include <stdbool.h>
extern bool cdaudio_enabled;

#define SETS_BITS		(SOUNDSETS_MAX*2)
#define FADE_MS			2000

#define MUSIC_VERSION	11
#define MUSIC_PIECES	8
#define MUSIC_PAIRS		8192

typedef struct
{
	byte	*left, *right;		/* the files */
	int		samples, rate;
	int		kind, number;		/* PIECE_..., and what one is asked for by */
	int		again;				/* it begins again at its end */
	int		volume;				/* 0-255 */
} piece_t;

enum { PIECE_ASKED, PIECE_CALM, PIECE_ACTION = 3 };

enum { TRACK_CALM, TRACK_ACTION, TRACK_ASKED, TRACKS };

typedef struct
{
	const piece_t	*piece;		/* NULL: none */
	int			at;				/* the next sample to decode */
	qboolean	ended;
	s_adpcm_t	left, right;
	s_stream_t	stream;
	/* its level is on its way from one to the other (0-1) in so many frames
	 * of sound */
	float		from, to;
	int			gone, span;
} track_t;

static sfx_t	*sets_sfx[1024];
static qboolean	sets_on;

static int		area, area_was;		/* sets; and since when */
static int		area_since, area_next;
static int		point_next[MAX_EDICTS];

static piece_t	pieces[MUSIC_PIECES];
static int		numpieces;
static track_t	tracks[TRACKS];
static short	*music_buf;			/* MUSIC_PAIRS for each */
static int		music_mode;
/* (which piece it is, by numbers of its own: the music goes on where a state
 * is loaded, and what else happens by chance has to be the same again) */
static unsigned	music_seed;

/* --- the music --- */

static void S_FreeMusic (void)
{
	int		i;

	for (i = 0; i < numpieces; i++)
	{
		FS_FreeFile (pieces[i].left);
		FS_FreeFile (pieces[i].right);
	}
	numpieces = 0;
	memset (tracks, 0, sizeof(tracks));
	if (music_buf)
		Z_Free (music_buf);
	music_buf = NULL;
	music_mode = MUSIC_NONE;
}

static void S_LoadMusic (const char *name)
{
	char	path[MAX_QPATH + 32];
	byte	*file;
	const byte	*p, *end, *names[2];
	int		size, i, k, sizes[2];

	S_FreeMusic ();
	if (!name[0] || strlen (name) >= MAX_QPATH)
		return;
	Com_sprintf (path, sizeof(path), "sound/music/%s.dms", name);
	size = FS_LoadFile (path, (void **)&file);
	if (!file)
	{
		Com_DPrintf ("Couldn't load %s\n", path);
		return;
	}
	end = file + size;
	p = file + 9;
	for (i = size > 9 && file[0] == MUSIC_VERSION ? file[1] : 0; i > 0 && numpieces < MUSIC_PIECES; i--)
	{
		piece_t	*piece = &pieces[numpieces];

		for (k = 0; k < 2; k++)
		{
			names[k] = p;
			p = p < end ? (const byte *)memchr (p, 0, end - p) : NULL;
			if (!p || p == names[k])
				break;
			p++;
		}
		if (k < 2 || end - p < 12)
			break;
		memset (piece, 0, sizeof(*piece));
		piece->kind = p[0];
		piece->number = p[1];
		piece->again = p[2] || p[0] != PIECE_ASKED;
		piece->volume = p[3];
		p += 12;
		sizes[0] = FS_LoadFile ((char *)names[0], (void **)&piece->left);
		sizes[1] = FS_LoadFile ((char *)names[1], (void **)&piece->right);
		if (piece->left && piece->right)
		{
			size = sizes[0] < sizes[1] ? sizes[0] : sizes[1];
			piece->samples = S_AdpcmLength (size);
			if (piece->samples > 0)
				piece->rate = piece->left[0] | (piece->left[1] << 8) | (piece->left[2] << 16)
					| ((piece->left[3] & 0x7f) << 24);
		}
		if (piece->rate < 1000 || piece->rate > s_rate*4 || piece->samples < 1000)
		{
			Com_DPrintf ("Couldn't load %s\n", names[0]);
			if (piece->left)
				FS_FreeFile (piece->left);
			if (piece->right)
				FS_FreeFile (piece->right);
			continue;
		}
		numpieces++;
	}
	FS_FreeFile (file);
	if (numpieces)
		music_buf = (short *)Z_Malloc (TRACKS*MUSIC_PAIRS*2*(int)sizeof(short));
}

/* from its beginning */
static void S_TrackPlay (track_t *t, const piece_t *piece)
{
	t->piece = piece;
	t->at = 0;
	t->ended = false;
	memset (&t->left, 0, sizeof(t->left));
	memset (&t->right, 0, sizeof(t->right));
	if (piece)
		S_StreamReset (&t->stream, music_buf + (t - tracks)*MUSIC_PAIRS*2, MUSIC_PAIRS, piece->rate, s_rate);
}

static float S_TrackLevel (const track_t *t)
{
	return t->gone >= t->span ? t->to : t->from + (t->to - t->from)*t->gone/t->span;
}

static void S_TrackFade (int track, float to, float seconds)
{
	track_t	*t = &tracks[track];

	if (!t->piece)
		return;
	t->from = S_TrackLevel (t);
	t->to = to;
	t->gone = 0;
	t->span = (int)(seconds*s_rate) + 1;
}

/* one of the pieces of a kind */
static const piece_t *S_PickPiece (int kind)
{
	const piece_t	*piece = NULL;
	int				i, n = 0;

	for (i = 0; i < numpieces; i++)
		if (pieces[i].kind == kind)
		{
			music_seed = music_seed*1664525u + 1013904223u;
			if ((music_seed >> 16) % (unsigned)++n == 0)
				piece = &pieces[i];
		}
	return piece;
}

/* what the server says is to be heard, when it says another thing */
static void S_MusicMode (int mode)
{
	int		i, was = music_mode;

	if (mode == was || !numpieces)
		return;
	music_mode = mode;
	if (mode == MUSIC_CALM || mode == MUSIC_ACTION)
	{
		int		track = mode == MUSIC_CALM ? TRACK_CALM : TRACK_ACTION;

		if (!tracks[track].piece)
			S_TrackPlay (&tracks[track], S_PickPiece (mode == MUSIC_CALM ? PIECE_CALM : PIECE_ACTION));
		/* (a fight begins at once, and is over slowly) */
		S_TrackFade (track, 1, was == MUSIC_ACTION ? 4.5f : 0.45f);
		for (i = 0; i < TRACKS; i++)
			if (i != track)
				S_TrackFade (i, 0, i != TRACK_ASKED && mode == MUSIC_CALM ? 4.5f : 0.7f);
		return;
	}
	for (i = 0; i < TRACKS; i++)
		if (mode == MUSIC_SILENT || i != TRACK_ASKED)
			S_TrackFade (i, 0, mode == MUSIC_SILENT ? 0.01f : 0.7f);
	for (i = 0; mode > MUSIC_ACTION && i < numpieces; i++)
		if (pieces[i].kind == PIECE_ASKED && pieces[i].number == mode - MUSIC_ACTION)
		{
			S_TrackPlay (&tracks[TRACK_ASKED], &pieces[i]);
			tracks[TRACK_ASKED].to = 0;
			tracks[TRACK_ASKED].span = 0;
			S_TrackFade (TRACK_ASKED, 1, 0.45f);
			break;
		}
}

/* decodes what so many frames of sound take */
static void S_TrackFeed (track_t *t, int frames)
{
	int		need = S_StreamNeed (&t->stream, frames), n;
	short	*out;

	while (need > 0 && !t->ended)
	{
		n = t->piece->samples - t->at;
		n = n < need ? n : need;
		out = S_StreamSpace (&t->stream, n);
		if (!out)
			return;
		S_AdpcmDecode (&t->left, out, 2, t->piece->left + 4, t->at, n);
		S_AdpcmDecode (&t->right, out + 1, 2, t->piece->right + 4, t->at, n);
		S_StreamAdd (&t->stream, n);
		t->at += n;
		need -= n;
		if (t->at < t->piece->samples)
			continue;
		t->at = 0;
		memset (&t->left, 0, sizeof(t->left));
		memset (&t->right, 0, sizeof(t->right));
		if (t->piece->again)
			continue;
		/* (silence behind it for the resampler's reach) */
		t->ended = true;
		out = t->stream.reach ? S_StreamSpace (&t->stream, t->stream.reach) : NULL;
		if (out)
		{
			memset (out, 0, (size_t)t->stream.reach*2*sizeof(short));
			S_StreamAdd (&t->stream, t->stream.reach);
		}
	}
}

void S_PaintSets (int *acc, int frames, int gain)
{
	int			i;
	track_t		*t;

	if (!music_buf || cls.state != ca_active)
		return;
	if (!cdaudio_enabled)
		gain = 0;
	for (i = 0, t = tracks; i < TRACKS; i++, t++)
	{
		if (!t->piece)
			continue;
		/* (where nothing is heard of it it waits) */
		if (t->gone >= t->span && t->to <= 0)
			continue;
		t->gone += frames;
		S_TrackFeed (t, frames);
		if (S_StreamPaint (&t->stream, acc, frames, (int)(S_TrackLevel (t)*t->piece->volume*gain/255)) < frames
			&& t->ended)
			t->piece = NULL;
	}
}

/* --- the sets --- */

/* is a set one of the level's */
static qboolean S_SetIsHere (int group, int number)
{
	const char	*s = cl.configstrings[CS_SOUNDSETS + group];
	int			c;

	if (number/4 >= (int)strlen (s))
		return false;
	c = s[number/4];
	c = c >= 'a' ? c - 'a' + 10 : c - '0';
	return (c >> (number & 3)) & 1;
}

static void S_RegisterWave (int sound)
{
	const char	*name = SoundSets_Wave (sound);

	if (name && sound < (int)(sizeof(sets_sfx)/sizeof(sets_sfx[0])) && strlen (name) < MAX_QPATH)
		sets_sfx[sound] = S_RegisterSound ((char *)name);
}

void S_RegisterSets (void)
{
	const soundset_t	*set;
	int					bit, i;

	memset (sets_sfx, 0, sizeof(sets_sfx));
	area = area_was = 0;
	area_since = area_next = 0;
	memset (point_next, 0, sizeof(point_next));
	sets_on = false;
	if (!cl.sof)
	{
		S_FreeMusic ();
		return;
	}
	S_LoadMusic (cl.configstrings[CS_MUSICSET]);
	if (!SoundSets_Load ())
		return;
	sets_on = true;
	for (bit = 0; bit < SETS_BITS; bit++)
	{
		set = S_SetIsHere (bit/SOUNDSETS_MAX, bit%SOUNDSETS_MAX) ?
			SoundSets_Get (bit/SOUNDSETS_MAX, bit%SOUNDSETS_MAX) : NULL;
		if (!set)
			continue;
		S_RegisterWave (set->loop);
		for (i = 0; i < set->count; i++)
			S_RegisterWave (SoundSets_Pick (set, i));
	}
}

void S_FreeSets (void)
{
	S_FreeMusic ();
	music_seed = 0;
	sets_on = false;
	memset (sets_sfx, 0, sizeof(sets_sfx));
}

/* the sound of a set that goes on: @left and @right of 0-255 */
static void S_SetLoop (const soundset_t *set, float left, float right)
{
	sfx_t	*sfx = set && set->loop >= 0 ? S_LoadSound (sets_sfx[set->loop]) : NULL;

	if (sfx && (left >= 1 || right >= 1))
		S_LoopVoice (sfx, (int)(left*256), (int)(right*256));
}

/* one of the others, wherever one looks; and when the next is */
static int S_SetNow (const soundset_t *set, float much, qboolean play)
{
	float	wait = set->least + frand ()*(set->most - set->least);
	int		sound = set->count ? SoundSets_Pick (set, (int)(frand ()*set->count) % set->count) : -1;
	float	loud = (set->quiet + frand ()*(set->loud - set->quiet))*much/255;

	if (play && sound >= 0 && sets_sfx[sound] && loud > 0.004f)
		S_StartSound (NULL, cl.playernum + 1, 0, sets_sfx[sound], loud, 0, 0);
	/* (one for each frame there is is no sound) */
	return cl.time + (int)(1000*(wait < 0.05f ? 0.05f : wait));
}

void S_UpdateSets (vec3_t listener)
{
	const soundset_t	*set;
	entity_state_t		*ent;
	vec3_t				v;
	float				f, loud;
	int					i, left, right, stat;

	if (!cl.sof || cl_paused->value || cls.state != ca_active || !cl.sound_prepped)
		return;

	stat = cl.frame.playerstate.stats[STAT_SOUNDS];
	/* (a frame that is taken back starts none) */
	if (!Com_Ahead ())
		S_MusicMode ((stat >> 8) & 255);
	if (!sets_on)
		return;

	/* where one is: what is heard there comes as what was heard before goes */
	if ((stat & 255) != area)
	{
		area_was = area;
		area = stat & 255;
		area_since = cl.time;
		set = SoundSets_Get (SOUNDSETS_AREA, area);
		area_next = set ? S_SetNow (set, 1, false) : 0;
	}
	f = (float)(cl.time - area_since)/FADE_MS;
	f = f < 0 ? 0 : f > 1 ? 1 : f;
	for (i = 0; i < 2; i++)
	{
		int		number = i ? area_was : area;

		/* (the first of them is none) */
		set = number ? SoundSets_Get (SOUNDSETS_AREA, number) : NULL;
		if (!set)
			continue;
		loud = (set->quiet + 0.2f*(set->loud - set->quiet))*(i ? 1 - f : f);
		S_SetLoop (set, loud, loud);
		if (!i && set->count && cl.time > area_next)
			area_next = S_SetNow (set, 1, true);
	}

	/* the things about one */
	for (i = 0; i < cl.frame.num_entities; i++)
	{
		ent = &cl_parse_entities[(cl.frame.parse_entities + i) & (MAX_PARSE_ENTITIES - 1)];
		set = ent->modelindex4 == SOUNDSETS_ENTITY ? SoundSets_Get (SOUNDSETS_POINT, ent->sound - 1) : NULL;
		if (!set || set->distance <= 0)
			continue;
		VectorSubtract (ent->origin, listener, v);
		f = 1 - VectorLength (v)/set->distance;
		if (f <= 0)
			continue;
		/* (it is as far off as that says, and to one side) */
		S_SpatializeOrigin (ent->origin, 0.5f*(set->quiet + set->loud)*f, 0.000001f, &left, &right);
		S_SetLoop (set, left/256.0f, right/256.0f);
		if (set->count && cl.time > point_next[ent->number & (MAX_EDICTS - 1)])
			point_next[ent->number & (MAX_EDICTS - 1)] = S_SetNow (set, f, true);
	}
}

/* (not the music, which goes on: S_MusicMode has it follow the level) */
void S_SetsVisitState (ss_visit_t visit, void *ctx)
{
	SS_VAR (area);
	SS_VAR (area_was);
	SS_VAR (area_since);
	SS_VAR (area_next);
	SS_VAR (point_next);
}
