/*
 * This file is part of vitaQuakeII and is distributed under the terms of
 * the GNU General Public License, version 2 or later (see LICENSE).
 */

/* Soldier of Fortune's sets of sounds: sound/sound.ams, which is
 *
 *   a byte 11, how many sounds there are, and how many sets of each group;
 *   each sound's file;
 *   each set: its name, two bytes that say nothing, the least and most
 *   seconds, a short for the sound that goes on, a short for how many
 *   there are of the others and one for each, the distance, and two bytes
 *   for how loud.
 */

#include "qcommon.h"
#include "soundsets.h"

#define SETS_VERSION	11
#define SETS_WAVES		1024

static byte			*sets_file;
static const char	*sets_wave[SETS_WAVES];
static int			sets_waves;
static soundset_t	*sets;
static int			sets_first[SOUNDSETS_GROUPS + 1];

static unsigned sets_long (const byte *p)
{
	return p[0] | (p[1] << 8) | (p[2] << 16) | ((unsigned)p[3] << 24);
}

static float sets_float (const byte *p)
{
	union { unsigned u; float f; } v;

	v.u = sets_long (p);
	/* (no number, or one that is no time or distance) */
	return (v.f >= 0 && v.f < 1e6f) ? v.f : 0;
}

/* a string that ends before @end, or NULL; @p goes behind it */
static const char *sets_string (const byte **p, const byte *end)
{
	const byte	*s = *p, *e = (const byte *)memchr (s, 0, end - s);

	if (!e)
		return NULL;
	*p = e + 1;
	return (const char *)s;
}

static qboolean sets_read (const byte *p, const byte *end)
{
	unsigned	n[SOUNDSETS_GROUPS + 1], total = 0;
	int			i, sound;

	if (end - p < 17 || *p != SETS_VERSION)
		return false;
	for (i=0 ; i<=SOUNDSETS_GROUPS ; i++)
	{
		n[i] = sets_long (p + 1 + i*4);
		if (n[i] > (i ? SOUNDSETS_MAX : SETS_WAVES))
			return false;
	}
	p += 17;
	for (sets_waves=0 ; sets_waves<(int)n[0] ; sets_waves++)
		if (!(sets_wave[sets_waves] = sets_string (&p, end)))
			return false;
	for (i=0 ; i<SOUNDSETS_GROUPS ; i++)
	{
		sets_first[i] = (int)total;
		total += n[i+1];
	}
	sets_first[SOUNDSETS_GROUPS] = (int)total;
	sets = (soundset_t *)Z_Malloc ((int)(total + 1) * (int)sizeof(*sets));
	for (i=0 ; i<(int)total ; i++)
	{
		soundset_t	*s = &sets[i];

		s->name = sets_string (&p, end);
		if (!s->name || end - p < 14)
			return false;
		s->least = sets_float (p + 2);
		s->most = sets_float (p + 6);
		if (s->most < s->least)
			s->most = s->least;
		s->loop = (short)(p[10] | (p[11] << 8));
		if (s->loop < -1 || s->loop >= sets_waves)
			s->loop = -1;
		s->count = p[12] | (p[13] << 8);
		p += 14;
		if (end - p < s->count*2 + 6)
			return false;
		s->waves = p;
		for (sound=0 ; sound<s->count ; sound++)
			if ((p[sound*2] | (p[sound*2 + 1] << 8)) >= sets_waves)
				return false;
		p += s->count*2;
		s->distance = sets_float (p);
		s->quiet = p[4];
		s->loud = p[5] < p[4] ? p[4] : p[5];
		p += 6;
	}
	return true;
}

int SoundSets_Load (void)
{
	int		size;

	if (sets_file)
		return 1;
	size = FS_LoadFile ("sound/sound.ams", (void **)&sets_file);
	if (!sets_file)
		return 0;
	if (!sets_read (sets_file, sets_file + size))
	{
		Com_Printf ("sound/sound.ams is not one of version %d\n", SETS_VERSION);
		SoundSets_Free ();
		return 0;
	}
	return 1;
}

void SoundSets_Free (void)
{
	if (sets)
		Z_Free (sets);
	if (sets_file)
		FS_FreeFile (sets_file);
	sets = NULL;
	sets_file = NULL;
	sets_waves = 0;
	memset (sets_first, 0, sizeof(sets_first));
}

const soundset_t *SoundSets_Get (int group, int number)
{
	if (!sets || group < 0 || group >= SOUNDSETS_GROUPS || number < 0
		|| number >= sets_first[group+1] - sets_first[group])
		return NULL;
	return &sets[sets_first[group] + number];
}

int SoundSets_Find (int group, const char *name)
{
	const soundset_t	*s;
	int					i;

	for (i=0 ; name && (s = SoundSets_Get (group, i)) != NULL ; i++)
		if (!Q_stricmp ((char *)s->name, (char *)name))
			return i;
	return -1;
}

int SoundSets_Pick (const soundset_t *set, int n)
{
	if (!set || n < 0 || n >= set->count)
		return -1;
	return set->waves[n*2] | (set->waves[n*2 + 1] << 8);
}

const char *SoundSets_Wave (int sound)
{
	return (sound < 0 || sound >= sets_waves) ? NULL : sets_wave[sound];
}
