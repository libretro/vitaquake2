/*
Copyright (C) 1997-2001 Id Software, Inc.

This program is free software; you can redistribute it and/or
modify it under the terms of the GNU General Public License
as published by the Free Software Foundation; either version 2
of the License, or (at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  

See the GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program; if not, write to the Free Software
Foundation, Inc., 59 Temple Place - Suite 330, Boston, MA  02111-1307, USA.

*/

#include <libretro_file.h>

#include "client.h"
#include "smacker.h"

cvar_t *cin_force43;
extern bool is_soft_render;

typedef struct
{
	byte	*data;
	int		count;
} cblock_t;

/* The most a film's sound is sampled at */
#define CIN_MAX_RATE 48000

typedef struct
{
	int		s_rate;
	int		s_width;
	int		s_channels;

	int		width;
	int		height;
	/* The frame shown and the one after it: two buffers for the length
	 * of the film, not one a frame (a still's is its .pcx) */
	byte	*pic;
	byte	*pic_pending;
	qboolean	pic_ready;
	qboolean	pending_ready;
	/* the colours of the frame last decoded, and whether they are others
	 * than those of the one shown */
	byte	palette[768];
	qboolean	recoloured;
	/* frames a second: @fps_num / @fps_den */
	int		fps_num, fps_den;
	/* the frame the film's time is counted from: not the first of one that
	 * goes on where a save state has it */
	int		from;

	/* A Smacker film (Heretic II's), and its sound that is ahead of its
	 * picture - a second of it comes with the first frame - which is kept
	 * back, so that the two stay together through a pause */
	smk_t	*smk;
	byte	*ahead;
	int		ahead_at, ahead_end, ahead_room;
	int		ahead_max;		/* the most that comes with a frame */

	// order 1 huffman stuff
	int		*hnodes1;	// [256][256][2];
	int		numhnodes1[256];

	int		h_used[512];
	int		h_count[512];
} cinematics_t;

cinematics_t	cin;

/* The film that is on, or was last; the one a save state was saved in, and the
 * frame it was at, until it has played on for a while (loaded as the core starts,
 * the film the core starts with may be on its way still, and is one that is
 * begun and at once begun again) */
static char	film_shown[MAX_QPATH];
static char	film_name[MAX_QPATH];
static int	film_frame;

/*
=================================================================

PCX LOADING

=================================================================
*/


/*
==============
SCR_LoadPCX
==============
*/
void SCR_LoadPCX (char *filename, byte **pic, byte **palette, int *width, int *height)
{
	byte	*raw;
	pcx_t	*pcx;
	int		x, y;
	int		len;
	int		dataByte, runLength;
	byte	*out, *pix;
	byte	*end;

	*pic = NULL;

	//
	// load the file
	//
	len = FS_LoadFile (filename, (void **)&raw);
	if (!raw)
		return;	// Com_Printf ("Bad pcx file %s\n", filename);

	//
	// parse the PCX file
	//
	pcx = (pcx_t *)raw;
	raw = &pcx->data;
	end = (byte *)pcx + len;

	/* (a header and the palette that closes the file; sizes that are
	 * sizes: they are signed in the file) */
	if (len < (int)sizeof(pcx_t) + 768
		|| pcx->manufacturer != 0x0a
		|| pcx->version != 5
		|| pcx->encoding != 1
		|| pcx->bits_per_pixel != 8
		|| pcx->xmax < 0
		|| pcx->ymax < 0
		|| pcx->xmax >= 640
		|| pcx->ymax >= 480)
	{
		Com_Printf ("Bad pcx file %s\n", filename);
		FS_FreeFile (pcx);
		return;
	}

	out = Z_Malloc ( (pcx->ymax+1) * (pcx->xmax+1) );

	*pic = out;

	pix = out;

	if (palette)
	{
		*palette = Z_Malloc(768);
		memcpy (*palette, (byte *)pcx + len - 768, 768);
	}

	if (width)
		*width = pcx->xmax+1;
	if (height)
		*height = pcx->ymax+1;

	for (y=0 ; y<=pcx->ymax ; y++, pix += pcx->xmax+1)
	{
		for (x=0 ; x<=pcx->xmax ; )
		{
			/* (the file's end stops the reading, and a run is cut at
			 * its row's end: see LoadPCX) */
			if (raw >= end)
			{
				raw = end + 1;
				break;
			}
			dataByte = *raw++;

			if((dataByte & 0xC0) == 0xC0)
			{
				runLength = dataByte & 0x3F;
				if (raw >= end)
				{
					raw = end + 1;
					break;
				}
				dataByte = *raw++;
			}
			else
				runLength = 1;

			while(runLength-- > 0 && x <= pcx->xmax)
				pix[x++] = dataByte;
		}
		if (raw > end)
			break;

	}

	if ( raw - (byte *)pcx > len)
	{
		Com_Printf ("PCX file %s was malformed", filename);
		Z_Free (*pic);
		*pic = NULL;
	}

	FS_FreeFile (pcx);
}

//=============================================================

/*
==================
SCR_StopCinematic
==================
*/
void SCR_StopCinematic (void)
{
	cl.cinematictime = 0;	// done
	cin.pic_ready = cin.pending_ready = false;
	cin.recoloured = false;
	SMK_Close (cin.smk);
	cin.smk = NULL;
	if (cin.ahead)
	{
		Z_Free (cin.ahead);
		cin.ahead = NULL;
	}
	if (cin.pic)
	{
		Z_Free (cin.pic);
		cin.pic = NULL;
	}
	if (cin.pic_pending)
	{
		Z_Free (cin.pic_pending);
		cin.pic_pending = NULL;
	}
	if (cl.cinematicpalette_active)
	{
		re.CinematicSetPalette(NULL);
		cl.cinematicpalette_active = false;
	}
	if (cl.cinematic_file)
	{
		rfclose (cl.cinematic_file);
		cl.cinematic_file = NULL;
	}
	if (cin.hnodes1)
	{
		Z_Free (cin.hnodes1);
		cin.hnodes1 = NULL;
	}

}

/*
====================
SCR_FinishCinematic

Called when either the cinematic completes, or it is aborted
====================
*/
void SCR_FinishCinematic (void)
{
	film_name[0] = 0;
	// tell the server to advance to the next map / cinematic
	MSG_WriteByte (&cls.netchan.message, clc_stringcmd);
	SZ_Print (&cls.netchan.message, va("nextserver %i\n", cl.servercount));
}

//==========================================================================

/*
==================
SmallestNode1
==================
*/
int	SmallestNode1 (int numhnodes)
{
	int		i;
	int		best, bestnode;

	best = 99999999;
	bestnode = -1;
	for (i=0 ; i<numhnodes ; i++)
	{
		if (cin.h_used[i])
			continue;
		if (!cin.h_count[i])
			continue;
		if (cin.h_count[i] < best)
		{
			best = cin.h_count[i];
			bestnode = i;
		}
	}

	if (bestnode == -1)
		return -1;

	cin.h_used[bestnode] = true;
	return bestnode;
}


/*
==================
Huff1TableInit

Reads the 64k counts table and initializes the node trees
==================
*/
/* A film's bytes: all @len of them or, from one that is cut short, what
 * there is with nothing behind it - the film then ends, it is not an
 * error that stops the game (as FS_Read's is). */
static qboolean cin_read (void *buffer, int len)
{
	byte	*buf = (byte *)buffer;
	int		got = 0;

	while (got < len)
	{
		int		r = (int)rfread (buf + got, 1, len - got, cl.cinematic_file);
		if (r <= 0)
			break;
		got += r;
	}
	if (got < len)
	{
		memset (buf + got, 0, len - got);
		return false;
	}
	return true;
}

void Huff1TableInit (void)
{
	int		prev;
	int		j;
	int		*node, *nodebase;
	byte	counts[256];
	int		numhnodes;

	cin.hnodes1 = Z_Malloc (256*256*2*4);
	memset (cin.hnodes1, 0, 256*256*2*4);

	for (prev=0 ; prev<256 ; prev++)
	{
		memset (cin.h_count,0,sizeof(cin.h_count));
		memset (cin.h_used,0,sizeof(cin.h_used));

		// read a row of counts
		cin_read (counts, sizeof(counts));
		for (j=0 ; j<256 ; j++)
			cin.h_count[j] = counts[j];

		// build the nodes
		numhnodes = 256;
		nodebase = cin.hnodes1 + prev*256*2;

		while (numhnodes != 511)
		{
			node = nodebase + (numhnodes-256)*2;

			// pick two lowest counts
			node[0] = SmallestNode1 (numhnodes);
			if (node[0] == -1)
				break;	// no more

			node[1] = SmallestNode1 (numhnodes);
			if (node[1] == -1)
				break;

			cin.h_count[numhnodes] = cin.h_count[node[0]] + cin.h_count[node[1]];
			numhnodes++;
		}

		cin.numhnodes1[prev] = numhnodes-1;
	}
}

/*
==================
Huff1Decompress
==================
*/
/* @in decompressed into @out, a frame of @size bytes that is the
 * caller's and is filled whatever the file says: nothing is read past
 * the end of @in or written past @size. */
static void Huff1Decompress (cblock_t in, byte *out, int size)
{
	const byte	*input, *end = in.data + in.count;
	int			nodenum, count, inbyte = 0, bits = 0, done = 0;
	int			*hnodes, *hnodesbase;

	if (in.count < 4)
	{
		memset (out, 0, size);
		return;
	}
	/* get decompressed count */
	count = in.data[0] + (in.data[1]<<8) + (in.data[2]<<16) + ((unsigned)in.data[3]<<24);
	if (count < 0 || count > size)
		count = size;
	input = in.data + 4;

	hnodesbase = cin.hnodes1 - 256*2;	/* nodes 0-255 aren't stored */
	hnodes = hnodesbase;
	nodenum = cin.numhnodes1[0];
	while (done < count)
	{
		if (nodenum < 256)
		{
			hnodes = hnodesbase + (nodenum<<9);
			out[done++] = nodenum;
			nodenum = cin.numhnodes1[nodenum];
			continue;
		}
		if (!bits)
		{
			if (input >= end)
				break;
			inbyte = *input++;
			bits = 8;
		}
		nodenum = hnodes[nodenum*2 + (inbyte&1)];
		inbyte >>= 1;
		bits--;
		/* (a table of nothing but zeroes, or one cut short, leads nowhere) */
		if (nodenum < 0 || nodenum >= 511)
			break;
	}
	if (done < size)
		memset (out + done, 0, size - done);
}

/* The frame a film is at after @ms, and when a frame is due */
static int cin_frame_at (int ms)
{
	return (int)((int64_t)ms * cin.fps_num / ((int64_t)cin.fps_den * 1000));
}

static int cin_time_of (int frame)
{
	return (int)((int64_t)frame * 1000 * cin.fps_den / cin.fps_num);
}

/* When the film began, or would have, for @frame to be due now */
static int cin_began (int frame)
{
	return cls.realtime - cin_time_of (frame - cin.from);
}

/* A film's bytes for the Smacker decoder */
static int cin_smk_read (void *user, void *buffer, int len)
{
	(void)user;
	return cin_read (buffer, len) ? len : 0;
}

static qboolean SCR_ReadSmackerFrame (byte *pic)
{
	int		recoloured, came, size = cin.s_width * cin.s_channels, bytes;

	/* (what is still ahead goes to the front where there is no room
	 * behind it: once in many frames) */
	if (cin.ahead && cin.ahead_room - cin.ahead_end < cin.ahead_max)
	{
		memmove (cin.ahead, cin.ahead + cin.ahead_at, cin.ahead_end - cin.ahead_at);
		cin.ahead_end -= cin.ahead_at;
		cin.ahead_at = 0;
	}
	/* (a film whose sound runs away from its picture loses it) */
	if (cin.ahead && cin.ahead_room - cin.ahead_end < cin.ahead_max)
		cin.ahead_at = cin.ahead_end = 0;
	if (!SMK_Frame (cin.smk, cin.pic_ready ? cin.pic : NULL, pic, cin.palette, &recoloured,
			cin.ahead ? cin.ahead + cin.ahead_end : NULL, &came))
		return false;
	if (recoloured)
		cin.recoloured = true;
	if (cin.ahead)
	{
		cin.ahead_end += came;
		/* this frame's part of what there is */
		bytes = (int)((int64_t)(cl.cinematicframe + 1) * cin.s_rate * cin.fps_den / cin.fps_num
				- (int64_t)cl.cinematicframe * cin.s_rate * cin.fps_den / cin.fps_num) * size;
		if (bytes > cin.ahead_end - cin.ahead_at)
			bytes = cin.ahead_end - cin.ahead_at;
		if (cl.cinematicframe >= cin.from - 1)
			S_RawSamples (bytes / size, cin.s_rate, cin.s_width, cin.s_channels, cin.ahead + cin.ahead_at);
		cin.ahead_at += bytes;
	}
	cl.cinematicframe++;
	return true;
}

/*
==================
SCR_ReadNextFrame
==================
*/
/* The next frame into @pic (cin.width * cin.height bytes), its sound to
 * the mixer; false at the end of the film. (Those before cin.from were heard,
 * and all but the last of them seen.) */
static qboolean SCR_ReadNextFrame (byte *pic)
{
	int		command;
	/* ~140 KiB of decode scratch: keep it off the stack for low-stack
	 * consoles (Switch, 3DS). The cinematic decoder is single-threaded and
	 * both buffers are written before they are read within this call. */
	static byte	samples[CIN_MAX_RATE/14*4 + 4];
	static byte	compressed[0x20000];
	int		size;
	cblock_t	in;
	int		start, end, count;

	if (cin.smk)
		return SCR_ReadSmackerFrame (pic);

	/* read the next frame */
	if (!cin_read (&command, 4))
		return false;
	command = LittleLong(command);
	if (command == 2)
		return false;	/* last frame marker */

	if (command == 1)
	{	/* read palette */
		if (!cin_read (cin.palette, sizeof(cin.palette)))
			return false;
		cin.recoloured = true;
	}

	/* decompress the next frame */
	if (!cin_read (&size, 4))
		return false;
	size = LittleLong(size);
	if (size > (int)sizeof(compressed) || size < 1)
		return false;

	/* read sound (SCR_PlayCinematic has seen that a frame's fits) */
	start = (int)((unsigned)cl.cinematicframe*(unsigned)cin.s_rate/14);
	end = (int)((unsigned)(cl.cinematicframe+1)*(unsigned)cin.s_rate/14);
	count = end - start;

	if (cl.cinematicframe < cin.from - 2)
	{
		cl.cinematicframe++;
		return rfseek (cl.cinematic_file, size + count*cin.s_width*cin.s_channels, SEEK_CUR) == 0;
	}

	if (!cin_read (compressed, size))
		return false;

	/* (the last frame of a film cut short keeps what sound it has) */
	cin_read (samples, count*cin.s_width*cin.s_channels);

	if (cl.cinematicframe >= cin.from - 1)
		S_RawSamples (count, cin.s_rate, cin.s_width, cin.s_channels, samples);

	in.data = compressed;
	in.count = size;
	Huff1Decompress (in, pic, cin.width * cin.height);

	cl.cinematicframe++;

	return true;
}

/* The frame last decoded is the one that is shown: with its own colours */
static void SCR_ShowFrameColours (void)
{
	if (!cin.recoloured)
		return;
	memcpy (cl.cinematicpalette, cin.palette, sizeof(cl.cinematicpalette));
	cl.cinematicpalette_active = false;
	cin.recoloured = false;
}

/*
==================
SCR_RunCinematic

==================
*/
void SCR_RunCinematic (void)
{
	
	int		frame;

	if (cl.cinematictime <= 0)
	{
		SCR_StopCinematic ();
		return;
	}

	if (cl.cinematicframe == -1)
		return;		// static image

	if (cls.key_dest != key_game)
	{	// pause if menu or console is up
		cl.cinematictime = cin_began (cl.cinematicframe);
		return;
	}

	frame = cin.from + cin_frame_at (cls.realtime - cl.cinematictime);
	if (frame <= cl.cinematicframe)
		return;
	if (frame > cl.cinematicframe+1)
	{
		Com_Printf ("Dropped frame: %i > %i\n", frame, cl.cinematicframe+1);
		cl.cinematictime = cin_began (cl.cinematicframe);
	}
	if (cl.cinematicframe > cin.from + 12)
		film_name[0] = 0;
	/* (the first frame stays until there is another) */
	if (cin.pending_ready)
	{
		byte	*shown = cin.pic;
		cin.pic = cin.pic_pending;
		cin.pic_pending = shown;
		cin.pic_ready = true;
		SCR_ShowFrameColours ();
	}
	cin.pending_ready = cin.pic_pending && SCR_ReadNextFrame (cin.pic_pending);
	if (!cin.pending_ready)
	{
		SCR_FinishCinematic();
		cl.cinematictime = 0;	// done
		return;
	}
}

/*
==================
SCR_DarkestColor

Returns the index of the 'darkest' colour value
in the cinematic palette
==================
*/
static int SCR_DarkestColor(void)
{
	float min_luma = 255.0f;
	int min_index   = 0;
	int i;

	/* Luminosity factors: photometric/digital ITU BT.709 */
	static const float luma_r = 0.2126f;
	static const float luma_g = 0.7152f;
	static const float luma_b = 0.0722f;

	for(i = 0; i < 255; i++)
	{
		/* Get 'brightness' of current palette colour */
		float current_luma =
				(cl.cinematicpalette[(i * 3)    ] * luma_r) +
				(cl.cinematicpalette[(i * 3) + 1] * luma_g) +
				(cl.cinematicpalette[(i * 3) + 2] * luma_b);

		if (current_luma < min_luma)
		{
			min_luma = current_luma;
			min_index = i;
		}
	}

	return min_index;
}

/*
==================
SCR_DrawCinematic

Returns true if a cinematic is active, meaning the view rendering
should be skipped
==================
*/
qboolean SCR_DrawCinematic (void)
{
	int x, y, w, h;
	static int darkest_color = 0;

	if (cl.cinematictime <= 0)
		return false;

	/* Blank screen and pause if menu is up */
	if (cls.key_dest == key_menu)
	{
		re.CinematicSetPalette(NULL);
		cl.cinematicpalette_active = false;
		return true;
	}

	if (!cl.cinematicpalette_active)
	{
		re.CinematicSetPalette(cl.cinematicpalette);
		cl.cinematicpalette_active = true;

		/* If we are using the software renderer then
		 * each time the cinematic palette is set we
		 * must find the 'darkest' colour */
		if (is_soft_render)
			darkest_color = SCR_DarkestColor();
	}

	if (!cin.pic || !cin.pic_ready)
		return true;

	if (cin_force43->value)
	{
		/* (a .cin fills a 4:3 screen; Heretic II's are wider than that,
		 * their pixels square) */
		int shape_w = cin.smk ? cin.width : 4, shape_h = cin.smk ? cin.height : 3;
		int border_color = is_soft_render ? darkest_color : 0;

		w  = viddef.height * shape_w / shape_h;
		w  = (w > viddef.width) ? viddef.width : w;
		w &= ~3;
		h  = w * shape_h / shape_w;
		x  = (viddef.width - w) >> 1;
		y  = (viddef.height - h) >> 1;

		/* Draw border, if required */
		if (x > 0)
			re.DrawFill(0, 0, x, viddef.height, border_color);

		if (x + w < viddef.width)
			re.DrawFill(x + w, 0, viddef.width - (x + w), viddef.height, border_color);

		if (y > 0)
			re.DrawFill(x, 0, w, y, border_color);

		if (y + h < viddef.height)
			re.DrawFill(x, y + h, w, viddef.height - (y + h), border_color);
	}
	else
	{
		x = 0;
		y = 0;
		w = viddef.width;
		h = viddef.height;
	}

	/* Draw video frame */
	re.DrawStretchRaw(x, y, w, h, cin.width, cin.height, cin.pic);

	return true;
}

/* The film's file is open and what its frames are is known: its first two, or
 * those it was at when a save state was saved */
static void SCR_FirstFrames (void)
{
	byte	*shown;

	cin.pic = Z_Malloc (cin.width * cin.height);
	cin.pic_pending = Z_Malloc (cin.width * cin.height);
	cin.pending_ready = false;
	cin.pic_ready = SCR_ReadNextFrame (cin.pic);
	while (cin.pic_ready && cl.cinematicframe < cin.from - 1 && SCR_ReadNextFrame (cin.pic_pending))
	{
		shown = cin.pic_pending;
		cin.pic_pending = cin.pic;
		cin.pic = shown;
	}
	SCR_ShowFrameColours ();
	if (cin.from > 1)
		cin.pending_ready = cin.pic_ready && SCR_ReadNextFrame (cin.pic_pending);
	cl.cinematictime = curtime;
}

/* The frame of the film that is on, for a save state; 0 with none */
int SCR_FilmFrame (void)
{
	return cl.cinematictime > 0 && cl.cinematicframe > 0 ? cl.cinematicframe : 0;
}

const char *SCR_FilmName (void)
{
	return film_shown;
}

/* ...which starts with that one if it is the next that is played */
void SCR_FilmFrom (const char *name, int frame)
{
	Q_strlcpy (film_name, name, sizeof(film_name));
	film_frame = frame;
}

/* One of Heretic II's films, whose file is open */
static void SCR_PlaySmacker (char *name, int length)
{
	smk_info_t	info;

	cin.smk = SMK_Open (cin_smk_read, NULL, length, &info);
	if (!cin.smk)
	{
		Com_Printf ("%s: not a cinematic that is played\n", name);
		rfclose (cl.cinematic_file);
		cl.cinematic_file = NULL;
		SCR_FinishCinematic ();
		cl.cinematictime = 0;	/* done */
		return;
	}
	cin.width = info.width;
	cin.height = info.height;
	cin.fps_num = 1000000;
	cin.fps_den = info.frame_us;
	cin.s_rate = info.rate;
	cin.s_width = info.sample_bytes;
	cin.s_channels = info.channels;
	cin.ahead_at = cin.ahead_end = 0;
	if (info.rate)
	{
		cin.ahead_max = info.sound_max;
		cin.ahead_room = info.sound_max * 4;
		cin.ahead = Z_Malloc (cin.ahead_room);
	}
	memset (cin.palette, 0, sizeof(cin.palette));
	cin.recoloured = true;
	SCR_FirstFrames ();
}

/*
==================
SCR_PlayCinematic

==================
*/
void SCR_PlayCinematic (char *arg)
{
	int		width, height, length;
	byte	*palette;
	char	name[MAX_OSPATH], *dot;

	// make sure CD isn't playing music
	SCR_StopCinematic();
	CDAudio_Stop();

	cl.cinematicframe = 0;
	cin.from = strcmp (film_name, arg) ? 0 : film_frame;
	if (!cin.from)
		film_name[0] = 0;
	Q_strlcpy (film_shown, arg, sizeof(film_shown));
	dot = strstr (arg, ".");
	if (dot && !strcmp (dot, ".pcx"))
	{	// static pcx image
		Com_sprintf (name, sizeof(name), "pics/%s", arg);
		SCR_LoadPCX (name, &cin.pic, &palette, &cin.width, &cin.height);
		cin.pic_ready = cin.pic != NULL;
		cl.cinematicframe = -1;
		cl.cinematictime = 1;
		SCR_EndLoadingPlaque ();
		cls.state = ca_active;
		if (!cin.pic)
		{
			Com_Printf ("%s not found.\n", name);
			cl.cinematictime = 0;
		}
		else
		{
			memcpy (cl.cinematicpalette, palette, sizeof(cl.cinematicpalette));
			Z_Free (palette);
		}
		return;
	}

	Com_sprintf (name, sizeof(name), "video/%s", arg);
	length = FS_FOpenFile (name, &cl.cinematic_file);
	if (!cl.cinematic_file)
	{
//		Com_Error (ERR_DROP, "Cinematic %s not found.\n", name);
		SCR_FinishCinematic ();
		cl.cinematictime = 0;	// done
		return;
	}

	SCR_EndLoadingPlaque ();

	cls.state = ca_active;

	if (FS_IsSmacker (arg))
	{
		SCR_PlaySmacker (name, length);
		return;
	}

	cin_read (&width, 4);
	cin_read (&height, 4);
	cin.width = LittleLong(width);
	cin.height = LittleLong(height);

	cin_read (&cin.s_rate, 4);
	cin.s_rate = LittleLong(cin.s_rate);
	cin_read (&cin.s_width, 4);
	cin.s_width = LittleLong(cin.s_width);
	cin_read (&cin.s_channels, 4);
	cin.s_channels = LittleLong(cin.s_channels);

	/* what the frame buffers and the sound's are sized by is the file's */
	if (cin.width < 1 || cin.width > 1024 || cin.height < 1 || cin.height > 1024
			|| cin.s_rate < 1 || cin.s_rate > CIN_MAX_RATE
			|| (cin.s_width != 1 && cin.s_width != 2)
			|| (cin.s_channels != 1 && cin.s_channels != 2))
	{
		Com_Printf ("%s: not a cinematic that is played\n", name);
		rfclose (cl.cinematic_file);
		cl.cinematic_file = NULL;
		SCR_FinishCinematic ();
		cl.cinematictime = 0;	/* done */
		return;
	}

	Huff1TableInit ();
	cin.fps_num = 14;
	cin.fps_den = 1;

	cl.cinematicframe = 0;
	SCR_FirstFrames ();
}
