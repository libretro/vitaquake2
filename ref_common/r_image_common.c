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
