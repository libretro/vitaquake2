/*
 * A frame of sound: the voices, the cinematic's stream and the music
 * added into one accumulator, and that written out once into the buffer
 * the platform layer lends (snd_loc.h).
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 */
#include "client.h"
#include "cdaudio.h"
#include "snd_loc.h"

static int		s_acc[S_MAX_FRAMES * 2];

/* What ending a voice where it was would have made a step of: added
 * back, and let down to nothing over DECLICK_FRAMES. s_declick is what
 * is still to come of that, from the start of the next frame mixed. */
#define	DECLICK_FRAMES	256
static int		s_declick[2];
static int		s_declick_left;

/* The master gain the last frame went out at (0-256): silence comes and
 * goes over a frame */
static int		s_master;

/* Cinematics: their frames at their own rate, resampled as they are
 * mixed. A second and a half at 22 kHz. They come a fourteenth of a
 * second at a time, so nothing is played until RAW_CUSHION_MS of it is
 * there, and again after it has run dry; what is left when no more comes
 * is dropped. */
#define	RAW_PAIRS	32768
#define	RAW_CUSHION_MS	90
static short		s_raw[RAW_PAIRS * 2];
static s_stream_t	s_raw_stream;
static int			s_raw_rate;
static qboolean		s_raw_playing;
static unsigned		s_raw_fed;		/* s_time when it last was */

void S_DeclickAdd (int left, int right)
{
	s_declick[0] += left;
	s_declick[1] += right;
	if (s_declick[0] || s_declick[1])
		s_declick_left = DECLICK_FRAMES;
}

void S_MixReset (void)
{
	s_raw_rate = 0;
	s_raw_stream.buf = NULL;
}

void S_MixRaw (int samples, int rate, int width, int channels, const byte *data)
{
	short	*out;
	int		i;

	if (samples <= 0 || rate <= 0 || (width != 1 && width != 2) || (channels != 1 && channels != 2))
		return;
	if (rate != s_raw_rate || !s_raw_stream.buf)
	{
		S_StreamReset (&s_raw_stream, s_raw, RAW_PAIRS, rate, s_rate);
		s_raw_rate = rate;
		s_raw_playing = false;
	}
	s_raw_fed = s_time;
	out = S_StreamSpace (&s_raw_stream, samples);
	if (!out)
		return;		/* (more than is being played: it is dropped) */
	if (width == 2 && channels == 2)
	{
		for (i = 0; i < samples * 2; i++)
			out[i] = (short)(data[i * 2] | (data[i * 2 + 1] << 8));
	}
	else if (width == 2)
	{
		for (i = 0; i < samples; i++)
			out[i * 2] = out[i * 2 + 1] = (short)(data[i * 2] | (data[i * 2 + 1] << 8));
	}
	else if (channels == 2)
	{
		/* (8-bit stereo is signed in the .cin files) */
		for (i = 0; i < samples * 2; i++)
			out[i] = (short)(((signed char)data[i]) * 256);
	}
	else
	{
		for (i = 0; i < samples; i++)
			out[i * 2] = out[i * 2 + 1] = (short)(((int)data[i] - 128) * 256);
	}
	S_StreamAdd (&s_raw_stream, samples);
}

/* ====================================================================
 * Voices into the accumulator. The gains are volume (0-255) times master
 * (0-256); a sample times one, >> 8, is in the accumulator's units.
 * ==================================================================== */

static void mix_steady (int *acc, const short *s, int n, int gl, int gr)
{
	int		i;

	if (gl == gr)
	{
		for (i = 0; i < n; i++)
		{
			int		v = (s[i] * gl) >> 8;
			acc[i * 2] += v;
			acc[i * 2 + 1] += v;
		}
		return;
	}
	for (i = 0; i < n; i++)
	{
		int		d = s[i];
		acc[i * 2] += (d * gl) >> 8;
		acc[i * 2 + 1] += (d * gr) >> 8;
	}
}

/* @g: the gains << 12, stepped by @dg a frame */
static void mix_ramp (int *acc, const short *s, int n, int *g, const int *dg)
{
	int		i, gl = g[0], gr = g[1];
	int		dl = dg[0], dr = dg[1];

	for (i = 0; i < n; i++)
	{
		int		d = s[i];
		acc[i * 2] += (d * (gl >> 12)) >> 8;
		acc[i * 2 + 1] += (d * (gr >> 12)) >> 8;
		gl += dl;
		gr += dr;
	}
	g[0] = gl;
	g[1] = gr;
}

/* The same for a voice that ends @off frames into the frame being
 * mixed: let down from there, and what the frame has no room for left
 * to the next */
static void S_DeclickFrom (int off, int frames, int left, int right)
{
	int		n = frames - off < DECLICK_FRAMES ? frames - off : DECLICK_FRAMES;
	int		dl = left / DECLICK_FRAMES, dr = right / DECLICK_FRAMES;
	int		i;

	if (!left && !right)
		return;
	for (i = 0; i < n; i++)
	{
		s_acc[(off + i) * 2] += left;
		s_acc[(off + i) * 2 + 1] += right;
		left -= dl;
		right -= dr;
	}
	if (n < DECLICK_FRAMES)
	{
		s_declick[0] += left;
		s_declick[1] += right;
		if (s_declick_left < DECLICK_FRAMES - n)
			s_declick_left = DECLICK_FRAMES - n;
	}
}

static void S_MixVoice (s_voice_t *v, int frames)
{
	sfx_t	*sfx = v->sfx;
	int		off = v->start;
	int		total = frames - off;
	qboolean	ramp = v->gain[0] != v->target[0] || v->gain[1] != v->target[1];
	int		g[2], dg[2];

	if (off >= frames)
	{
		/* (it begins in a frame to come) */
		v->start -= frames;
		return;
	}
	v->start = 0;
	g[0] = v->gain[0] << 12;
	g[1] = v->gain[1] << 12;
	dg[0] = ((v->target[0] - v->gain[0]) * 4096) / total;
	dg[1] = ((v->target[1] - v->gain[1]) * 4096) / total;

	while (off < frames)
	{
		int		n = sfx->length - v->pos;

		if (n > frames - off)
			n = frames - off;
		if (n > 0)
		{
			if (ramp)
				mix_ramp (s_acc + off * 2, sfx->samples + v->pos, n, g, dg);
			else if (v->gain[0] || v->gain[1])
				mix_steady (s_acc + off * 2, sfx->samples + v->pos, n, v->gain[0], v->gain[1]);
			v->pos += n;
			off += n;
		}
		if (v->pos >= sfx->length)
		{
			if (v->autosound)
				v->pos = 0;		/* autolooping sounds always go back to start */
			else if (sfx->loopstart >= 0)
				v->pos = sfx->loopstart;
			else
			{
				/* played out: where its last sample left the output is
				 * let down like any other end */
				int		d = sfx->samples[sfx->length - 1];
				S_DeclickFrom (off, frames, (d * (ramp ? g[0] >> 12 : v->gain[0])) >> 8,
						(d * (ramp ? g[1] >> 12 : v->gain[1])) >> 8);
				memset (v, 0, sizeof(*v));
				return;
			}
		}
	}
	v->gain[0] = v->target[0];
	v->gain[1] = v->target[1];
}

/* A volume cvar (0-1) as a gain (0-256) */
static int gain_of (const cvar_t *volume)
{
	int		gain = volume ? (int)(volume->value * 256) : 0;

	if (gain < 0)
		gain = 0;
	if (gain > 256)
		gain = 256;
	return gain;
}

static void S_MixDeclick (int frames)
{
	int		n = frames < s_declick_left ? frames : s_declick_left;
	int		l = s_declick[0], r = s_declick[1];
	int		dl, dr, i;

	if (n <= 0)
		return;
	dl = l / s_declick_left;
	dr = r / s_declick_left;
	for (i = 0; i < n; i++)
	{
		s_acc[i * 2] += l;
		s_acc[i * 2 + 1] += r;
		l -= dl;
		r -= dr;
	}
	s_declick_left -= n;
	if (s_declick_left <= 0)
		l = r = 0;
	s_declick[0] = l;
	s_declick[1] = r;
}

void S_Render (void *out, int frames, qboolean as_float)
{
	int			i, master;
	playsound_t	*ps;
	s_voice_t	*v;

	if (frames <= 0)
		return;
	if (frames > S_MAX_FRAMES)
		frames = S_MAX_FRAMES;

	master = S_Muted () ? 0 : 256;
	if (!s_volume)
	{
		/* (never started: silence) */
		if (as_float)
			S_OutputFloat ((float *)out, s_acc, frames, 0, 0);
		else
			S_Output16 ((short *)out, s_acc, frames, 0, 0);
		return;
	}

	/* what has been asked for and is due in this frame gets a voice */
	while ((ps = s_pendingplays.next) != &s_pendingplays
			&& (int)(ps->begin - (s_time + (unsigned)frames)) < 0)
		S_IssuePlaysound (ps);

	memset (s_acc, 0, (size_t)frames * 2 * sizeof(int));

	if (s_raw_stream.buf)
	{
		if (!s_raw_playing && S_StreamLeft (&s_raw_stream) >= s_rate * RAW_CUSHION_MS / 1000)
			s_raw_playing = true;
		if (s_raw_playing)
		{
			if (S_StreamPaint (&s_raw_stream, s_acc, frames, gain_of (s_volume)) < frames)
				s_raw_playing = false;
		}
		else if (s_time - s_raw_fed > (unsigned)s_rate / 2)
			S_MixReset ();
	}
	CDAudio_Paint (s_acc, frames, gain_of (s_music_volume));

	/* (before the voices: one that ends in this frame adds to what is
	 * left for the next) */
	S_MixDeclick (frames);
	for (i = 0, v = s_voices; i < S_MAX_VOICES; i++, v++)
		if (v->sfx)
			S_MixVoice (v, frames);

	if (as_float)
		S_OutputFloat ((float *)out, s_acc, frames, s_master, master);
	else
		S_Output16 ((short *)out, s_acc, frames, s_master, master);
	s_master = master;
	s_time += (unsigned)frames;
}
