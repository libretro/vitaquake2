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
#include "../qcommon/savestate.h"
#include "cdaudio.h"
#include "snd_loc.h"
#define SK_MIXER
#include "snd_kernel.h"

/* (a frame nobody hears of those that are run ahead: the streams, which no
 * state takes back, stay where they are for the one that is heard) */
qboolean		s_streams_held;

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

/* The limiter's gain (see S_Limit) */
static int		s_limit = S_LIMIT_UNITY;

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
/* What each stream put into the last frame's last pair, should it be
 * gone by the next: let down like a voice's */
static int			s_raw_last[2], s_music_last[2];

void S_DeclickAdd (int left, int right)
{
	s_declick[0] += left;
	s_declick[1] += right;
	if (s_declick[0] || s_declick[1])
		s_declick_left = DECLICK_FRAMES;
}

/* The mixer as it is before any game: what the last one's sounds still had
 * to be let down by is not the next one's */
void S_MixForget (void)
{
	s_declick[0] = s_declick[1] = s_declick_left = 0;
	s_raw_last[0] = s_raw_last[1] = 0;
	s_music_last[0] = s_music_last[1] = 0;
	s_master = 0;
	s_limit = S_LIMIT_UNITY;
	s_raw_fed = 0;
	S_DitherForget ();
}

void S_MixReset (void)
{
	if (s_raw_playing)
		S_DeclickAdd (s_raw_last[0], s_raw_last[1]);
	s_raw_last[0] = s_raw_last[1] = 0;
	s_raw_playing = false;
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
 * Voices into the accumulator, by snd_kernel.h's loops. A voice's gains
 * are volume (0-255) times master (0-256); SK_GAIN makes of one the part
 * in 1024 a sample is multiplied by, and the product is in the
 * accumulator's units.
 * ==================================================================== */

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

/* The streams, first into the frame while it is still empty: what each
 * leaves in its last pair is then read off the accumulator. One that
 * stops short - a film that ran dry, a track at its end or stopped - is
 * let down from where it stopped. */
static void S_MixStreams (int frames)
{
	int		n;

	if (s_streams_held)
		return;

	if (s_raw_stream.buf)
	{
		if (!s_raw_playing && S_StreamLeft (&s_raw_stream) >= s_rate * RAW_CUSHION_MS / 1000)
			s_raw_playing = true;
		if (s_raw_playing)
		{
			n = S_StreamPaint (&s_raw_stream, s_acc, frames, gain_of (s_volume));
			if (n < frames)
			{
				if (n > 0)
				{
					s_raw_last[0] = s_acc[(n - 1) * 2];
					s_raw_last[1] = s_acc[(n - 1) * 2 + 1];
				}
				S_DeclickFrom (n, frames, s_raw_last[0], s_raw_last[1]);
				s_raw_last[0] = s_raw_last[1] = 0;
				s_raw_playing = false;
			}
			else
			{
				s_raw_last[0] = s_acc[(frames - 1) * 2];
				s_raw_last[1] = s_acc[(frames - 1) * 2 + 1];
			}
		}
		else if (s_time - s_raw_fed > (unsigned)s_rate / 2)
			S_MixReset ();
	}

	/* the music's own, over whatever the film put where it ends */
	n = CDAudio_Paint (s_acc, frames, gain_of (s_music_volume));
	if (n >= frames)
	{
		s_music_last[0] = s_acc[(frames - 1) * 2] - (s_raw_playing ? s_raw_last[0] : 0);
		s_music_last[1] = s_acc[(frames - 1) * 2 + 1] - (s_raw_playing ? s_raw_last[1] : 0);
		return;
	}
	if (n > 0)
	{
		/* (under a film its part of that pair is not known apart: music
		 * does not play over one) */
		s_music_last[0] = s_raw_playing ? 0 : s_acc[(n - 1) * 2];
		s_music_last[1] = s_raw_playing ? 0 : s_acc[(n - 1) * 2 + 1];
	}
	S_DeclickFrom (n, frames, s_music_last[0], s_music_last[1]);
	s_music_last[0] = s_music_last[1] = 0;
}

static void S_MixVoice (s_voice_t *v, int frames)
{
	sfx_t	*sfx = v->sfx;
	int		off = v->start;
	int		total = frames - off;
	int		from[2], to[2], g[2], dg[2];
	qboolean	ramp;

	if (off >= frames)
	{
		/* (it begins in a frame to come) */
		v->start -= frames;
		return;
	}
	v->start = 0;
	from[0] = SK_GAIN (v->gain[0]);
	from[1] = SK_GAIN (v->gain[1]);
	to[0] = SK_GAIN (v->target[0]);
	to[1] = SK_GAIN (v->target[1]);
	ramp = from[0] != to[0] || from[1] != to[1];
	/* (a gain on its way moves a step every SK_RAMP samples: in as many
	 * steps as the frame has runs of them) */
	g[0] = from[0] << 16;
	g[1] = from[1] << 16;
	dg[0] = ((to[0] - from[0]) * 65536) / ((total + SK_RAMP - 1) / SK_RAMP);
	dg[1] = ((to[1] - from[1]) * 65536) / ((total + SK_RAMP - 1) / SK_RAMP);

	while (off < frames)
	{
		int		n = sfx->length - v->pos;

		if (n > frames - off)
			n = frames - off;
		if (n > 0)
		{
			if (ramp)
				sk_mix_ramp (s_acc + off * 2, sfx->samples + v->pos, n, g, dg);
			else if (from[0] | from[1])
				sk_mix (s_acc + off * 2, sfx->samples + v->pos, n, from[0], from[1]);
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
				S_DeclickFrom (off, frames, d * (ramp ? g[0] >> 16 : from[0]),
						d * (ramp ? g[1] >> 16 : from[1]));
				memset (v, 0, sizeof(*v));
				return;
			}
		}
	}
	v->gain[0] = v->target[0];
	v->gain[1] = v->target[1];
}

/* What is left to let down, as this frame's share: taken at the start
 * of the frame, before anything ending in it adds to what is left for the
 * next, and added in at its end */
typedef struct
{
	int		n, value[2], step[2];
} s_letdown_t;

static void S_DeclickTake (int frames, s_letdown_t *take)
{
	take->n = frames < s_declick_left ? frames : s_declick_left;
	if (take->n <= 0)
	{
		take->n = 0;
		return;
	}
	take->value[0] = s_declick[0];
	take->value[1] = s_declick[1];
	take->step[0] = s_declick[0] / s_declick_left;
	take->step[1] = s_declick[1] / s_declick_left;
	s_declick_left -= take->n;
	if (s_declick_left <= 0)
		s_declick[0] = s_declick[1] = 0;
	else
	{
		s_declick[0] -= take->step[0] * take->n;
		s_declick[1] -= take->step[1] * take->n;
	}
}

static void S_DeclickApply (const s_letdown_t *take)
{
	int		l = take->value[0], r = take->value[1], i;

	for (i = 0; i < take->n; i++)
	{
		s_acc[i * 2] += l;
		s_acc[i * 2 + 1] += r;
		l -= take->step[0];
		r -= take->step[1];
	}
}

void S_Render (void *out, int frames, qboolean as_float)
{
	int			i, master;
	s_letdown_t	letdown;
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

	S_DeclickTake (frames, &letdown);
	S_MixStreams (frames);
	if (!s_streams_held)
		S_PaintSets (s_acc, frames, gain_of (s_music_volume));

	/* The voices' samples are asked for before the first is mixed (see
	 * SK_FETCH) */
	for (i = 0, v = s_voices; i < S_MAX_VOICES; i++, v++)
		if (v->sfx && v->sfx->samples && v->start < frames)
		{
			const char	*p = (const char *)(v->sfx->samples + v->pos);
			int			k, bytes = (frames - v->start) * (int)sizeof(short);

			for (k = 0; k < bytes; k += 64)
				SK_FETCH (p + k);
		}
	for (i = 0, v = s_voices; i < S_MAX_VOICES; i++, v++)
		if (v->sfx)
			S_MixVoice (v, frames);
	S_DeclickApply (&letdown);
	S_Limit (s_acc, frames, s_rate, &s_limit);

	if (as_float)
		S_OutputFloat ((float *)out, s_acc, frames, s_master, master);
	else
		S_Output16 ((short *)out, s_acc, frames, s_master, master);
	s_master = master;
	s_time += (unsigned)frames;
}

/* (the streams go on: a film's and the music) */
void S_MixVisitState (ss_visit_t visit, void *ctx)
{
	SS_VAR (s_declick);
	SS_VAR (s_declick_left);
	SS_VAR (s_master);
	SS_VAR (s_limit);
}
