/*
 * This file is part of vitaQuakeII and is distributed under the terms of
 * the GNU General Public License, version 2 or later (see LICENSE).
 */
#ifndef SOUNDSETS_H
#define SOUNDSETS_H

/* Soldier of Fortune's sets of sounds (sound/sound.ams): what is heard in
 * a part of a level, about a thing in it, or as a door moves, by a name.
 * (Shared by the game, the server and the client.) */

enum { SOUNDSETS_AREA, SOUNDSETS_POINT, SOUNDSETS_MOVER, SOUNDSETS_GROUPS };

#define SOUNDSETS_MAX	252		/* of a group: bits of a config string's 63 digits */

typedef struct
{
	const char	*name;
	float	least, most;		/* seconds from one of its sounds to the next */
	int		loop;				/* a sound that goes on, or -1 */
	int		count;				/* those that are heard now and then */
	const unsigned char	*waves;	/* (SoundSets_Pick) */
	float	distance;			/* a point's: it is not heard from further */
	int		quiet, loud;		/* 0-255 */
} soundset_t;

/* false: there is no such file. It is read once and kept */
int SoundSets_Load (void);
void SoundSets_Free (void);
/* a set by its name or number (NULL), and the number of a name (-1) */
const soundset_t *SoundSets_Get (int group, int number);
int SoundSets_Find (int group, const char *name);
/* the n'th sound of a set (-1), and a sound's file */
int SoundSets_Pick (const soundset_t *set, int n);
const char *SoundSets_Wave (int sound);

/* What the server says of them. An entity that is a point has this for its
 * modelindex4, no model, and its set's number and one for its sound; the
 * player's stat has the number of his area's set, and above it the music's
 * mode. The sets there are in a level are bits of two strings of
 * hexadecimal digits, the areas' and the points', and the music's name
 * follows. */
#define SOUNDSETS_ENTITY	255
#define SOUNDSETS_REACH		1500
#define STAT_SOUNDS			30
#define CS_SOUNDSETS		(CS_GENERAL + 256)
#define CS_MUSICSET			(CS_GENERAL + 258)

/* (4 and on: a piece that is asked for, from 1 on) */
enum { MUSIC_NONE, MUSIC_SILENT, MUSIC_CALM, MUSIC_ACTION };

#endif
