/*
 * Sound effects from their .wav files to what the mixer plays: 16-bit
 * mono at the output's rate.
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 */
#include "client.h"
#include "snd_loc.h"

typedef struct
{
	int		rate;
	int		width;			/* bytes a sample */
	int		channels;
	int		loopstart;		/* -1: none */
	int		samples;
	const byte	*data;
} wavinfo_t;

static unsigned wav_u16 (const byte *p) { return p[0] | (p[1] << 8); }
static unsigned wav_u32 (const byte *p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((unsigned)p[3] << 24); }

/* The chunk @id among those from @at to @end: its data, and its length
 * in @len; NULL if it is not there. Nothing past @end is read. */
static const byte *wav_chunk (const byte *at, const byte *end, const char *id, unsigned *len)
{
	while (end - at >= 8)
	{
		unsigned n = wav_u32 (at + 4);
		if (n > (unsigned)(end - at - 8))
			n = (unsigned)(end - at - 8);
		if (!memcmp (at, id, 4))
		{
			*len = n;
			return at + 8;
		}
		/* (chunks are padded to an even length) */
		n += n & 1;
		if (n > (unsigned)(end - at - 8))
			break;
		at += 8 + n;
	}
	return NULL;
}

static qboolean wav_info (const char *name, const byte *wav, int length, wavinfo_t *info)
{
	const byte	*end = wav + length, *chunks, *p;
	unsigned	len, loop_samples = 0;

	memset (info, 0, sizeof(*info));
	info->loopstart = -1;
	if (length < 12 || memcmp (wav, "RIFF", 4) || memcmp (wav + 8, "WAVE", 4))
	{
		Com_Printf ("%s: not a RIFF/WAVE file\n", name);
		return false;
	}
	chunks = wav + 12;
	p = wav_chunk (chunks, end, "fmt ", &len);
	if (!p || len < 16)
	{
		Com_Printf ("%s: no fmt chunk\n", name);
		return false;
	}
	if (wav_u16 (p) != 1)
	{
		Com_Printf ("%s: Microsoft PCM format only\n", name);
		return false;
	}
	info->channels = (int)wav_u16 (p + 2);
	info->rate = (int)wav_u32 (p + 4);
	info->width = (int)wav_u16 (p + 14) / 8;
	if (info->channels != 1)
	{
		Com_Printf ("%s is a stereo sample\n", name);
		return false;
	}
	if ((info->width != 1 && info->width != 2) || info->rate < 1000 || info->rate > 384000)
	{
		Com_Printf ("%s: %i bits at %i Hz is not played\n", name, info->width * 8, info->rate);
		return false;
	}
	/* a cue point is where a loop starts; a "mark" in the LIST chunk
	 * after it (as cooledit wrote them) is how long the loop is */
	p = wav_chunk (chunks, end, "cue ", &len);
	if (p && len >= 28)
	{
		const byte *list;
		unsigned list_len;
		info->loopstart = (int)wav_u32 (p + 24);
		list = wav_chunk (p + len + (len & 1), end, "LIST", &list_len);
		if (list && list_len >= 24 && !memcmp (list + 20, "mark", 4))
			loop_samples = wav_u32 (list + 16);
	}
	p = wav_chunk (chunks, end, "data", &len);
	if (!p)
	{
		Com_Printf ("%s: no data chunk\n", name);
		return false;
	}
	info->data = p;
	info->samples = (int)(len / (unsigned)info->width);
	if (info->loopstart >= 0)
	{
		if (loop_samples && (unsigned)info->loopstart + loop_samples <= (unsigned)info->samples)
			info->samples = info->loopstart + (int)loop_samples;
		if (info->loopstart >= info->samples)
			info->loopstart = -1;
	}
	if (info->samples <= 0)
	{
		Com_Printf ("%s is empty\n", name);
		return false;
	}
	return true;
}

static qboolean sfx_native16 (const byte *data)
{
	static const union { unsigned short s; byte c[2]; } order = { 1 };
	return order.c[0] == 1 && !(((size_t)data) & 1);
}

/* Soldier of Fortune's voices (.adp): the rate, and four bits a sample
 * (S_AdpcmSamples), handed over as a .wav's samples are. The last few of a
 * file are not of the sound, but what stood after it in the one it was made
 * of. */
static byte *adp_samples (const byte *file, int size, wavinfo_t *info)
{
	byte	*out;

	memset (info, 0, sizeof(*info));
	info->loopstart = -1;
	if (S_AdpcmLength (size) <= 0)
		return NULL;
	info->rate = (int)wav_u32 (file);
	info->channels = 1;
	info->width = 2;
	info->samples = S_AdpcmLength (size);
	if (info->rate < 1000 || info->rate > 96000)
		return NULL;
	out = (byte *)Z_Malloc (info->samples*2);
	S_AdpcmSamples (out, file + 4, info->samples);
	info->data = out;
	return out;
}

sfx_t *S_LoadSound (sfx_t *s)
{
	char		path[MAX_QPATH + 8];
	byte		*file;
	wavinfo_t	info;
	int			size, length;
	short		*samples;

	if (!s || s->name[0] == '*')
		return NULL;
	while (s->alias)
		s = s->alias;
	if (s->samples)
		return s;
	if (s->missing)
		return NULL;

	if (s->name[0] == '#')
	{
		strncpy (path, &s->name[1], sizeof(path) - 1);
		path[sizeof(path) - 1] = 0;
	}
	else
		Com_sprintf (path, sizeof(path), "sound/%s", s->name);
	size = FS_LoadFile (path, (void **)&file);
	if (!file)
	{
		Com_DPrintf ("Couldn't load %s\n", path);
		s->missing = true;
		return NULL;
	}
	length = (int)strlen (path);
	if (length > 4 && !Q_stricmp (path + length - 4, ".adp"))
	{
		byte	*samples16 = adp_samples (file, size, &info);

		FS_FreeFile (file);
		if (!samples16)
		{
			s->missing = true;
			return NULL;
		}
		/* (what FS_LoadFile gives is of the same memory) */
		file = samples16;
	}
	else if (!wav_info (s->name, file, size, &info))
	{
		FS_FreeFile (file);
		s->missing = true;
		return NULL;
	}
	length = S_ResampleLength (info.samples, info.rate, s_rate);
	if (length <= 0)
	{
		FS_FreeFile (file);
		s->missing = true;
		return NULL;
	}
	if (info.rate == s_rate && info.width == 2 && sfx_native16 (info.data))
	{
		/* what the file holds is what is played: kept as it was read */
		s->block = file;
		s->samples = (const short *)(const void *)info.data;
	}
	else
	{
		samples = (short *)Z_Malloc (length * (int)sizeof(short));
		S_ResampleMono (samples, info.data, info.samples, info.width, info.rate, s_rate);
		FS_FreeFile (file);
		s->block = samples;
		s->samples = samples;
	}
	s->length = length;
	s->loopstart = info.loopstart < 0 ? -1 : S_ResampleLength (info.loopstart, info.rate, s_rate);
	if (s->loopstart >= length)
		s->loopstart = -1;
	return s;
}
