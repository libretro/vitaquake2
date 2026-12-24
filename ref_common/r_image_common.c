#include <stdio.h>
#include <stdint.h>
#include <formats/image.h>
#include <formats/rjpeg.h>

#include "r_image_common.h"

extern refimport_t ri;
char	*suf[6] = {"rt", "bk", "lf", "ft", "up", "dn"};

/*
=================================================================

PCX LOADING

=================================================================
*/


/*
==============
LoadPCX
==============
*/
void LoadPCX (char *filename, byte **pic, byte **palette, int *width, int *height)
{
	byte	*raw;
	pcx_t	*pcx;
	int		x, y;
	int		len;
	int		dataByte, runLength;
	byte	*out, *pix;

	const byte *end;
	int		wide, high, bad = 0;

	*pic     = NULL;
	if (palette)
		*palette = NULL;

	/*
	 * load the file
	 */
	len = ri.FS_LoadFile (filename, (void **)&raw);
	if (!raw)
	{
		ri.Con_Printf (PRINT_DEVELOPER, "Bad pcx file %s\n", filename);
		return;
	}

	/*
	 * parse the PCX file
	 */
	pcx = (pcx_t *)raw;

	/* (a header, and the palette that closes the file, or it is no PCX) */
	if (len < (int)sizeof(pcx_t) + 768)
	{
		ri.Con_Printf (PRINT_ALL, "Bad pcx file %s\n", filename);
		ri.FS_FreeFile (pcx);
		return;
	}

    pcx->xmin = LittleShort(pcx->xmin);
    pcx->ymin = LittleShort(pcx->ymin);
    pcx->xmax = LittleShort(pcx->xmax);
    pcx->ymax = LittleShort(pcx->ymax);
    pcx->hres = LittleShort(pcx->hres);
    pcx->vres = LittleShort(pcx->vres);
    pcx->bytes_per_line = LittleShort(pcx->bytes_per_line);
    pcx->palette_type = LittleShort(pcx->palette_type);

	raw = &pcx->data;
	end = (const byte *)pcx + len;

	/* (the sizes are signed in the file: one below nothing is as bad
	 * as one too large) */
	if (pcx->manufacturer != 0x0a
		|| pcx->version != 5
		|| pcx->encoding != 1
		|| pcx->bits_per_pixel != 8
		|| pcx->xmax < 0
		|| pcx->ymax < 0
		|| pcx->xmax >= 640
		|| pcx->ymax >= 480)
	{
		ri.Con_Printf (PRINT_ALL, "Bad pcx file %s\n", filename);
		ri.FS_FreeFile (pcx);
		return;
	}

	wide = pcx->xmax + 1;
	high = pcx->ymax + 1;
	out = malloc ( wide * high );
	if (!out)
	{
		ri.FS_FreeFile (pcx);
		return;
	}

	pix = out;

	/* A run is cut at its row's end (one that went on was written over
	 * by the next row, and past the picture after the last), and the
	 * file's end stops the reading. */
	for (y=0 ; y<high && !bad ; y++, pix += wide)
	{
		for (x=0 ; x<wide ; )
		{
			if (raw >= end)
			{
				bad = 1;
				break;
			}
			dataByte = *raw++;

			if((dataByte & 0xC0) == 0xC0)
			{
				runLength = dataByte & 0x3F;
				if (raw >= end)
				{
					bad = 1;
					break;
				}
				dataByte = *raw++;
			}
			else
				runLength = 1;

			while(runLength-- > 0 && x < wide)
				pix[x++] = dataByte;
		}
	}

	if (bad)
	{
		ri.Con_Printf (PRINT_DEVELOPER, "PCX file %s was malformed", filename);
		free (out);
		ri.FS_FreeFile (pcx);
		return;
	}

	*pic = out;
	if (palette)
	{
		*palette = malloc(768);
		if (*palette)
			memcpy (*palette, (byte *)pcx + len - 768, 768);
	}

	if (width)
		*width = wide;
	if (height)
		*height = high;

	ri.FS_FreeFile (pcx);
}

/*
=========================================================

TARGA LOADING

=========================================================
*/

typedef struct _TargaHeader {
	unsigned char 	id_length, colormap_type, image_type;
	unsigned short	colormap_index, colormap_length;
	unsigned char	colormap_size;
	unsigned short	x_origin, y_origin, width, height;
	unsigned char	pixel_size, attributes;
} TargaHeader;

/*
=============
LoadTGA
=============
*/
void LoadTGA (char *name, byte **pic, int *width, int *height)
{
	int		columns, rows, numPixels;
	byte	*pixbuf;
	int		row, column;
	byte	*buf_p;
	byte	*buf_end;
	int		bpp;
	byte	*buffer;
	int		length;
	TargaHeader		targa_header;
	byte			*targa_rgba;
	byte tmp[2];

	*pic = NULL;

	/*
	 * load the file
	 */
	length = ri.FS_LoadFile (name, (void **)&buffer);
	if (!buffer)
	{
		ri.Con_Printf (PRINT_DEVELOPER, "Bad tga file %s\n", name);
		return;
	}
	/* (its header, or it is not one) */
	if (length < 18)
	{
		ri.Con_Printf (PRINT_ALL, "Bad tga file %s\n", name);
		ri.FS_FreeFile (buffer);
		return;
	}
	buf_end = buffer + length;

	buf_p = buffer;

	targa_header.id_length = *buf_p++;
	targa_header.colormap_type = *buf_p++;
	targa_header.image_type = *buf_p++;
	
	tmp[0] = buf_p[0];
	tmp[1] = buf_p[1];
	targa_header.colormap_index = LittleShort ( *((short *)tmp) );
	buf_p+=2;
	tmp[0] = buf_p[0];
	tmp[1] = buf_p[1];
	targa_header.colormap_length = LittleShort ( *((short *)tmp) );
	buf_p+=2;
	targa_header.colormap_size = *buf_p++;
	targa_header.x_origin = LittleShort ( *((short *)buf_p) );
	buf_p+=2;
	targa_header.y_origin = LittleShort ( *((short *)buf_p) );
	buf_p+=2;
	targa_header.width = LittleShort ( *((short *)buf_p) );
	buf_p+=2;
	targa_header.height = LittleShort ( *((short *)buf_p) );
	buf_p+=2;
	targa_header.pixel_size = *buf_p++;
	targa_header.attributes = *buf_p++;

	if (targa_header.image_type!=2 
		&& targa_header.image_type!=10) 
		ri.Sys_Error (ERR_DROP, "LoadTGA: Only type 2 and 10 targa RGB images supported\n");

	if (targa_header.colormap_type !=0 
		|| (targa_header.pixel_size!=32 && targa_header.pixel_size!=24))
		ri.Sys_Error (ERR_DROP, "LoadTGA: Only 32 or 24 bit images supported (no colormaps)\n");

	columns = targa_header.width;
	rows = targa_header.height;
	numPixels = columns * rows;

	if (width)
		*width = columns;
	if (height)
		*height = rows;

	if (targa_header.id_length != 0)
		buf_p += targa_header.id_length;  /* skip TARGA image comment */

	/* A size that is one, and for a picture that is not packed all of
	 * its pixels in the file; a packed one is watched as it is read. */
	bpp = targa_header.pixel_size / 8;
	if (   columns < 1 || rows < 1 || columns > 4096 || rows > 4096
		|| buf_p > buf_end
		|| (targa_header.image_type == 2 && (buf_end - buf_p) / bpp < numPixels))
	{
		ri.Con_Printf (PRINT_ALL, "Bad tga file %s\n", name);
		ri.FS_FreeFile (buffer);
		return;
	}

	targa_rgba = calloc (numPixels, 4);
	if (!targa_rgba)
	{
		ri.FS_FreeFile (buffer);
		return;
	}
	*pic = targa_rgba;
	
	if (targa_header.image_type==2)
   {
      /* Uncompressed, RGB images */
		for(row=rows-1; row>=0; row--)
      {
			pixbuf = targa_rgba + row*columns*4;
			for(column=0; column<columns; column++)
         {
            unsigned char red       = 0;
            unsigned char green     = 0;
            unsigned char blue      = 0;
            unsigned char alphabyte = 0;
            switch (targa_header.pixel_size)
            {
               case 24:

                  blue = *buf_p++;
                  green = *buf_p++;
                  red = *buf_p++;
                  *pixbuf++ = red;
                  *pixbuf++ = green;
                  *pixbuf++ = blue;
                  *pixbuf++ = 255;
                  break;
               case 32:
                  blue = *buf_p++;
                  green = *buf_p++;
                  red = *buf_p++;
                  alphabyte = *buf_p++;
                  *pixbuf++ = red;
                  *pixbuf++ = green;
                  *pixbuf++ = blue;
                  *pixbuf++ = alphabyte;
                  break;
            }
         }
		}
	}
	else if (targa_header.image_type==10)
   {
      /* Runlength encoded RGB images */
      unsigned char red          = 0;
      unsigned char green        = 0;
      unsigned char blue         = 0;
      unsigned char alphabyte    = 0;
      unsigned char packetHeader = 0;
      unsigned char packetSize   = 0;
      unsigned char j;

      for(row=rows-1; row>=0; row--)
      {
         pixbuf = targa_rgba + row*columns*4;
         for(column=0; column<columns; )
         {
            /* (the file ends: what is not there stays as it was made) */
            if (buf_end - buf_p < 1 + bpp)
               goto breakOut;
            packetHeader= *buf_p++;
            packetSize = 1 + (packetHeader & 0x7f);
            if (!(packetHeader & 0x80) && buf_end - buf_p < bpp * (int)packetSize)
               goto breakOut;
            if (packetHeader & 0x80)
            {
               /* run-length packet */
               switch (targa_header.pixel_size)
               {
                  case 24:
                     blue = *buf_p++;
                     green = *buf_p++;
                     red = *buf_p++;
                     alphabyte = 255;
                     break;
                  case 32:
                     blue = *buf_p++;
                     green = *buf_p++;
                     red = *buf_p++;
                     alphabyte = *buf_p++;
                     break;
               }

               for(j=0;j<packetSize;j++)
               {
                  *pixbuf++=red;
                  *pixbuf++=green;
                  *pixbuf++=blue;
                  *pixbuf++=alphabyte;
                  column++;
                  if (column==columns)
                  {
                     /* run spans across rows */
                     column=0;
                     if (row>0)
                        row--;
                     else
                        goto breakOut;
                     pixbuf = targa_rgba + row*columns*4;
                  }
               }
            }
            else
            {
               /* non run-length packet */
               for(j=0;j<packetSize;j++)
               {
                  switch (targa_header.pixel_size)
                  {
                     case 24:
                        blue = *buf_p++;
                        green = *buf_p++;
                        red = *buf_p++;
                        *pixbuf++ = red;
                        *pixbuf++ = green;
                        *pixbuf++ = blue;
                        *pixbuf++ = 255;
                        break;
                     case 32:
                        blue = *buf_p++;
                        green = *buf_p++;
                        red = *buf_p++;
                        alphabyte = *buf_p++;
                        *pixbuf++ = red;
                        *pixbuf++ = green;
                        *pixbuf++ = blue;
                        *pixbuf++ = alphabyte;
                        break;
                  }
                  column++;
                  if (column==columns)
                  {
                     /* pixel packet run spans across rows */
                     column=0;
                     if (row>0)
                        row--;
                     else
                        goto breakOut;
                     pixbuf = targa_rgba + row*columns*4;
                  }						
               }
            }
         }
breakOut:;
      }
   }

	ri.FS_FreeFile (buffer);
}

/*
==============
LoadJPG
==============
*/
void LoadJPG (char *filename, byte **pic, int *width, int *height)
{
	byte     *rawdata = NULL;
	void     *pixels  = NULL;
	rjpeg_t  *jpg;
	unsigned  w       = 0;
	unsigned  h       = 0;
	int       ret;
	int       rawsize = ri.FS_LoadFile(filename, (void **)&rawdata);

	if (!rawdata)
	{
		ri.Con_Printf (PRINT_DEVELOPER, "Bad jpg file %s\n", filename);
		return;
	}

	jpg = (rawsize > 0) ? rjpeg_alloc() : NULL;
	if (     !jpg
			|| !rjpeg_set_buf_ptr(jpg, rawdata, (size_t)rawsize)
			|| !rjpeg_start(jpg))
	{
		ri.Con_Printf(PRINT_ALL, "Bad jpg file %s\n", filename);
		rjpeg_free(jpg);
		ri.FS_FreeFile(rawdata);
		return;
	}

	/* Four bytes a pixel in red, green, blue, alpha order */
	do
	{
		ret = rjpeg_process_image(jpg, &pixels, (size_t)rawsize,
				&w, &h, true);
	} while (ret == IMAGE_PROCESS_NEXT);

	rjpeg_free(jpg);
	ri.FS_FreeFile(rawdata);

	if (ret != IMAGE_PROCESS_END || !pixels || !w || !h)
	{
		ri.Con_Printf(PRINT_ALL, "Bad jpg file %s\n", filename);
		if (pixels)
			free(pixels);
		return;
	}

	*width  = (int)w;
	*height = (int)h;
	*pic    = (byte *)pixels;
}

/*
=================================================================

IMAGES THAT ARE NOT THERE

=================================================================
*/

#define MISSING_IMAGES 128

static char missing_images[MISSING_IMAGES][MAX_QPATH];
static int  missing_image_count;

qboolean R_ImageKnownMissing (const char *name)
{
	int i;

	for (i = 0; i < missing_image_count; i++)
		if (!strcmp(name, missing_images[i]))
			return true;
	return false;
}

void R_ImageNoteMissing (const char *name)
{
	if (strlen(name) >= MAX_QPATH || R_ImageKnownMissing(name))
		return;
	if (missing_image_count == MISSING_IMAGES)
		missing_image_count = 0;
	strcpy(missing_images[missing_image_count++], name);
}

void R_ImageForgetMissing (void)
{
	missing_image_count = 0;
}

/*
=================================================================

HERETIC II'S FILES

A wall texture or skin is an .m8 (8 bits, sixteen mip levels, a palette
of its own) or an .m32 (32 bits); a model is an .fm, the same frames,
texture coordinates, triangles and draw commands a Quake II model has,
each in a chunk with a name.

=================================================================
*/

#define M8_HEADER	1040	/* version, name[32], 16 widths, heights and offsets, animname[32], palette, flags, contents, value */
#define M32_HEADER	968

static unsigned h2_long (const byte *p)
{
	return p[0] | (p[1] << 8) | (p[2] << 16) | ((unsigned)p[3] << 24);
}

/*
==============
LoadM8

The first mip level and the texture's palette (768 bytes), as LoadPCX
gives a picture.
==============
*/
void LoadM8 (char *name, byte **pic, byte **palette, int *width, int *height)
{
	byte		*raw;
	int			len;
	unsigned	w, h, ofs;

	*pic = NULL;
	if (palette)
		*palette = NULL;

	len = ri.FS_LoadFile (name, (void **)&raw);
	if (!raw)
		return;

	if (len >= M8_HEADER && h2_long (raw) == 2)
	{
		w = h2_long (raw + 36);
		h = h2_long (raw + 36 + 64);
		ofs = h2_long (raw + 36 + 128);
		if (w >= 1 && h >= 1 && w <= 4096 && h <= 4096
			&& ofs >= M8_HEADER && ofs <= (unsigned)len && w*h <= (unsigned)len - ofs)
		{
			*pic = (byte *)malloc (w*h);
			if (*pic)
			{
				memcpy (*pic, raw + ofs, w*h);
				if (palette && (*palette = (byte *)malloc (768)) != NULL)
					memcpy (*palette, raw + 36 + 192 + 32, 768);
				*width = (int)w;
				*height = (int)h;
			}
		}
	}
	if (!*pic)
		ri.Con_Printf (PRINT_ALL, "LoadM8: %s is not a texture\n", name);

	ri.FS_FreeFile (raw);
}

/*
==============
LoadM8RGBA

The same in 32 bits, by the texture's palette.
==============
*/
void LoadM8RGBA (char *name, byte **pic, int *width, int *height)
{
	byte	*pic8, *pal, *out;
	int		i, count;

	*pic = NULL;
	LoadM8 (name, &pic8, &pal, width, height);
	if (pic8 && pal)
	{
		count = *width * *height;
		out = (byte *)malloc (count * 4);
		if (out)
		{
			for (i = 0; i < count; i++)
			{
				out[i*4+0] = pal[pic8[i]*3+0];
				out[i*4+1] = pal[pic8[i]*3+1];
				out[i*4+2] = pal[pic8[i]*3+2];
				out[i*4+3] = 255;
			}
			*pic = out;
		}
	}
	if (pic8)
		free (pic8);
	if (pal)
		free (pal);
}

/*
==============
LoadM32
==============
*/
void LoadM32 (char *name, byte **pic, int *width, int *height)
{
	byte		*raw;
	int			len;
	unsigned	w, h, ofs;

	*pic = NULL;

	len = ri.FS_LoadFile (name, (void **)&raw);
	if (!raw)
		return;

	if (len >= M32_HEADER && h2_long (raw) == 4)
	{
		w = h2_long (raw + 516);
		h = h2_long (raw + 516 + 64);
		ofs = h2_long (raw + 516 + 128);
		if (w >= 1 && h >= 1 && w <= 4096 && h <= 4096
			&& ofs >= M32_HEADER && ofs <= (unsigned)len && w*h <= ((unsigned)len - ofs) / 4)
		{
			*pic = (byte *)malloc (w*h*4);
			if (*pic)
			{
				memcpy (*pic, raw + ofs, w*h*4);
				*width = (int)w;
				*height = (int)h;
			}
		}
	}
	if (!*pic)
		ri.Con_Printf (PRINT_ALL, "LoadM32: %s is not a texture\n", name);

	ri.FS_FreeFile (raw);
}

/*
==============
R_FlexToAlias

A Quake II model made of an .fm's chunks, for the loaders there are: NULL
when the file is not one, or says more than it holds. The model's draw
commands are those of its mesh nodes, one list after the other. (The
loaders check what the tables say, as they do a model's of their own.)
==============
*/
static const byte *flex_chunk (const byte *buf, int len, const char *name, int version, int *size)
{
	int		pos = 0, csize;
	char	cname[32];

	while (len - pos >= 40)
	{
		memcpy (cname, buf + pos, 32);
		cname[31] = 0;
		csize = (int)h2_long (buf + pos + 36);
		if (csize < 0 || csize > len - pos - 40)
			return NULL;
		if (!strcmp (cname, name))
		{
			if ((int)h2_long (buf + pos + 32) != version)
				return NULL;
			*size = csize;
			return buf + pos + 40;
		}
		pos += 40 + csize;
	}
	return NULL;
}

qboolean R_IsFlexModel (const void *buf, int len)
{
	return len >= 40 && !memcmp (buf, "header\0", 7);
}

/* (a number as the file has it, whatever the machine's order is) */
static void flex_put (int *to, int value)
{
	byte	*b = (byte *)to;

	b[0] = value & 255;
	b[1] = (value >> 8) & 255;
	b[2] = (value >> 16) & 255;
	b[3] = (value >> 24) & 255;
}

/*
==============
R_FlexNodes

The mesh nodes of a model that are drawn (bit n for node n). A player's
model holds everything a player can carry or wear, each in a node of
its own - body, back, the staff stowed and the bow stowed, armour, the
arms, the hands as they cast, the staff in hand and its two blades, the
bow in hand, the legs, the head: what is drawn is the body with the
staff stowed, until a node is something the game sets for each player.
==============
*/
unsigned R_FlexNodes (const char *name)
{
	if (!strncmp (name, "players/", 8))
		return (1u << 0) | (1u << 1) | (1u << 2) | (1u << 5) | (1u << 10)
			| (1u << 13) | (1u << 14) | (1u << 15);
	return ~0u;
}

void *R_FlexToAlias (const void *in, int len, int *outlen, unsigned nodes)
{
	const byte	*buf = (const byte *)in;
	const byte	*head, *skins, *st, *tris, *frames, *cmds, *nodes_data;
	int			headsize, skinsize = 0, stsize, trisize, framesize, cmdsize, nodesize = 0;
	int			num[10], i, n, total, start, count, numcmds;
	dmdl_t		*out;
	int			*outcmd;

	head = flex_chunk (buf, len, "header", 2, &headsize);
	if (!head || headsize < 40)
		return NULL;
	/* skinwidth, skinheight, framesize, then the counts of skins, xyz, st,
	 * tris, glcmds, frames and mesh nodes */
	for (i = 0; i < 10; i++)
	{
		num[i] = (int)h2_long (head + i*4);
		if (num[i] < 0 || num[i] > 0x100000)
			return NULL;
	}

	skins  = flex_chunk (buf, len, "skin", 1, &skinsize);
	st     = flex_chunk (buf, len, "st coord", 1, &stsize);
	tris   = flex_chunk (buf, len, "tris", 1, &trisize);
	frames = flex_chunk (buf, len, "frames", 1, &framesize);
	cmds   = flex_chunk (buf, len, "glcmds", 1, &cmdsize);
	nodes_data = flex_chunk (buf, len, "mesh nodes", 3, &nodesize);
	if (!st || !tris || !frames || !cmds)
		return NULL;
	if (!skins)
		num[3] = 0;
	if (num[3] > skinsize / MAX_SKINNAME || num[5] > stsize / 4 || num[6] > trisize / 12
		|| num[7] > cmdsize / 4 || num[2] < 1 || num[8] > framesize / num[2])
		return NULL;
	if (!nodes_data || nodesize / 516 < num[9])
		num[9] = 0;

	/* (the draw commands and one to end them; a model of 16 MB is none) */
	if (num[8] > 0x1000000 / num[2])
		return NULL;
	total = (int)sizeof(dmdl_t) + num[3]*MAX_SKINNAME + num[5]*4 + num[6]*12
		+ num[8]*num[2] + (num[7] + 1)*4;
	out = (dmdl_t *)malloc (total);
	if (!out)
		return NULL;

	flex_put (&out->ident, IDALIASHEADER);
	flex_put (&out->version, ALIAS_VERSION);
	flex_put (&out->skinwidth, num[0]);
	flex_put (&out->skinheight, num[1]);
	flex_put (&out->framesize, num[2]);
	flex_put (&out->num_skins, num[3]);
	flex_put (&out->num_xyz, num[4]);
	flex_put (&out->num_st, num[5]);
	flex_put (&out->num_tris, num[6]);
	flex_put (&out->num_frames, num[8]);

	n = (int)sizeof(dmdl_t);
	flex_put (&out->ofs_skins, n);
	if (num[3])
	{
		/* (the game writes a skin's directories with either slash) */
		memcpy ((byte *)out + n, skins, num[3]*MAX_SKINNAME);
		for (i = 0; i < num[3]*MAX_SKINNAME; i++)
			if (((char *)out)[n + i] == '\\')
				((char *)out)[n + i] = '/';
	}
	n += num[3]*MAX_SKINNAME;
	flex_put (&out->ofs_st, n);
	memcpy ((byte *)out + n, st, num[5]*4);
	n += num[5]*4;
	flex_put (&out->ofs_tris, n);
	if (num[9])
	{
		/* (the triangles of the nodes that are drawn: a node has a bit
		 * for each of the model's) */
		int		kept = 0, t;

		for (t = 0; t < num[6]; t++)
		{
			for (i = 0; i < num[9]; i++)
				if ((i >= 32 || (nodes & (1u << i))) && t < 2048
					&& ((nodes_data[i*516 + (t >> 3)] >> (t & 7)) & 1))
					break;
			if (i < num[9])
			{
				memcpy ((byte *)out + n + kept*12, tris + t*12, 12);
				kept++;
			}
		}
		/* (nodes that name no triangle are no account of the model's) */
		if (kept)
		{
			num[6] = kept;
			flex_put (&out->num_tris, kept);
		}
		else
			memcpy ((byte *)out + n, tris, num[6]*12);
	}
	else
		memcpy ((byte *)out + n, tris, num[6]*12);
	n += num[6]*12;
	flex_put (&out->ofs_frames, n);
	memcpy ((byte *)out + n, frames, num[8]*num[2]);
	n += num[8]*num[2];
	flex_put (&out->ofs_glcmds, n);

	outcmd = (int *)((byte *)out + n);
	numcmds = 0;
	if (num[9])
	{
		for (i = 0; i < num[9]; i++)
		{
			/* (a node: 256 bytes of its triangles, 256 of its vertices,
			 * then where its commands start and how many they are) */
			start = nodes_data[i*516 + 512] | (nodes_data[i*516 + 513] << 8);
			count = nodes_data[i*516 + 514] | (nodes_data[i*516 + 515] << 8);
			if (start + count > num[7] || numcmds + count > num[7])
			{
				free (out);
				return NULL;
			}
			if (count && !h2_long (cmds + (start + count - 1)*4))
				count--;	/* (its end is not the model's) */
			if (i < 32 && !(nodes & (1u << i)))
				continue;
			memcpy (outcmd + numcmds, cmds + start*4, count*4);
			numcmds += count;
		}
	}
	else
	{
		memcpy (outcmd, cmds, num[7]*4);
		numcmds = num[7];
	}
	outcmd[numcmds++] = 0;
	n += numcmds*4;

	flex_put (&out->num_glcmds, numcmds);
	flex_put (&out->ofs_end, n);
	*outlen = n;
	return out;
}

/*
=================================================================

A PALETTE WHERE THE GAME HAS NONE

Heretic II's pictures each carry a palette of their own and the game has
no pics/colormap.pcx: the software renderer, and anything drawn by
palette index, is given a palette made here - a cube of six levels of
red, green and blue, and greys between them - and the software
renderer the colour map it lights and blends by.

=================================================================
*/
void R_SynthPalette (byte *pal)
{
	static const byte	level[6] = { 0, 51, 102, 153, 204, 255 };
	int		i, r, g, b;

	i = 0;
	for (r = 0; r < 6; r++)
		for (g = 0; g < 6; g++)
			for (b = 0; b < 6; b++)
			{
				pal[i*3+0] = level[r];
				pal[i*3+1] = level[g];
				pal[i*3+2] = level[b];
				i++;
			}
	/* (39 greys in the steps the cube leaves out; the last index is the
	 * one pictures use for nothing drawn) */
	for (; i < 255; i++)
		pal[i*3+0] = pal[i*3+1] = pal[i*3+2] = (byte)(((i - 216) * 255 + 19) / 39);
	pal[255*3+0] = pal[255*3+1] = pal[255*3+2] = 0;
}

static int synth_nearest (const byte *pal, int r, int g, int b)
{
	int		i, best = 0, bestdist = 0x7fffffff, dist, dr, dg, db;

	for (i = 0; i < 255; i++)
	{
		dr = r - pal[i*3+0];
		dg = g - pal[i*3+1];
		db = b - pal[i*3+2];
		dist = dr*dr + dg*dg + db*db;
		if (dist < bestdist)
		{
			bestdist = dist;
			best = i;
		}
	}
	return best;
}

/*
==============
R_SynthColormap

256 colours wide: 64 rows of light, from twice as bright to black, then
256 rows that are each colour mixed with every other. malloc'd, as
LoadPCX gives the game's own.
==============
*/
byte *R_SynthColormap (const byte *pal)
{
	byte	*map = (byte *)malloc (256 * (64 + 256));
	int		l, c, d, r, g, b;

	if (!map)
		return NULL;

	for (l = 0; l < 64; l++)
		for (c = 0; c < 256; c++)
		{
			r = pal[c*3+0] * (63 - l) * 2 / 63;
			g = pal[c*3+1] * (63 - l) * 2 / 63;
			b = pal[c*3+2] * (63 - l) * 2 / 63;
			if (r > 255) r = 255;
			if (g > 255) g = 255;
			if (b > 255) b = 255;
			map[l*256 + c] = (c == 255) ? 255 : (byte)synth_nearest (pal, r, g, b);
		}

	for (c = 0; c < 256; c++)
		for (d = 0; d < 256; d++)
			map[(64 + c)*256 + d] = (byte)synth_nearest (pal,
				(pal[c*3+0] + pal[d*3+0]) >> 1,
				(pal[c*3+1] + pal[d*3+1]) >> 1,
				(pal[c*3+2] + pal[d*3+2]) >> 1);
	return map;
}
