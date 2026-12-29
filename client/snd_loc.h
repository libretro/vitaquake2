/*
 * The sound system's own: what snd_main.c, snd_mix.c and snd_sample.c
 * share, and what the platform layer (libretro/libretro.c) calls.
 *
 * Sound effects are held as 16-bit mono at the output's rate, resampled
 * once when a level registers them. A frame of sound is mixed straight
 * from them, and from the streams music and cinematics come in by, into
 * one accumulator (snd_resample.h) and written from that into the buffer
 * the platform layer lends: nothing is copied on the way, and nothing is
 * allocated once a level is up.
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 */
#ifndef SND_LOC_H
#define SND_LOC_H

#include "snd_resample.h"

/* A sound effect by name. @samples is NULL until it is loaded, and
 * stays NULL for one that is not there (@missing: not looked for
 * again). */
typedef struct sfx_s
{
	char		name[MAX_QPATH];
	int			registration_sequence;
	const short	*samples;		/* @length of them, at the output's rate */
	void		*block;			/* the allocation they are in */
	int			length;
	int			loopstart;		/* -1: plays once */
	struct sfx_s	*alias;		/* plays this one's instead (a player sound
								 * that falls back to the male's) */
	qboolean	missing;
} sfx_t;

/* A sound that has been asked for, until the mixer's clock reaches
 * @begin */
typedef struct playsound_s
{
	struct playsound_s	*prev, *next;
	sfx_t		*sfx;
	int			volume;			/* 0-255 */
	float		attenuation;
	int			entnum;
	int			entchannel;
	qboolean	fixed_origin;	/* @origin, not the entity's */
	vec3_t		origin;
	unsigned	begin;
} playsound_t;

/* A sound that is playing. Its gain moves to @target over a frame
 * rather than at once, so a source or a listener that moves does not
 * step it. */
typedef struct
{
	sfx_t		*sfx;			/* NULL: free */
	int			pos;			/* the next sample of it */
	int			start;			/* frames into the coming frame it begins at */
	int			gain[2];		/* left, right: volume (0-255) times the
								 * master's (0-256) */
	int			target[2];
	int			vol[2];			/* 0-255 << 8, as spatialized */
	int			master_vol;		/* 0-255 */
	int			entnum;
	int			entchannel;
	vec3_t		origin;
	float		dist_mult;
	qboolean	fixed_origin;
	qboolean	autosound;		/* an entity's looping sound: kept for as
								 * long as the entity is sent */
	qboolean	seen;			/* (this frame) */
} s_voice_t;

#define	S_MAX_VOICES	32
/* The most one call mixes (the platform layer's buffer holds as many) */
#define	S_MAX_FRAMES	4096

extern	s_voice_t	s_voices[S_MAX_VOICES];
extern	playsound_t	s_pendingplays;
/* The mixer's clock: frames mixed so far */
extern	unsigned	s_time;
extern	qboolean	s_streams_held;
/* The output's rate. Set by the platform layer before S_Init. */
extern	int			s_rate;
extern	int			audio_sample_rate;

extern	cvar_t	*s_volume;
extern	cvar_t	*s_show;
/* (the music's, 0-1: the options menu's slider) */
extern	cvar_t	*s_music_volume;

/* snd_sample.c: @s loaded, or what plays for it; NULL if there is nothing */
sfx_t *S_LoadSound (sfx_t *s);

/* how many samples there are in an .adp of so many bytes: after its rate, two
 * a byte, and at its end what is not of the sound */
#define S_AdpcmLength(size)	(((size) - 4)*2 - 40)

/* snd_main.c */
/* What goes on sounding is made anew each frame: the voice of @sfx is as loud
 * as all that is asked of it in one (0-255 << 8) */
void S_LoopVoice (sfx_t *sfx, int left, int right);
void S_SpatializeOrigin (vec3_t origin, float master_vol, float dist_mult, int *left_vol, int *right_vol);
void S_IssuePlaysound (playsound_t *ps);
/* Ends @v where it is; what it was putting out is let down, not cut */
void S_VoiceEnd (s_voice_t *v);
/* (in accumulator units) */
void S_DeclickAdd (int left, int right);
qboolean S_Muted (void);

/* snd_mix.c */
void S_MixReset (void);
void S_MixForget (void);
/* Cinematics' sound: @samples frames as they come from the file */
void S_MixRaw (int samples, int rate, int width, int channels, const byte *data);

/* snd_sets.c: Soldier of Fortune's sets of sounds and music. Its sounds are
 * registered and its music loaded with a level's */
void S_RegisterSets (void);
void S_FreeSets (void);
/* once a frame, with the entities' loops */
void S_UpdateSets (vec3_t listener);
/* Adds @frames of the music to @acc at @gain (0-256) */
void S_PaintSets (int *acc, int frames, int gain);

/* What the platform layer calls: @frames of sound into @out, 16-bit or
 * float stereo pairs. Once a call of the frame loop. */
void S_Render (void *out, int frames, qboolean as_float);

#endif
