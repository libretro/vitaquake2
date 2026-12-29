/* Smacker films. See smacker.h.
 *
 * Nothing a file says is believed: its bits run out into zeroes, which end
 * every tree and every code there is, a tree has the room its own bits can
 * fill, and what is written is held to the picture and to the sound's room. */

#include <stdlib.h>
#include <string.h>
#include "smacker.h"

#define SMK_HEADER	104
#define SMK_TRACKS	7
#define SMK_CUT		0xffffffffu		/* a frame of more bytes than there are */
#define SMK_NODE	0x80000000u		/* a node: the rest is where its 1 is; its 0 is next to it */

typedef struct
{
	const unsigned char	*at, *end;
	unsigned			bits;
	int					have;
} smk_bits_t;

typedef struct
{
	unsigned	*cell;		/* the tree, a cell a node or value */
	int			room;
	int			recent[3];	/* the cells that stand for the last values there were */
} smk_tree_t;

typedef struct { unsigned cell[511]; } smk_bytes_t;	/* a tree of bytes */

enum { SMK_MONO_MAP, SMK_MONO_COLOUR, SMK_FULL, SMK_TYPE, SMK_TREES };

struct smk
{
	smk_read_t		read;
	void			*user;
	smk_info_t		info;
	int				at;			/* the frame that is next */
	int				four;		/* SMK4: a full block may be a coarse one */
	int				track;		/* whose sound is played, -1: none's */
	int				plain;		/* it is samples as they are */
	unsigned		*size;		/* a frame's bytes... */
	unsigned char	*kind;		/* ...and what is in it */
	unsigned char	*packed;
	smk_tree_t		tree[SMK_TREES];
	smk_bytes_t		bytes[4];
};

static unsigned smk_u32 (const unsigned char *p)
{
	return p[0] | ((unsigned)p[1] << 8) | ((unsigned)p[2] << 16) | ((unsigned)p[3] << 24);
}

/* --- bits, a byte's lowest first --- */

static void smk_bits (smk_bits_t *b, const unsigned char *data, int len)
{
	b->at = data;
	b->end = data + len;
	b->bits = 0;
	b->have = 0;
}

static void smk_fill (smk_bits_t *b)
{
	while (b->have <= 24)
	{
		if (b->at < b->end)
			b->bits |= (unsigned)*b->at++ << b->have;
		b->have += 8;
	}
}

/* (@n of them, to 16) */
static unsigned smk_get (smk_bits_t *b, int n)
{
	unsigned	v;

	if (b->have < n)
		smk_fill (b);
	v = b->bits & ((1u << n) - 1);
	b->bits >>= n;
	b->have -= n;
	return v;
}

/* The cell a code leads to */
static int smk_walk (smk_bits_t *b, const unsigned *cell)
{
	int		at = 0;

	while (cell[at] & SMK_NODE)
	{
		if (!b->have)
			smk_fill (b);
		at = (b->bits & 1) ? (int)(cell[at] & ~SMK_NODE) : at + 1;
		b->bits >>= 1;
		b->have--;
	}
	return at;
}

/* --- trees: a 1 is a node, with what its 0 leads to behind it and then
 * what its 1 does; a 0 is a value ---
 *
 * Of the nodes whose 1 is still to come, each holds the one before it, so
 * that a tree is as deep as it likes with no stack to run out of. */

typedef struct { int count, open; } smk_grow_t;

/* A node; false where it has no room */
static int smk_grow_node (smk_grow_t *g, unsigned *cell, int room)
{
	if (g->count >= room)
		return 0;
	cell[g->count] = (unsigned)(g->open + 1);
	g->open = g->count++;
	return 1;
}

/* After a value: false where the tree is whole */
static int smk_grow_on (smk_grow_t *g, unsigned *cell)
{
	int		node = g->open;

	if (node < 0)
		return 0;
	g->open = (int)cell[node] - 1;
	cell[node] = SMK_NODE | (unsigned)g->count;
	return 1;
}

static int smk_read_bytes (smk_bits_t *b, smk_bytes_t *t)
{
	smk_grow_t	g;

	t->cell[0] = 0;
	if (!smk_get (b, 1))
		return 1;
	g.count = 0;
	g.open = -1;
	for (;;)
	{
		if (smk_get (b, 1))
		{
			if (!smk_grow_node (&g, t->cell, 511))
				return 0;
			continue;
		}
		if (g.count >= 511)
			return 0;
		t->cell[g.count++] = smk_get (b, 8);
		if (!smk_grow_on (&g, t->cell))
			break;
	}
	smk_get (b, 1);
	return 1;
}

/* One of the film's four trees of 16-bit values. Three of them mean the
 * last value there was, the one before that and the one before that. */
static int smk_read_tree (smk_bits_t *b, smk_tree_t *t, smk_bytes_t *low, smk_bytes_t *high)
{
	unsigned	escape[3];
	smk_grow_t	g;
	int			i;

	t->cell[0] = 0;
	for (i = 0; i < 3; i++)
	{
		t->recent[i] = t->room + i;
		t->cell[t->room + i] = 0;
	}
	if (!smk_get (b, 1))
		return 1;
	if (!smk_read_bytes (b, low) || !smk_read_bytes (b, high))
		return 0;
	for (i = 0; i < 3; i++)
		escape[i] = smk_get (b, 16);
	g.count = 0;
	g.open = -1;
	for (;;)
	{
		unsigned	v;

		if (smk_get (b, 1))
		{
			if (!smk_grow_node (&g, t->cell, t->room))
				return 0;
			continue;
		}
		if (g.count >= t->room)
			return 0;
		v = low->cell[smk_walk (b, low->cell)];
		v |= high->cell[smk_walk (b, high->cell)] << 8;
		for (i = 0; i < 3; i++)
			if (v == escape[i])
			{
				t->recent[i] = g.count;
				v = 0;
				break;
			}
		t->cell[g.count++] = v;
		if (!smk_grow_on (&g, t->cell))
			break;
	}
	smk_get (b, 1);
	return 1;
}

static unsigned smk_value (smk_bits_t *b, smk_tree_t *t)
{
	unsigned	*cell = t->cell;
	unsigned	v = cell[smk_walk (b, cell)];

	if (v != cell[t->recent[0]])
	{
		cell[t->recent[2]] = cell[t->recent[1]];
		cell[t->recent[1]] = cell[t->recent[0]];
		cell[t->recent[0]] = v;
	}
	return v;
}

/* --- the film --- */

void SMK_Close (smk_t *s)
{
	int		i;

	if (!s)
		return;
	for (i = 0; i < SMK_TREES; i++)
		free (s->tree[i].cell);
	free (s->size);
	free (s->kind);
	free (s->packed);
	free (s);
}

static int smk_all (smk_t *s, void *buf, int len)
{
	return s->read (s->user, buf, len) == len;
}

static int smk_start (smk_t *s, int length)
{
	unsigned char	head[SMK_HEADER];
	unsigned char	*raw;
	smk_bits_t		b;
	unsigned		frames, trees, most = 0, left;
	int				rate, i, ok;

	if (length < SMK_HEADER || !smk_all (s, head, SMK_HEADER))
		return 0;
	if (memcmp (head, "SMK2", 4) && memcmp (head, "SMK4", 4))
		return 0;
	s->four = head[3] == '4';
	left = (unsigned)length - SMK_HEADER;
	if (smk_u32 (head + 4) - 4 > 1020 || smk_u32 (head + 8) - 4 > 1020)
		return 0;
	s->info.width = (int)smk_u32 (head + 4);
	s->info.height = (int)smk_u32 (head + 8);
	frames = smk_u32 (head + 12);
	/* (one that goes round has its first again behind the last: it is not
	 * played, but it is in the lists) */
	if (!frames || frames > left / 5 || ((smk_u32 (head + 20) & 1) && ++frames > left / 5))
		return 0;
	left -= frames * 5;
	s->info.frames = (int)(frames - (smk_u32 (head + 20) & 1));

	/* (milliseconds, or below nothing hundredths of them) */
	rate = (int)smk_u32 (head + 16);
	if (rate > 10000 || rate < -1000000)
		return 0;
	s->info.frame_us = rate > 0 ? rate * 1000 : rate < 0 ? -rate * 10 : 100000;
	if (s->info.frame_us < 1000)
		return 0;

	s->track = -1;
	for (i = 0; i < SMK_TRACKS && s->track < 0; i++)
	{
		unsigned	what = smk_u32 (head + 72 + 4 * i), most_sound = smk_u32 (head + 24 + 4 * i);

		/* (there, and as it is or packed in Smacker's own way) */
		if (!(what & 0x40000000u) || (what & 0x0c000000u) || !(what & 0xffffffu)
				|| (what & 0xffffffu) > 48000 || !most_sound || most_sound > 0x100000)
			continue;
		s->track = i;
		s->plain = !(what & 0x80000000u);
		s->info.rate = (int)(what & 0xffffffu);
		s->info.sample_bytes = (what & 0x20000000u) ? 2 : 1;
		s->info.channels = (what & 0x10000000u) ? 2 : 1;
		s->info.sound_max = (int)(most_sound + 3) & ~3;
	}

	trees = smk_u32 (head + 52);
	if (trees > left)
		return 0;
	left -= trees;
	s->size = (unsigned *)malloc (frames * sizeof(*s->size));
	s->kind = (unsigned char *)malloc (frames);
	if (!s->size || !s->kind || !smk_all (s, s->size, (int)(frames * 4)) || !smk_all (s, s->kind, (int)frames))
		return 0;
	for (i = 0; i < (int)frames; i++)
	{
		/* (its low bits are marks) */
		s->size[i] = smk_u32 ((unsigned char *)&s->size[i]) & ~3u;
		if (s->size[i] > left)
			s->size[i] = SMK_CUT;
		else if (s->size[i] > most)
			most = s->size[i];
	}
	/* (a film cut short is played as far as it goes) */
	s->packed = (unsigned char *)malloc (most + 1);
	raw = (unsigned char *)malloc (trees + 1);
	ok = s->packed && raw && smk_all (s, raw, (int)trees);
	if (ok)
		smk_bits (&b, raw, (int)trees);
	for (i = 0; ok && i < SMK_TREES; i++)
	{
		unsigned	cells = smk_u32 (head + 56 + 4 * i) / 4 + 1;

		if (cells > trees * 8 + 1)
			cells = trees * 8 + 1;
		s->tree[i].room = (int)cells;
		s->tree[i].cell = (unsigned *)malloc ((cells + 3) * sizeof(unsigned));
		ok = s->tree[i].cell && smk_read_tree (&b, &s->tree[i], &s->bytes[0], &s->bytes[1]);
	}
	free (raw);
	return ok;
}

smk_t *SMK_Open (smk_read_t read, void *user, int length, smk_info_t *info)
{
	smk_t	*s = (smk_t *)calloc (1, sizeof(*s));

	if (!s)
		return NULL;
	s->read = read;
	s->user = user;
	if (!smk_start (s, length))
	{
		SMK_Close (s);
		return NULL;
	}
	*info = s->info;
	return s;
}

/* --- a frame's parts --- */

/* Its colours: as they were, taken from among those there were, or new
 * (6 bits each) */
static void smk_palette (const unsigned char *p, const unsigned char *end, unsigned char *palette)
{
	unsigned char	old[768];
	int				at = 0;

	memcpy (old, palette, sizeof(old));
	while (at < 256 && p < end)
	{
		int		c = *p++;

		if (c & 0x80)
			at += (c & 0x7f) + 1;
		else if (c & 0x40)
		{
			int		n = (c & 0x3f) + 1, from;

			if (p >= end)
				break;
			from = *p++;
			while (n-- > 0 && at < 256 && from < 256)
			{
				memcpy (palette + 3 * at, old + 3 * from, 3);
				at++;
				from++;
			}
		}
		else
		{
			int		i;

			if (end - p < 2)
				break;
			for (i = 0; i < 3; i++)
			{
				int		v = (i ? *p++ : c) & 0x3f;

				palette[3 * at + i] = (unsigned char)((v << 2) | (v >> 4));
			}
			at++;
		}
	}
}

/* Its sound, each sample what it is more than the one before it. Returns
 * the bytes of it. */
static int smk_sound (smk_t *s, const unsigned char *p, int len, unsigned char *out)
{
	smk_bits_t	b;
	unsigned	last[2] = { 0, 0 };
	int			two = s->info.channels == 2, wide = s->info.sample_bytes == 2;
	int			size, count, i;

	if (s->plain)
	{
		if (len > s->info.sound_max)
			len = s->info.sound_max;
		len -= len % (s->info.channels * s->info.sample_bytes);
		memcpy (out, p, len);
		return len;
	}
	if (len < 4)
		return 0;
	size = (int)smk_u32 (p);
	if (size < 0 || size > s->info.sound_max)
		size = s->info.sound_max;
	size -= size % (s->info.channels * s->info.sample_bytes);
	smk_bits (&b, p + 4, len - 4);
	if (!smk_get (&b, 1) || (int)smk_get (&b, 1) != two || (int)smk_get (&b, 1) != wide)
		return 0;
	for (i = 0; i < (1 << (two + wide)); i++)
		if (!smk_read_bytes (&b, &s->bytes[i]))
			return 0;
	for (i = two; i >= 0; i--)
	{
		last[i] = smk_get (&b, 8);
		if (wide)
			last[i] = (last[i] << 8) | smk_get (&b, 8);
	}
	count = size / s->info.sample_bytes;
	for (i = 0; i < count; i++)
	{
		int		side = i & two;

		if (i > two)
		{
			const smk_bytes_t	*t = &s->bytes[side << wide];
			unsigned			more = t->cell[smk_walk (&b, t->cell)];

			if (wide)
				more |= t[1].cell[smk_walk (&b, t[1].cell)] << 8;
			last[side] += more;
		}
		if (wide)
		{
			out[2 * i] = (unsigned char)last[side];
			out[2 * i + 1] = (unsigned char)(last[side] >> 8);
		}
		else
			out[i] = (unsigned char)last[side];
	}
	return size;
}

static void smk_picture (smk_t *s, const unsigned char *p, int len, const unsigned char *before, unsigned char *pic)
{
	static const short	runs[5] = { 128, 256, 512, 1024, 2048 };
	int			stride = s->info.width, wide = stride >> 2, blocks = wide * (s->info.height >> 2);
	int			at = 0, x = 0, i, y;
	smk_bits_t	b;

	smk_bits (&b, p, len);
	/* (what was last is not carried from one frame to another) */
	for (i = 0; i < SMK_TREES; i++)
		for (y = 0; y < 3; y++)
			s->tree[i].cell[s->tree[i].recent[y]] = 0;

	while (at < blocks)
	{
		unsigned	type = smk_value (&b, &s->tree[SMK_TYPE]);
		int			run = (int)(type >> 2) & 63, coarse = 0;

		run = run < 59 ? run + 1 : runs[run - 59];
		if (run > blocks - at)
			run = blocks - at;
		at += run;
		if ((type & 3) == 1 && s->four)
			coarse = smk_get (&b, 1) ? 1 : smk_get (&b, 1) ? 2 : 0;
		while (run-- > 0)
		{
			switch (type & 3)
			{
			case 0:		/* two colours, a bit a pixel */
			{
				unsigned	colour = smk_value (&b, &s->tree[SMK_MONO_COLOUR]);
				unsigned	map = smk_value (&b, &s->tree[SMK_MONO_MAP]);
				unsigned char	two[2];

				two[0] = (unsigned char)colour;
				two[1] = (unsigned char)(colour >> 8);
				for (y = 0; y < 4; y++, map >>= 4)
				{
					unsigned char	*row = pic + y * stride;

					row[0] = two[map & 1];
					row[1] = two[(map >> 1) & 1];
					row[2] = two[(map >> 2) & 1];
					row[3] = two[(map >> 3) & 1];
				}
				break;
			}
			case 1:		/* every pixel, a row's right half first */
				for (y = 0; y < 4; y++)
				{
					unsigned char	*row = pic + y * stride;
					unsigned		v;

					if (coarse && (y & 1))
					{	/* (as the row over it) */
						memcpy (row, row - stride, 4);
						continue;
					}
					v = smk_value (&b, &s->tree[SMK_FULL]);
					if (coarse == 1)
					{
						row[0] = row[1] = (unsigned char)v;
						row[2] = row[3] = (unsigned char)(v >> 8);
						continue;
					}
					row[2] = (unsigned char)v;
					row[3] = (unsigned char)(v >> 8);
					v = smk_value (&b, &s->tree[SMK_FULL]);
					row[0] = (unsigned char)v;
					row[1] = (unsigned char)(v >> 8);
				}
				break;
			case 2:		/* as it was */
				for (y = 0; y < 4; y++)
				{
					if (before)
						memcpy (pic + y * stride, before + y * stride, 4);
					else
						memset (pic + y * stride, 0, 4);
				}
				break;
			default:	/* one colour */
				for (y = 0; y < 4; y++)
					memset (pic + y * stride, (int)(type >> 8), 4);
				break;
			}
			pic += 4;
			if (before)
				before += 4;
			if (++x == wide)
			{
				int		on = stride * 4 - wide * 4;

				x = 0;
				pic += on;
				if (before)
					before += on;
			}
		}
	}
}

int SMK_Frame (smk_t *s, const unsigned char *before, unsigned char *pic, unsigned char *palette,
		int *recoloured, unsigned char *sound, int *sound_bytes)
{
	const unsigned char	*p, *end;
	int					size, kind, i;

	*recoloured = 0;
	*sound_bytes = 0;
	if (s->at >= s->info.frames)
		return 0;
	size = (int)s->size[s->at];
	kind = s->kind[s->at];
	if (s->size[s->at] == SMK_CUT || !smk_all (s, s->packed, size))
		return 0;
	s->at++;
	p = s->packed;
	end = p + size;
	if (kind & 1)
	{
		int		len = p < end ? *p * 4 : 0;

		if (len < 1 || len > end - p)
			return 0;
		smk_palette (p + 1, p + len, palette);
		*recoloured = 1;
		p += len;
	}
	for (i = 0; i < SMK_TRACKS; i++)
	{
		int		len;

		if (!(kind & (2 << i)))
			continue;
		if (end - p < 4)
			return 0;
		len = (int)smk_u32 (p);
		if (len < 4 || len > end - p)
			return 0;
		if (i == s->track && sound)
			*sound_bytes = smk_sound (s, p + 4, len - 4, sound);
		p += len;
	}
	smk_picture (s, p, (int)(end - p), before, pic);
	return 1;
}
