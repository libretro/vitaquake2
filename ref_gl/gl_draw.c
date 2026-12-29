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

/* draw.c */

typedef struct
{
	unsigned		width, height;			/* coordinates from main game */
} viddef_t;

#include "gl_local.h"
#include "../ref_common/r_image_common.h"

image_t		*refgl_draw_chars;

/*
===============
Draw_InitLocal
===============
*/
image_t	*Draw_FindPic (char *name);

void Draw_InitLocal (void)
{
	/* load console characters (don't bilerp characters) */
	refgl_draw_chars = Draw_FindPic ("conchars");
	/* (none, or one that would not load: the stand-in for any picture
	 * that is not there) */
	if (!refgl_draw_chars)
		refgl_draw_chars = r_notexture;
	if (!refgl_draw_chars)
		return;
	GL_Bind( refgl_draw_chars->texnum );
	qglTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
	qglTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
}


static void DrawQuad(float x, float y, float w, float h, float u, float v, float uw, float vh)
{
   float texcoord[2*4] = {u, v, u + uw, v, u + uw, v + vh, u, v + vh};
   float vertex[3*4] = {x,y,0.5f,x+w,y,0.5f, x+w, y+h,0.5f, x, y+h,0.5f};
   glVertexAttribPointerMapped(0, vertex);
   glVertexAttribPointerMapped(1, texcoord);
   GL_DrawPolygon(GL_TRIANGLE_FAN, 4);
}

static void DrawPic(float x, float y, float w, float h, float u, float v, float u2, float v2)
{
   float texcoord[2*4] = {u, v, u2, v, u2, v2, u, v2};
   float vertex[3*4] = {x,y,0.5f,x+w,y,0.5f, x+w, y+h,0.5f, x, y+h,0.5f};
   glVertexAttribPointerMapped(0, vertex);
   glVertexAttribPointerMapped(1, texcoord);
   GL_DrawPolygon(GL_TRIANGLE_FAN, 4);
}

static void DrawQuad_NoTex(float x, float y, float w, float h, float r, float g, float b, float a)
{
   float vertex[3*4] = {x,y,0.5f,x+w,y,0.5f, x+w, y+h,0.5f, x, y+h,0.5f};
   qglDisableClientState(GL_TEXTURE_COORD_ARRAY);
   qglColor4f(r, g, b, a);
   glVertexAttribPointerMapped(0, vertex);
   GL_DrawPolygon(GL_TRIANGLE_FAN, 4);
   qglEnableClientState(GL_TEXTURE_COORD_ARRAY);
}

/*
================
Draw_Char

Draws one 8*8 graphics character with 0 being transparent.
It can be clipped to the top of the screen to allow the console to be
smoothly scrolled off.
================
*/
void Draw_Char (int x, int y, int num, float factor)
{
	int				row, col;
	float			frow, fcol, size;

	num &= 255;
	
	if ( (num&127) == 32 )
		return;		/* space */

	if (y <= -8)
		return;			/* totally off screen */

	row = num>>4;
	col = num&15;

	frow = row*0.0625;
	fcol = col*0.0625;
	size = 0.0625;

	GL_Bind (refgl_draw_chars->texnum);
	
	DrawQuad(x, y, 8 * factor, 8 * factor, fcol, frow, size, size);

}

/*
=============
Draw_FindPic
=============
*/
image_t	*Draw_FindPic (char *name)
{
	image_t *gl;
	char	fullname[MAX_QPATH];

	if (name[0] != '/' && name[0] != '\\')
	{
		Com_sprintf (fullname, sizeof(fullname), "pics/%s.pcx", name);
		gl = GL_FindImage (fullname, it_pic, false);
		if (!gl && R_OtherPicName (name, fullname, sizeof(fullname)))
			gl = GL_FindImage (fullname, it_pic, false);
	}
	else
		gl = GL_FindImage (name+1, it_pic, false);

	return gl;
}

/*
=============
Draw_GetPicSize
=============
*/
void Draw_GetPicSize (int *w, int *h, char *pic)
{
	image_t *gl;

	gl = Draw_FindPic (pic);
	if (!gl)
	{
		*w = *h = -1;
		return;
	}
	*w = gl->width;
	*h = gl->height;
}

/*
=============
Draw_StretchPic
=============
*/
void Draw_StretchPic (int x, int y, int w, int h, char *pic)
{
	image_t *gl;

	gl = Draw_FindPic (pic);
	if (!gl)
	{
		ri.Con_Printf (PRINT_ALL, "Can't find pic: %s\n", pic);
		return;
	}

	GL_Bind (gl->texnum);
	DrawPic(x, y, w, h, gl->sl, gl->tl, gl->sh, gl->th);
}


/*
=============
Draw_Pic
=============
*/
void Draw_Pic (int x, int y, char *pic, float factor)
{
	image_t *gl;

	gl = Draw_FindPic (pic);
	if (!gl)
	{
		ri.Con_Printf (PRINT_ALL, "Can't find pic: %s\n", pic);
		return;
	}

	GL_Bind (gl->texnum);
	DrawPic(x, y, gl->width * factor, gl->height * factor, gl->sl, gl->tl, gl->sh, gl->th);
}

/*
=============
Draw_PicPart
=============
*/
void Draw_PicPart (int x, int y, char *pic, int sx, int sy, int w, int h, float factor)
{
	image_t	*gl;
	float	s, t;

	gl = Draw_FindPic (pic);
	if (!gl || sx < 0 || sy < 0 || sx + w > gl->width || sy + h > gl->height)
		return;

	s = (gl->sh - gl->sl) / gl->width;
	t = (gl->th - gl->tl) / gl->height;
	GL_Bind (gl->texnum);
	DrawPic(x, y, w * factor, h * factor, gl->sl + s * sx, gl->tl + t * sy, gl->sl + s * (sx + w), gl->tl + t * (sy + h));
}

/*
=============
Draw_TileClear

This repeats a 64*64 tile graphic to fill the screen around a sized down
refresh window.
=============
*/
void Draw_TileClear (int x, int y, int w, int h, char *pic)
{
	image_t	*image;

	image = Draw_FindPic (pic);
	if (!image)
	{
		ri.Con_Printf (PRINT_ALL, "Can't find pic: %s\n", pic);
		return;
	}

	GL_Bind (image->texnum);
	DrawQuad(x, y, w, h, x/64.0, y/64.0, w/64.0, h/64.0);
}


/*
=============
Draw_Fill

Fills a box of pixels with a single color
=============
*/
void Draw_Fill (int x, int y, int w, int h, int c)
{
	union
	{
		unsigned	c;
		byte     v[4];
	} color;

	if ((unsigned)c > 255)
		ri.Sys_Error (ERR_FATAL, "Draw_Fill: bad color");

	color.c = d_refgl_8to24table[c];

	qglDisable(GL_TEXTURE_2D);
	DrawQuad_NoTex(x, y, w, h, (color.v[0]) / 255.0f, (color.v[1]) / 255.0f, (color.v[2]) / 255.0f, 1.0f);
	qglEnable(GL_TEXTURE_2D);

	qglColor4f(1,1,1,1);
}

/*============================================================================= */

/*
================
Draw_FadeScreen

================
*/
void Draw_FadeScreen (int transparent)
{
	qglDisable(GL_TEXTURE_2D);
	qglEnable (GL_BLEND);
	DrawQuad_NoTex(0, 0, gl_vid.width, gl_vid.height, 0, 0, 0, transparent ? 0.8f : 1.0f);
	qglColor4f (1,1,1,1);
	qglEnable(GL_TEXTURE_2D);
	qglDisable (GL_BLEND);
}


/*==================================================================== */


/*
=============
Draw_StretchRaw
=============
*/
extern unsigned	r_rawpalette[256];

void Draw_StretchRaw (int x, int y, int w, int h, int cols, int rows, byte *data)
{
	uint32_t	*texels, *dest;
	int			i, j, tw, th;

	if (cols < 1 || rows < 1 || cols > 1024 || rows > 1024)
		return;
	/* a texel for every pixel there is, in a corner of a texture whose
	 * sides every device takes; the rest of that is never looked at */
	for (tw = 1; tw < cols; tw <<= 1)
		;
	for (th = 1; th < rows; th <<= 1)
		;

	GL_Bind (0);
	texels = GL_UploadDest (tw * th);
	for (i = 0; i < rows; i++, data += cols)
	{
		dest = texels + (size_t)i * tw;
		for (j = 0; j < cols; j++)
			dest[j] = r_rawpalette[data[j]];
	}

	qglTexImage2D(GL_TEXTURE_2D, 0, gl_tex_solid_format, tw, th, 0, GL_RGBA, GL_UNSIGNED_BYTE, texels);

	qglTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
	qglTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);

	qglDisable(GL_ALPHA_TEST);

	/* (from the middle of its first pixel to that of its last: nothing is
	 * mixed in from outside it) */
	DrawPic(x, y, w, h, 0.5f / tw, 0.5f / th, (cols - 0.5f) / tw, (rows - 0.5f) / th);

	qglEnable(GL_ALPHA_TEST);
}

