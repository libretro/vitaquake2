/*
 * This file is part of vitaQuakeII and is distributed under the terms of
 * the GNU General Public License, version 2 or later (see LICENSE).
 */

/* Soldier of Fortune's models (.ghb).
 *
 * A file is a description (sequences, materials, bolts, meshes) and a bulk
 * of numbers. The bulk stays as it was read: a character's frames - one
 * or two thousand - are in it by the eight, packed, and are unpacked when
 * they are looked at, into a cache that is made when a level is loaded.
 *
 * Written from the format's description in openMERC's documents
 * (github.com/sidreshot/openMERC, docs/specs) and the files themselves. */

#include "qcommon.h"
#include "ghoul.h"

#define GHB_MAGIC		0x198237FE
#define GHB_TAG			0x033FB1A3
#define GHB_VERSION		74
#define GHB_CHUNK		43			/* bytes that tell of one */
#define GHB_CHUNKFRAMES	8

#define CACHE_SLOTS		64

typedef struct
{
	const ghoul_t	*g;
	int			chunk;
	unsigned	used;
	short		*pos;				/* [vertex][frame][axis] */
} ghoulslot_t;

static ghoul_t		*ghoul_models;
static int			ghoul_level;
static ghoulslot_t	ghoul_slots[CACHE_SLOTS];
static short		*ghoul_slotmem;
static int			ghoul_slotverts;	/* a slot has room for as many */
static unsigned		ghoul_clock;
static float		ghoul_dirs[256][3];
static qboolean		ghoul_havedirs;

/*
==============================================================================

READING

==============================================================================
*/

typedef struct
{
	const byte	*at, *end;
	qboolean	bad;
	int			frames;
} rd_t;

static unsigned p_long (const byte *p)
{
	return (unsigned)p[0] | ((unsigned)p[1] << 8) | ((unsigned)p[2] << 16) | ((unsigned)p[3] << 24);
}

static int p_short (const byte *p)
{
	return (short)(p[0] | (p[1] << 8));
}

static float p_float (const byte *p)
{
	union { unsigned u; float f; } v;

	v.u = p_long (p);
	return v.f;
}

static const byte *rd_skip (rd_t *r, unsigned n)
{
	const byte	*p = r->at;

	if (r->bad || n > (unsigned)(r->end - r->at))
	{
		r->bad = true;
		return NULL;
	}
	r->at += n;
	return p;
}

static int rd_byte (rd_t *r)
{
	const byte	*p = rd_skip (r, 1);

	return p ? *p : 0;
}

static unsigned rd_long (rd_t *r)
{
	const byte	*p = rd_skip (r, 4);

	return p ? p_long (p) : 0;
}

static float rd_float (rd_t *r)
{
	const byte	*p = rd_skip (r, 4);

	return p ? p_float (p) : 0;
}

static void rd_vec (rd_t *r, float *v)
{
	v[0] = rd_float (r);
	v[1] = rd_float (r);
	v[2] = rd_float (r);
}

static void rd_string (rd_t *r, char *out, int size)
{
	unsigned	n = rd_long (r);
	const byte	*p = rd_skip (r, n);

	if (!size)
		return;
	if (!p)
		n = 0;
	if (n > (unsigned)size - 1)
		n = size - 1;
	if (n)
		memcpy (out, p, n);
	out[n] = 0;
}

/* a value that is one for all frames or one for each: where it is, and
 * which of the two */
static const byte *rd_track (rd_t *r, unsigned size, qboolean *animated)
{
	unsigned	n;

	*animated = rd_byte (r) != 1;
	if (!*animated)
		return rd_skip (r, size);
	n = rd_long (r);
	if (n < (unsigned)r->frames || n > 65536)
		r->bad = true;
	return rd_skip (r, n * size);
}

static float rd_ftrack (rd_t *r)
{
	qboolean	animated;
	const byte	*p = rd_track (r, 4, &animated);

	return p ? p_float (p) : 0;
}

static void rd_node (rd_t *r, ghoulnode_t *n, const byte *bulk, int bulksize)
{
	unsigned	count, ofs;
	int			i;

	memset (n, 0, sizeof(*n));
	rd_string (r, n->name, sizeof(n->name));
	rd_string (r, NULL, 0);
	if (rd_byte (r) == 1)
		n->visible = rd_byte (r) == 1;
	else
	{
		count = rd_long (r);
		if (count < (unsigned)r->frames || count > 65536)
			r->bad = true;
		n->seen = rd_skip (r, (count + 31) / 32 * 4);
	}
	i = rd_byte (r) == 1;
	n->sprite = (rd_byte (r) == 1) ? i*2 : i;
	rd_skip (r, 3 + 24);
	count = rd_long (r);
	if (!count)
	{
		n->matrix = rd_track (r, 68, &n->animated);
		return;
	}
	rd_skip (r, 12);
	rd_vec (r, n->scale);
	rd_vec (r, n->base);
	ofs = rd_long (r);
	n->animated = true;
	i = r->frames;
	if (count < (unsigned)i || ofs > (unsigned)bulksize || (unsigned)i*8 > (unsigned)bulksize - ofs)
		r->bad = true;
	else
		n->track = bulk + ofs;
}

/*
=================
Ghoul_LoadStrips

A mesh's list of corners - strips, fans and what is left - as triangles,
each gone round as Quake II's are: the other way than here.
Returns how many indexes they are; with out NULL they are only counted.
-1: the list is broken.
=================
*/
static int Ghoul_LoadStrips (const byte *list, int size, int numcorners, unsigned short *out)
{
	int			at = 0, n = 0, count, i, a, b, c;
	qboolean	fan;

	for (;;)
	{
		if (at >= size)
			return -1;
		count = p_short (list + at++*2);
		if (!count)
			break;
		fan = count < 0;
		if (fan)
			count = -count;
		if (count > size - at)
			return -1;
		for (i=0 ; i<count ; i++)
			if (p_short (list + (at + i)*2) < 0 || p_short (list + (at + i)*2) >= numcorners)
				return -1;
		for (i=2 ; i<count ; i++, n+=3)
		{
			if (!out)
				continue;
			a = p_short (list + (fan ? at : at + i - 2)*2);
			b = p_short (list + (at + i - 1)*2);
			c = p_short (list + (at + i)*2);
			if (!fan && (i & 1))
			{
				int		t = a;

				a = b;
				b = t;
			}
			out[n] = (unsigned short)a;
			out[n+1] = (unsigned short)c;
			out[n+2] = (unsigned short)b;
		}
		at += count;
	}
	if (at >= size)
		return -1;
	count = p_short (list + at++*2);
	if (count < 0 || count > size - at)
		return -1;
	for (i=0 ; i<count - count%3 ; i++, n++)
	{
		a = p_short (list + (at + i)*2);
		if (a < 0 || a >= numcorners)
			return -1;
		if (out)
			out[n + (i%3 ? 3 - 2*(i%3) : 0)] = (unsigned short)a;
	}
	return n;
}

static void Ghoul_Free (ghoul_t *g)
{
	int		i;

	for (i=0 ; i<CACHE_SLOTS ; i++)
		if (ghoul_slots[i].g == g)
			ghoul_slots[i].g = NULL;
	if (g->file)
		FS_FreeFile (g->file);
	if (g->seqs)
		Z_Free (g->seqs);
	if (g->events)
		Z_Free (g->events);
	if (g->mats)
		Z_Free (g->mats);
	if (g->nodes)
		Z_Free (g->nodes);
	if (g->meshes)
		Z_Free (g->meshes);
	if (g->surfs)
		Z_Free (g->surfs);
	if (g->indexes)
		Z_Free (g->indexes);
	Z_Free (g);
}

/* the sections of the block that holds what does not move, all in bounds */
static qboolean Ghoul_LoadGeometry (ghoul_t *g, rd_t *r)
{
	unsigned	count[13], ofs[10], size, at, room, need;
	const byte	*block, *surfs, *lists;
	int			i, j, n, numsurfs, numlist;
	qboolean	chunked;

	if (rd_long (r) != 0xffffffff)
		return false;
	for (i=0 ; i<13 ; i++)
		count[i] = rd_long (r);
	ofs[0] = count[12];
	for (i=1 ; i<10 ; i++)
		ofs[i] = rd_long (r);
	for (i=2 ; i<12 ; i++)
		if (count[i] > 65535)
			return false;
	rd_skip (r, 2 + 24 + 12);
	rd_vec (r, g->unquant);
	rd_vec (r, g->center);
	rd_skip (r, 12);
	g->numpositions = count[3];
	g->numuvs = count[4];
	g->numnormals = count[5];
	numsurfs = count[6];
	numlist = count[7];
	g->numcorners = count[8];
	g->numapos = count[9];
	g->numanorm = count[11];
	if (g->numcorners > GHOUL_MAX_CORNERS || count[10])
		return false;

	chunked = rd_byte (r) == 1;
	if (chunked)
	{
		unsigned	first, vsize;

		rd_skip (r, 8);
		if (rd_long (r) != (unsigned)g->numframes)
			return false;
		g->framechunk = rd_skip (r, (unsigned)g->numframes*4);
		vsize = rd_long (r);
		first = rd_long (r);
		g->numchunks = rd_long (r);
		if (g->numchunks < 1 || g->numchunks > 65536)
			return false;
		g->chunks = rd_skip (r, (unsigned)g->numchunks*GHB_CHUNK);
		if (r->bad || first > (unsigned)g->bulksize || vsize > (unsigned)g->bulksize - first)
			return false;
		g->chunkdata = g->bulk + first;
		g->chunkdatasize = vsize;
		for (i=0 ; i<g->numframes ; i++)
		{
			unsigned	c = p_long (g->framechunk + i*4);
			unsigned	from, frames;

			if (c >= (unsigned)g->numchunks)
				return false;
			from = p_long (g->chunks + c*GHB_CHUNK);
			frames = p_long (g->chunks + c*GHB_CHUNK + 4);
			if (frames < 1 || frames > GHB_CHUNKFRAMES || from > (unsigned)i || (unsigned)i - from >= frames)
				return false;
		}
	}
	size = rd_long (r);
	at = rd_long (r);
	if (r->bad || at > (unsigned)g->bulksize || size > (unsigned)g->bulksize - at)
		return false;
	block = g->bulk + at;
	for (i=0 ; i<10 ; i++)
	{
		static const byte	elem[10] = { 12, 12, 8, 12, 6, 2, 6, 6, 4, 1 };
		unsigned			end = i < 9 ? ofs[i+1] : size;

		switch (i)
		{
		case 0: need = count[2]; break;
		case 7: need = chunked ? 0 : count[9]*g->numframes; break;
		case 8: need = 0; break;
		case 9: need = chunked ? 0 : count[11]*g->numframes; break;
		case 1: need = count[3]; break;
		case 2: need = count[4]; break;
		case 3: need = count[5]; break;
		case 4: need = count[6]; break;
		case 5: need = count[7]; break;
		default: need = count[8]; break;
		}
		if (ofs[i] > end || end > size)
			return false;
		room = end - ofs[i];
		if (need > room / elem[i])
			return false;
	}
	g->positions = block + ofs[1];
	g->uvs = block + ofs[2];
	g->normals = block + ofs[3];
	surfs = block + ofs[4];
	lists = block + ofs[5];
	g->corners = block + ofs[6];
	if (!chunked)
	{
		g->apositions = block + ofs[7];
		g->anormals = block + ofs[9];
	}

	/* (below nothing: one that does not move, from the first on; else one
	 * that does) */
	for (i=0 ; i<g->numcorners ; i++)
	{
		int		p = p_short (g->corners + i*6);
		int		q = p_short (g->corners + i*6 + 2);
		int		t = p_short (g->corners + i*6 + 4);

		if (p < 0 ? ~p >= g->numpositions : p >= g->numapos)
			return false;
		if (q < 0 ? ~q >= g->numnormals : q >= g->numanorm)
			return false;
		if (t >= 0 || ~t >= g->numuvs)
			return false;
	}

	g->numsurfs = numsurfs;
	g->surfs = Z_Malloc ((numsurfs + 1) * sizeof(*g->surfs));
	for (i=n=0 ; i<numsurfs ; i++)
	{
		int		mesh = p_short (surfs + i*6);
		int		first = (unsigned short)p_short (surfs + i*6 + 2);
		int		size2 = (unsigned short)p_short (surfs + i*6 + 4);

		if (mesh < 0 || mesh >= g->nummeshes || first + size2 > numlist)
			return false;
		j = Ghoul_LoadStrips (lists + first*2, size2, g->numcorners, NULL);
		if (j < 0)
			return false;
		g->surfs[i].mesh = mesh;
		g->surfs[i].firstindex = n;
		g->surfs[i].numindexes = j;
		n += j;
	}
	g->numindexes = n;
	g->indexes = Z_Malloc ((n + 1) * sizeof(*g->indexes));
	for (i=0 ; i<numsurfs ; i++)
		Ghoul_LoadStrips (lists + (unsigned short)p_short (surfs + i*6 + 2)*2,
			(unsigned short)p_short (surfs + i*6 + 4), g->numcorners, g->indexes + g->surfs[i].firstindex);
	for (i=0 ; i<(int)count[2] ; i++)
	{
		unsigned	mat = p_long (block + ofs[0] + i*12);
		unsigned	first = p_long (block + ofs[0] + i*12 + 4);
		unsigned	num = p_long (block + ofs[0] + i*12 + 8);

		if (mat >= (unsigned)g->nummats || first > (unsigned)numsurfs || num > (unsigned)numsurfs - first)
			return false;
		while (num--)
			g->surfs[first + num].material = mat;
	}
	return true;
}

static qboolean Ghoul_Parse (ghoul_t *g, int len)
{
	rd_t		r;
	const byte	*start;
	unsigned	size_a, size_b;
	int			i, j, n;
	qboolean	animated;

	if (len < 28 || p_long (g->file) != GHB_MAGIC || p_long (g->file + 12) != GHB_TAG
		|| p_long (g->file + 16) != GHB_VERSION || p_long (g->file + 20))
		return false;
	size_a = p_long (g->file + 4);
	size_b = p_long (g->file + 8);
	if (size_a < 28 || size_a > (unsigned)len || size_b > (unsigned)len - size_a)
		return false;
	g->bulk = g->file + size_a;
	g->bulksize = size_b;
	memset (&r, 0, sizeof(r));
	r.at = g->file + 24;
	r.end = g->bulk;
	rd_string (&r, NULL, 0);

	/* sequences (gone through twice: how many events there are first) */
	g->numframes = r.frames = rd_long (&r);
	g->numseqs = rd_long (&r);
	if (g->numframes < 1 || g->numframes > 32768 || g->numseqs < 0 || g->numseqs > 4096)
		return false;
	g->seqs = Z_Malloc ((g->numseqs + 1) * sizeof(*g->seqs));
	start = r.at;
	for (j=0 ; j<2 ; j++)
	{
		r.at = start;
		for (i=n=0 ; i<g->numseqs && !r.bad ; i++)
		{
			ghoulseq_t	*s = &g->seqs[i];
			int			k;

			rd_skip (&r, 12);
			s->ms = rd_float (&r);
			rd_string (&r, s->name, sizeof(s->name));
			s->firstevent = n;
			s->numevents = rd_long (&r);
			if (s->numevents < 0 || s->numevents > 4096)
				return false;
			for (k=0 ; k<s->numevents && !r.bad ; k++, n++)
			{
				ghoulevent_t	skip, *e = j ? &g->events[n] : &skip;

				e->ms = rd_float (&r);
				rd_long (&r);
				rd_string (&r, e->type, sizeof(e->type));
				rd_string (&r, e->what, sizeof(e->what));
			}
			s->first = rd_long (&r);
			s->count = rd_long (&r);
			if (s->first < 0 || s->count < 1 || s->first > g->numframes - s->count)
				return false;
		}
		if (r.bad)
			return false;
		if (!j)
		{
			g->numevents = n;
			g->events = Z_Malloc ((n + 1) * sizeof(*g->events));
		}
	}

	g->nummats = rd_long (&r);
	if (g->nummats < 0 || g->nummats > 256)
		return false;
	g->mats = Z_Malloc ((g->nummats + 1) * sizeof(*g->mats));
	for (i=0 ; i<g->nummats ; i++)
	{
		ghoulmat_t	*m = &g->mats[i];
		const byte	*p;
		float		gloss, level;

		rd_string (&r, m->name, sizeof(m->name));
		m->twosided = rd_byte (&r) == 1;
		m->alpha = rd_byte (&r) == 1;
		m->additive = rd_long (&r) != 0;
		rd_long (&r);
		for (j=0 ; j<2 ; j++)
		{
			char	name[GHOUL_NAME];

			rd_string (&r, name, sizeof(name));
			rd_string (&r, NULL, 0);
			n = rd_byte (&r);
			if (!j)
			{
				if (n == 1)
					strcpy (m->texture, name);
				m->environment = rd_byte (&r) == 1;
			}
			else
			{
				if (n == 1)
					strcpy (m->shine, name);
				rd_byte (&r);
			}
			rd_skip (&r, 2);
			p = rd_track (&r, 1, &animated);
			if (!j && p)
			{
				m->images = animated ? p : NULL;
				m->image = *p;
			}
			rd_track (&r, 68, &animated);
			rd_byte (&r);
		}
		p = rd_track (&r, 12, &animated);
		if (p)
			for (j=0 ; j<3 ; j++)
				m->color[j] = p_float (p + j*4);
		p = rd_track (&r, 12, &animated);
		gloss = rd_ftrack (&r);
		level = rd_ftrack (&r);
		m->glow = rd_ftrack (&r);
		if (p && gloss > 0 && level >= 0.051f && m->glow < 0.99f)
		{
			m->gloss = (float)pow (2, 10*(gloss > 1 ? 1 : gloss));
			/* (what a picture says of it has its own colours) */
			for (j=0 ; j<3 ; j++)
				m->shinecolor[j] = level*(m->shine[0] ? 1 : p_float (p + j*4));
		}
		m->opacity = rd_ftrack (&r);
	}

	rd_skip (&r, 2);
	rd_vec (&r, g->mins);
	rd_vec (&r, g->maxs);

	rd_long (&r);
	g->numnodes = rd_long (&r);
	if (r.bad || g->numnodes < 0 || g->numnodes > 4096)
		return false;
	g->nodes = Z_Malloc ((g->numnodes + 1) * sizeof(*g->nodes));
	for (i=0 ; i<g->numnodes && !r.bad ; i++)
		rd_node (&r, &g->nodes[i], g->bulk, g->bulksize);
	rd_long (&r);
	if (rd_long (&r))
		return false;	/* (cameras: no file has one) */
	rd_long (&r);
	g->nummeshes = rd_long (&r);
	if (r.bad || g->nummeshes < 0 || g->nummeshes > 4096)
		return false;
	g->meshes = Z_Malloc ((g->nummeshes + 1) * sizeof(*g->meshes));
	for (i=0 ; i<g->nummeshes && !r.bad ; i++)
	{
		rd_node (&r, &g->meshes[i], g->bulk, g->bulksize);
		rd_skip (&r, 2 + 24);
	}
	if (r.bad)
		return false;
	return !g->nummeshes || Ghoul_LoadGeometry (g, &r);
}

/*
==============================================================================

THE FRAMES

==============================================================================
*/

typedef struct
{
	const byte	*data;
	unsigned	at, end;		/* in bits */
} bits_t;

static unsigned bits_get (bits_t *b, unsigned n)
{
	const byte	*p;
	unsigned	v;

	if (!n)
		return 0;
	if (b->at + n > b->end)
	{
		b->at = b->end;
		return 0;
	}
	p = b->data + (b->at >> 3);
	/* (four bytes past the last are there: a stream ends on them) */
	v = p_long (p) >> (b->at & 7);
	b->at += n;
	return v & ((1u << n) - 1);
}

/* the positions of a chunk's frames, as they are counted there */
static void Ghoul_Unpack (const ghoul_t *g, int chunk, short *out)
{
	const byte	*c = g->chunks + chunk*GHB_CHUNK;
	int			frames = p_long (c + 4);
	int			width[3], low[3], bits[3];
	int			v, f, a, m, ref, sign, refbits = 1;
	unsigned	from = p_long (c + 35), to = p_long (c + 39);
	short		*o, *q;
	bits_t		b;

	for (a=0 ; a<3 ; a++)
		bits[a] = c[32+a] & 15;
	if (from > (unsigned)g->chunkdatasize || to > (unsigned)g->chunkdatasize || to < from + 4)
	{
		memset (out, 0, g->numapos * GHB_CHUNKFRAMES * 3 * sizeof(short));
		return;
	}
	b.data = g->chunkdata + from;
	b.at = 0;
	b.end = (to - from - 4) * 8;
	for (v=0, o=out ; v<g->numapos ; v++, o+=GHB_CHUNKFRAMES*3)
	{
		if (frames == 1)
		{
			for (a=0 ; a<3 ; a++)
				o[a] = (short)bits_get (&b, bits[a]);
			continue;
		}
		if (v > 1 && (1 << refbits) <= v - 1)
			refbits++;
		if (!bits_get (&b, 2))
		{	/* by how much each frame is away from the one before */
			for (a=0 ; a<3 ; a++)
			{
				o[a] = (short)bits_get (&b, bits[a]);
				width[a] = bits_get (&b, 4);
			}
			for (f=1 ; f<frames ; f++)
				for (a=0 ; a<3 ; a++)
				{
					o[f*3+a] = o[f*3-3+a];
					if (width[a])
						o[f*3+a] = (short)(o[f*3+a] + (int)bits_get (&b, width[a] + 1) - (1 << width[a]));
				}
			continue;
		}
		/* by how much it is away from a vertex that was before it */
		ref = bits_get (&b, refbits);
		if (ref >= v)
			ref = v ? v - 1 : 0;
		q = out + ref*GHB_CHUNKFRAMES*3;
		m = bits_get (&b, 4);
		for (a=0 ; a<3 ; a++)
		{
			width[a] = bits_get (&b, 4);
			low[a] = bits_get (&b, m);
			sign = m ? bits_get (&b, 1) : 0;
			if (sign)
				low[a] = -low[a];
		}
		for (f=0 ; f<frames ; f++)
			for (a=0 ; a<3 ; a++)
				o[f*3+a] = (short)(q[f*3+a] + low[a] + (int)bits_get (&b, width[a]));
	}
}

static const short *Ghoul_Chunk (const ghoul_t *g, int chunk)
{
	int			i, best = 0;

	ghoul_clock++;
	for (i=0 ; i<CACHE_SLOTS ; i++)
	{
		if (ghoul_slots[i].g == g && ghoul_slots[i].chunk == chunk)
		{
			ghoul_slots[i].used = ghoul_clock;
			return ghoul_slots[i].pos;
		}
		if (!ghoul_slots[i].g)
		{
			ghoul_slots[i].used = 0;
			best = i;
		}
		else if (ghoul_slots[i].used < ghoul_slots[best].used)
			best = i;
	}
	ghoul_slots[best].g = g;
	ghoul_slots[best].chunk = chunk;
	ghoul_slots[best].used = ghoul_clock;
	Ghoul_Unpack (g, chunk, ghoul_slots[best].pos);
	return ghoul_slots[best].pos;
}

static int Ghoul_SequenceAt (const ghoul_t *g, int frame)
{
	int		i;

	for (i=0 ; i<g->numseqs ; i++)
		if (frame >= g->seqs[i].first && frame < g->seqs[i].first + g->seqs[i].count)
			return i;
	return -1;
}

/* one frame of what moves: where its numbers are and what they come to */
typedef struct
{
	const byte	*file;			/* a short for each axis, or */
	const short	*pos;			/* the cache's */
	int			step, offset;	/* from a vertex to the next, and the frame's */
	float		scale[3], base[3];
	const byte	*normals;		/* normal n's index: normals[n*keys + key] */
	int			keys, key;
} ghoulframe_t;

static void Ghoul_Frame (const ghoul_t *g, int frame, ghoulframe_t *f)
{
	int		i, n;

	memset (f, 0, sizeof(*f));
	if (g->chunks)
	{
		int			chunk = p_long (g->framechunk + frame*4);
		const byte	*c = g->chunks + chunk*GHB_CHUNK;
		unsigned	at = p_long (c + 39);

		n = p_long (c + 4);
		frame -= p_long (c);
		for (i=0 ; i<3 ; i++)
		{
			f->scale[i] = p_float (c + 8 + i*4);
			f->base[i] = p_float (c + 20 + i*4);
		}
		f->pos = Ghoul_Chunk (g, chunk);
		f->step = GHB_CHUNKFRAMES*3;
		f->offset = frame*3;
		/* (a chunk has a normal for its first frame, its last and, if
		 * it is long, its middle: the nearest is taken) */
		f->keys = n < 2 ? 1 : n < 5 ? 2 : 3;
		if (f->keys == 2)
			f->key = frame*2 >= n;
		else if (f->keys == 3)
			f->key = (frame*4 + n - 1) / (2*(n - 1));
		if (at <= (unsigned)g->chunkdatasize && (unsigned)(g->numanorm*f->keys) <= (unsigned)g->chunkdatasize - at)
			f->normals = g->chunkdata + at;
		return;
	}
	/* (as they are: by the sequence, and there by the vertex) */
	i = Ghoul_SequenceAt (g, frame);
	n = i < 0 ? g->numframes : g->seqs[i].count;
	i = i < 0 ? 0 : g->seqs[i].first;
	f->file = g->apositions + i*g->numapos*6;
	f->step = n;
	f->offset = frame - i;
	f->normals = g->anormals + i*g->numanorm;
	f->keys = n;
	f->key = frame - i;
	VectorCopy (g->unquant, f->scale);
	VectorCopy (g->center, f->base);
}

static void Ghoul_Position (const ghoulframe_t *f, int v, float *out)
{
	int		a;

	if (f->file)
	{
		const byte	*p = f->file + (v*f->step + f->offset)*6;

		for (a=0 ; a<3 ; a++)
			out[a] = f->base[a] + p_short (p + a*2)*f->scale[a];
	}
	else
	{
		const short	*p = f->pos + v*f->step + f->offset;

		for (a=0 ; a<3 ; a++)
			out[a] = f->base[a] + p[a]*f->scale[a];
	}
}

void Ghoul_Corners (const ghoul_t *g, int frame, int oldframe, float backlerp,
	float (*xyz)[3], float (*normal)[3])
{
	ghoulframe_t	now, old;
	float			p[3];
	const float		*d;
	int				i, a, v, n;
	qboolean		lerp;

	if (frame < 0 || frame >= g->numframes)
		frame = 0;
	if (oldframe < 0 || oldframe >= g->numframes)
		oldframe = frame;
	lerp = backlerp > 0 && oldframe != frame;
	memset (&now, 0, sizeof(now));
	memset (&old, 0, sizeof(old));
	if (g->numapos || g->numanorm)
	{
		Ghoul_Frame (g, frame, &now);
		if (lerp)
			Ghoul_Frame (g, oldframe, &old);
	}
	for (i=0 ; i<g->numcorners ; i++)
	{
		v = p_short (g->corners + i*6);
		n = p_short (g->corners + i*6 + 2);
		if (v < 0)
		{
			const byte	*s = g->positions + ~v*12;

			for (a=0 ; a<3 ; a++)
				xyz[i][a] = p_float (s + a*4);
		}
		else
		{
			Ghoul_Position (&now, v, xyz[i]);
			if (lerp)
			{
				Ghoul_Position (&old, v, p);
				for (a=0 ; a<3 ; a++)
					xyz[i][a] += (p[a] - xyz[i][a])*backlerp;
			}
		}
		if (n < 0)
		{
			const byte	*s = g->normals + ~n*12;

			for (a=0 ; a<3 ; a++)
				normal[i][a] = p_float (s + a*4);
		}
		else
		{
			d = ghoul_dirs[now.normals ? now.normals[n*now.keys + now.key] : 4];
			VectorCopy (d, normal[i]);
		}
	}
}

void Ghoul_CornerUV (const ghoul_t *g, int corner, float *uv)
{
	const byte	*p = g->uvs + ~p_short (g->corners + corner*6 + 4)*8;

	uv[0] = p_float (p);
	uv[1] = p_float (p + 4);
}

/*
==============================================================================

PLACES ON A MODEL

==============================================================================
*/

qboolean Ghoul_Seen (const ghoul_t *g, const ghoulnode_t *node, int frame)
{
	if (!node->seen)
		return node->visible;
	if (frame < 0 || frame >= g->numframes)
		frame = 0;
	return (node->seen[frame >> 3] >> (frame & 7)) & 1;
}

static void Ghoul_Normalize (float *v)
{
	float	len = (float)sqrt (DotProduct (v, v));

	if (len > 1e-10f)
	{
		v[0] /= len;
		v[1] /= len;
		v[2] /= len;
	}
}

/*
=================
Ghoul_Turned

The three directions a packed turn stands for: the first by the table and a
small correction, the second by an angle about it, from a line that is
across the first and the axis furthest from it.
=================
*/
static void Ghoul_Turned (unsigned word, float *a, float *d, float *e)
{
	float		*t = ghoul_dirs[word & 255];
	float		p[3], b[3], c[3], best = -1, size, angle;
	int			i;

	for (i=0 ; i<3 ; i++)
		a[i] = t[i] + ((word >> (8 + i*4)) & 15)*0.018666666f - 0.14f;
	Ghoul_Normalize (a);
	VectorClear (p);
	for (i=0 ; i<3 ; i++)
	{
		float	axis[3] = { 0, 0, 0 }, q[3];

		axis[i] = 1;
		CrossProduct (t, axis, q);
		size = DotProduct (q, q);
		if (size > best)
		{
			best = size;
			VectorCopy (q, p);
		}
	}
	CrossProduct (p, a, b);
	Ghoul_Normalize (b);
	CrossProduct (a, b, c);
	Ghoul_Normalize (c);
	angle = ((word >> 20) & 2047) * (float)(2*M_PI/2047);
	for (i=0 ; i<3 ; i++)
		d[i] = b[i]*(float)cos (angle) + c[i]*(float)sin (angle);
	Ghoul_Normalize (d);
	CrossProduct (a, d, e);
	if (word >> 31)
		VectorNegate (e, e);
	Ghoul_Normalize (e);
}

void Ghoul_NodeMatrix (const ghoul_t *g, const ghoulnode_t *node, int frame, float m[4][3])
{
	int		i, j;

	if (frame < 0 || frame >= g->numframes)
		frame = 0;
	if (node->track)
	{
		unsigned	word = p_long (node->track + frame*8), at = p_long (node->track + frame*8 + 4);
		float		a[3], d[3], e[3];

		Ghoul_Turned (word, a, d, e);
		for (i=0 ; i<3 ; i++)
		{
			m[i][0] = a[i];
			m[i][1] = d[i];
			m[i][2] = e[i];
		}
		m[3][0] = node->base[0] + (at & 1023)*node->scale[0];
		m[3][1] = node->base[1] + ((at >> 10) & 1023)*node->scale[1];
		m[3][2] = node->base[2] + (at >> 20)*node->scale[2];
		return;
	}
	for (i=0 ; i<4 ; i++)
		for (j=0 ; j<3 ; j++)
			m[i][j] = node->matrix ? p_float (node->matrix + (node->animated ? frame*68 : 0) + (i*4 + j)*4) : (i == j);
}

static int Ghoul_FindIn (const char *names, int count, int size, const char *name)
{
	int		i;

	for (i=0 ; i<count ; i++, names += size)
		if (!Q_stricmp ((char *)names, (char *)name))
			return i;
	return -1;
}

int Ghoul_FindSequence (const ghoul_t *g, const char *name)
{
	return Ghoul_FindIn (g->seqs ? g->seqs->name : NULL, g->numseqs, sizeof(*g->seqs), name);
}

int Ghoul_FindNode (const ghoul_t *g, const char *name)
{
	return Ghoul_FindIn (g->nodes ? g->nodes->name : NULL, g->numnodes, sizeof(*g->nodes), name);
}

int Ghoul_FindMesh (const ghoul_t *g, const char *name)
{
	return Ghoul_FindIn (g->meshes ? g->meshes->name : NULL, g->nummeshes, sizeof(*g->meshes), name);
}

int Ghoul_FindMaterial (const ghoul_t *g, const char *name)
{
	return Ghoul_FindIn (g->mats ? g->mats->name : NULL, g->nummats, sizeof(*g->mats), name);
}

/*
==============================================================================

THE MODELS THERE ARE

==============================================================================
*/

/*
=================
Ghoul_MakeDirs

The 256 directions of a normal: the six axes, then the corners of an
icosahedron whose faces are each cut into 25, but for the two poles. Faces
are gone through from the top band to the bottom one, each row by row.
=================
*/
static void slerp (const float *a, const float *b, float t, float *out)
{
	float	dot = DotProduct (a, b), angle, s;
	int		i;

	if (dot > 1)
		dot = 1;
	angle = (float)acos (dot);
	s = (float)sin (angle);
	for (i=0 ; i<3 ; i++)
		out[i] = s < 1e-6f ? a[i] : (a[i]*(float)sin ((1 - t)*angle) + b[i]*(float)sin (t*angle)) / s;
}

static void Ghoul_MakeDirs (void)
{
	float	n[3] = { 0, 0, 1 }, s[3] = { 0, 0, -1 }, up[5][3], down[5][3];
	float	from[3], to[3], p[3];
	int		count = 6, band, face, i, j, k;

	if (ghoul_havedirs)
		return;
	ghoul_havedirs = true;
	memset (ghoul_dirs, 0, sizeof(ghoul_dirs));
	for (i=0 ; i<6 ; i++)
		ghoul_dirs[i][i >> 1] = (i & 1) ? -1.0f : 1.0f;
	for (k=0 ; k<5 ; k++)
	{
		float	r = (float)(2/sqrt (5)), z = (float)(1/sqrt (5)), a = (float)(k*2*M_PI/5), h = (float)(M_PI/5);

		VectorSet (up[k], r*(float)cos (a), r*(float)sin (a), z);
		VectorSet (down[k], r*(float)cos (a + h), r*(float)sin (a + h), -z);
	}
	for (band=0 ; band<4 ; band++)
		for (face=0 ; face<5 ; face++)
		{
			const float	*a, *b, *c;
			int			f = band == 1 ? (face + 4) % 5 : face, g = (f + 1) % 5;

			switch (band)
			{
			case 0:  a = n;       b = up[f];   c = up[g];   break;
			case 1:  a = up[g];   b = down[f]; c = down[g]; break;
			case 2:  a = down[f]; b = up[g];   c = up[f];   break;
			default: a = s;       b = down[g]; c = down[f]; break;
			}
			for (i=0 ; i<=5 ; i++)
			{
				slerp (a, b, i/5.0f, from);
				slerp (a, c, i/5.0f, to);
				for (j=0 ; j<=i ; j++)
				{
					slerp (from, to, i ? (float)j/i : 0, p);
					if (p[2] > 0.9999f || p[2] < -0.9999f)
						continue;
					for (k=6 ; k<count ; k++)
						if (DotProduct (p, ghoul_dirs[k]) > 0.9999f)
							break;
					if (k == count && count < 256)
					{
						VectorCopy (p, ghoul_dirs[count]);
						count++;
					}
				}
			}
		}
}

/* the cache holds the model that has the most to unpack */
static void Ghoul_FitCache (void)
{
	const ghoul_t	*g;
	int				verts = 0, i;

	for (g=ghoul_models ; g ; g=g->next)
		if (g->chunks && g->numapos > verts)
			verts = g->numapos;
	if (verts <= ghoul_slotverts)
		return;
	if (ghoul_slotmem)
		Z_Free (ghoul_slotmem);
	ghoul_slotverts = verts;
	ghoul_slotmem = Z_Malloc (CACHE_SLOTS * verts * GHB_CHUNKFRAMES*3 * sizeof(short));
	for (i=0 ; i<CACHE_SLOTS ; i++)
	{
		ghoul_slots[i].g = NULL;
		ghoul_slots[i].pos = ghoul_slotmem + i * verts * GHB_CHUNKFRAMES*3;
	}
}

ghoul_t *Ghoul_Load (const char *name)
{
	ghoul_t	*g;
	byte	*file;
	int		len;

	for (g=ghoul_models ; g ; g=g->next)
		if (!Q_stricmp (g->name, (char *)name))
		{
			g->used = ghoul_level;
			return g->numframes ? g : NULL;
		}
	if (strlen (name) >= MAX_QPATH)
		return NULL;

	Ghoul_MakeDirs ();
	g = Z_Malloc (sizeof(*g));
	strcpy (g->name, name);
	g->used = ghoul_level;
	len = FS_LoadFile (g->name, (void **)&file);
	g->file = file;
	if (!file || !Ghoul_Parse (g, len))
	{
		/* (what was not found is remembered, and not looked for again) */
		ghoul_t	*none = Z_Malloc (sizeof(*g));

		Com_DPrintf (file ? "%s is not a model\n" : "%s not found\n", name);
		strcpy (none->name, name);
		none->used = ghoul_level;
		Ghoul_Free (g);
		none->next = ghoul_models;
		ghoul_models = none;
		return NULL;
	}
	g->next = ghoul_models;
	ghoul_models = g;
	Ghoul_FitCache ();
	return g;
}

void Ghoul_BeginLevel (void)
{
	ghoul_level++;
}

void Ghoul_EndLevel (void)
{
	ghoul_t	**at = &ghoul_models, *g;

	while ((g = *at) != NULL)
	{
		if (g->used == ghoul_level)
		{
			at = &g->next;
			continue;
		}
		*at = g->next;
		Ghoul_Free (g);
	}
}

void Ghoul_Shutdown (void)
{
	ghoul_level++;
	Ghoul_EndLevel ();
	if (ghoul_slotmem)
		Z_Free (ghoul_slotmem);
	ghoul_slotmem = NULL;
	ghoul_slotverts = 0;
	memset (ghoul_slots, 0, sizeof(ghoul_slots));
	ghoul_clock = 0;
}
