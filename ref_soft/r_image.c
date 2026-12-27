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

#include "r_local.h"
#include "../ref_common/r_image_common.h"
#include "../qcommon/qcheck.h"

#define	MAX_RIMAGES	1024
image_t		r_images[MAX_RIMAGES];
int			numr_images;


/*
===============
R_ImageList_f
===============
*/
void	R_ImageList_f (void)
{
	int		i;
	image_t	*image;
	int		texels;

	ri.Con_Printf (PRINT_ALL, "------------------\n");
	texels = 0;

	for (i=0, image=r_images ; i<numr_images ; i++, image++)
	{
		if (image->registration_sequence <= 0)
			continue;
		texels += image->width*image->height;
		switch (image->type)
		{
		case it_skin:
			ri.Con_Printf (PRINT_ALL, "M");
			break;
		case it_sprite:
			ri.Con_Printf (PRINT_ALL, "S");
			break;
		case it_wall:
			ri.Con_Printf (PRINT_ALL, "W");
			break;
		case it_pic:
			ri.Con_Printf (PRINT_ALL, "P");
			break;
		default:
			ri.Con_Printf (PRINT_ALL, " ");
			break;
		}

		ri.Con_Printf (PRINT_ALL,  " %3i %3i : %s\n",
			image->width, image->height, image->name);
	}
	ri.Con_Printf (PRINT_ALL, "Total texel count: %i\n", texels);
}

//=======================================================

image_t *R_FindFreeImage (void)
{
	image_t		*image;
	int			i;

	// find a free image_t
	for (i=0, image=r_images ; i<numr_images ; i++,image++)
	{
		if (!image->registration_sequence)
			break;
	}
	if (i == numr_images)
	{
		if (numr_images == MAX_RIMAGES)
			ri.Sys_Error (ERR_DROP, "MAX_RIMAGES");
		numr_images++;
	}
	image = &r_images[i];

	return image;
}

/*
================
SWR_LoadPic

================
*/
static image_t *SWR_LoadPic (char *name, byte *pic, int width, int height, imagetype_t type)
{
	image_t		*image;
	int			i, c, b;

	image = R_FindFreeImage ();
	if (strlen(name) >= sizeof(image->name))
		ri.Sys_Error (ERR_DROP, "Draw_LoadPic: \"%s\" is too long", name);
	strcpy (image->name, name);
	image->stands = 0;
	image->registration_sequence = refsoft_registration_sequence;

	image->width = width;
	image->height = height;
	image->type = type;

	c = width*height;
	image->pixels[0] = malloc (c);
	image->transparent = false;
	for (i=0 ; i<c ; i++)
	{
		b = pic[i];
		if (b == 255)
			image->transparent = true;
		image->pixels[0][i] = b;
	}

	return image;
}

/*
================
R_LoadWal
================
*/
image_t *R_LoadWal (char *name)
{
	miptex_t	*mt;
	int			ofs;
	image_t		*image;
	int			size;
	int			len;

	len = ri.FS_LoadFile (name, (void **)&mt);
	if (!mt)
	{
		ri.Con_Printf (PRINT_ALL, "R_LoadWal: can't load %s\n", name);
		return r_notexture_mip;
	}
	/* (its size and where its pixels are, before either is gone by) */
	{
		const char *wrong = "is shorter than its header";
		if (len >= (int)sizeof(miptex_t))
		{
			int w = LittleLong (mt->width), h = LittleLong (mt->height);
			wrong = QCheck_Wal (w, h, LittleLong (mt->offsets[0]),
				(w > 0 && h > 0 && w <= 4096 && h <= 4096) ? w*h * (256+64+16+4)/256 : 0, len);
		}
		if (wrong)
		{
			ri.Con_Printf (PRINT_ALL, "R_LoadWal: %s %s\n", name, wrong);
			ri.FS_FreeFile ((void *)mt);
			return r_notexture_mip;
		}
	}

	image = R_FindFreeImage ();
	strcpy (image->name, name);
	image->stands = 0;
	image->width = LittleLong (mt->width);
	image->height = LittleLong (mt->height);
	image->type = it_wall;
	image->registration_sequence = refsoft_registration_sequence;

	size = image->width*image->height * (256+64+16+4)/256;
	image->pixels[0] = malloc (size);
	image->pixels[1] = image->pixels[0] + image->width*image->height;
	image->pixels[2] = image->pixels[1] + image->width*image->height/4;
	image->pixels[3] = image->pixels[2] + image->width*image->height/16;

	ofs = LittleLong (mt->offsets[0]);
	memcpy ( image->pixels[0], (byte *)mt + ofs, size);

	ri.FS_FreeFile ((void *)mt);

	return image;
}


/*
================
R_LoadM8

A Heretic II texture, its colours those of the game's palette nearest
its own: a wall with the four mip levels a wall has here, anything else
a picture of its first.
================
*/
static image_t	*R_FindImageLoad (char *name, imagetype_t type);

static image_t *R_LoadM8 (char *name, imagetype_t type)
{
	byte		*raw;
	byte		remap[256];
	image_t		*image;
	int			len, i, j, best, bestdist, dist, dr, dg, db;
	unsigned	w, h, lw, lh, ofs, size, c;
	const byte	*in;
	byte		pal[768], *out;

	len = ri.FS_LoadFile (name, (void **)&raw);
	if (!raw)
		return NULL;

	w = h = 0;
	if (len >= 1040 && raw[0] == 2 && !raw[1] && !raw[2] && !raw[3])
	{
		w = raw[36] | (raw[37] << 8) | (raw[38] << 16) | ((unsigned)raw[39] << 24);
		h = raw[100] | (raw[101] << 8) | (raw[102] << 16) | ((unsigned)raw[103] << 24);
	}
	if (w < 1 || h < 1 || w > 4096 || h > 4096)
	{
		ri.Con_Printf (PRINT_ALL, "R_LoadM8: %s is not a texture\n", name);
		ri.FS_FreeFile ((void *)raw);
		return NULL;
	}

	for (i=0 ; i<768 ; i++)
		pal[i] = r_look_curve[raw[260+i]];
	for (i=0 ; i<256 ; i++)
	{
		best = 0;
		bestdist = 0x7fffffff;
		for (j=0 ; j<255 ; j++)
		{
			c = d_refsoft_8to24table[j];
			dr = (int)pal[i*3+0] - (int)(c & 255);
			dg = (int)pal[i*3+1] - (int)((c >> 8) & 255);
			db = (int)pal[i*3+2] - (int)((c >> 16) & 255);
			dist = dr*dr + dg*dg + db*db;
			if (dist < bestdist)
			{
				bestdist = dist;
				best = j;
			}
		}
		/* (a sprite is light on black: what is dark is not there) */
		if (!strncmp (name, "sprites/", 8) && pal[i*3+0] < 56 && pal[i*3+1] < 56 && pal[i*3+2] < 56)
			best = 255;
		remap[i] = (byte)best;
	}

	image = R_FindFreeImage ();
	strcpy (image->name, name);
	image->stands = 0;
	image->width = (int)w;
	image->height = (int)h;
	image->type = type;
	image->registration_sequence = refsoft_registration_sequence;
	image->transparent = false;

	size = w*h * (256+64+16+4)/256;
	image->pixels[0] = malloc (size);
	image->pixels[1] = image->pixels[0] + w*h;
	image->pixels[2] = image->pixels[1] + w*h/4;
	image->pixels[3] = image->pixels[2] + w*h/16;
	memset (image->pixels[0], 0, size);

	/* (a level the file does not hold is left black) */
	for (i=0 ; i<4 ; i++)
	{
		lw = w >> i;
		lh = h >> i;
		ofs = raw[164+i*4] | (raw[165+i*4] << 8) | (raw[166+i*4] << 16) | ((unsigned)raw[167+i*4] << 24);
		if (!lw || !lh || ofs < 1040 || ofs > (unsigned)len || lw*lh > (unsigned)len - ofs)
			continue;
		in = raw + ofs;
		out = image->pixels[i];
		for (c=0 ; c<lw*lh ; c++)
			out[c] = remap[in[c]];
	}

	ri.FS_FreeFile ((void *)raw);
	return image;
}

/*
================
R_NearestColor

The game palette's colour nearest one of 24 bits: found once for each of
32768 and kept.
================
*/
static short	nearest_color[32768];

static void R_NearestColorsFor (void)
{
	static unsigned	nearest_for;
	unsigned	sum;
	int			i;

	/* (the table is the palette's: another palette, another table) */
	for (i=0, sum=1 ; i<256 ; i++)
		sum = sum*31 + d_refsoft_8to24table[i];
	if (sum == nearest_for)
		return;
	for (i=0 ; i<32768 ; i++)
		nearest_color[i] = -1;
	nearest_for = sum;
}

static byte R_NearestColor (const byte *rgb)
{
	int			key = ((rgb[0] >> 3) << 10) | ((rgb[1] >> 3) << 5) | (rgb[2] >> 3);
	int			j, best, bestdist, dist, dr, dg, db;
	unsigned	c;

	if (nearest_color[key] < 0)
	{
		best = 0;
		bestdist = 0x7fffffff;
		for (j=0 ; j<255 ; j++)
		{
			c = d_refsoft_8to24table[j];
			dr = (int)rgb[0] - (int)(c & 255);
			dg = (int)rgb[1] - (int)((c >> 8) & 255);
			db = (int)rgb[2] - (int)((c >> 16) & 255);
			dist = dr*dr + dg*dg + db*db;
			if (dist < bestdist)
			{
				bestdist = dist;
				best = j;
			}
		}
		nearest_color[key] = (short)best;
	}
	return (byte)nearest_color[key];
}

byte R_ColorFor (const byte *rgb)
{
	R_NearestColorsFor ();
	return R_NearestColor (rgb);
}

static qboolean	keep_colors;

/* the pictures that are loaded from now on keep their own colors too */
void SWR_LoadColors (qboolean keep)
{
	keep_colors = keep;
}

/*
================
R_LoadM32

A 32-bit picture in the game's palette (Heretic II's, and all of Soldier
of Fortune's): each colour the nearest there is, and what is less than
half there not drawn. A wall gets its four mip levels, each the one
before with four texels made one, and keeps its own colours for a renderer
that draws in more than the palette's.
================
*/
static image_t *R_LoadM32 (char *name, imagetype_t type)
{
	byte		*pic, *out;
	image_t		*image;
	int			width, height, w, h, i, x, y;

	if (!strcmp (name + strlen (name) - 4, ".tga"))
		LoadTGA (name, &pic, &width, &height);
	else
		LoadM32 (name, &pic, &width, &height);
	if (!pic)
		return NULL;
	R_NearestColorsFor ();

	/* (a sky's side is 256 across here) */
	while (type == it_sky && width == height && width > 256)
		R_HalveRGBA (pic, &width, &height);

	/* (a wall is drawn by the 16 texels: a narrower one is laid out more
	 * than once) */
	while (type == it_wall && width && height && (width < 16 || height < 16))
	{
		int		across = width < 16 ? 2 : 1, down = height < 16 ? 2 : 1;
		byte	*more = (byte *)malloc (width*across * height*down * 4);

		if (!more)
			break;
		for (y=0 ; y<height*down ; y++)
			for (x=0 ; x<across ; x++)
				memcpy (more + (y*across + x)*width*4, pic + (y % height)*width*4, width*4);
		free (pic);
		pic = more;
		width *= across;
		height *= down;
	}

	if (type != it_wall || (width & 7) || (height & 7) || width < 16 || height < 16)
	{
		byte	*pic8 = (byte *)malloc (width*height);

		if (!pic8)
		{
			free (pic);
			return NULL;
		}
		for (i=0 ; i<width*height ; i++)
			pic8[i] = pic[i*4+3] < 128 ? 255 : R_NearestColor (pic + i*4);
		image = SWR_LoadPic (name, pic8, width, height, type);
		free (pic8);
		/* (a quad's is drawn in its own colours, and as much there as its
		 * alpha says) */
		if (keep_colors || name[0] == '+' || name[0] == '-')
		{
			image->rgb = (unsigned *)pic;
			return image;
		}
		free (pic);
		return image;
	}

	image = R_FindFreeImage ();
	image->stands = 0;
	strncpy (image->name, name, sizeof(image->name) - 1);
	image->name[sizeof(image->name) - 1] = 0;
	image->width = width;
	image->height = height;
	image->type = type;
	image->registration_sequence = refsoft_registration_sequence;
	image->transparent = false;
	image->pixels[0] = malloc (width*height * (256+64+16+4)/256);
	image->rgb = malloc (width*height * (256+64+16+4)/256 * sizeof(unsigned));
	for (i=0, w=width, h=height ; ; i++)
	{
		out = image->pixels[i];
		if (image->rgb)
			memcpy (image->rgb + (out - image->pixels[0]), pic, w*h*4);
		for (x=0 ; x<w*h ; x++)
		{
			if (pic[x*4+3] < 128)
				image->transparent = true;
			out[x] = pic[x*4+3] < 128 ? 255 : R_NearestColor (pic + x*4);
		}
		if (i == 3)
			break;
		image->pixels[i+1] = out + w*h;
		R_HalveRGBA (pic, &w, &h);
	}
	free (pic);
	return image;
}

/*
===============
R_FindImage

Finds or loads the given image
===============
*/
static image_t	*R_FindImageLoad (char *name, imagetype_t type)
{
	image_t	*image;
	int		i, len;
	byte	*pic, *palette;
	int		width, height;

	if (!name)
		return NULL;	// ri.Sys_Error (ERR_DROP, "R_FindImage: NULL name");
	len = strlen(name);
	if (len<5)
		return NULL;	// ri.Sys_Error (ERR_DROP, "R_FindImage: bad name: %s", name);

	// look for it
	for (i=0, image=r_images ; i<numr_images ; i++,image++)
	{
		if (R_ImageAskedAs(name, len, image->name, image->stands))
		{
			image->registration_sequence = refsoft_registration_sequence;
			return image;
		}
	}

	//
	// load the pic from disk
	//
	pic = NULL;
	palette = NULL;
	if (!strcmp(name+len-4, ".pcx") && ri.FS_LoadFile (name, NULL) < 0)
	{
		/* (Heretic II's skins and pictures: the name with .m8 or .m32) */
		char	s[128];

		image = NULL;
		if (len < (int)sizeof(s) - 1)
		{
			strcpy (s, name);
			s[len-3] = 'm'; s[len-2] = '8'; s[len-1] = 0;
			image = R_FindImageLoad (s, type);
			if (!image)
			{
				s[len-3] = 'm'; s[len-2] = '3'; s[len-1] = '2'; s[len] = 0;
				image = R_FindImageLoad (s, type);
			}
		}
		if (!image)
			return NULL;
		image->stands = R_ImageStands (name, image->name);
	}
	else if (!strcmp(name+len-4, ".pcx"))
	{
		LoadPCX (name, &pic, &palette, &width, &height);
		if (!pic)
			return NULL;	// ri.Sys_Error (ERR_DROP, "R_FindImage: can't load %s", name);
		image = SWR_LoadPic (name, pic, width, height, type);
	}
	else if (!strcmp(name+len-4, ".wal"))
	{
		image = NULL;
		if (ri.FS_LoadFile (name, NULL) < 0)
		{
			/* (Heretic II's walls: the name with .m8, and Soldier of
			 * Fortune's with .m32) */
			char	s[128];

			strncpy (s, name, sizeof(s) - 1);
			s[sizeof(s) - 1] = 0;
			if (len < (int)sizeof(s))
			{
				s[len-3] = 'm'; s[len-2] = '8'; s[len-1] = 0;
				image = R_FindImageLoad (s, type);
				if (!image && len < (int)sizeof(s) - 1)
				{
					strcpy (s + len - 3, "m32");
					image = R_FindImageLoad (s, type);
				}
			}
		}
		if (image)
			image->stands = R_ImageStands (name, image->name);
		else
			image = R_LoadWal (name);
	}
	else if (!strcmp(name+len-3, ".m8"))
	{
		image = R_LoadM8 (name, type);
	}
	else if (!strcmp(name+len-4, ".m32"))
	{
		image = R_LoadM32 (name, type);
	}
	else if (!strcmp(name+len-4, ".tga"))
	{
		/* (the skins of Soldier of Fortune's models) */
		if (strncmp (name, "ghoul/", 6))
			return NULL;	// ri.Sys_Error (ERR_DROP, "R_FindImage: can't load %s in software renderer", name);
		image = R_LoadM32 (name, type);
	}
	else
		return NULL;	// ri.Sys_Error (ERR_DROP, "R_FindImage: bad extension on: %s", name);

	if (pic)
		free(pic);
	if (palette)
		free(palette);

	return image;
}

image_t	*R_FindImage (char *name, imagetype_t type)
{
	image_t	*image;

	if (!name)
		return NULL;
	if (R_ImageKnownMissing(name))
		return NULL;
	image = R_FindImageLoad(name, type);
	if (!image)
		R_ImageNoteMissing(name);
	return image;
}



/*
===============
SWR_RegisterSkin
===============
*/
struct image_s *SWR_RegisterSkin (char *name)
{
	return R_FindImage (name, it_skin);
}


/*
================
R_FreeUnusedImages

Any image that was not touched on this registration sequence
will be freed.
================
*/
void R_FreeUnusedImages (void)
{
	int		i;
	image_t	*image;

	for (i=0, image=r_images ; i<numr_images ; i++, image++)
	{
		if (image->registration_sequence == refsoft_registration_sequence)
		{
			Com_PageInMemory ((byte *)image->pixels[0], image->width*image->height);
			continue;		// used this sequence
		}
		if (!image->registration_sequence)
			continue;		// free texture
		if (image->type == it_pic)
			continue;		// don't free pics
		// free it
		free (image->pixels[0]);	// the other mip levels just follow
		free (image->rgb);
		memset (image, 0, sizeof(*image));
	}
}



/*
===============
R_InitImages
===============
*/
void	R_InitImages (void)
{
	refsoft_registration_sequence = 1;
	R_InitLook ();
}

/*
===============
R_ShutdownImages
===============
*/
void	R_ShutdownImages (void)
{
	int		i;
	image_t	*image;

	R_ImageForgetMissing ();

	for (i=0, image=r_images ; i<numr_images ; i++, image++)
	{
		if (!image->registration_sequence)
			continue;		// free texture
		// free it
		free (image->pixels[0]);	// the other mip levels just follow
		free (image->rgb);
		memset (image, 0, sizeof(*image));
	}
}

