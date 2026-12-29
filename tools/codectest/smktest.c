/* The Smacker decoder (client/smacker.c), by films made here: every kind
 * of block and of code there is, colours that change, sound of each kind.
 * What comes out is what was put in; and a film with any of its bytes
 * another, or cut anywhere, is played or refused and nothing else.
 *
 *    smktest                       the test
 *    smktest film.smk FRAMES       a film to play: tools/rhitest/run.sh's */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "client/smacker.h"

typedef unsigned char byte;

typedef struct { byte *data; int size, room, bit; } out_t;

static void out_byte (out_t *o, int v)
{
	if (o->size == o->room)
	{
		o->room = o->room ? o->room * 2 : 4096;
		o->data = (byte *)realloc (o->data, o->room);
	}
	o->data[o->size++] = (byte)v;
	o->bit = 0;
}

static void out_u32 (out_t *o, unsigned v)
{
	int		i;

	for (i = 0; i < 4; i++)
		out_byte (o, (int)(v >> (8 * i)) & 255);
}

static void out_all (out_t *o, const out_t *from)
{
	int		i;

	for (i = 0; i < from->size; i++)
		out_byte (o, from->data[i]);
}

static void put_u32 (out_t *o, int at, unsigned v)
{
	int		i;

	for (i = 0; i < 4; i++)
		o->data[at + i] = (byte)(v >> (8 * i));
}

static void out_bits (out_t *o, unsigned v, int n)
{
	for (; n > 0; n--, v >>= 1)
	{
		if (!o->bit)
		{
			out_byte (o, 0);
			o->bit = 8;
		}
		o->data[o->size - 1] |= (v & 1) << (8 - o->bit);
		o->bit--;
	}
}

/* A tree of bytes with every byte in it, eight bits a code */
static void bytes_branch (out_t *o, int first, int count)
{
	if (count == 1)
	{
		out_bits (o, 0, 1);
		out_bits (o, first, 8);
		return;
	}
	out_bits (o, 1, 1);
	bytes_branch (o, first, count / 2);
	bytes_branch (o, first + count / 2, count / 2);
}

static void out_bytes_tree (out_t *o)
{
	out_bits (o, 1, 1);
	bytes_branch (o, 0, 256);
	out_bits (o, 0, 1);
}

/* (the byte's highest bit is the first turn) */
static void out_code (out_t *o, int index, int turns)
{
	while (turns-- > 0)
		out_bits (o, (index >> turns) & 1, 1);
}

/* A tree of values, and what was last asked of it */
#define ESCAPES 0xfff0
typedef struct
{
	unsigned	value[256];
	int			count, turns;	/* (made up to 1 << turns) */
	unsigned	last[3];
} tree_t;

static void tree_add (tree_t *t, unsigned v)
{
	int		i;

	for (i = 0; i < t->count; i++)
		if (t->value[i] == v)
			return;
	t->value[t->count++] = v;
}

static void tree_branch (out_t *o, const tree_t *t, int first, int count)
{
	unsigned	v;

	if (count > 1)
	{
		out_bits (o, 1, 1);
		tree_branch (o, t, first, count / 2);
		tree_branch (o, t, first + count / 2, count / 2);
		return;
	}
	v = first < t->count ? t->value[first] : 0;
	out_bits (o, 0, 1);
	out_code (o, v & 255, 8);
	out_code (o, (v >> 8) & 255, 8);
}

static void out_tree (out_t *o, tree_t *t)
{
	int		i;

	if (!t->count)
	{
		out_bits (o, 0, 1);
		return;
	}
	for (i = 0; i < 3; i++)
		tree_add (t, ESCAPES + i);
	for (t->turns = 0; (1 << t->turns) < t->count; t->turns++)
		;
	out_bits (o, 1, 1);
	out_bytes_tree (o);
	out_bytes_tree (o);
	for (i = 0; i < 3; i++)
		out_bits (o, ESCAPES + i, 16);
	tree_branch (o, t, 0, 1 << t->turns);
	out_bits (o, 0, 1);
}

static void out_value (out_t *o, tree_t *t, unsigned v)
{
	int		i, code = -1;

	if (!t->count)
		return;
	for (i = 0; i < 3 && code < 0; i++)
		if (t->last[i] == v)
			v = ESCAPES + i;
	for (i = 0; i < t->count; i++)
		if (t->value[i] == v)
			code = i;
	if (code < 0)
	{
		fprintf (stderr, "smktest: value %x is not in the tree\n", v);
		exit (2);
	}
	out_code (o, code, t->turns);
	if (v >= ESCAPES)
		v = t->last[v - ESCAPES];
	if (v != t->last[0])
	{
		t->last[2] = t->last[1];
		t->last[1] = t->last[0];
		t->last[0] = v;
	}
}

/* --- a film, and what is to come of it --- */

typedef struct
{
	int		width, height, frames, four;
	int		wide, two;		/* its sound: 16 bits, stereo */
	int		plain;			/* ...and not packed */
	int		cycle;			/* the frames after which its pictures are the same */
	int		ring;			/* a frame more behind the last */
	int		lead;			/* sound that comes with the first frame, in frames */
	int		rate;
} film_t;

#define FULL_VALUES 64

static unsigned full_value (int f, int bx, int by, int n)
{
	return (unsigned)(((f * 7 + bx * 3 + by * 5 + n / 2) % FULL_VALUES) * 0x0301 + 0x1020);
}

static unsigned mono_colour (int f, int bx) { return ((f + bx) & 1) ? 0x0201 : 0x0102; }
static unsigned mono_map (int f, int by) { return ((f + by) & 1) ? 0xa5c3 : 0x5a3c; }
static int fill_colour (int f, int by) { return 3 + ((f >> 2) + by) % 5; }

/* (columns: a sixth of one colour, then of two, of all pixels, and what
 * stays as it was from the first frame on) */
static int block_kind (const film_t *m, int f, int bx)
{
	int		part = bx * 6 / (m->width / 4);

	/* (now and then a frame is the one before it) */
	if (f % 5 == 4)
		return 2;
	return part < 2 ? 3 : part == 2 ? 0 : part == 3 ? 1 : f ? 2 : 3;
}

static int sample (const film_t *m, int at, int side)
{
	double	v = sin (2 * 3.14159265358979 * 220 * at / m->rate) * (side ? 0.5 : 1);

	return m->wide ? (int)floor (v * 8000 + 0.5) : (int)floor (v * 60 + 0.5) + 128;
}

static int sound_to (const film_t *m, int frame)
{
	return (int)((double)frame * m->rate / 15);
}

static void film_picture (const film_t *m, int f, byte *pic)
{
	int		x, y;

	for (y = 0; y < m->height; y++)
		for (x = 0; x < m->width; x++)
		{
			int		bx = x / 4, by = y / 4, px = x & 3, py = y & 3, n;
			int		mode = m->four ? (f + by) % 3 : 0;
			unsigned	v;

			switch (block_kind (m, f, bx))
			{
			case 0:
				v = mono_colour (f, bx);
				pic[y * m->width + x] = (byte)(((mono_map (f, by) >> (py * 4 + px)) & 1) ? v >> 8 : v);
				break;
			case 1:
				if (mode == 1)
				{
					n = py / 2;
					v = full_value (f, bx, by, n);
					pic[y * m->width + x] = (byte)(px > 1 ? v >> 8 : v);
				}
				else
				{
					n = (mode == 2 ? py / 2 : py) * 2 + (px < 2);
					v = full_value (f, bx, by, n);
					pic[y * m->width + x] = (byte)((px & 1) ? v >> 8 : v);
				}
				break;
			case 3:
				pic[y * m->width + x] = (byte)fill_colour (f, by);
				break;
			default:
				break;
			}
		}
}

static void film_sound (const film_t *m, int first, int last, out_t *o)
{
	int		i, side;

	for (i = first; i < last; i++)
		for (side = 0; side <= m->two; side++)
		{
			int		v = sample (m, i, side);

			out_byte (o, v & 255);
			if (m->wide)
				out_byte (o, (v >> 8) & 255);
		}
}

static int sound_first (const film_t *m, int f) { return f ? sound_to (m, f + m->lead) : 0; }

static void film_make (const film_t *m, out_t *o)
{
	tree_t	map, colour, full, type;
	out_t	trees, frames;
	int		i, f, y, all = m->frames + m->ring, most = 0;
	int		*size = (int *)calloc (all, sizeof(int));
	byte	*kind = (byte *)calloc (all, 1);
	static const int	runs[5] = { 128, 256, 512, 1024, 2048 };

	memset (&map, 0, sizeof(map));
	memset (&colour, 0, sizeof(colour));
	memset (&full, 0, sizeof(full));
	memset (&type, 0, sizeof(type));
	memset (&trees, 0, sizeof(trees));
	memset (&frames, 0, sizeof(frames));
	tree_add (&map, 0xa5c3);
	tree_add (&map, 0x5a3c);
	tree_add (&colour, 0x0102);
	tree_add (&colour, 0x0201);
	for (i = 0; i < FULL_VALUES; i++)
		tree_add (&full, i * 0x0301 + 0x1020);
	/* (what stays goes in runs, of any length) */
	for (i = 0; i < 64; i++)
		tree_add (&type, 2 | (i << 2));
	tree_add (&type, 0);
	tree_add (&type, 1);
	for (i = 0; i < 5; i++)
		tree_add (&type, 3 | ((3 + i) << 8));
	out_tree (&trees, &map);
	out_tree (&trees, &colour);
	out_tree (&trees, &full);
	out_tree (&trees, &type);

	for (f = 0; f < all; f++)
	{
		int		start = frames.size, area = m->width / 4 * (m->height / 4);
		int		first = sound_first (m, f), last = sound_first (m, f + 1), bytes;
		tree_t	*t[4];

		if (last > sound_to (m, m->frames))
			last = sound_to (m, m->frames);
		if (first > last)
			first = last;
		if (!f || f == m->cycle * 2)
		{	/* the palette: 8 colours by their parts, those behind them as
			 * the four before, and the rest left; then two exchanged */
			kind[f] |= 1;
			i = frames.size;
			out_byte (&frames, 0);
			if (!f)
			{
				static const byte	rgb[8][3] = { {0,0,0}, {63,50,0}, {0,15,40}, {50,0,0}, {0,50,0}, {0,0,50}, {50,50,50}, {16,33,48} };
				for (y = 0; y < 8; y++)
				{
					out_byte (&frames, rgb[y][0]);
					out_byte (&frames, rgb[y][1]);
					out_byte (&frames, rgb[y][2]);
				}
				for (y = 8; y < 192; y++)
				{
					out_byte (&frames, y & 63);
					out_byte (&frames, (y * 3) & 63);
					out_byte (&frames, y >> 2);
				}
				out_byte (&frames, 0x80 | 63);
			}
			else
			{
				out_byte (&frames, 0x40);
				out_byte (&frames, 2);
				out_byte (&frames, 0x40);
				out_byte (&frames, 0);
				out_byte (&frames, 0x40);
				out_byte (&frames, 1);
			}
			while ((frames.size - i) & 3)
				out_byte (&frames, 0x80);
			frames.data[i] = (byte)((frames.size - i) / 4);
		}
		bytes = (last - first) << (m->wide + m->two);
		if (bytes)
		{	/* the sound, on the second of the tracks; one that is no kind
			 * that is known is on the first */
			int		at, side, prev[2], n;

			kind[f] |= 2 | 4;
			out_u32 (&frames, 8);
			out_u32 (&frames, 0x5a5a5a5a);
			at = frames.size;
			out_u32 (&frames, 0);
			if (m->plain)
				film_sound (m, first, last, &frames);
			else
			{
				out_u32 (&frames, bytes);
				out_bits (&frames, 1 | (m->two << 1) | (m->wide << 2), 3);
				for (n = 0; n < 1 << (m->two + m->wide); n++)
					out_bytes_tree (&frames);
				for (side = m->two; side >= 0; side--)
				{
					prev[side] = sample (m, first, side);
					if (m->wide)
						out_bits (&frames, (prev[side] >> 8) & 255, 8);
					out_bits (&frames, prev[side] & 255, 8);
				}
				for (n = first + 1; n < last; n++)
					for (side = 0; side <= m->two; side++)
					{
						int		v = sample (m, n, side), more = v - prev[side];

						out_code (&frames, more & 255, 8);
						if (m->wide)
							out_code (&frames, (more >> 8) & 255, 8);
						prev[side] = v;
					}
			}
			frames.bit = 0;
			put_u32 (&frames, at, frames.size - at);
			if (bytes > most)
				most = bytes;
		}

		t[0] = &map; t[1] = &colour; t[2] = &full; t[3] = &type;
		for (i = 0; i < 4; i++)
			memset (t[i]->last, 0, sizeof(t[i]->last));
		for (i = 0; i < area; i++)
		{
			int		bx = i % (m->width / 4), by = i / (m->width / 4), k = block_kind (m, f, bx), n;

			if (k == 2)
			{
				int		run = 1, code;

				while (i + run < area && block_kind (m, f, (i + run) % (m->width / 4)) == 2)
					run++;
				for (code = 63; code >= 59 && runs[code - 59] > run; code--)
					;
				if (code < 59)
					code = (run > 59 ? 59 : run) - 1;
				out_value (&frames, &type, 2 | (code << 2));
				i += (code < 59 ? code + 1 : runs[code - 59]) - 1;
				continue;
			}
			if (k == 3)
				out_value (&frames, &type, 3 | (fill_colour (f, by) << 8));
			else
				out_value (&frames, &type, k);
			if (k == 0)
			{
				out_value (&frames, &colour, mono_colour (f, bx));
				out_value (&frames, &map, mono_map (f, by));
			}
			if (k == 1)
			{
				int		mode = m->four ? (f + by) % 3 : 0;

				if (m->four)
				{
					if (mode == 1)
						out_bits (&frames, 1, 1);
					else
						out_bits (&frames, mode ? 2 : 0, 2);
				}
				for (n = 0; n < (mode == 0 ? 8 : mode == 1 ? 2 : 4); n++)
					out_value (&frames, &full, full_value (f, bx, by, n));
			}
		}
		frames.bit = 0;
		while ((frames.size - start) & 3)
			out_byte (&frames, 0);
		size[f] = frames.size - start;
	}

	out_byte (o, 'S'); out_byte (o, 'M'); out_byte (o, 'K'); out_byte (o, m->four ? '4' : '2');
	out_u32 (o, m->width);
	out_u32 (o, m->height);
	out_u32 (o, m->frames);
	out_u32 (o, (unsigned)-6666);
	out_u32 (o, m->ring);
	for (i = 0; i < 7; i++)
		out_u32 (o, i == 0 ? 64 : i == 1 ? most : 0);
	out_u32 (o, trees.size);
	out_u32 (o, 8 << map.turns);
	out_u32 (o, 8 << colour.turns);
	out_u32 (o, 8 << full.turns);
	out_u32 (o, 8 << type.turns);
	for (i = 0; i < 7; i++)
		out_u32 (o, i == 0 ? 0xc8005622u : i != 1 ? 0 : (m->plain ? 0x40000000u : 0xc0000000u)
				| (m->wide ? 0x20000000u : 0) | (m->two ? 0x10000000u : 0) | m->rate);
	out_u32 (o, 0);
	for (f = 0; f < all; f++)
		out_u32 (o, size[f] | (f ? 0 : 1));
	for (f = 0; f < all; f++)
		out_byte (o, kind[f]);
	out_all (o, &trees);
	out_all (o, &frames);
	free (trees.data);
	free (frames.data);
	free (size);
	free (kind);
}

/* --- the test --- */

typedef struct { const byte *data; int size, at; } from_t;

static int from_read (void *user, void *buf, int len)
{
	from_t	*f = (from_t *)user;

	if (len > f->size - f->at)
		len = f->size - f->at;
	memcpy (buf, f->data + f->at, len);
	f->at += len;
	return len;
}

static int fails;

static void film_check (const char *name, const film_t *m)
{
	out_t		o, sound;
	from_t		from;
	smk_info_t	info;
	smk_t		*s;
	byte		*pic[2], *want, palette[768], *heard;
	int			f, bad_picture = 0, bad_sound = 0, bad_colour = 0, changed, came, area = m->width * m->height;

	memset (&o, 0, sizeof(o));
	film_make (m, &o);
	from.data = o.data;
	from.size = o.size;
	from.at = 0;
	s = SMK_Open (from_read, &from, o.size, &info);
	if (!s || info.width != m->width || info.height != m->height || info.frames != m->frames
		|| info.frame_us != 66660 || info.rate != m->rate || info.sample_bytes != 1 + m->wide || info.channels != 1 + m->two)
	{
		printf ("FAIL  smacker: %s: not opened as it is\n", name);
		fails++;
		SMK_Close (s);
		free (o.data);
		return;
	}
	pic[0] = (byte *)malloc (area);
	pic[1] = (byte *)malloc (area);
	want = (byte *)calloc (1, area);
	heard = (byte *)malloc (info.sound_max);
	memset (palette, 0, sizeof(palette));
	for (f = 0; SMK_Frame (s, f ? pic[~f & 1] : NULL, pic[f & 1], palette, &changed, heard, &came); f++)
	{
		int		first = sound_first (m, f), last = sound_first (m, f + 1);

		film_picture (m, f, want);
		if (memcmp (want, pic[f & 1], area))
			bad_picture++;
		if (last > sound_to (m, m->frames))
			last = sound_to (m, m->frames);
		memset (&sound, 0, sizeof(sound));
		if (first < last)
			film_sound (m, first, last, &sound);
		if (came != sound.size || (came && memcmp (heard, sound.data, came)))
			bad_sound++;
		free (sound.data);
		/* (63, 50, 0 is 255, 203, 0; and at the change the third is first) */
		if (changed != (!f || f == m->cycle * 2)
			|| (f < m->cycle * 2 ? palette[3] != 255 || palette[4] != 203 || palette[5] : palette[3] || palette[4] || palette[5])
			|| palette[0] || (f >= m->cycle * 2 && (palette[2] != 162 || palette[6] != 255)) || palette[192 * 3])
			bad_colour++;
	}
	if (f != m->frames || bad_picture || bad_sound || bad_colour)
	{
		printf ("FAIL  smacker: %s: %d frames of %d, %d pictures, %d frames' sound and %d palettes not as they were put in\n",
				name, f, m->frames, bad_picture, bad_sound, bad_colour);
		fails++;
	}
	else
		printf ("ok    smacker: %s\n", name);
	SMK_Close (s);
	free (pic[0]);
	free (pic[1]);
	free (want);
	free (heard);
	free (o.data);
}

/* As much of a film as there is, whatever is in it */
static int film_play (const byte *data, int size)
{
	from_t		from;
	smk_info_t	info;
	smk_t		*s;
	byte		*pic[2], palette[768], *heard;
	int			f, changed, came;

	from.data = data;
	from.size = size;
	from.at = 0;
	s = SMK_Open (from_read, &from, size, &info);
	if (!s)
		return 0;
	pic[0] = (byte *)calloc (1, info.width * info.height);
	pic[1] = (byte *)calloc (1, info.width * info.height);
	heard = info.sound_max ? (byte *)malloc (info.sound_max) : NULL;
	memset (palette, 0, sizeof(palette));
	for (f = 0; SMK_Frame (s, f ? pic[~f & 1] : NULL, pic[f & 1], palette, &changed, heard, &came); f++)
		if (came < 0 || came > info.sound_max)
		{
			printf ("FAIL  smacker: a damaged film has %d bytes of sound\n", came);
			fails++;
		}
	SMK_Close (s);
	free (pic[0]);
	free (pic[1]);
	free (heard);
	return f;
}

int main (int argc, char **argv)
{
	/* width height frames SMK4 wide two plain cycle ring lead rate */
	static const film_t	small = { 320, 192, 12, 0, 1, 0, 0, 3, 0, 3, 22050 };
	static const film_t	four = { 48, 24, 12, 1, 1, 1, 0, 3, 1, 0, 11025 };
	static const film_t	eight = { 48, 24, 12, 0, 0, 0, 0, 3, 0, 0, 11025 };
	static const film_t	eight2 = { 48, 24, 12, 0, 0, 1, 0, 3, 0, 1, 22050 };
	static const film_t	plain = { 48, 24, 12, 0, 1, 1, 1, 3, 0, 1, 22050 };
	film_t		m;
	out_t		o;
	unsigned	r = 1;
	int			i, played = 0;

	memset (&o, 0, sizeof(o));
	if (argc == 3)
	{
		FILE	*f = fopen (argv[1], "wb");

		m = small;
		m.frames = atoi (argv[2]);
		m.cycle = m.frames;		/* (its colours stay) */
		m.lead = 15;
		film_make (&m, &o);
		i = f && fwrite (o.data, 1, o.size, f) == (size_t)o.size;
		if (f && fclose (f))
			i = 0;
		free (o.data);
		return !i;
	}
	film_check ("every kind of block, and sound ahead of its picture", &small);
	film_check ("SMK4's coarse blocks, stereo, a film that goes round", &four);
	film_check ("8-bit sound", &eight);
	film_check ("8-bit sound in stereo", &eight2);
	film_check ("sound that is not packed", &plain);

	m = four;
	m.frames = 4;
	film_make (&m, &o);
	/* (cut: at every byte of the header and the lists, and then here and
	 * there; and its bytes others, one and three at a time) */
	for (i = 0; i < o.size; i += i < 400 ? 1 : 97)
	{
		byte	*part = (byte *)malloc (i ? i : 1);

		memcpy (part, o.data, i);
		played += film_play (part, i);
		free (part);
	}
	for (i = 0; i < 6000; i++)
	{
		int		at[3], was[3], k, n = i < o.size && i < 3000 ? 1 : 3;

		for (k = 0; k < n; k++)
		{
			r = r * 1664525u + 1013904223u;
			at[k] = n == 1 ? i : (int)((r >> 8) % (unsigned)o.size);
			was[k] = o.data[at[k]];
			r = r * 1664525u + 1013904223u;
			o.data[at[k]] = (byte)(r >> 16);
		}
		played += film_play (o.data, o.size);
		while (--k >= 0)
			o.data[at[k]] = (byte)was[k];
	}
	if (film_play (o.data, o.size) != m.frames || !played)
	{
		printf ("FAIL  smacker: the film is not whole again\n");
		fails++;
	}
	else
		printf ("ok    smacker: damaged films\n");
	free (o.data);
	printf (fails ? "smktest: %d failed\n" : "smktest: all passed\n", fails);
	return fails != 0;
}
