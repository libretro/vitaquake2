/*
 * This file is part of vitaQuakeII and is distributed under the terms of
 * the GNU General Public License, version 2 or later (see LICENSE).
 */

/* The levels of Soldier of Fortune, version 46 of the format.
 *
 * They are Quake II's but for the faces, which say how their light samples
 * lie (one for every 16 texels or every 32, either way), the leafs, which
 * name a volume of fog, and three lumps more. A level is made into the
 * version 38 all else reads as it is loaded: the samples are spread to one
 * every 16 texels, from where a loader takes a face to begin. */

#include "qcommon.h"

#define BSP46_LUMPS		22
#define BSP46_HEADER	(8 + 8*BSP46_LUMPS)
#define BSP46_FACE		44
#define BSP46_LEAF		32
#define BSP46_LAMP		36
#define BSP46_PIECE		8
#define BSP46_FOG		76
#define LUMP46_PIECES	19
#define LUMP46_LAMPS	20
#define LUMP46_FOGS		21
#define MORE_MAGIC		0x45524f4d
#define MORE_HEAD		24

typedef struct
{
	const byte	*data;		/* the file */
	int			ofs[BSP46_LUMPS], len[BSP46_LUMPS];
} bsp46_t;

static int b46_long (const byte *p)
{
	return (int)((unsigned)p[0] | ((unsigned)p[1] << 8) | ((unsigned)p[2] << 16) | ((unsigned)p[3] << 24));
}

static int b46_short (const byte *p)
{
	return (short)(p[0] | (p[1] << 8));
}

static float b46_float (const byte *p)
{
	union { int i; float f; } u;

	u.i = b46_long (p);
	return u.f;
}

static void b46_put (byte *p, int v)
{
	p[0] = (byte)v;
	p[1] = (byte)((unsigned)v >> 8);
	p[2] = (byte)((unsigned)v >> 16);
	p[3] = (byte)((unsigned)v >> 24);
}

/*
=================
B46_FaceGrid

Where a loader has a face's samples begin and how many there are, from the
face's corners as CalcSurfaceExtents goes about it. False: the file is not
right.
=================
*/
static qboolean B46_FaceGrid (const bsp46_t *b, const byte *face, int *first, int *count)
{
	const byte	*tex, *v;
	float	mins[2], maxs[2], vecs[2][4], val, x, y, z;
	int		firstedge = b46_long (face + 4), numedges = b46_short (face + 8);
	int		texinfo = b46_short (face + 10);
	int		i, j, e;

	if (texinfo < 0 || texinfo >= b->len[LUMP_TEXINFO] / 76 || numedges < 0
		|| firstedge < 0 || firstedge > b->len[LUMP_SURFEDGES] / 4 - numedges)
		return false;
	tex = b->data + b->ofs[LUMP_TEXINFO] + texinfo*76;
	for (j=0 ; j<2 ; j++)
	{
		mins[j] = 999999;
		maxs[j] = -99999;
		for (i=0 ; i<4 ; i++)
			vecs[j][i] = b46_float (tex + j*16 + i*4);
	}
	for (i=0 ; i<numedges ; i++)
	{
		e = b46_long (b->data + b->ofs[LUMP_SURFEDGES] + (firstedge + i)*4);
		j = e < 0;
		if (j)
			e = -e;
		if (e < 0 || e >= b->len[LUMP_EDGES] / 4)
			return false;
		e = (unsigned short)b46_short (b->data + b->ofs[LUMP_EDGES] + e*4 + j*2);
		if (e >= b->len[LUMP_VERTEXES] / 12)
			return false;
		v = b->data + b->ofs[LUMP_VERTEXES] + e*12;
		x = b46_float (v);
		y = b46_float (v + 4);
		z = b46_float (v + 8);
		for (j=0 ; j<2 ; j++)
		{
			val = x*vecs[j][0] + y*vecs[j][1] + z*vecs[j][2] + vecs[j][3];
			if (val < mins[j])
				mins[j] = val;
			if (val > maxs[j])
				maxs[j] = val;
		}
	}
	for (j=0 ; j<2 ; j++)
	{
		if (!(mins[j] > -500000 && maxs[j] < 500000 && maxs[j] >= mins[j]))
			return false;
		first[j] = (int)floor (mins[j]/16);
		count[j] = (int)ceil (maxs[j]/16) - first[j] + 1;
		if (count[j] < 2)
			count[j] = 2;	/* (as the software renderer has it) */
		if (count[j] > 1024)
			return false;
	}
	return true;
}

/* where sample i of a loader's lies among a face's own, in 256ths */
static int b46_place (int i, int first, int mins, int scale, int size)
{
	int		at;

	if (scale < 1)
		scale = 1;
	at = ((first + i)*16 - mins) * 16 / scale;
	if (at < 0)
		at = 0;
	if (at > (size - 1)*256)
		at = (size - 1)*256;
	return at;
}

/* A lamp, or what shines on its own: how far, and its color. False: it is the
 * sun, or shines on everything. */
static qboolean B46_Lamp (const byte *in, byte *out)
{
	float	r = b46_float (in + 24);
	int		type = b46_long (in + 28);

	if (type == 3 || !(r > 0))
		return false;
	if (!type || b46_long (in + 32) > 1)
		r = (float)sqrt (r)/2;
	if (!(r <= 1500))
		return false;
	if (out)
	{
		union { float f; int i; } u;

		u.f = r;
		memcpy (out, in, 12);
		b46_put (out + 12, u.i);
		memcpy (out + 16, in + 12, 12);
	}
	return true;
}

/* what of the lump the counts at its beginning come to; -1: too much */
static int b46_more (const int *n)
{
	int		i;

	for (i=0 ; i<5 ; i++)
		if (n[i] < 0 || n[i] > 0x100000)
			return -1;
	return MORE_HEAD + n[0]*(int)sizeof(bsplamp_t) + n[1]*(int)sizeof(bspfog_t) + n[2]*8 + n[3]*12 + n[4]*4;
}

/*
=================
BSP46_More

False: the level is of another game's, or has nothing more.
=================
*/
qboolean BSP46_More (const void *lump, int len, bspmore_t *more)
{
	const int	*in = (const int *)lump;

	memset (more, 0, sizeof(*more));
	if (len < MORE_HEAD || in[0] != MORE_MAGIC || b46_more (in + 1) != len)
		return false;
	more->numlamps = in[1];
	more->numfogs = in[2];
	more->numpieces = in[3];
	more->numfaces = in[4];
	more->numleafs = in[5];
	more->lamps = (const bsplamp_t *)(in + MORE_HEAD/4);
	more->fogs = (const bspfog_t *)(more->lamps + more->numlamps);
	more->pieces = (const int *)(more->fogs + more->numfogs);
	more->faces = more->pieces + more->numpieces*2;
	more->leafs = more->faces + more->numfaces*3;
	return true;
}

static int B46_Fog (const byte *in, int count)
{
	int		i = b46_short (in);

	return i < 0 || i >= count ? -1 : i;
}

/* writes it: the lamps, how many there are, are after its head */
static void B46_PutMore (const bsp46_t *b, byte *out, const int *n)
{
	byte	*to = out + MORE_HEAD + n[0]*sizeof(bsplamp_t);
	int		i, j;

	((int *)(void *)out)[0] = MORE_MAGIC;
	memcpy (out + 4, n, 20);
	for (i=0 ; i<n[1] ; i++, to += sizeof(bspfog_t))
	{
		const byte	*in = b->data + b->ofs[LUMP46_FOGS] + i*BSP46_FOG;
		bspfog_t	*fog = (bspfog_t *)(void *)to;

		fog->thick = b46_float (in + 4);
		fog->stir = b46_float (in + 8);
		fog->start = b46_float (in + 12);
		fog->range = b46_float (in + 16);
		for (j=0 ; j<3 ; j++)
			fog->color[j] = in[24+j]/255.0f;
		fog->flags = b46_long (in + 28);
		fog->speed = b46_float (in + 32);
		fog->wall = b46_float (in + 36) != 0;
	}
	for (i=0 ; i<n[2] ; i++, to += 8)
	{
		const byte	*in = b->data + b->ofs[LUMP46_PIECES] + i*BSP46_PIECE;

		((int *)(void *)to)[0] = b46_long (in);
		((int *)(void *)to)[1] = b46_long (in + 4);
	}
	for (i=0 ; i<n[3] ; i++, to += 12)
	{
		const byte	*in = b->data + b->ofs[LUMP_FACES] + i*BSP46_FACE;
		int			*face = (int *)(void *)to;

		face[0] = B46_Fog (in + 12, n[1]);
		face[1] = b46_long (in + 16);
		face[2] = b46_short (in + 20);
		if (face[0] < 0 || face[2] < 1 || face[1] < 0 || face[1] > n[2] - face[2])
			face[1] = face[2] = 0;
	}
	for (i=0 ; i<n[4] ; i++, to += 4)
		((int *)(void *)to)[0] = B46_Fog (b->data + b->ofs[LUMP_LEAFS] + i*BSP46_LEAF + 8, n[1]);
}

/*
=================
BSP46_Convert

The version 38 file (Z_Malloc'd, its size in outlen) a version 46 one
comes to; NULL if it is not a level of that version, or a broken one.
=================
*/
byte *BSP46_Convert (const byte *data, int len, int *outlen)
{
	/* (the samples come last: how many there are is known when every
	 * face has been gone through) */
	static const byte order[] = {
		LUMP_PLANES, LUMP_VERTEXES, LUMP_VISIBILITY, LUMP_NODES, LUMP_TEXINFO,
		LUMP_LEAFFACES, LUMP_LEAFBRUSHES, LUMP_EDGES, LUMP_SURFEDGES,
		LUMP_MODELS, LUMP_BRUSHES, LUMP_BRUSHSIDES, LUMP_AREAS,
		LUMP_AREAPORTALS, LUMP_ENTITIES
	};
	bsp46_t	b;
	byte	*out, *to, *light;
	int		more[5] = { 0, 0, 0, 0, 0 };	/* (as in bspmore_t) */
	int		numfaces, numleafs, room, size, pos, i, k, j, s, t, c;

	if (len < BSP46_HEADER || b46_long (data) != IDBSPHEADER || b46_long (data + 4) != 46)
		return NULL;
	b.data = data;
	for (i=0 ; i<BSP46_LUMPS ; i++)
	{
		b.ofs[i] = b46_long (data + 8 + i*8);
		b.len[i] = b46_long (data + 12 + i*8);
		if (b.ofs[i] < 0 || b.len[i] < 0 || b.ofs[i] > len || b.len[i] > len - b.ofs[i])
			return NULL;
	}
	numfaces = b.len[LUMP_FACES] / BSP46_FACE;
	numleafs = b.len[LUMP_LEAFS] / BSP46_LEAF;

	for (i=0 ; i<b.len[LUMP46_LAMPS] / BSP46_LAMP ; i++)
		more[0] += B46_Lamp (data + b.ofs[LUMP46_LAMPS] + i*BSP46_LAMP, NULL);
	more[1] = b.len[LUMP46_FOGS] / BSP46_FOG;
	if (more[1])
	{
		more[2] = b.len[LUMP46_PIECES] / BSP46_PIECE;
		more[3] = numfaces;
		more[4] = numleafs;
	}
	room = b46_more (more);
	if (room < 0)
		return NULL;

	/* how much there will be */
	size = 0;
	for (i=0 ; i<numfaces ; i++)
	{
		const byte	*in = data + b.ofs[LUMP_FACES] + i*BSP46_FACE;
		int			first[2], count[2], own;

		own = in[32] * in[33] * 3;
		if (!own)
			continue;
		if (!B46_FaceGrid (&b, in, first, count))
			return NULL;
		for (k=0 ; k<4 && in[22+k] != 255 ; k++)
			;
		pos = b46_long (in + 28);
		if (pos < 0 || pos > b.len[LUMP_LIGHTING] || own*k > b.len[LUMP_LIGHTING] - pos)
			return NULL;
		size += count[0]*count[1]*3*k;
		if (size > 0x4000000)
			return NULL;
	}
	size = (size + 3) & ~3;
	pos = 8 + 8*HEADER_LUMPS + numfaces*20 + numleafs*28 + room;
	for (i=0 ; i<(int)sizeof(order) ; i++)
		pos += (b.len[order[i]] + 3) & ~3;
	*outlen = pos + size;
	out = Z_Malloc (*outlen);
	b46_put (out, IDBSPHEADER);
	b46_put (out + 4, BSPVERSION);

	pos = 8 + 8*HEADER_LUMPS;
	for (i=0 ; i<(int)sizeof(order) ; i++)
	{
		k = order[i];
		b46_put (out + 8 + k*8, pos);
		b46_put (out + 12 + k*8, b.len[k]);
		memcpy (out + pos, data + b.ofs[k], b.len[k]);
		pos += (b.len[k] + 3) & ~3;
	}
	/* (Heretic II's bit for a wall without samples is something else's
	 * here, and one says that the picture has holes) */
	to = out + b46_long (out + 8 + LUMP_TEXINFO*8);
	for (i=0 ; i<b.len[LUMP_TEXINFO] / 76 ; i++, to += 76)
	{
		int		flags = b46_long (to + 32);

		if ((flags & 0x800) && !(flags & (SURF_WARP|SURF_SKY|SURF_NODRAW)))
			flags |= SURF_CUTOUT;
		b46_put (to + 32, flags & ~SURF_TALL_WALL);
	}

	b46_put (out + 8 + LUMP_LEAFS*8, pos);
	b46_put (out + 12 + LUMP_LEAFS*8, numleafs*28);
	for (i=0 ; i<numleafs ; i++, pos += 28)
	{
		const byte	*in = data + b.ofs[LUMP_LEAFS] + i*BSP46_LEAF;

		memcpy (out + pos, in, 8);
		memcpy (out + pos + 8, in + 10, 20);
	}

	b46_put (out + 8 + LUMP_POP*8, pos);
	b46_put (out + 12 + LUMP_POP*8, room);
	B46_PutMore (&b, out + pos, more);
	to = out + pos + MORE_HEAD;
	for (i=0 ; i<b.len[LUMP46_LAMPS] / BSP46_LAMP ; i++)
		if (B46_Lamp (data + b.ofs[LUMP46_LAMPS] + i*BSP46_LAMP, to))
			to += sizeof(bsplamp_t);
	pos += room;

	light = out + pos + numfaces*20;
	b46_put (out + 8 + LUMP_LIGHTING*8, pos + numfaces*20);
	b46_put (out + 12 + LUMP_LIGHTING*8, size);
	b46_put (out + 8 + LUMP_FACES*8, pos);
	b46_put (out + 12 + LUMP_FACES*8, numfaces*20);
	to = light;
	for (i=0 ; i<numfaces ; i++, pos += 20)
	{
		const byte	*in = data + b.ofs[LUMP_FACES] + i*BSP46_FACE;
		const byte	*from;
		int			first[2], count[2], width = in[32], height = in[33];

		memcpy (out + pos, in, 12);
		if (!width || !height)
		{
			memset (out + pos + 12, 0xff, 8);
			continue;
		}
		memcpy (out + pos + 12, in + 22, 4);
		b46_put (out + pos + 16, (int)(to - light));
		B46_FaceGrid (&b, in, first, count);
		from = data + b.ofs[LUMP_LIGHTING] + b46_long (in + 28);
		for (k=0 ; k<4 && in[22+k] != 255 ; k++, from += width*height*3)
		{
			for (t=0 ; t<count[1] ; t++)
			{
				int			at = b46_place (t, first[1], b46_short (in + 38), in[35], height);
				const byte	*row = from + (at >> 8)*width*3;
				const byte	*next = (at & 255) ? row + width*3 : row;
				int			ft = at & 255;

				for (s=0 ; s<count[0] ; s++)
				{
					at = b46_place (s, first[0], b46_short (in + 36), in[34], width);
					j = (at >> 8)*3;
					at &= 255;
					for (c=0 ; c<3 ; c++, j++)
					{
						int		n = at ? 3 : 0;
						int		a = row[j]*(256 - at) + row[j+n]*at;
						int		d = next[j]*(256 - at) + next[j+n]*at;

						*to++ = (byte)((a*(256 - ft) + d*ft) >> 16);
					}
				}
			}
		}
	}
	return out;
}
