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

/* (what a skin has beside its colours is how it shines, unless its material
 * says it is what is seen through) */
static qboolean	tga_solid;

int		r_look;
byte	r_look_curve[256];

/*
=================
R_InitLook

Before a picture is read. The curve is what each game has it at when it is
new: Heretic II's middle tones are lighter by a gamma of a half, and Soldier of
Fortune's (default_video.cfg) is some brighter with more contrast. What the
player sets in the menu comes on top of it.
=================
*/
void R_InitLook (void)
{
	float	gamma, brightness, contrast, v, side;
	int		i, c;

	r_look = ri.Cvar_Get ("sof", "0", 0)->value ? LOOK_SOF : ri.Cvar_Get ("heretic2", "0", 0)->value ? LOOK_HERETIC2 : LOOK_QUAKE2;
	gamma = r_look == LOOK_HERETIC2 ? 0.5f : 1;
	brightness = contrast = r_look == LOOK_SOF ? 0.6f : 0.5f;
	contrast = (float)pow (1.5f - contrast, contrast < 0.5f ? 3 : 0.5);
	r_look_curve[0] = 0;
	for (i=1 ; i<256 ; i++)
	{
		if (r_look == LOOK_QUAKE2)
		{
			r_look_curve[i] = (byte)i;
			continue;
		}
		v = 255*(float)pow ((i + 0.5f)/255.5f, gamma) + 0.5f - 128;
		side = v < 0 ? -1.0f : 1.0f;
		c = (int)(128*(1 + side*(float)pow (v*side/128, contrast)) + 160*brightness - 80);
		r_look_curve[i] = (byte)(c < 0 ? 0 : c > 255 ? 255 : c);
	}
}

/* a picture of 32 bits as its game shows it */
static void R_LookAt (byte *rgba, int count)
{
	if (r_look == LOOK_QUAKE2)
		return;
	for ( ; count > 0 ; count--, rgba += 4)
	{
		rgba[0] = r_look_curve[rgba[0]];
		rgba[1] = r_look_curve[rgba[1]];
		rgba[2] = r_look_curve[rgba[2]];
	}
}

void R_LoadSolid (qboolean solid)
{
	tga_solid = solid;
}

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

	R_LookAt (targa_rgba, columns*rows);
	if (tga_solid)
		for (row=0 ; row<columns*rows ; row++)
			targa_rgba[row*4+3] = 255;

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

/* Pictures under another name than their .pcx, and which of the names */
#define OTHER_PICS 256

static struct
{
	char	name[MAX_QPATH];
	int		way;
} other_pics[OTHER_PICS];
static int  other_pic_count;

char R_ImageStands (const char *asked, const char *name)
{
	int len = (int)strlen(asked);

	/* (not what is shown for a picture that is broken) */
	return (len > 4 && !strncmp(asked, name, len - 3)) ? asked[len - 1] : 0;
}

qboolean R_ImageAskedAs (const char *asked, int len, const char *name, char stands)
{
	if (!stands || asked[len - 1] != stands)
		return !strcmp(asked, name);
	/* (.pcx and .wal are the two that others stand for) */
	return !strncmp(asked, name, len - 3) && (!strcmp(asked + len - 3, "pcx") || !strcmp(asked + len - 3, "wal"))
		&& !strchr(name + len - 3, '/') && !strchr(name + len - 3, '.');
}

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
	other_pic_count = 0;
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
				{
					byte	*c = *palette;

					memcpy (c, raw + 36 + 192 + 32, 768);
					for ( ; r_look != LOOK_QUAKE2 && c<*palette + 768 ; c++)
						*c = r_look_curve[*c];
				}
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
			/* (a sprite is light on black: what is dark is not there) */
			for (i = strncmp (name, "sprites/", 8) ? count : 0; i < count; i++)
			{
				int		c, most = 0;

				for (c = 0; c < 3; c++)
					if (out[i*4+c] > most)
						most = out[i*4+c];
				for (c = 0; most && c < 3; c++)
					out[i*4+c] = (byte)(out[i*4+c] * 255 / most);
				out[i*4+3] = (byte)most;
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

	/* (a quad's: ref.h) */
	char		kind = name[0];

	*pic = NULL;

	if (kind == '+' || kind == '-')
		name++;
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
				R_LookAt (*pic, (int)(w*h));
				/* (what darkens is black, and there where it is light) */
				for (ofs=0 ; kind == '-' && ofs<w*h*4 ; ofs+=4)
				{
					byte	*p = *pic + ofs;

					p[3] = (byte)((p[0] + p[1] + p[2])/3);
					p[0] = p[1] = p[2] = 0;
				}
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

static int flex_get (const int *from)
{
	return (int)h2_long ((const byte *)from);
}

static unsigned short flex_short (unsigned short value)
{
	const byte	*b = (const byte *)&value;

	return (unsigned short)(b[0] | (b[1] << 8));
}

/* (a float's bytes, little-endian, either way) */
static float flex_float (float value)
{
	int		bits;

	memcpy (&bits, &value, 4);
	bits = flex_get (&bits);
	memcpy (&value, &bits, 4);
	return value;
}

/*
==============
R_FlexNodes

The mesh nodes of a model that are drawn (bit n for node n). A player's
model holds everything a player can carry or wear, each in a node of
its own - 0 body, 1 back, 2 the staff at the hip and 3 the bow on the
back, 4 armour, 5 and 10 the arms, 6 and 11 the hands, 7 the hand that
holds a staff, 8 the staff and 9 the hellstaff, 12 the hand with the
bow, 13 and 14 the legs, 15 the head. The body is one model, and what is
in its hands another made of the same file (w_h2...), and what is worn
(a_h2...): names of files there are not, for the model beside them.
==============
*/
unsigned R_FlexNodes (const char *name)
{
	static const struct { const char *file; unsigned nodes; } held[] = {
		{ "w_h2hands", (1u << 2) | (1u << 6) | (1u << 11) },
		{ "w_h2staff", (1u << 7) | (1u << 8) | (1u << 11) },
		{ "w_h2hell",  (1u << 2) | (1u << 6) | (1u << 9) | (1u << 11) },
		{ "w_h2bow",   (1u << 2) | (1u << 6) | (1u << 12) },
		{ "a_h2armor", (1u << 4) }
	};
	/* (a monster's model has each thing one may be armed with: the elf's
	 * hammer, hoe and hook, the insects' spear and staff) */
	static const struct { const char *end; unsigned nodes; } armed[] = {
		{ "plaguelf/h2_hammer.md2", (1u << 1) | (1u << 4) | 0x7e0u },
		{ "plaguelf/h2_hoe.md2",    (1u << 1) | (1u << 2) | 0x7e0u },
		{ "plaguelf/h2_gaff.md2",   (1u << 1) | (1u << 3) | 0x7e0u },
		{ "male/h2_spear.md2",      0xffffu & ~((1u << 9) | (1u << 10)) },
		{ "female/h2_staff.md2",    0xffffu & ~((1u << 7) | (1u << 9)) }
	};
	const char	*file;
	int			i, len;

	if (!strncmp (name, "models/monsters/", 16))
	{
		len = (int)strlen (name);
		for (i = 0; i < (int)(sizeof(armed)/sizeof(armed[0])); i++)
		{
			int		endlen = (int)strlen (armed[i].end);

			if (len > endlen && !strcmp (name + len - endlen, armed[i].end))
				return armed[i].nodes;
		}
	}
	/* (Corvus in a scene: what he had in his hands is put away) */
	if (!strncmp (name, "models/player/", 14))
		return (1u << 0) | (1u << 1) | (1u << 2) | (1u << 5) | (1u << 6) | (1u << 10)
			| (1u << 11) | (1u << 13) | (1u << 14) | (1u << 15);
	if (strncmp (name, "players/", 8))
		return ~0u;
	file = strrchr (name, '/') + 1;
	for (i = 0; i < (int)(sizeof(held)/sizeof(held[0])); i++)
		if (!strncmp (file, held[i].file, strlen (held[i].file)))
			return held[i].nodes;
	return (1u << 0) | (1u << 1) | (1u << 5) | (1u << 10)
		| (1u << 13) | (1u << 14) | (1u << 15);
}

/*
==============
R_FlexFileName

The file a model that is not there is made of: Heretic II's .fm for an
.md2, and for what a player holds or wears the player's own. False if the
name is none of these.
==============
*/
qboolean R_FlexFileName (const char *name, char *out)
{
	int			len = (int)strlen (name);
	const char	*file;

	if (len <= 4 || len >= MAX_QPATH || strcmp (name + len - 4, ".md2"))
		return false;
	strcpy (out, name);
	file = strrchr (name, '/');
	if (file && ((!strncmp (name, "players/", 8)
		&& (!strncmp (file, "/w_h2", 5) || !strncmp (file, "/a_h2", 5)))
		|| (!strncmp (name, "models/monsters/", 16) && !strncmp (file, "/h2_", 4))))
	{
		if ((file - name) + 9 >= MAX_QPATH)
			return false;
		strcpy (out + (file - name), "/tris.fm");
		return true;
	}
	strcpy (out + len - 3, "fm");
	return true;
}

/*
==============
R_SpriteImageName

A sprite's picture as its file is named: Heretic II's sprites leave the
"sprites/" they are in out of it.
==============
*/
void R_SpriteImageName (char *name)
{
	char	full[MAX_SKINNAME + 8];
	int		len;

	name[MAX_SKINNAME - 1] = 0;
	len = (int)strlen (name);
	if (len < 4 || !strncmp (name, "sprites/", 8)
		|| (strcmp (name + len - 3, ".m8") && strcmp (name + len - 4, ".m32")))
		return;
	strcpy (full, "sprites/");
	strcpy (full + 8, name);
	if (len + 8 < MAX_SKINNAME)
		strcpy (name, full);
}

/*
==============
flex_compact

Leaves out of a model that is some of its nodes the vertices of the
others: a hand has no need of the 1400 poses of a whole body. num is the
header's counts, as R_FlexToAlias has them; the length it is then.
==============
*/
static int flex_compact (dmdl_t *out, const int *num, int numcmds)
{
	byte		*base = (byte *)out;
	byte		*used, *from, *to;
	short		*place;
	int			*cmd, *end;
	int			i, j, count, kept, stride, at, newend, ofs_tris, ofs_frames, ofs_cmds;
	unsigned short	index;

	ofs_tris   = flex_get (&out->ofs_tris);
	ofs_frames = flex_get (&out->ofs_frames);
	ofs_cmds   = flex_get (&out->ofs_glcmds);
	newend     = flex_get (&out->ofs_end);
	if (num[4] < 1 || num[4] > 0x7fff || num[2] != 40 + num[4]*4)
		return newend;
	used = (byte *)calloc (num[4], 1);
	if (!used)
		return newend;
	place = (short *)(void *)malloc (num[4]*sizeof(short));
	if (!place)
	{
		free (used);
		return newend;
	}

	/* (an index past the end, or commands that do not end, are for the
	 * model's own check to find: such a model is left as it is) */
	for (i = 0; i < num[6]; i++)
		for (j = 0; j < 3; j++)
		{
			memcpy (&index, base + ofs_tris + i*12 + j*2, 2);
			index = flex_short (index);
			if (index >= num[4])
				goto done;
			used[index] = 1;
		}
	cmd = (int *)(void *)(base + ofs_cmds);
	end = cmd + numcmds;
	while (cmd < end && (count = flex_get (cmd++)) != 0)
	{
		if (count == (int)0x80000000)
			goto done;
		if (count < 0)
			count = -count;
		if (count > (end - cmd) / 3)
			goto done;
		for (; count > 0; count--, cmd += 3)
		{
			i = flex_get (&cmd[2]);
			if (i < 0 || i >= num[4])
				goto done;
			used[i] = 1;
		}
	}

	for (i = 0, kept = 0; i < num[4]; i++)
		if (used[i])
			place[i] = (short)kept++;
	if (!kept || kept == num[4])
		goto done;

	for (i = 0; i < num[6]; i++)
		for (j = 0; j < 3; j++)
		{
			memcpy (&index, base + ofs_tris + i*12 + j*2, 2);
			index = flex_short ((unsigned short)place[flex_short (index)]);
			memcpy (base + ofs_tris + i*12 + j*2, &index, 2);
		}
	cmd = (int *)(void *)(base + ofs_cmds);
	while (cmd < end && (count = flex_get (cmd++)) != 0)
	{
		if (count < 0)
			count = -count;
		for (; count > 0; count--, cmd += 3)
			flex_put (&cmd[2], place[flex_get (&cmd[2])]);
	}

	/* (each frame moves down over what was left out of the ones before) */
	stride = 40 + kept*4;
	for (i = 0; i < num[8]; i++)
	{
		from = base + ofs_frames + i*num[2];
		to   = base + ofs_frames + i*stride;
		memmove (to, from, 40);
		for (j = 0, at = 40; j < num[4]; j++)
			if (used[j])
			{
				memmove (to + at, from + 40 + j*4, 4);
				at += 4;
			}
	}
	at = ofs_frames + num[8]*stride;
	memmove (base + at, base + ofs_cmds, numcmds*4);
	newend = at + numcmds*4;
	flex_put (&out->num_xyz, kept);
	flex_put (&out->framesize, stride);
	flex_put (&out->ofs_glcmds, at);
	flex_put (&out->ofs_end, newend);

done:
	free (place);
	free (used);
	return newend;
}

/*
==============
flex_scale

How large a model is drawn, of the size it is made. Heretic II's
entities have a size of their own, which this engine's have not: the
few that are made far from the size the game has them are made it as they
are read (their radius is 90 and 126, for 24 and 16).
==============
*/
static float flex_scale (const char *name)
{
	/* (the giant rat's is an ordinary one's with a skin of its own) */
	if (!strncmp (name, "models/monsters/rat/superduperat/", 33))
		return 2.0f;
	if (!strncmp (name, "models/spells/sphere/", 21))
		return 24.0f / 90.0f;
	if (!strncmp (name, "models/spells/maceball/", 23))
		return 16.0f / 126.0f;
	if (!strncmp (name, "models/objects/globe/", 21))
		return 1.75f;
	return 1.0f;
}

void *R_FlexToAlias (const void *in, int len, int *outlen, const char *name)
{
	const unsigned	nodes = R_FlexNodes (name);
	const float	size = flex_scale (name);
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
		|| num[7] > cmdsize / 4 || num[2] < 1 || (num[2] & 3) || num[8] > framesize / num[2])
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
	/* (a frame begins with its scale and where it is moved to) */
	for (i = 0; size != 1.0f && num[2] >= 24 && i < num[8]; i++)
	{
		float	place[6];
		int		k;

		memcpy (place, (byte *)out + n + i*num[2], sizeof(place));
		for (k = 0; k < 6; k++)
			place[k] = flex_float (flex_float (place[k]) * size);
		memcpy ((byte *)out + n + i*num[2], place, sizeof(place));
	}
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
	if (nodes != ~0u && num[9])
		n = flex_compact (out, num, numcmds);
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

/*
==============
R_OtherPicName

Pictures that are no .pcx: Heretic II's are .m32 or .m8, in pics or one
of three directories there, and Soldier of Fortune's .m32, in others.
Where one was found, or that it is nowhere, is kept: the status bar asks
in every frame.
==============
*/
qboolean R_OtherPicName (const char *name, char *path, int size)
{
	static const char	*dirs[] = { "", "misc/", "menu/", "icons/", "console/", "interface2/", "menus/status/" };
	const int			ways = 2 * (int)(sizeof(dirs) / sizeof(dirs[0]));
	int					i, n;

	if (strlen (name) >= MAX_QPATH)
		return false;
	for (i = 0; i < other_pic_count; i++)
		if (!strcmp (name, other_pics[i].name))
			break;
	n = i < other_pic_count ? other_pics[i].way : 0;
	for ( ; n < ways; n++)
	{
		Com_sprintf (path, size, "pics/%s%s.%s", dirs[n >> 1], name, (n & 1) ? "m8" : "m32");
		if (i < other_pic_count || ri.FS_LoadFile (path, NULL) >= 0)
			break;
	}
	if (i == other_pic_count)
	{
		if (i == OTHER_PICS)
			i = other_pic_count = 0;
		strcpy (other_pics[i].name, name);
		other_pics[i].way = n;
		other_pic_count++;
	}
	return n < ways;
}

qboolean R_SkyListed (const char *sky)
{
	char	name[MAX_QPATH];

	Com_sprintf (name, sizeof(name), "pics/sky/%s.txt", sky);
	return ri.FS_LoadFile (name, NULL) >= 0;
}

/*
==============
R_SkySideName

Soldier of Fortune's skies: a line for each side - right, back, left,
front, up, down - with a picture's name, or "none".
==============
*/
qboolean R_SkySideName (const char *sky, int side, char *path, int size)
{
	char	name[MAX_QPATH];
	byte	*text;
	int		len, i, n = 0;

	Com_sprintf (name, sizeof(name), "pics/sky/%s.txt", sky);
	len = ri.FS_LoadFile (name, (void **)&text);
	if (!text)
		return false;
	for (i=0 ; i<len && side ; i++)
		if (text[i] == '\n')
			side--;
	for ( ; i<len && text[i] > ' ' && n < (int)sizeof(name) - 1 ; i++)
		name[n++] = text[i];
	name[n] = 0;
	ri.FS_FreeFile (text);
	if (side || !n || !strcmp (name, "none"))
		return false;
	Com_sprintf (path, size, "%s.m32", name);
	return true;
}

/*
==============
R_HalveRGBA

A picture of half the size, each texel of it four made one, in place.
==============
*/
void R_HalveRGBA (byte *pic, int *width, int *height)
{
	int			w = *width, h = *height, x, y, c;
	const byte	*a;
	byte		*out = pic;

	for (y=0 ; y<h/2 ; y++)
		for (x=0 ; x<w/2 ; x++)
		{
			a = pic + (y*2*w + x*2)*4;
			for (c=0 ; c<4 ; c++)
				*out++ = (byte)((a[c] + a[c+4] + a[w*4+c] + a[w*4+c+4] + 2) >> 2);
		}
	*width = w/2;
	*height = h/2;
}
