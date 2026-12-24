/* Tests of Soldier of Fortune's files, by themselves: a model whose frames
 * are packed (qcommon/ghoul.c) and a level (qcommon/bsp46.c), made here, are
 * read as they were meant, and damaged ones are refused or read, not run
 * past the end of. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <stdarg.h>
#include "../../qcommon/qcommon.h"
#include "../../qcommon/ghoul.h"

static byte  file[1 << 16];
static int   filelen;
static byte *given;
static int   givenlen;
static int   fails;

/* what the two take from the engine */
void *Z_Malloc (int size)
{
	void	*p = calloc (1, size);

	if (!p)
		abort ();
	return p;
}
void Z_Free (void *p) { free (p); }
void FS_FreeFile (void *p) { free (p); }
int Q_stricmp (char *a, char *b) { return strcmp (a, b); }
void Com_DPrintf (char *fmt, ...) { (void)fmt; }
void CrossProduct (vec3_t a, vec3_t b, vec3_t c)
{
	c[0] = a[1]*b[2] - a[2]*b[1];
	c[1] = a[2]*b[0] - a[0]*b[2];
	c[2] = a[0]*b[1] - a[1]*b[0];
}
int FS_LoadFile (char *path, void **buffer)
{
	(void)path;
	*buffer = malloc (givenlen);
	memcpy (*buffer, given, givenlen);
	return givenlen;
}

static void put (const void *p, int n) { memcpy (file + filelen, p, n); filelen += n; }
static void put_byte (int v) { file[filelen++] = (byte)v; }
static void put_short (int v) { put_byte (v & 255); put_byte ((v >> 8) & 255); }
static void put_long (unsigned v) { put_short (v & 0xffff); put_short (v >> 16); }
static void put_float (float f) { unsigned u; memcpy (&u, &f, 4); put_long (u); }
static void put_zero (int n) { while (n--) put_byte (0); }
static void put_string (const char *s) { put_long ((unsigned)strlen (s)); put (s, (int)strlen (s)); }

static void put_matrix (float x, float y, float z)
{
	int		i;

	for (i=0 ; i<16 ; i++)
		put_float (i == 12 ? x : i == 13 ? y : i == 14 ? z : i % 5 ? 0.0f : 1.0f);
	put_long (0);
}

/* three positions in three frames, each way they can be packed in, and a
 * bolt with a packed turn: words and what they come to are the format's
 * description's own (openMERC, docs/specs/SPEC-014) */
static const byte	stream[] = { 0x54, 0x08, 0xE0, 0x22, 0x51, 0x10, 0xC0, 0x06, 0, 0, 0, 0 };
static const float	positions[2][3][3] = {
	{ { 12.5f, 22, 30 }, { 13, 22, 30 }, { 12.5f, 22, 30 } },
	{ { 12, 24, 30 }, { 13, 24, 30 }, { 12.5f, 24, 30 } }
};
static const unsigned	turns[3] = { 0x1ff7a9c3u, 0x40088800u, 0x80088800u };
static const float	turned[3][3][3] = {
	{ { -0.168538f, -0.985485f, -0.020335f }, { -0.981041f, 0.169709f, -0.093583f }, { 0.095675f, 0.004177f, -0.995404f } },
	{ { 0.999915f, 0.009261f, 0.009232f }, { 0.009246f, -0.999956f, 0.001620f }, { 0.009246f, -0.001535f, -0.999956f } },
	{ { 0.999915f, -0.009247f, 0.009246f }, { 0.009246f, 0.999957f, 0.000085f }, { 0.009246f, 0, -0.999957f } }
};

static void make_model (void)
{
	int		i, at_a, end_a;

	filelen = 0;
	put_long (0x198237FE);
	at_a = filelen;
	put_long (0);
	put_long (0);
	put_long (0x033FB1A3);
	put_long (74);
	put_long (0);
	put_string ("made");
	put_long (3);				/* frames */
	put_long (1);				/* sequences */
	put_zero (12);
	put_float (50);
	put_string ("WALK");
	put_long (1);
	put_float (50);
	put_long (0xffffffff);
	put_string ("sound");
	put_string ("step");
	put_long (0);
	put_long (3);
	put_long (0);				/* materials: none */
	put_zero (2 + 24);
	put_long (0x05DC159C);
	put_long (1);				/* a bolt, turned in every frame */
	put_string ("HAND");
	put_string ("");
	put_byte (1);
	put_byte (1);
	put_zero (5 + 24);
	put_long (3);
	put_zero (12);
	put_float (0.5f); put_float (0.5f); put_float (0.25f);
	put_float (1); put_float (2); put_float (3);
	put_long (0);
	put_long (0x05DC159D);
	put_long (0);
	put_long (0x05DC159E);
	put_long (1);				/* a mesh, not there in the second frame */
	put_string ("BODY");
	put_string ("");
	put_byte (0);
	put_long (3);
	put_long (5);
	put_zero (5 + 24);
	put_long (0);
	put_byte (1);
	put_matrix (0, 0, 0);
	put_zero (2 + 24);
	put_long (0xffffffff);		/* the geometry */
	{
		static const unsigned count[13] = { 1, 1, 0, 0, 1, 0, 1, 8, 3, 3, 0, 3, 0 };
		static const unsigned ofs[9] = { 0, 0, 8, 8, 16, 32, 52, 52, 52 };

		for (i=0 ; i<13 ; i++)
			put_long (count[i]);
		for (i=0 ; i<9 ; i++)
			put_long (ofs[i]);
	}
	put_zero (2 + 24 + 36 + 12);
	put_byte (1);
	put_long (3);
	put_long (3);
	put_long (3);
	put_zero (12);
	put_long (24);				/* the packed frames' size, and where they begin */
	put_long (24);
	put_long (1);
	put_long (0);
	put_long (3);
	put_float (0.5f); put_float (1); put_float (1);
	put_float (10); put_float (20); put_float (30);
	put_byte (4); put_byte (3); put_byte (0);
	put_long (0);
	put_long (12);
	put_long (52);				/* the still part */
	put_long (48);
	put_long (0x05DC159F);
	put_long (0);
	end_a = filelen;
	for (i=0 ; i<3 ; i++)
	{
		put_long (turns[i]);
		put_long (i | (2u << 10) | (4u << 20));
	}
	put (stream, 12);
	for (i=0 ; i<6 ; i++)
		put_byte (i & 1 ? 0 : 4);	/* each normal: up, then along x */
	put_zero (6);
	put_float (0.25f);
	put_float (0.75f);
	put_short (0); put_short (0); put_short (8);
	put_zero (2);
	put_short (0); put_short (3); put_short (0); put_short (1); put_short (2);
	put_zero (6);
	for (i=0 ; i<3 ; i++)
	{
		put_short (i);
		put_short (i);
		put_short (-1);
	}
	put_zero (2);
	i = filelen;
	filelen = at_a;
	put_long (end_a);
	put_long (i - end_a);
	filelen = i;
}

static void near_to (const char *what, float got, float want)
{
	if (fabs (got - want) > 0.0005)
	{
		printf ("ghoultest: %s: %f, not %f\n", what, got, want);
		fails++;
	}
}

static void check_model (void)
{
	static float	xyz[GHOUL_MAX_CORNERS][3], normal[GHOUL_MAX_CORNERS][3];
	const ghoul_t	*g;
	float			m[4][3], uv[2];
	int				i, j, k;

	Ghoul_BeginLevel ();
	g = Ghoul_Load ("ghoul/made.ghb");
	if (!g)
	{
		printf ("ghoultest: the model was refused\n");
		fails++;
		return;
	}
	if (g->numindexes != 3 || Ghoul_FindSequence (g, "WALK") || strcmp (g->events[0].what, "step")
		|| !Ghoul_Seen (g, g->meshes, 0) || Ghoul_Seen (g, g->meshes, 1) || !Ghoul_Seen (g, g->meshes, 2))
	{
		printf ("ghoultest: the model is not what it was made\n");
		fails++;
	}
	Ghoul_CornerUV (g, 0, uv);
	near_to ("a place on the texture", uv[1], 0.75f);
	for (i=0 ; i<3 ; i++)
	{
		Ghoul_Corners (g, i, i, 0, xyz, normal);
		for (j=0 ; j<3 ; j++)
		{
			near_to ("a position", xyz[0][j], positions[0][i][j]);
			near_to ("a position by another's", xyz[1][j], positions[1][i][j]);
			near_to ("a position that is another's", xyz[2][j], positions[1][i][j]);
		}
		near_to ("a normal", normal[0][2], i < 2 ? 1.0f : 0.0f);
		Ghoul_NodeMatrix (g, g->nodes, i, m);
		for (j=0 ; j<3 ; j++)
			for (k=0 ; k<3 ; k++)
				near_to ("a bolt's turn", m[j][k], turned[i][j][k]);
		near_to ("a bolt's place", m[3][0], 1 + i*0.5f);
		near_to ("a bolt's place", m[3][2], 4);
	}
	Ghoul_Corners (g, 1, 0, 0.5f, xyz, normal);
	near_to ("a position between frames", xyz[0][0], 12.75f);
	Ghoul_Shutdown ();
}

static unsigned seed = 1;
static unsigned rnd (void) { seed = seed*1103515245u + 12345u; return seed >> 8; }

static void break_model (void)
{
	static float	xyz[GHOUL_MAX_CORNERS][3], normal[GHOUL_MAX_CORNERS][3];
	byte			*copy = malloc (filelen);
	const ghoul_t	*g;
	float			m[4][3], uv[2];
	int				n, i, whole = filelen;

	for (n=0 ; n<20000 ; n++)
	{
		memcpy (copy, file, whole);
		for (i=rnd () % 4 ; i>=0 ; i--)
			copy[24 + rnd () % (whole - 24)] = (byte)((rnd () & 1) ? rnd () : (rnd () & 2) ? 255 : 0);
		given = copy;
		givenlen = (n & 7) ? whole : (int)(rnd () % whole);
		Ghoul_BeginLevel ();
		g = Ghoul_Load ("ghoul/broken.ghb");
		if (g)
		{
			for (i=0 ; i<g->numframes && i<4 ; i++)
			{
				Ghoul_Corners (g, i, 0, 0.5f, xyz, normal);
				if (g->numnodes)
					Ghoul_NodeMatrix (g, g->nodes, i, m);
				if (g->nummeshes)
					Ghoul_Seen (g, g->meshes, i);
			}
			for (i=0 ; i<g->numcorners ; i++)
				Ghoul_CornerUV (g, i, uv);
		}
		Ghoul_Shutdown ();
	}
	free (copy);
}

/* one wall, 64 by 32, with light for every 32 texels of it */
static int make_level (void)
{
	static const byte	sizes[22] = { 2, 20, 48, 0, 0, 76, 44, 18, 32, 0, 0, 16, 16, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
	static const short	corner[4][2] = { { 0, 0 }, { 64, 0 }, { 64, 32 }, { 0, 32 } };
	int		i, at = 8 + 22*8;

	filelen = 0;
	put ("IBSP", 4);
	put_long (46);
	for (i=0 ; i<22 ; i++)
	{
		put_long (at);
		put_long (sizes[i]);
		at += (sizes[i] + 3) & ~3;
	}
	put_zero (4 + 20);
	for (i=0 ; i<4 ; i++)
	{
		put_float (corner[i][0]);
		put_float (corner[i][1]);
		put_float (0);
	}
	put_float (1); put_zero (16); put_float (1); put_zero (8);
	put_long (0x800 | 0x400);
	put_zero (40);
	put_zero (4); put_long (0); put_short (4); put_short (0); put_short (-1); put_short (0);
	put_long (0xffffffff); put_short (0);
	put_byte (0); put_byte (255); put_byte (255); put_byte (255); put_short (0);
	put_long (0);
	put_byte (3); put_byte (2); put_byte (2); put_byte (2);
	put_zero (4); put_short (64); put_short (32);
	for (i=0 ; i<6 ; i++)
	{
		put_byte (i*20);
		put_byte (100);
		put_byte (i < 3 ? 0 : 200);
	}
	put_zero (2);
	put_long (1); put_short (5); put_short (6); put_short (7); put_short (-8); put_zero (18); put_short (0);
	for (i=0 ; i<4 ; i++)
	{
		put_short (i);
		put_short ((i + 1) & 3);
	}
	for (i=0 ; i<4 ; i++)
		put_long (i);
	return filelen;
}

static int get_long (const byte *p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((unsigned)p[3] << 24); }

static void check_level (void)
{
	int		len = make_level (), out, n, i;
	byte	*level = BSP46_Convert (file, len, &out), *copy;
	const byte	*light, *leaf;

	if (!level)
	{
		printf ("ghoultest: the level was refused\n");
		fails++;
		return;
	}
	light = level + get_long (level + 8 + LUMP_LIGHTING*8);
	leaf = level + get_long (level + 8 + LUMP_LEAFS*8);
	near_to ("the version", get_long (level + 4), 38);
	/* (5 by 3 samples of the 3 by 2) */
	near_to ("the light samples", get_long (level + 12 + LUMP_LIGHTING*8), 5*3*3 + 3);
	near_to ("a sample that was there", light[2*3], 20);
	near_to ("one between two", light[1*3], 10);
	near_to ("one between four", light[(5 + 1)*3], 40);
	near_to ("one between two rows", light[5*3 + 2], 100);
	near_to ("the last", light[14*3], 100);
	near_to ("a leaf's corner", (short)(leaf[8] | (leaf[9] << 8)), -8);
	near_to ("a picture with holes", (get_long (level + get_long (level + 8 + LUMP_TEXINFO*8) + 32) & SURF_CUTOUT) != 0, 1);
	free (level);

	for (n=0 ; n<20000 ; n++)
	{
		int		size = (n & 7) ? len : (int)(rnd () % len);

		copy = malloc (size + 1);
		memcpy (copy, file, size);
		for (i=rnd () % 4 ; i>=0 && size > 8 ; i--)
			copy[8 + rnd () % (size - 8)] = (byte)rnd ();
		level = BSP46_Convert (copy, size, &out);
		if (level)
			free (level);
		free (copy);
	}
}

int main (void)
{
	make_model ();
	given = file;
	givenlen = filelen;
	check_model ();
	break_model ();
	check_level ();
	printf ("ghoultest: %s\n", fails ? "FAILED" : "all passed");
	return fails != 0;
}
