/*
 * This file is part of vitaQuakeII and is distributed under the terms of
 * the GNU General Public License, version 2 or later (see LICENSE).
 */

/* The image of a game's CD, or an archive, as a directory of files.
 *
 * Three layers. A source is a run of bytes that can be read from anywhere
 * in it: a file, the data of a raw image's sectors, what a member of a ZIP
 * unpacks to, the frames of a CHD, the volumes of a split RAR as one, or
 * memory. A file is a part
 * of a source - or, out of InstallShield's cabinet, a row of blocks that are
 * deflated each by itself. And the core's own files are put in front of the
 * frontend's, so that all of the core sees "disc:/base/pak0.pak".
 *
 * All that takes long is done as the game is loaded. What a ZIP or a cabinet
 * has packed is never unpacked whole: it is gone through once, noting where
 * it can be gone on from. A RAR's or a 7z's is in memory, as those can only
 * be unpacked from their beginning.
 *
 * Every number here is from a file that may be damaged or made to harm, and
 * is held against the size of what it points into. */

#include <retro_posix_source.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <compat/posix_string.h>
#include <compat/strl.h>
#include <encodings/crc32.h>
#include <encodings/deflate.h>
#include <file/file_path.h>
#include <retro_dirent.h>
#include <streams/file_stream.h>
#include <string/stdstring.h>
#include <vfs/vfs_implementation.h>
#ifdef HAVE_RAR
#include <rar/rrar_archive.h>
#endif
#ifdef HAVE_7ZIP
#include <7z/r7z_archive.h>
#endif
#ifdef HAVE_CHD
#include <formats/rchd.h>
#endif

#include "disc.h"

typedef struct retro_vfs_file_handle vfile_t;

#define SECTOR		2048
#define RAW_SECTOR	2352
#define CHD_FRAME	2448	/* (one and its subchannels) */
#define RAW_AT_ONCE	32
#define MAX_FILES	32768
#define MAX_SOURCES	8192
#define MAX_TRACKS	99
#define MAX_VOLUMES	100
#define NAME_ROOM	256
#define MAX_DIRS	4096	/* (one that leads back to itself comes to an end) */
#define MAX_DIRBYTES	(16 * 1024 * 1024)
#define WINDOW		32768
#define INPUT		65536
#define POINT_EVERY	(512 * 1024)
#define WAV_HEAD	44
#define BLOCK_MOST	65536	/* (a cabinet's: before and after) */
#define BLOCK_ROOM	(BLOCK_MOST + 1024)	/* (what cannot be packed is longer) */

/* ------------------------------------------------------------- sources */

typedef enum { FROM_FILE, FROM_MEMORY, FROM_SECTORS, FROM_DEFLATE, FROM_PARTS, FROM_CHD } from_t;

typedef struct
{
	int64_t at, size, begin;	/* here; and in the source, or in memory */
	int source;
	const uint8_t *memory;
} part_t;

typedef struct { int64_t out, bits; } point_t;

typedef struct
{
	from_t from;
	int64_t size;
	vfile_t *file;
	uint8_t *memory;
	int parent;
	int64_t begin, stored;		/* in the parent */
	int sector, skip;		/* bytes of one, and what is before its data */
	int data;			/* and of that, where it is not SECTOR */
	bool swapped;			/* its samples have the high byte first */
	void *chd;
	part_t *parts;
	int numparts;
	bool scrambled;			/* InstallShield's cipher, by the place alone */

	point_t *points;		/* where the unpacking can go on from */
	uint8_t *windows;		/* and what is before each */
	int numpoints, room;
	void *inflate;
	uint8_t *input;
	int64_t in, out, given;
	bool ended;
} source_t;

/* A file: the part of a source, or not taken out of its archive yet */
typedef struct
{
	char *name;			/* small letters, '/' */
	unsigned hash;
	int source;			/* -1: with the archive still */
	int64_t begin, size, stored;
	uint32_t *blocks;		/* where each begins, from begin on */
	int block;			/* what one is unpacked, 0: not packed */
	int lead;			/* bytes of its length, before each: 2, or none */
	bool track;			/* a WAV file, whose head is made up */
	uint32_t crc;
	int method;
	uint32_t index;			/* in a RAR or 7z */
} dfile_t;

typedef enum { ARCHIVE_NONE, ARCHIVE_ZIP, ARCHIVE_RAR, ARCHIVE_7Z } archive_t;

static struct retro_vfs_interface inner, outer;
static struct retro_vfs_interface_info frontends, outer_info;
static bool mounted;
static retro_log_printf_t disc_log;

static source_t *sources;
static int numsources;
static dfile_t *files;
static int numfiles, roomfiles;
static uint8_t *raw;			/* RAW_AT_ONCE sectors */

static archive_t archive;
static void *archive_reader;
static int archive_source;

static char pack[NAME_ROOM + 8];	/* "disc:/base/pak0.pak" */
static char beside[1024];		/* the directory of the image */
static bool beside_game, beside_quake;	/* it has a directory of the game's */
static char home[1024];			/* where what is written goes */

static int64_t Source_Read(int n, void *out, int64_t at, int64_t size);

static uint32_t Le16(const uint8_t *p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8); }
static uint32_t Le32(const uint8_t *p) { return Le16(p) | (Le16(p + 2) << 16); }

static void Put32(uint8_t *p, uint32_t v)
{
	p[0] = (uint8_t)v;
	p[1] = (uint8_t)(v >> 8);
	p[2] = (uint8_t)(v >> 16);
	p[3] = (uint8_t)(v >> 24);
}

static void Disc_Say(const char *what, const char *name)
{
	if (disc_log)
		disc_log(RETRO_LOG_WARN, "vitaQuakeII: %s: %s\n", name, what);
}

/* A new one, or -1. (The others may be somewhere else then.) */
static int Source_New(from_t from, int parent, int64_t begin, int64_t size)
{
	source_t *s;

	if (numsources == MAX_SOURCES || size < 0)
		return -1;
	if (!(numsources & 63))
	{
		s = (source_t *)realloc(sources, (size_t)(numsources + 64) * sizeof(*s));
		if (!s)
			return -1;
		sources = s;
	}
	s = &sources[numsources];
	memset(s, 0, sizeof(*s));
	s->from = from;
	s->parent = parent;
	s->begin = begin;
	s->size = size;
	return numsources++;
}

static int Source_Open(const char *path)
{
	vfile_t *f = inner.open(path, RETRO_VFS_FILE_ACCESS_READ, RETRO_VFS_FILE_ACCESS_HINT_NONE);
	int n;

	if (!f)
		return -1;
	n = Source_New(FROM_FILE, -1, 0, inner.size(f));
	if (n < 0)
		inner.close(f);
	else
		sources[n].file = f;
	return n;
}

/* One more piece of a source that is of several */
static bool Parts_Add(source_t *s, int64_t size, int source, int64_t begin, const uint8_t *memory)
{
	part_t *p;

	if (!(s->numparts & 63))
	{
		p = (part_t *)realloc(s->parts, (size_t)(s->numparts + 64) * sizeof(*p));
		if (!p)
			return false;
		s->parts = p;
	}
	p = &s->parts[s->numparts++];
	p->at = s->size;
	p->size = size;
	p->source = source;
	p->begin = begin;
	p->memory = memory;
	s->size += size;
	return true;
}

#if defined(HAVE_RAR) || defined(HAVE_7ZIP)
static int Source_Memory(uint8_t *memory, int64_t size)
{
	int n = memory ? Source_New(FROM_MEMORY, -1, 0, size) : -1;

	if (n < 0)
		free(memory);
	else
		sources[n].memory = memory;
	return n;
}
#endif

static int64_t Sectors_Read(const source_t *s, uint8_t *out, int64_t at, int64_t size)
{
	const int data = s->data ? s->data : SECTOR;
	int64_t got = 0, n, bytes;
	int skip, i;

	while (got < size)
	{
		skip = (int)((at + got) % data);
		bytes = data - skip;
		if (bytes > size - got)
			bytes = size - got;
		n = (at + got) / data;
		/* (what is in one of them is read as it is) */
		if (size - got <= data && bytes == size - got)
			return got + Source_Read(s->parent, out + got, s->begin + n * s->sector + s->skip + skip, bytes);
		i = (int)((skip + size - got + data - 1) / data < RAW_AT_ONCE
			? (skip + size - got + data - 1) / data : RAW_AT_ONCE);
		n = Source_Read(s->parent, raw, s->begin + n * s->sector, (int64_t)i * s->sector) / s->sector;
		if (n <= 0)
			break;
		for (i = 0 ; i < n && got < size ; i++, skip = 0)
		{
			bytes = data - skip;
			if (bytes > size - got)
				bytes = size - got;
			memcpy(out + got, raw + i * s->sector + s->skip + skip, (size_t)bytes);
			got += bytes;
		}
	}
	return got;
}

/* Samples with the low byte first, as all else here has them */
static int64_t Swapped_Read(const source_t *s, uint8_t *out, int64_t at, int64_t size)
{
	int64_t got = 0, n, i;
	uint8_t c;

	while (got < size)
	{
		n = (at + got) & 1 ? 1 : (size - got) & ~(int64_t)1;
		if (n > 1)
		{
			n = Sectors_Read(s, out + got, at + got, n) & ~(int64_t)1;
			for (i = got ; i < got + n ; i += 2)
			{
				c = out[i];
				out[i] = out[i + 1];
				out[i + 1] = c;
			}
		}
		else
			n = Sectors_Read(s, out + got, (at + got) ^ 1, 1);
		if (n <= 0)
			break;
		got += n;
	}
	return got;
}

#ifdef HAVE_CHD
/* What it asks for of the file it is in, into where it has it; r: what it
 * said last */
static int Chd_Feed(const source_t *s, const rchd_request_t *ask)
{
	rchd_t *chd = (rchd_t *)s->chd;
	size_t room = 0;
	uint8_t *to;
	int64_t n;

	if (ask->source != RCHD_SOURCE_SELF || ask->offset > (uint64_t)s->stored)
		return RCHD_ERROR_NO_PARENT;
	to = rchd_feed_buffer(chd, &room);
	if (!to)
		return RCHD_ERROR_MEM;
	n = Source_Read(s->parent, to, s->begin + (int64_t)ask->offset, ask->length < room ? ask->length : (int64_t)room);
	return n > 0 ? rchd_feed(chd, to, (size_t)n) : RCHD_ERROR_DATA;
}

static int64_t Chd_Read(const source_t *s, uint8_t *out, int64_t at, int64_t size)
{
	rchd_t *chd = (rchd_t *)s->chd;
	rchd_request_t ask;
	int r = rchd_read_begin(chd, (uint64_t)at, out, (size_t)size);

	if (r != RCHD_OK)
		return 0;
	while ((r = rchd_read_step(chd, &ask)) == RCHD_PENDING)
		if (Chd_Feed(s, &ask) != RCHD_OK)
			break;
	return r == RCHD_OK ? size : 0;
}

/* The one that is a part of a source; -1: it is none that can be read */
static int Chd_Open(int in, int64_t begin, int64_t size, const char *name)
{
	const int n = Source_New(FROM_CHD, in, begin, 0);
	const rchd_info_t *info;
	rchd_request_t ask;
	rchd_t *chd;
	int r;

	if (n < 0)
		return -1;
	sources[n].stored = size;
	sources[n].chd = chd = rchd_new();
	if (!chd)
		return -1;
	/* (nobody asks for what is not data) */
	rchd_set_cd_skip(chd, RCHD_CD_NO_PARITY | RCHD_CD_NO_SUBCODE);
	while ((r = rchd_open_step(chd, &ask)) == RCHD_PENDING)
		if ((r = Chd_Feed(&sources[n], &ask)) != RCHD_OK)
			break;
	info = r == RCHD_OK ? rchd_info(chd) : NULL;
	if (!info || info->has_parent || info->logical_bytes > INT64_C(0x7fffffffffff))
	{
		Disc_Say(info && info->has_parent ? "a CHD that is only what is different from another" : "a damaged CHD", name);
		return -1;
	}
	sources[n].size = (int64_t)info->logical_bytes;
	return n;
}
#endif

static bool Deflate_Begin(source_t *s, int point)
{
	const int64_t bits = point >= 0 ? s->points[point].bits : 0;

	if (!s->inflate)
		s->inflate = rinflate_new(-15);
	else
		rinflate_reset(s->inflate, -15);
	if (!s->input)
		s->input = (uint8_t *)malloc(INPUT);
	if (!s->inflate || !s->input)
		return false;
	if (point >= 0)
		rinflate_set_dictionary(s->inflate, s->windows + (size_t)point * WINDOW, WINDOW);
	if (bits & 7)
		rinflate_set_start_bit(s->inflate, (int)(bits & 7));
	rinflate_set_in(s->inflate, s->input, 0);
	s->in = bits >> 3;
	s->out = point >= 0 ? s->points[point].out : 0;
	s->given = 0;
	s->ended = false;
	return true;
}

/* Unpacks up to size bytes from where it is */
static int64_t Deflate_Next(source_t *s, uint8_t *out, int64_t size, int *how)
{
	int64_t got = 0, n;
	size_t used, wrote;

	*how = RDEFLATE_PROCESS_NEXT;
	rinflate_set_out(s->inflate, out, (size_t)size);
	while (got < size && !s->ended)
	{
		used = wrote = 0;
		*how = rinflate_process(s->inflate, &used, &wrote);
		got += (int64_t)wrote;
		if (*how == RDEFLATE_PROCESS_END)
			s->ended = true;
		else if (*how != RDEFLATE_PROCESS_NEXT)
			break;
		else if (got < size)
		{
			n = s->stored - s->in < INPUT ? s->stored - s->in : INPUT;
			n = n > 0 ? Source_Read(s->parent, s->input, s->begin + s->in, n) : 0;
			if (n <= 0)
			{
				*how = RDEFLATE_PROCESS_ERROR;
				break;
			}
			rinflate_set_in(s->inflate, s->input, (size_t)n);
			s->in += n;
			s->given = n;
		}
	}
	s->out += got;
	return got;
}

/* Goes through it once, and notes the places to go on from; its sum is
 * checked on the way. */
static bool Deflate_Index(source_t *s, uint32_t crc)
{
	const size_t room = WINDOW + 262144;
	uint8_t *buf = (uint8_t *)malloc(room);
	uint32_t sum = 0;
	size_t have = 0;
	int64_t n;
	int how;
	bool ok = buf && Deflate_Begin(s, -1);

	s->room = (int)(s->size / POINT_EVERY) + 1;
	s->points = (point_t *)malloc((size_t)s->room * sizeof(*s->points));
	s->windows = (uint8_t *)malloc((size_t)s->room * WINDOW);
	ok = ok && s->points && s->windows;
	if (ok)
		rinflate_set_stop_at_block(s->inflate, 1);
	while (ok && !s->ended)
	{
		if (room - have < 65536)
		{
			memmove(buf, buf + have - WINDOW, WINDOW);
			have = WINDOW;
		}
		n = Deflate_Next(s, buf + have, (int64_t)(room - have), &how);
		if (how == RDEFLATE_PROCESS_ERROR || s->out > s->size)
			ok = false;
		sum = encoding_crc32(sum, buf + have, (size_t)n);
		have += (size_t)n;
		if (ok && how == RDEFLATE_PROCESS_BLOCK && have >= WINDOW && s->numpoints < s->room
			&& s->out >= (s->numpoints ? s->points[s->numpoints - 1].out : 0) + POINT_EVERY)
		{
			s->points[s->numpoints].out = s->out;
			s->points[s->numpoints].bits = (s->in - s->given) * 8 + (int64_t)rinflate_tell_bits(s->inflate);
			memcpy(s->windows + (size_t)s->numpoints * WINDOW, buf + have - WINDOW, WINDOW);
			s->numpoints++;
		}
	}
	free(buf);
	if (s->inflate)
		rinflate_set_stop_at_block(s->inflate, 0);
	return ok && s->out == s->size && sum == crc;
}

static int64_t Deflate_Read(source_t *s, uint8_t *out, int64_t at, int64_t size)
{
	int low = -1, high = s->numpoints - 1, mid, how;
	uint8_t skipped[4096];
	int64_t n;

	while (low < high)	/* the last place not behind it */
	{
		mid = (low + high + 1) / 2;
		if (s->points[mid].out <= at)
			low = mid;
		else
			high = mid - 1;
	}
	if ((!s->inflate || s->out > at || (low >= 0 && s->points[low].out > s->out)) && !Deflate_Begin(s, low))
		return 0;
	while (s->out < at)
	{
		n = at - s->out < (int64_t)sizeof(skipped) ? at - s->out : (int64_t)sizeof(skipped);
		if (Deflate_Next(s, skipped, n, &how) != n)
			return 0;
	}
	return Deflate_Next(s, out, size, &how);
}

static int64_t Source_Read(int n, void *out, int64_t at, int64_t size)
{
	source_t *s = n >= 0 && n < numsources ? &sources[n] : NULL;
	int64_t got = 0, some;
	int i;

	if (!s || at < 0 || at >= s->size)
		return 0;
	if (size > s->size - at)
		size = s->size - at;
	switch (s->from)
	{
		case FROM_MEMORY:
			memmove(out, s->memory + at, (size_t)size);	/* (Memory_Pack's) */
			return size;
		case FROM_SECTORS:
			return s->swapped ? Swapped_Read(s, (uint8_t *)out, at, size) : Sectors_Read(s, (uint8_t *)out, at, size);
#ifdef HAVE_CHD
		case FROM_CHD:
			return Chd_Read(s, (uint8_t *)out, at, size);
#endif
		case FROM_DEFLATE:
			return Deflate_Read(s, (uint8_t *)out, at, size);
		case FROM_PARTS:
			for (i = 0 ; i < s->numparts && got < size ; i++)
			{
				const part_t *p = &s->parts[i];

				if (at + got < p->at || at + got >= p->at + p->size)
					continue;
				some = p->at + p->size - at - got;
				if (some > size - got)
					some = size - got;
				if (p->memory)
					memcpy((uint8_t *)out + got, p->memory + (at + got - p->at), (size_t)some);
				else if (Source_Read(p->source, (uint8_t *)out + got, p->begin + at + got - p->at, some) != some)
					break;
				got += some;
			}
			for (some = 0 ; s->scrambled && some < got ; some++)
			{
				const unsigned c = ((uint8_t *)out)[some] ^ 0xd5u;

				((uint8_t *)out)[some] = (uint8_t)(((c >> 2) | (c << 6)) - (unsigned)((at + some) % 0x47));
			}
			return got;
		default:
			if (inner.seek(s->file, at, RETRO_VFS_SEEK_POSITION_START) < 0)
				return 0;
			while (got < size)
			{
				some = inner.read(s->file, (uint8_t *)out + got, (uint64_t)(size - got));
				if (some <= 0)
					break;
				got += some;
			}
			return got;
	}
}

static bool Source_All(int n, void *out, int64_t at, int64_t size)
{
	return Source_Read(n, out, at, size) == size;
}

/* A small file whole, with a 0 behind it */
static char *Source_Text(int n, int64_t begin, int64_t size)
{
	char *text = size > 0 && size < 256 * 1024 ? (char *)malloc((size_t)size + 1) : NULL;

	if (text && !Source_All(n, text, begin, size))
	{
		free(text);
		text = NULL;
	}
	if (text)
		text[size] = 0;
	return text;
}

/* --------------------------------------------------------------- names */

static unsigned Name_Clean(const char *in, char *out, size_t size)
{
	unsigned hash = 5381;
	size_t n = 0;
	char c;

	while (*in && n + 1 < size)
	{
		c = *in++;
		if (c == '\\')
			c = '/';
		if (c >= 'A' && c <= 'Z')
			c += 'a' - 'A';
		if (c == '/' && (!n || out[n - 1] == '/'))
			continue;
		out[n++] = c;
	}
	while (n && out[n - 1] == '/')
		n--;
	out[n] = 0;
	for (n = 0 ; out[n] ; n++)
		hash = hash * 33u + (uint8_t)out[n];
	return hash;
}

static dfile_t *File_Find(const char *path)
{
	char name[NAME_ROOM];
	const unsigned hash = Name_Clean(path, name, sizeof(name));
	int i;

	for (i = 0 ; i < numfiles ; i++)
		if (files[i].hash == hash && !strcmp(files[i].name, name))
			return &files[i];
	return NULL;
}

/* (the others may be somewhere else then) */
static dfile_t *File_Add(const char *path, int source, int64_t begin, int64_t size)
{
	char name[NAME_ROOM];
	const unsigned hash = Name_Clean(path, name, sizeof(name));
	dfile_t *f;

	if (numfiles == MAX_FILES || !name[0] || size < 0 || begin < 0
		|| (source >= 0 && (begin > sources[source].size || size > sources[source].size - begin)))
		return NULL;
	if (numfiles == roomfiles)
	{
		f = (dfile_t *)realloc(files, (size_t)(roomfiles + 512) * sizeof(*f));
		if (!f)
			return NULL;
		files = f;
		roomfiles += 512;
	}
	f = &files[numfiles];
	memset(f, 0, sizeof(*f));
	f->name = strdup(name);
	if (!f->name)
		return NULL;
	f->hash = hash;
	f->source = source;
	f->begin = begin;
	f->size = f->stored = size;
	numfiles++;
	return f;
}

static const char *Name_Base(const char *name)
{
	const char *slash = strrchr(name, '/');

	return slash ? slash + 1 : name;
}

static bool Name_Ends(const char *name, const char *end)
{
	const size_t n = strlen(name), m = strlen(end);

	return n >= m && string_is_equal_case_insensitive(name + n - m, end);
}

/* ------------------------------------------- InstallShield's cabinet */

/* The older way: a block has no length before it, and ends with the four
 * bytes of an empty one. How long the one at "at" is, 0: there is none;
 * *wrote: unpacked. */
static uint32_t Cab_Marked(const dfile_t *f, void *z, int64_t at, uint8_t *in, uint8_t *out, uint32_t *wrote)
{
	const int64_t n = f->stored - at < BLOCK_ROOM ? f->stored - at : BLOCK_ROOM;
	size_t used, some, end;
	uint64_t bits;
	int how;

	*wrote = 0;
	if (n < 4 || !Source_All(f->source, in, f->begin + at, n))
		return 0;
	rinflate_reset(z, -15);
	rinflate_set_stop_at_block(z, 1);
	rinflate_set_in(z, in, (size_t)n);
	rinflate_set_out(z, out, BLOCK_MOST);
	do
	{
		used = some = 0;
		how = rinflate_process(z, &used, &some);
		*wrote += (uint32_t)some;
		bits = rinflate_tell_bits(z);
		end = (size_t)(bits >> 3);
		if (how == RDEFLATE_PROCESS_BLOCK && *wrote && !(bits & 7) && end >= 4 && end <= (size_t)n
			&& Le32(in + end - 4) == 0xffff0000u)
			return (uint32_t)end;
	} while (how == RDEFLATE_PROCESS_BLOCK);
	return 0;
}

static bool Cab_MarkedBlocks(dfile_t *f)
{
	uint8_t *in = (uint8_t *)malloc(BLOCK_ROOM + BLOCK_MOST);
	void *z = rinflate_new(-15);
	uint32_t n = 0, wrote = 0, all = 0, count = 0;
	int64_t at = 0;

	free(f->blocks);
	f->blocks = NULL;
	f->lead = 0;
	if (in && z)
		n = Cab_Marked(f, z, 0, in, in + BLOCK_ROOM, &wrote);
	if (n)
	{
		f->block = (int)wrote;
		all = (uint32_t)((f->size + f->block - 1) / f->block);
		if (all <= f->stored / 4)
			f->blocks = (uint32_t *)malloc(((size_t)all + 1) * sizeof(*f->blocks));
	}
	while (f->blocks && n && count < all && wrote == (count + 1 < all ? (uint32_t)f->block
		: (uint32_t)(f->size - (int64_t)count * f->block)))
	{
		f->blocks[count++] = (uint32_t)at;
		at += n;
		n = count < all ? Cab_Marked(f, z, at, in, in + BLOCK_ROOM, &wrote) : 0;
	}
	if (z)
		rinflate_free(z);
	free(in);
	if (!f->blocks || count != all)
		return false;
	f->blocks[all] = (uint32_t)at;
	return true;
}

/* Where a file's blocks are: each has its length before it (16 bits), and
 * all but the last are as long unpacked as the first. */
static bool Cab_Blocks(dfile_t *f)
{
	uint8_t head[2], *in = (uint8_t *)malloc(BLOCK_MOST * 2);
	uint32_t count = 0, all = 0;
	void *z = rinflate_new(-15);
	size_t used, wrote = 0;
	int64_t at = 0;
	uint32_t n = 0;
	bool ok = false;

	f->lead = 2;
	if (in && z && Source_All(f->source, head, f->begin, 2) && (n = Le16(head)) != 0
		&& Source_All(f->source, in, f->begin + 2, n))
	{
		rinflate_set_in(z, in, n);
		rinflate_set_out(z, in + BLOCK_MOST, BLOCK_MOST);
		if (rinflate_process(z, &used, &wrote) != RDEFLATE_PROCESS_END)
			wrote = 0;
	}
	if (z)
		rinflate_free(z);
	free(in);
	if (f->stored > 0xffffffffu)
		return false;
	if (!wrote)
		return Cab_MarkedBlocks(f);
	if (f->size > (int64_t)wrote * 0x1000000)
		return false;
	f->block = (int)wrote;
	all = (uint32_t)((f->size + f->block - 1) / f->block);
	f->blocks = (uint32_t *)malloc(((size_t)all + 1) * sizeof(*f->blocks));
	while (f->blocks && count < all && at < f->stored && Source_All(f->source, head, f->begin + at, 2))
	{
		f->blocks[count++] = (uint32_t)at;
		at += 2 + Le16(head);
	}
	ok = f->blocks && count == all && at == f->stored;
	if (ok)
		f->blocks[all] = (uint32_t)at;
	return ok || Cab_MarkedBlocks(f);
}

#define CAB_MAGIC	0x28635349u
#define CAB_VOLUMES	32
#define CAB_LIST_MOST	(16 * 1024 * 1024)

/* A cabinet: data1.cab, or one of those after it. A file may go on from one
 * into the next: "first" is what the first of it is, "last" the last */
typedef struct { int64_t at, size, stored; } piece_t;
typedef struct { int file; uint32_t first, last; piece_t begins, ends; } volume_t;

/* What its list says of a file */
typedef struct
{
	uint32_t name, dir, flags;
	int64_t size, stored, at;
	int volume, linked;		/* linked: another file is the same */
} cabfile_t;

/* (a number of 64 bits that is none of ours) */
static int64_t Le64(const uint8_t *p)
{
	return Le32(p + 4) ? -1 : (int64_t)Le32(p);
}

static bool Cab_File(const uint8_t *table, uint32_t room, bool five, uint32_t dirs, uint32_t more, uint32_t i, cabfile_t *c)
{
	const uint8_t *f;
	uint64_t at;

	memset(c, 0, sizeof(*c));
	c->linked = -1;
	if (five)
	{
		at = Le32(table + (dirs + i) * 4);
		if (at + 0x2a > room)
			return false;
		f = table + at;
		c->name = Le32(f);
		c->dir = Le16(f + 4);
		c->flags = Le16(f + 8);
		c->size = Le32(f + 10);
		c->stored = Le32(f + 14);
		c->at = Le32(f + 38);
	}
	else
	{
		at = (uint64_t)more + (uint64_t)i * 0x57;
		if (at + 0x57 > room)
			return false;
		f = table + at;
		c->flags = Le16(f);
		c->size = Le64(f + 2);
		c->stored = Le64(f + 10);
		c->at = Le64(f + 18);
		c->name = Le32(f + 58);
		c->dir = Le16(f + 62);
		if (f[84] & 1)
			c->linked = (int)(Le32(f + 76) & 0x7fffffff);
		c->volume = (int)Le16(f + 85);
	}
	return c->size >= 0 && c->stored >= 0 && c->at >= 0;
}

static void Cab_Piece(piece_t *p, const uint8_t *v, bool five)
{
	p->at = five ? (int64_t)Le32(v) : Le64(v);
	p->size = five ? (int64_t)Le32(v + 4) : Le64(v + 8);
	p->stored = five ? (int64_t)Le32(v + 8) : Le64(v + 16);
}

/* The source of file i, of all the cabinets it is in, and where in that it
 * begins; -1: it is not whole */
static int Cab_Parts(const volume_t *volumes, int count, bool five, uint32_t i, const cabfile_t *c, int64_t stored,
	int64_t *begin)
{
	const bool packed = (c->flags & 4) != 0;
	int64_t left = stored, at, n;
	int whole, k = five ? 0 : c->volume - 1;
	bool parted = (c->flags & 1) != 0, begun = false;

	while (five && k < count && (i < volumes[k].first || i > volumes[k].last))
		k++;
	if (k < 0 || k >= count || (whole = Source_New(FROM_PARTS, -1, 0, 0)) < 0)
		return -1;
	sources[whole].scrambled = (c->flags & 2) != 0;
	for ( ; left > 0 && k < count ; k++, begun = true)
	{
		const volume_t *v = &volumes[k];
		const dfile_t *d = &files[v->file];

		at = c->at;
		n = left;
		if (begun || parted || n > d->size - at)
		{
			const piece_t *p = i == v->last && v->ends.at > 0 ? &v->ends : &v->begins;

			if (i != v->first && i != v->last)
				return -1;
			at = p->at;
			n = packed ? p->stored : p->size;
			if (n > left)
				n = left;
		}
		if (at < 0 || n <= 0 || at > d->size || n > d->size - at
			|| !Parts_Add(&sources[whole], n, d->source, d->begin + at, NULL))
			return -1;
		left -= n;
	}
	*begin = 0;
	if (left || whole != numsources - 1)
		return -1;
	/* (nearly all are in one piece: that is a part of the cabinet itself) */
	if (sources[whole].numparts == 1 && !sources[whole].scrambled)
	{
		*begin = sources[whole].parts[0].begin;
		n = sources[whole].parts[0].source;
		free(sources[whole].parts);
		numsources--;
		return (int)n;
	}
	return whole;
}

/* header: data1.hdr; or data1.cab, that has its list in it */
static void Cab_List(int header)
{
	const dfile_t h = files[header];
	const uint8_t *table;
	uint8_t *cd = NULL, start[20], v[84];
	uint32_t cdo, size, table_at, dirs, num, more, room, i, k;
	volume_t *volumes = (volume_t *)calloc(CAB_VOLUMES, sizeof(*volumes));
	char path[NAME_ROOM * 3];
	const size_t dirlen = (size_t)(Name_Base(h.name) - h.name);
	int count = 0, version, source, n;
	cabfile_t c, same;
	int64_t stored, begin;
	bool five;
	dfile_t *d;

	if (!volumes || !Source_All(h.source, start, h.begin, sizeof(start)) || Le32(start) != CAB_MAGIC)
		goto done;
	cdo = Le32(start + 12);
	size = Le32(start + 16);
	/* (5, and what came before it and is like it; then 6 and up to 16, whose
	 * names are not of 16 bits yet) */
	version = start[7] == 1 ? (int)((Le32(start + 4) >> 12) & 15) : (int)(Le16(start + 4) / 100);
	five = version <= 5;
	if (version > 16)
	{
		Disc_Say("a cabinet of a version that is not read", h.name);
		goto done;
	}
	if (cdo > h.size)
		goto done;
	/* (that is how long what tells of the list is, and not the list) */
	if (size && h.size - cdo >= 24 && Source_All(h.source, start, h.begin + cdo + 12, 12)
		&& size < (uint64_t)Le32(start) + Le32(start + 8))
		size = Le32(start) + Le32(start + 8) < size ? 0 : Le32(start) + Le32(start + 8);
	if (!size || size > h.size - cdo)
		size = (uint32_t)(h.size - cdo);
	if (size < 64 || size > CAB_LIST_MOST || !(cd = (uint8_t *)malloc((size_t)size + 1))
		|| !Source_All(h.source, cd, h.begin + cdo, size))
		goto done;
	cd[size] = 0;
	table_at = Le32(cd + 12);
	dirs = Le32(cd + 28);
	num = Le32(cd + 40);
	more = Le32(cd + 44);
	if (table_at > size)
		goto done;
	table = cd + table_at;
	room = size - table_at;
	if (dirs > 65536 || num > 65536 || (dirs + (five ? num : 0)) * 4 > room)
		goto done;

	for (n = 1 ; n <= CAB_VOLUMES ; n++)
	{
		snprintf(path, sizeof(path), "%.*sdata%d.cab", (int)dirlen, h.name, n);
		d = File_Find(path);
		if (!d || d->source < 0 || !Source_All(d->source, v, d->begin, five ? 60 : 84) || Le32(v) != CAB_MAGIC)
			break;
		volumes[count].file = (int)(d - files);
		volumes[count].first = Le32(v + 28);
		volumes[count].last = Le32(v + 32);
		Cab_Piece(&volumes[count].begins, v + 36, five);
		Cab_Piece(&volumes[count++].ends, v + (five ? 48 : 60), five);
	}
	for (i = 0 ; i < num ; i++)
	{
		const char *name, *dir;

		if (!Cab_File(table, room, five, dirs, more, i, &c) || c.dir >= dirs || !c.name || c.name >= room
			|| Le32(table + c.dir * 4) >= room)
			continue;
		name = (const char *)table + c.name;
		dir = (const char *)table + Le32(table + c.dir * 4);
		/* (8: it is not there) */
		if ((c.flags & 8) || !strlen(name) || strlen(name) + strlen(dir) >= NAME_ROOM)
			continue;
		k = i;
		for (n = 0 ; c.linked >= 0 && n < 8 ; n++)
		{
			k = (uint32_t)c.linked;
			if (k >= num || !Cab_File(table, room, five, dirs, more, k, &same) || same.size != c.size)
				break;
			c = same;
		}
		stored = c.flags & 4 ? c.stored : c.size;
		snprintf(path, sizeof(path), "%.*scab/%s/%s", (int)dirlen, h.name, dir, name);
		if (c.linked >= 0 || !stored || File_Find(path))
			continue;
		source = Cab_Parts(volumes, count, five, k, &c, stored, &begin);
		if (source < 0)
			continue;
		d = File_Add(path, source, begin, stored);
		if (!d)
			break;
		d->size = c.size;
		if (c.flags & 4)
			d->block = 1;		/* (which it turns out to be: Cab_Blocks) */
	}
done:
	free(volumes);
	free(cd);
}

/* --------------------------------------------------------- the discs */

static int isodirs, isobytes;		/* gone through on this disc */

static void Iso_Directory(int source, const char *path, uint32_t sector, uint32_t size, int depth)
{
	uint8_t *dir;
	uint32_t at = 0, len, n;
	char name[NAME_ROOM];
	size_t k;

	if (depth > 8 || !size || size > 4 * 1024 * 1024 || isodirs >= MAX_DIRS || isobytes > MAX_DIRBYTES
		|| !(dir = (uint8_t *)malloc(size)))
		return;
	isodirs++;
	isobytes += (int)size;
	if (Source_All(source, dir, (int64_t)sector * SECTOR, size))
		while (at + 34 < size)
		{
			len = dir[at];
			n = dir[at + 32];
			if (!len)	/* the rest of a sector is left empty */
			{
				at = (at + SECTOR) & ~(uint32_t)(SECTOR - 1);
				continue;
			}
			if (len < 34 || at + len > size || n > len - 33)
				break;
			k = strlcpy(name, path, sizeof(name));
			if ((n > 1 || dir[at + 33] > 1) && k + n + 2 < sizeof(name))
			{
				name[k++] = '/';
				memcpy(name + k, dir + at + 33, n);
				name[k + n] = 0;
				if (strchr(name + k, ';'))
					*strchr(name + k, ';') = 0;
				k = strlen(name);
				if (name[k - 1] == '.')
					name[k - 1] = 0;
				if (dir[at + 25] & 2)
					Iso_Directory(source, name, Le32(dir + at + 2), Le32(dir + at + 10), depth + 1);
				else if (!File_Find(name))
					File_Add(name, source, (int64_t)Le32(dir + at + 2) * SECTOR, Le32(dir + at + 10));
			}
			at += len;
		}
	free(dir);
}

/* The data of a track, whose sectors say themselves what they are like;
 * frame: how far it is from one to the next, where that is more, or 0.
 * -1: that is no file system. */
static int Iso_Source(int image, int64_t begin, int sector, int frame)
{
	static const uint8_t sync[12] = { 0, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 0 };
	uint8_t head[16];
	int n, skip = 0;

	if (!Source_All(image, head, begin, sizeof(head)))
		return -1;
	if (!memcmp(head, sync, sizeof(sync)))
	{
		sector = RAW_SECTOR;
		skip = head[15] == 2 ? 24 : 16;
	}
	else if (sector == 2336)
		skip = 8;
	else
		sector = SECTOR;
	if (frame)
		sector = frame;
	n = Source_New(FROM_SECTORS, image, begin, (sources[image].size - begin) / sector * SECTOR);
	if (n < 0)
		return -1;
	sources[n].sector = sector;
	sources[n].skip = skip;
	if (!Source_All(n, head, 16 * SECTOR, 6) || head[0] != 1 || memcmp(head + 1, "CD001", 5))
		return -1;
	return n;
}

static bool Iso_List(int image, int64_t begin, int sector, int frame)
{
	const int n = Iso_Source(image, begin, sector, frame);
	uint8_t root[34];

	if (n < 0 || !Source_All(n, root, 16 * SECTOR + 156, sizeof(root)))
		return false;
	isodirs = isobytes = 0;
	Iso_Directory(n, "cd", Le32(root + 2), Le32(root + 10), 0);
	return true;
}

typedef struct
{
	int number, image, sector;
	bool audio;
	int64_t begin, end;
} track_t;

/* A word of a line, or what is between its quotes */
static const char *Cue_Word(const char *s, char *word, size_t size)
{
	size_t n = 0;
	const char *end;

	while (*s == ' ' || *s == '\t')
		s++;
	end = *s == '"' ? strchr(++s, '"') : NULL;
	while (*s && (end ? s < end : *s != ' ' && *s != '\t'))
	{
		if (n + 1 < size)
			word[n++] = *s;
		s++;
	}
	word[n] = 0;
	return end ? end + 1 : s;
}

static int File_Source(dfile_t *f);

/* A file beside the sheet: on the disk, or in the archive that has both */
static int Cue_Open(const char *sheet, const char *name)
{
	char path[2048];
	const char *a = strrchr(name, '/'), *b = strrchr(name, '\\');
	dfile_t *f;

	name = a > b ? a + 1 : b ? b + 1 : name;
	if (archive != ARCHIVE_NONE)
	{
		snprintf(path, sizeof(path), "%.*s%s", (int)(Name_Base(sheet) - sheet), sheet, name);
		f = File_Find(path);
		return f ? File_Source(f) : -1;
	}
	fill_pathname_basedir(path, sheet, sizeof(path));
	strlcat(path, name, sizeof(path));
	return Source_Open(path);
}

/* The image called as the sheet is: CloneCD's names none, and one may have
 * been renamed since */
static int Cue_Namesake(const char *sheet)
{
	static const char *ends[] = { "bin", "img", "iso", "BIN", "IMG", "ISO" };
	char name[1024];
	size_t n;
	int i, source;

	strlcpy(name, path_basename(sheet), sizeof(name) - 4);
	n = strlen(name) - strlen(path_get_extension(name));
	for (i = 0 ; i < 6 ; i++)
	{
		strcpy(name + n, ends[i]);
		source = Cue_Open(sheet, name);
		if (source >= 0)
			return source;
	}
	return -1;
}

static int Cue_Read(const char *path, char *text, track_t *tracks)
{
	char word[64], name[1024], *line, *next;
	const char *rest, *slash;
	int count = 0, image = -1, index, m, s, fr, i;
	int64_t at = 0, from = 0, frame;
	track_t *t = NULL;
	bool same;

	for (line = text ; line && *line ; line = next)
	{
		next = line + strcspn(line, "\r\n");
		while (*next == '\r' || *next == '\n')
			*next++ = 0;
		if (!strncmp(line, "\357\273\277", 3))	/* (a mark some editors make) */
			line += 3;
		rest = Cue_Word(line, word, sizeof(word));
		if (string_is_equal_case_insensitive(word, "FILE"))
		{
			rest = Cue_Word(rest, name, sizeof(name));
			Cue_Word(rest, word, sizeof(word));
			image = string_is_equal_case_insensitive(word, "BINARY") ? Cue_Open(path, name) : -1;
			if (image < 0 && !count && string_is_equal_case_insensitive(word, "BINARY"))
				image = Cue_Namesake(path);
			if (image < 0)
				Disc_Say("not found, or not to be played", name);
			t = NULL;
			at = from = 0;
		}
		else if (string_is_equal_case_insensitive(word, "TRACK") && image >= 0 && count < MAX_TRACKS)
		{
			t = &tracks[count++];
			memset(t, 0, sizeof(*t));
			rest = Cue_Word(rest, word, sizeof(word));
			t->number = atoi(word);
			Cue_Word(rest, word, sizeof(word));
			t->audio = string_is_equal_case_insensitive(word, "AUDIO");
			slash = strchr(word, '/');
			t->sector = !t->audio && slash ? atoi(slash + 1) : RAW_SECTOR;
			if (t->sector < SECTOR || t->sector > RAW_SECTOR)
				t->sector = RAW_SECTOR;
			t->image = image;
			t->begin = -1;
		}
		else if (string_is_equal_case_insensitive(word, "INDEX") && t && t->begin < 0
			&& sscanf(rest, "%d %d:%d:%d", &index, &m, &s, &fr) == 4
			&& m >= 0 && m < 1000 && s >= 0 && s < 60 && fr >= 0 && fr < 75)
		{
			frame = (m * 60 + s) * 75 + fr;
			if (frame < from)
				continue;
			/* (up to here the sectors are as long as the last track's) */
			same = t > tracks && t[-1].image == t->image;
			at += (frame - from) * (same && !t[-1].end ? t[-1].sector : t->sector);
			from = frame;
			if (same && !t[-1].end)
				t[-1].end = at;
			if (index == 1)
				t->begin = at;
		}
	}
	for (i = 0 ; i < count ; i++)
	{
		if (!tracks[i].end || tracks[i].end > sources[tracks[i].image].size)
			tracks[i].end = sources[tracks[i].image].size;
		if (tracks[i].begin < 0 || tracks[i].begin >= tracks[i].end)
			tracks[i].number = 0;
	}
	return count;
}

/* The file system of a sheet's disc, and its music */
static bool Cue_List(const char *path, char *text)
{
	track_t *tracks = (track_t *)calloc(MAX_TRACKS, sizeof(*tracks));
	int count = tracks ? Cue_Read(path, text, tracks) : 0, i;
	char name[32];
	dfile_t *f;
	bool ok = false;

	for (i = 0 ; i < count && !ok ; i++)
		if (!tracks[i].audio && tracks[i].number)
			ok = Iso_List(tracks[i].image, tracks[i].begin, tracks[i].sector, 0);
	for (i = 0 ; i < count && ok ; i++)
	{
		if (!tracks[i].audio || tracks[i].number < 1 || tracks[i].number > 99)
			continue;
		snprintf(name, sizeof(name), "music/track%02d.wav", tracks[i].number);
		f = File_Add(name, tracks[i].image, tracks[i].begin, (tracks[i].end - tracks[i].begin) & ~(int64_t)3);
		if (f)
		{
			f->track = true;
			f->size += WAV_HEAD;
		}
	}
	free(tracks);
	return ok;
}

#ifdef HAVE_CHD
/* A CHD's disc: of a CD its frames lie one after the other, each as long as
 * the longest; of a DVD, or what was made of an .iso, its sectors do */
static bool Chd_List(int image)
{
	rchd_t *chd = (rchd_t *)sources[image].chd;
	const uint32_t count = rchd_track_count(chd);
	const int unit = (int)rchd_info(chd)->unit_bytes;
	const rchd_track_t *t;
	char name[32];
	int64_t begin, size;
	uint32_t i;
	dfile_t *f;
	bool ok = false;
	int n;

	if (!count || unit == SECTOR)
		return Iso_List(image, 0, SECTOR, 0);
	if (unit < RAW_SECTOR || unit > CHD_FRAME)
		return false;
	for (i = 0 ; i < count && !ok ; i++)
	{
		t = rchd_track(chd, i);
		begin = (int64_t)t->logical_offset + (t->pregap_stored ? (int64_t)t->pregap * unit : 0);
		if (t->type != RCHD_TRACK_AUDIO && begin < sources[image].size)
			ok = Iso_List(image, begin, (int)t->data_size, unit);
	}
	for (i = 0 ; i < count && ok ; i++)
	{
		t = rchd_track(chd, i);
		begin = (int64_t)t->logical_offset + (t->pregap_stored ? (int64_t)t->pregap * unit : 0);
		size = (int64_t)t->frames - (t->pregap_stored ? t->pregap : 0);
		if (t->type != RCHD_TRACK_AUDIO || t->track < 1 || t->track > 99 || size <= 0 || begin >= sources[image].size
			|| size > (sources[image].size - begin) / unit)
			continue;
		n = Source_New(FROM_SECTORS, image, begin, size * RAW_SECTOR);
		if (n < 0)
			break;
		sources[n].sector = unit;
		sources[n].data = RAW_SECTOR;
		sources[n].swapped = true;
		snprintf(name, sizeof(name), "music/track%02d.wav", (int)t->track);
		f = File_Add(name, n, 0, sources[n].size);
		if (f)
		{
			f->track = true;
			f->size += WAV_HEAD;
		}
	}
	return ok;
}
#endif

/* ------------------------------------------------------- the archives */

static bool Zip_List(int source)
{
	const int64_t size = sources[source].size;
	int64_t room = size < 22 + 65535 ? size : 22 + 65535, i;
	uint8_t *tail, *dir = NULL;
	uint32_t length = 0, at = 0, all, len;
	char name[NAME_ROOM];
	dfile_t *f;

	if (room < 22 || !(tail = (uint8_t *)malloc((size_t)room)))
		return false;
	if (Source_All(source, tail, size - room, room))
		for (i = room - 22 ; i >= 0 && !dir ; i--)
			if (Le32(tail + i) == 0x06054b50u)
			{
				length = Le32(tail + i + 12);
				if (length && (int64_t)Le32(tail + i + 16) + length <= size
					&& (dir = (uint8_t *)malloc(length)) != NULL
					&& !Source_All(source, dir, Le32(tail + i + 16), length))
					length = 0;
				break;
			}
	free(tail);
	if (!dir)
		return false;
	while (length - at >= 46 && Le32(dir + at) == 0x02014b50u)
	{
		const uint8_t *e = dir + at;

		len = Le16(e + 28);
		all = 46 + len + Le16(e + 30) + Le16(e + 32);
		if (all > length - at)
			break;
		at += all;
		/* neither one with a password, nor one packed some other way */
		if ((Le16(e + 8) & 1) || (Le16(e + 10) && Le16(e + 10) != 8) || !len || len >= sizeof(name) - 8
			|| e[46 + len - 1] == '/' || e[46 + len - 1] == '\\')
			continue;
		strcpy(name, "in/");
		memcpy(name + 3, e + 46, len);
		name[3 + len] = 0;
		f = File_Add(name, -1, Le32(e + 42), Le32(e + 24));
		if (!f)
			break;
		f->stored = Le32(e + 20);
		f->crc = Le32(e + 16);
		f->method = (int)Le16(e + 10);
	}
	free(dir);
	return true;
}

#if defined(HAVE_RAR) || defined(HAVE_7ZIP)
static int64_t Archive_Read(void *of, uint64_t at, void *out, size_t size)
{
	(void)of;
	return at > INT64_C(0x7fffffffffffffff) ? 0 : Source_Read(archive_source, out, (int64_t)at, (int64_t)size);
}
#endif

#ifdef HAVE_RAR
static const uint8_t rar4[7] = { 'R', 'a', 'r', '!', 0x1a, 7, 0 };
static const uint8_t rar5[8] = { 'R', 'a', 'r', '!', 0x1a, 7, 1, 0 };

#define RAR_MADE	(1024 * 1024)
#define RAR_HEAD	4096	/* (no longer one is read) */

/* An archive that is made up of volumes, and what its last file has had of
 * itself so far */
typedef struct
{
	int whole, source;
	uint8_t *made;
	size_t used;
	struct { int source; int64_t begin, size; } pieces[MAX_VOLUMES];
	int count;
	int64_t gone;
} rarjoin_t;

/* RAR 5 has its numbers seven bits a byte */
static uint64_t Rar_Number(const uint8_t **p, const uint8_t *end)
{
	uint64_t v = 0;
	int shift = 0;
	uint8_t c = 0x80;

	while ((c & 0x80) && *p < end && shift < 63)
	{
		c = *(*p)++;
		v |= (uint64_t)(c & 0x7f) << shift;
		shift += 7;
	}
	if (c & 0x80)
		*p = end + 1;		/* (it does not end) */
	return v;
}

static size_t Rar_Put(uint8_t *p, uint64_t v)
{
	size_t n = 0;

	do
	{
		p[n++] = (uint8_t)((v & 0x7f) | (v > 0x7f ? 0x80 : 0));
		v >>= 7;
	} while (v);
	return n;
}

/* The next bytes of it are these */
static bool Rar_Add(rarjoin_t *j, const uint8_t *p, size_t n)
{
	if (j->used + n > RAR_MADE)
		return false;
	memcpy(j->made + j->used, p, n);
	j->used += n;
	return Parts_Add(&sources[j->whole], (int64_t)n, -1, 0, j->made + j->used - n);
}

/* A header of RAR 5: its sum and length are put before what is behind them */
static bool Rar_Header(rarjoin_t *j, const uint8_t *body, size_t size)
{
	uint8_t out[RAR_HEAD + 16];
	const size_t n = Rar_Put(out + 4, size);

	memcpy(out + 4 + n, body, size);
	Put32(out, encoding_crc32(0, out + 4, n + size));
	return Rar_Add(j, out, 4 + n + size);
}

/* A file goes on, or begins, with this */
static bool Rar_Piece(rarjoin_t *j, int64_t begin, int64_t size, bool first)
{
	if (first)
	{
		j->count = 0;
		j->gone = 0;
	}
	if (j->count == MAX_VOLUMES)
		return false;
	j->pieces[j->count].source = j->source;
	j->pieces[j->count].begin = begin;
	j->pieces[j->count++].size = size;
	j->gone += size;
	return true;
}

/* Behind its header */
static bool Rar_Pieces(const rarjoin_t *j)
{
	bool ok = true;
	int k;

	for (k = 0 ; ok && k < j->count ; k++)
		ok = Parts_Add(&sources[j->whole], j->pieces[k].size, j->pieces[k].source, j->pieces[k].begin, NULL);
	return ok;
}

/* One volume of RAR 5. more: there is another */
static bool Rar5_Volume(rarjoin_t *j, bool *more)
{
	uint8_t head[RAR_HEAD], body[RAR_HEAD];
	int64_t at = 8;
	size_t n;

	for (;;)
	{
		const int64_t got = Source_Read(j->source, head, at, sizeof(head));
		const uint8_t *h = head + 4, *end = head + (got > 0 ? got : 0);
		uint64_t length, type, flags, extra = 0, data = 0, size, attributes, packing, system, letters, fileflags;
		uint32_t crc = 0;

		if (got < 8)
			return true;
		length = Rar_Number(&h, end);
		if (h > end || length > (uint64_t)(end - h) || length < 2)
			return false;
		end = h + length;
		at += end - head;
		type = Rar_Number(&h, end);
		flags = Rar_Number(&h, end);
		if (flags & 1)
			extra = Rar_Number(&h, end);
		if (flags & 2)
			data = Rar_Number(&h, end);
		/* (4: it is in a cipher) */
		if (h > end || extra > (uint64_t)(end - h) || type == 4 || data > (uint64_t)sources[j->source].size)
			return false;
		if (type == 5)
		{
			*more = (Rar_Number(&h, end) & 1) != 0;
			return true;
		}
		if (type == 2)
		{
			fileflags = Rar_Number(&h, end);
			size = Rar_Number(&h, end);
			attributes = Rar_Number(&h, end);
			if ((fileflags & 2) && end - h >= 4)
				h += 4;
			if ((fileflags & 4) && end - h >= 4)
			{
				crc = Le32(h);
				h += 4;
			}
			packing = Rar_Number(&h, end);
			system = Rar_Number(&h, end);
			letters = Rar_Number(&h, end);
			if (h > end || letters > (uint64_t)(end - h) || letters > 1024
				|| !Rar_Piece(j, at, (int64_t)data, !(flags & 8)))
				return false;
			if (!(flags & 16))
			{
				n = 0;
				body[n++] = 2;
				body[n++] = 2;
				n += Rar_Put(body + n, (uint64_t)j->gone);
				n += Rar_Put(body + n, fileflags & (1 | 4 | 8));
				n += Rar_Put(body + n, size);
				n += Rar_Put(body + n, attributes);
				if (fileflags & 4)
				{
					Put32(body + n, crc);
					n += 4;
				}
				n += Rar_Put(body + n, packing);
				n += Rar_Put(body + n, system);
				n += Rar_Put(body + n, letters);
				memcpy(body + n, h, (size_t)letters);
				if (!Rar_Header(j, body, n + (size_t)letters) || !Rar_Pieces(j))
					return false;
			}
		}
		at += (int64_t)data;
	}
}

/* And of RAR 4. Those before RAR 3 have nothing at their end: there is
 * another then if the last file is not all there. */
static bool Rar4_Volume(rarjoin_t *j, bool *more)
{
	uint8_t head[RAR_HEAD];
	int64_t at = 7, got, data;
	unsigned type, flags, size;

	while ((got = Source_Read(j->source, head, at, sizeof(head))) >= 7)
	{
		type = head[2];
		flags = Le16(head + 3);
		size = Le16(head + 5);
		data = 0;
		if (type == 0x7b)
		{
			*more = (flags & 1) != 0;
			return true;
		}
		if (size < 7 || size > got || (type == 0x73 && (flags & 0x80)))
			return false;		/* (0x80: it is in a cipher) */
		at += size;
		if (type == 0x74 || (flags & 0x8000))
		{
			if (size < 11)
				return false;
			data = Le32(head + 7);
		}
		if (type == 0x74)
		{
			if (size < ((flags & 0x100) ? 40u : 32u))
				return false;
			if (flags & 0x100)
				data |= (int64_t)(Le32(head + 32) & 0x7fffffff) << 32;
			if (data > sources[j->source].size || !Rar_Piece(j, at, data, !(flags & 1)))
				return false;
			*more = (flags & 2) != 0;
			if (!*more)
			{
				if (!(flags & 0x100) && j->gone > INT64_C(0xffffffff))
					return false;
				head[3] &= (uint8_t)~3;
				Put32(head + 7, (uint32_t)j->gone);
				if (flags & 0x100)
					Put32(head + 32, (uint32_t)(j->gone >> 32));
				type = encoding_crc32(0, head + 2, size - 2) & 0xffff;
				head[0] = (uint8_t)type;
				head[1] = (uint8_t)(type >> 8);
				if (!Rar_Add(j, head, size) || !Rar_Pieces(j))
					return false;
			}
		}
		at += data;
	}
	return true;
}

/* The name of a volume (0: the first): "x.part01.rar", "x.part02.rar"; or
 * as it was of old "x.rar", "x.r00" to "x.r99", "x.s00" */
static bool Rar_Name(char *name, size_t room, const char *path, int volume)
{
	const char *part = NULL, *p;
	char format[16];
	size_t n;
	int digits = 0;

	if (strlen(path) + 8 > room)
		return false;
	for (p = path ; *p ; p++)
	{
		if (!string_starts_with_case_insensitive(p, "part"))
			continue;
		n = strspn(p + 4, "0123456789");
		if (n && n < 5 && string_is_equal_case_insensitive(p + 4 + n, ".rar"))
		{
			part = p + 4;
			digits = (int)n;
		}
	}
	if (part)
	{
		snprintf(format, sizeof(format), "%%.*s%%0%dd%%s", digits);
		snprintf(name, room, format, (int)(part - path), path, volume + 1, part + digits);
		return true;
	}
	strcpy(name, path);
	if (volume)
	{
		n = strlen(name) - 3;
		name[n] = (char)(name[n] + (volume - 1) / 100);
		snprintf(name + n + 1, 3, "%02d", (volume - 1) % 100);
	}
	return true;
}

/* The volumes of a split RAR as the one archive that they were cut from: its
 * headers are made anew, what they are of is read where it lies. -1: it is
 * none, or a volume is missing. */
static int Rar_Volumes(const char *path)
{
	static const uint8_t five[3] = { 1, 0, 0 }, five_end[3] = { 5, 0, 0 };
	/* (the sum is that of the eleven bytes behind it) */
	static const uint8_t four[13] = { 0xcf, 0x90, 0x73, 0, 0, 13, 0 };
	static const uint8_t four_end[7] = { 0xc4, 0x3d, 0x7b, 0, 0x40, 7, 0 };
	char name[2048];
	uint8_t head[32];
	const uint8_t *h = head + 12;
	rarjoin_t j;
	bool more = true, ok, new_one = false;
	int volume;

	memset(&j, 0, sizeof(j));
	j.whole = -1;
	for (volume = 0 ; more ; volume++)
	{
		more = false;
		if (!Rar_Name(name, sizeof(name), path, volume))
			return -1;
		j.source = volume < MAX_VOLUMES ? Source_Open(name) : -1;
		ok = j.source >= 0 && Source_All(j.source, head, 0, 20);
		if (!volume)
		{
			if (!ok)
				return -1;
			new_one = !memcmp(head, rar5, 8);
			if (!new_one && (memcmp(head, rar4, 7) || head[9] != 0x73 || !(head[10] & 1)))
				return -1;
			if (new_one)
			{
				uint64_t flags;

				/* its length, kind and flags, and the kind's own */
				(void)Rar_Number(&h, head + 20);
				(void)Rar_Number(&h, head + 20);
				flags = Rar_Number(&h, head + 20);
				if (flags & 1)
					(void)Rar_Number(&h, head + 20);
				if (flags & 2)
					(void)Rar_Number(&h, head + 20);
				if (h > head + 20 || !(Rar_Number(&h, head + 20) & 1))
					return -1;
			}
			j.whole = Source_New(FROM_PARTS, -1, 0, 0);
			j.made = (uint8_t *)malloc(RAR_MADE);
			if (!j.made || j.whole < 0)
			{
				free(j.made);
				return -1;
			}
			sources[j.whole].memory = j.made;
			ok = new_one ? Rar_Add(&j, rar5, 8) && Rar_Header(&j, five, 3)
				: Rar_Add(&j, rar4, 7) && Rar_Add(&j, four, 13);
		}
		else if (!ok || (new_one ? memcmp(head, rar5, 8) : memcmp(head, rar4, 7)))
		{
			Disc_Say("this volume is missing, or of another RAR", name);
			return -1;
		}
		if (!ok || !(new_one ? Rar5_Volume(&j, &more) : Rar4_Volume(&j, &more)))
			return -1;
	}
	ok = new_one ? Rar_Header(&j, five_end, 3) : Rar_Add(&j, four_end, 7);
	return ok ? j.whole : -1;
}

static bool Rar_List(void)
{
	rrar_archive_t *a = NULL;
	const rrar_entry_t *e;
	const char *not_read = NULL;
	char name[NAME_ROOM];
	uint32_t i;
	dfile_t *f;

	if (rrar_archive_open_read(&a, (uint64_t)sources[archive_source].size, Archive_Read, NULL) != RRAR_OK)
		return false;
	archive_reader = a;
	for (i = 0 ; i < rrar_archive_num_entries(a) ; i++)
	{
		e = rrar_archive_entry(a, i);
		if (!e->is_dir && !e->supported && !not_read)
			not_read = e->name;
		if (e->is_dir || !e->supported || e->size > 0x7fffffff || e->name_len >= sizeof(name) - 4)
			continue;
		snprintf(name, sizeof(name), "in/%s", e->name);
		f = File_Add(name, -1, 0, (int64_t)e->size);
		if (!f)
			break;
		f->index = i;
	}
	if (not_read)
		Disc_Say("not read, nor is what is packed like it: in a cipher, or by RAR 2", not_read);
	return true;
}
#endif

#ifdef HAVE_7ZIP
static bool Seven_List(void)
{
	r7z_archive_t *a = NULL;
	const r7z_entry_t *e;
	char name[NAME_ROOM];
	uint32_t i, k;
	dfile_t *f;

	if (r7z_archive_open_read(&a, (uint64_t)sources[archive_source].size, Archive_Read, NULL) != R7Z_OK)
		return false;
	archive_reader = a;
	for (i = 0 ; i < r7z_archive_num_entries(a) ; i++)
	{
		e = r7z_archive_entry(a, i);
		if (e->is_dir || !e->name || e->size > 0x7fffffff)
			continue;
		strcpy(name, "in/");
		for (k = 0 ; e->name[k] && k + 4 < sizeof(name) ; k++)
			name[3 + k] = e->name[k] < 128 ? (char)e->name[k] : '_';
		name[3 + k] = 0;
		if (e->name[k])
			continue;
		f = File_Add(name, -1, 0, (int64_t)e->size);
		if (!f)
			break;
		f->index = i;
	}
	return true;
}
#endif

/* The source of a file that is with the archive still; -1: it is damaged.
 * (Of all but a ZIP it is then in memory.) */
static int File_Source(dfile_t *f)
{
	int n = -1;
	uint8_t head[30], *memory = NULL;
	int64_t begin;

	if (f->source >= 0)
		return f->source;
	switch (archive)
	{
		case ARCHIVE_ZIP:
			if (!Source_All(archive_source, head, f->begin, sizeof(head)) || Le32(head) != 0x04034b50u)
				break;
			begin = f->begin + 30 + Le16(head + 26) + Le16(head + 28);
			if (begin > sources[archive_source].size || f->stored > sources[archive_source].size - begin
				|| (!f->method && f->stored != f->size))
				break;
			/* (one that is only stored is a sectors' source of nothing but data) */
			n = Source_New(f->method ? FROM_DEFLATE : FROM_SECTORS, archive_source, begin, f->size);
			if (n < 0)
				break;
			sources[n].sector = SECTOR;
			sources[n].stored = f->stored;
			if (f->method && !Deflate_Index(&sources[n], f->crc))
				n = -1;
			break;
#ifdef HAVE_RAR
		case ARCHIVE_RAR:
			memory = (uint8_t *)malloc((size_t)f->size + 1);
			if (memory && rrar_archive_extract_to((rrar_archive_t *)archive_reader, f->index, memory,
				(size_t)f->size, NULL) != RRAR_OK)
			{
				free(memory);
				memory = NULL;
			}
			n = Source_Memory(memory, f->size);
			break;
#endif
#ifdef HAVE_7ZIP
		case ARCHIVE_7Z:
			{
				size_t size = 0;

				if (r7z_archive_extract_detach((r7z_archive_t *)archive_reader, f->index, &memory, &size) != R7Z_OK)
					memory = NULL;
				else if (size != (size_t)f->size)
				{
					free(memory);
					memory = NULL;
				}
				n = Source_Memory(memory, f->size);
			}
			break;
#endif
		default:
			(void)memory;
			break;
	}
	if (n < 0)
	{
		Disc_Say("damaged, or too large for the memory", f->name);
		return -1;
	}
	f->source = n;
	f->begin = 0;
	f->stored = f->size;
	return n;
}

/* ------------------------------------------------ which game is in it */

static const struct { const char *ask, *dir, *pack; } games[] =
{
	{ "baseq2", "baseq2", "pak0.pak" },
	{ "heretic2", "base", "htic2-0.pak" },
	{ "sof", "base", "pak0.pak" },
	{ "xatrix", "xatrix", "pak0.pak" },
	{ "rogue", "rogue", "pak0.pak" },
	{ "zaero", "zaero", "pak0.pak" },
	{ "ctf", "ctf", "pak0.pak" }
};

#define NUM_GAMES ((int)(sizeof(games) / sizeof(games[0])))

/* The file that is this game's pack, -1: it has none. Of several (a disc has
 * demos on it) it is the largest */
static int Game_Find(int game)
{
	const char *base;
	size_t n = strlen(games[game].dir);
	int i, best = -1;

	for (i = 0 ; i < numfiles ; i++)
	{
		base = Name_Base(files[i].name);
		if (strcmp(base, games[game].pack) || (best >= 0 && files[i].size <= files[best].size))
			continue;
		/* (Heretic II's is known by its name) */
		if (game == 1 || (base - files[i].name > (int)n && base[-1] == '/' && !strncmp(base - 1 - n, games[game].dir, n)
			&& (base - 1 - n == files[i].name || base[-2 - (int)n] == '/')))
			best = i;
	}
	return best;
}

/* File i under another name, which is the one that is kept */
static bool File_As(int i, const char *path)
{
	dfile_t *f = File_Add(path, files[i].source, files[i].begin, files[i].stored);

	if (!f)
		return false;
	f->size = files[i].size;
	f->block = files[i].block;
	f->blocks = files[i].blocks;
	f->lead = files[i].lead;
	files[i].blocks = NULL;
	files[i].block = 0;
	return true;
}

/* All that is in a pack's directory, in the game's own now */
static bool Game_Take(int found, const char *dir)
{
	const size_t n = (size_t)(Name_Base(files[found].name) - files[found].name);
	char path[NAME_ROOM * 2], from[NAME_ROOM];
	int i, last = numfiles;

	memcpy(from, files[found].name, n);
	for (i = 0 ; i < last ; i++)
	{
		if (strncmp(files[i].name, from, n))
			continue;
		if (files[i].source < 0 && File_Source(&files[i]) < 0)
		{
			if (i == found)
				return false;
			continue;
		}
		if (files[i].block && !files[i].blocks && !Cab_Blocks(&files[i]))
		{
			Disc_Say("damaged on the disc", files[i].name);
			if (i == found)
				return false;
			continue;
		}
		snprintf(path, sizeof(path), "%s/%s", dir, files[i].name + n);
		if (strlen(path) >= NAME_ROOM || File_Find(path))
			continue;
		if (!File_As(i, path))
			return false;
	}
	return true;
}

/* A disc that is in memory: what is not the game's is let go. The files are
 * moved to its beginning, one after the other as they lie. */
static int File_ByPlace(const void *a, const void *b)
{
	const dfile_t *x = *(dfile_t *const *)a, *y = *(dfile_t *const *)b;

	return x->begin < y->begin ? -1 : x->begin > y->begin;
}

static void Memory_Pack(int disc)
{
	const int image = sources[disc].parent;
	dfile_t **order;
	uint8_t *memory;
	int64_t at = 0, end = 0, begin = 0;
	int i, n = 0;

	if (image < 0 || sources[image].from != FROM_MEMORY)
		return;
	for (i = 0 ; i < numfiles ; i++)
		if (files[i].source == image)	/* (its music is there, as it is) */
			return;
	for (i = 0 ; i < numsources ; i++)	/* (nor is what is in several pieces moved) */
		for (n = 0 ; n < sources[i].numparts ; n++)
			if (sources[i].from == FROM_PARTS && sources[i].parts[n].source == disc)
				return;
	n = 0;
	order = (dfile_t **)malloc((size_t)numfiles * sizeof(*order) + 1);
	if (!order)
		return;
	for (i = 0 ; i < numfiles ; i++)
		if (files[i].source == disc)
			order[n++] = &files[i];
	qsort(order, (size_t)n, sizeof(*order), File_ByPlace);
	memory = sources[image].memory;
	for (i = 0 ; i < n ; i++)
	{
		dfile_t *f = order[i];

		if (!i || f->begin >= end)
		{
			begin = f->begin;
			end = begin + f->stored;
			Source_Read(disc, memory + at, begin, f->stored);
			f->begin = at;
			at += f->stored;
		}
		else				/* (two names of one) */
			f->begin = at - (end - f->begin);
	}
	free(order);
	sources[disc].from = FROM_SECTORS;
	sources[disc].begin = 0;
	sources[disc].sector = SECTOR;
	sources[disc].skip = 0;
	sources[disc].size = sources[image].size = at;
	memory = (uint8_t *)realloc(memory, (size_t)at + 1);
	if (memory)
		sources[image].memory = memory;
}

/* ------------------------------------------------------ as the core's files */

/* Every handle given out is one of these: of a disc's file, or around one
 * of the frontend's. */
typedef struct
{
	vfile_t *theirs;
	const dfile_t *file;
	int64_t pos;
	void *inflate;			/* of one in blocks, and the last that a part of was asked for */
	uint8_t *packed, *block;
	int64_t number;
} handle_t;

static handle_t *Handle_Of(vfile_t *f) { return (handle_t *)(void *)f; }

static bool Is_Disc(const char *path)
{
	return path && !strncmp(path, DISC_ROOT, sizeof(DISC_ROOT) - 1);
}

/* The path beside the image that goes before the disc's, or the one that is
 * written to; NULL: there is none */
static const char *Real_Path(const char *path, bool write, char *out, size_t size)
{
	char game[32];
	size_t n;

	path += sizeof(DISC_ROOT) - 1;
	while (*path == '/')
		path++;
	n = strcspn(path, "/");
	if (n >= sizeof(game) || strstr(path, ".."))
		return NULL;
	memcpy(game, path, n);
	game[n] = 0;
	if (write)
	{
		if (!home[0] || !path[n])
			return NULL;
		strlcpy(out, home, size);
		return strlcat(out, path + n, size) < size ? out : NULL;
	}
	if (!strcmp(game, "baseq2") ? !beside_quake : !beside_game)
		return NULL;
	strlcpy(out, beside, size);
	strlcat(out, "/", size);
	return strlcat(out, path, size) < size ? out : NULL;
}

/* A block into out, which is as long as it is */
static bool Block_Read(handle_t *h, int64_t number, uint8_t *out)
{
	const dfile_t *f = h->file;
	const uint32_t at = f->blocks[number], size = f->blocks[number + 1] - at - f->lead;
	const int64_t left = f->size - number * f->block;
	size_t used, wrote = 0;

	if (!h->inflate)
		h->inflate = rinflate_new(-15);
	else
		rinflate_reset(h->inflate, -15);
	if (!h->packed)
		h->packed = (uint8_t *)malloc(BLOCK_ROOM);
	if (size > BLOCK_ROOM || !h->inflate || !h->packed || !Source_All(f->source, h->packed, f->begin + at + f->lead, size))
		return false;
	rinflate_set_in(h->inflate, h->packed, size);
	rinflate_set_out(h->inflate, out, (size_t)(left < f->block ? left : f->block));
	return rinflate_process(h->inflate, &used, &wrote) != RDEFLATE_PROCESS_ERROR
		&& (int64_t)wrote == (left < f->block ? left : f->block);
}

static int64_t Blocks_Read(handle_t *h, uint8_t *out, int64_t at, int64_t size)
{
	const dfile_t *f = h->file;
	int64_t got = 0, number, n;
	int skip;

	while (got < size)
	{
		number = (at + got) / f->block;
		skip = (int)((at + got) % f->block);
		n = f->size - number * f->block;
		if (n > f->block)
			n = f->block;
		n -= skip;
		if (!skip && size - got >= n && number != h->number)
		{
			if (!Block_Read(h, number, out + got))
				break;
		}
		else
		{
			if (n > size - got)
				n = size - got;
			if (!h->block)
				h->block = (uint8_t *)malloc((size_t)f->block);
			if (!h->block)
				break;
			if (number != h->number)
			{
				h->number = -1;
				if (!Block_Read(h, number, h->block))
					break;
				h->number = number;
			}
			memcpy(out + got, h->block + skip, (size_t)n);
		}
		got += n;
	}
	return got;
}

/* An audio track: what a WAV file begins with, and then the disc's bytes */
static int64_t Track_Read(const dfile_t *f, uint8_t *out, int64_t at, int64_t size)
{
	uint8_t head[WAV_HEAD];
	int64_t n = 0;

	if (at < WAV_HEAD)
	{
		memcpy(head, "RIFF....WAVEfmt \20\0\0\0\1\0\2\0", 24);
		Put32(head + 4, (uint32_t)(f->size - 8));
		Put32(head + 24, 44100);
		Put32(head + 28, 44100 * 4);
		Put32(head + 32, 4 | 16 << 16);
		memcpy(head + 36, "data", 4);
		Put32(head + 40, (uint32_t)(f->size - WAV_HEAD));
		n = WAV_HEAD - at < size ? WAV_HEAD - at : size;
		memcpy(out, head + at, (size_t)n);
	}
	if (n < size)
		n += Source_Read(f->source, out + n, f->begin + at + n - WAV_HEAD, size - n);
	return n;
}

static int RETRO_CALLCONV Disc_Close(vfile_t *stream)
{
	handle_t *h = Handle_Of(stream);
	int r = 0;

	if (!h)
		return -1;
	if (h->theirs)
		r = inner.close(h->theirs);
	if (h->inflate)
		rinflate_free(h->inflate);
	free(h->packed);
	free(h->block);
	free(h);
	return r;
}

static vfile_t * RETRO_CALLCONV Disc_Open(const char *path, unsigned mode, unsigned hints)
{
	const bool write = (mode & RETRO_VFS_FILE_ACCESS_WRITE) != 0;
	char real[2048];
	const char *p = path;
	handle_t *h;

	if (!path || !(h = (handle_t *)calloc(1, sizeof(*h))))
		return NULL;
	h->number = -1;
	if (Is_Disc(path))
		p = Real_Path(path, write, real, sizeof(real));
	if (p)
		h->theirs = inner.open(p, mode, hints);
	if (!h->theirs && Is_Disc(path) && !write)
		h->file = File_Find(path + sizeof(DISC_ROOT) - 1);
	if (!h->theirs && !h->file)
	{
		free(h);
		return NULL;
	}
	return (vfile_t *)(void *)h;
}

static const char * RETRO_CALLCONV Disc_GetPath(vfile_t *stream)
{
	handle_t *h = Handle_Of(stream);

	return h->theirs ? inner.get_path(h->theirs) : h->file->name;
}

static int64_t RETRO_CALLCONV Disc_Size(vfile_t *stream)
{
	handle_t *h = Handle_Of(stream);

	return h->theirs ? inner.size(h->theirs) : h->file->size;
}

static int64_t RETRO_CALLCONV Disc_Tell(vfile_t *stream)
{
	handle_t *h = Handle_Of(stream);

	return h->theirs ? inner.tell(h->theirs) : h->pos;
}

static int64_t RETRO_CALLCONV Disc_Seek(vfile_t *stream, int64_t offset, int from)
{
	handle_t *h = Handle_Of(stream);
	int64_t to;

	if (h->theirs)
		return inner.seek(h->theirs, offset, from);
	to = offset + (from == RETRO_VFS_SEEK_POSITION_CURRENT ? h->pos
		: from == RETRO_VFS_SEEK_POSITION_END ? h->file->size : 0);
	if (to < 0)
		return -1;
	h->pos = to;
	return to;
}

static int64_t RETRO_CALLCONV Disc_Read(vfile_t *stream, void *out, uint64_t len)
{
	handle_t *h = Handle_Of(stream);
	const dfile_t *f = h->file;
	int64_t n;

	if (h->theirs)
		return inner.read(h->theirs, out, len);
	n = f->size - h->pos;
	if (n <= 0)
		return 0;
	if ((uint64_t)n > len)
		n = (int64_t)len;
	if (f->track)
		n = Track_Read(f, (uint8_t *)out, h->pos, n);
	else if (f->block)
		n = Blocks_Read(h, (uint8_t *)out, h->pos, n);
	else
		n = Source_Read(f->source, out, f->begin + h->pos, n);
	h->pos += n;
	return n;
}

static int64_t RETRO_CALLCONV Disc_Write(vfile_t *stream, const void *s, uint64_t len)
{
	handle_t *h = Handle_Of(stream);

	return h->theirs ? inner.write(h->theirs, s, len) : -1;
}

static int RETRO_CALLCONV Disc_Flush(vfile_t *stream)
{
	handle_t *h = Handle_Of(stream);

	return h->theirs ? inner.flush(h->theirs) : 0;
}

static int64_t RETRO_CALLCONV Disc_Truncate(vfile_t *stream, int64_t length)
{
	handle_t *h = Handle_Of(stream);

	return h->theirs ? inner.truncate(h->theirs, length) : -1;
}

/* (what is written, by the name it has there) */
static const char *Written(const char *path, char *real, size_t size)
{
	return Is_Disc(path) ? Real_Path(path, true, real, size) : path;
}

static int RETRO_CALLCONV Disc_Remove(const char *path)
{
	char real[2048];

	path = Written(path, real, sizeof(real));
	return path ? inner.remove(path) : -1;
}

static int RETRO_CALLCONV Disc_Rename(const char *from, const char *to)
{
	char real[2048], other[2048];

	from = Written(from, real, sizeof(real));
	to = Written(to, other, sizeof(other));
	return from && to ? inner.rename(from, to) : -1;
}

static int RETRO_CALLCONV Disc_Mkdir(const char *path)
{
	char real[2048];

	path = Written(path, real, sizeof(real));
	if (!path)
		return -1;
	/* (it may be there from the last time: that is not seen on the disc) */
	if (path == real && (inner.stat(path, NULL) & RETRO_VFS_STAT_IS_DIRECTORY))
		return 0;
	return inner.mkdir(path);
}

/* (is there a file in it) */
static bool Disc_IsDir(const char *path)
{
	char name[NAME_ROOM];
	size_t n;
	int i;

	Name_Clean(path, name, sizeof(name));
	n = strlen(name);
	for (i = 0 ; i < numfiles ; i++)
		if (!n || (!strncmp(files[i].name, name, n) && files[i].name[n] == '/'))
			return true;
	return false;
}

static int RETRO_CALLCONV Disc_Stat(const char *path, int32_t *size)
{
	char real[2048];
	const dfile_t *f;
	int found;

	if (!Is_Disc(path))
		return inner.stat(path, size);
	if (Real_Path(path, false, real, sizeof(real)))
	{
		found = inner.stat(real, size);
		if (found & RETRO_VFS_STAT_IS_VALID)
			return found;
	}
	path += sizeof(DISC_ROOT) - 1;
	f = File_Find(path);
	if (size)
		*size = f ? (int32_t)f->size : 0;
	return f ? RETRO_VFS_STAT_IS_VALID : Disc_IsDir(path)
		? RETRO_VFS_STAT_IS_VALID | RETRO_VFS_STAT_IS_DIRECTORY : 0;
}

/* The game a pack is of, by what is in it: 2 is Soldier of Fortune, whose
 * models are like no other's, 0 Quake II; -1: neither */
static int Pack_Game(int i)
{
	handle_t h;
	uint8_t head[12], *list = NULL;
	char name[57];
	uint32_t at, size, k;
	int game = -1;

	if ((files[i].source < 0 && File_Source(&files[i]) < 0) || (files[i].block && !files[i].blocks && !Cab_Blocks(&files[i])))
		return -1;
	memset(&h, 0, sizeof(h));
	h.file = &files[i];
	h.number = -1;
	if (Disc_Read((vfile_t *)(void *)&h, head, 12) == 12 && !memcmp(head, "PACK", 4))
	{
		at = Le32(head + 4);
		size = Le32(head + 8) & ~63u;
		h.pos = at;
		if (size <= 32768 * 64 && (int64_t)at + size <= files[i].size && (list = (uint8_t *)malloc((size_t)size + 1)) != NULL
			&& Disc_Read((vfile_t *)(void *)&h, list, size) == (int64_t)size)
			for (k = 0 ; k < size && game != 2 ; k += 64)
			{
				memcpy(name, list + k, 56);
				name[56] = 0;
				if (Name_Ends(name, ".ghb") || string_is_equal_case_insensitive(name, "sound/sound.ams"))
					game = 2;
				else if (string_is_equal_case_insensitive(name, "pics/colormap.pcx"))
					game = 0;
			}
	}
	free(list);
	if (h.inflate)
		rinflate_free(h.inflate);
	free(h.packed);
	free(h.block);
	return game;
}

/* Packs that are in no directory of a game's name, as a setup program may
 * have them (and an archive of nothing but them): "pak1.pak" may be in
 * another one than "pak0.pak" then. The game; -1: there is none */
static int Game_Guess(const char *ask)
{
	const int last = numfiles;
	char path[NAME_ROOM];
	const char *base;
	int i, first = -1, game = -1;

	for (i = 0 ; i < last && first < 0 ; i++)
		if (!strcmp(Name_Base(files[i].name), "pak0.pak") && (game = Pack_Game(i)) >= 0
			&& (!ask[0] || string_is_equal_case_insensitive(ask, games[game].ask)))
			first = i;
	if (first < 0)
		return -1;
	if (!Game_Take(first, games[game].dir))
		return -1;
	for (i = 0 ; i < last ; i++)
	{
		base = Name_Base(files[i].name);
		if (strlen(base) != 8 || strncmp(base, "pak", 3) || base[3] < '1' || base[3] > '9' || strcmp(base + 4, ".pak"))
			continue;
		snprintf(path, sizeof(path), "%s/%s", games[game].dir, base);
		if (!File_Find(path) && Pack_Game(i) == game)
			File_As(i, path);
	}
	return game;
}

/* A directory: what is beside the image in it, and then what is on it */
typedef struct
{
	struct retro_vfs_dir_handle *theirs;
	bool disc, told, isdir;		/* told: the entry it is at is theirs */
	char dir[NAME_ROOM], name[NAME_ROOM];
	int next;
} dir_t;

static dir_t *Dir_Of(struct retro_vfs_dir_handle *d) { return (dir_t *)(void *)d; }

static struct retro_vfs_dir_handle * RETRO_CALLCONV Disc_Opendir(const char *path, bool hidden)
{
	dir_t *d = (dir_t *)calloc(1, sizeof(*d));
	char real[2048];
	const char *p = path;

	if (!d)
		return NULL;
	if (Is_Disc(path))
	{
		p = Real_Path(path, false, real, sizeof(real));
		path += sizeof(DISC_ROOT) - 1;
		Name_Clean(path, d->dir, sizeof(d->dir));
		d->disc = Disc_IsDir(path);
	}
	if (p)
		d->theirs = inner.opendir(p, hidden);
	if (!d->theirs && !d->disc)
	{
		free(d);
		return NULL;
	}
	return (struct retro_vfs_dir_handle *)(void *)d;
}

/* (a directory in one on the disc is told of once for each file it has:
 * nobody here minds) */
static bool RETRO_CALLCONV Disc_Readdir(struct retro_vfs_dir_handle *stream)
{
	dir_t *d = Dir_Of(stream);
	const size_t len = strlen(d->dir);
	const char *n, *slash;

	d->told = d->theirs && inner.readdir(d->theirs);
	if (d->told)
		return true;
	while (d->disc && d->next < numfiles)
	{
		n = files[d->next++].name;
		if (len && (strncmp(n, d->dir, len) || n[len] != '/'))
			continue;
		n += len ? len + 1 : 0;
		slash = strchr(n, '/');
		d->isdir = slash != NULL;
		strlcpy(d->name, n, slash ? (size_t)(slash - n) + 1 : sizeof(d->name));
		return true;
	}
	return false;
}

static const char * RETRO_CALLCONV Disc_DirentName(struct retro_vfs_dir_handle *stream)
{
	dir_t *d = Dir_Of(stream);

	return d->told ? inner.dirent_get_name(d->theirs) : d->name;
}

static bool RETRO_CALLCONV Disc_DirentIsDir(struct retro_vfs_dir_handle *stream)
{
	dir_t *d = Dir_Of(stream);

	return d->told ? inner.dirent_is_dir(d->theirs) : d->isdir;
}

static int RETRO_CALLCONV Disc_Closedir(struct retro_vfs_dir_handle *stream)
{
	dir_t *d = Dir_Of(stream);
	const int r = d->theirs ? inner.closedir(d->theirs) : 0;

	free(d);
	return r;
}

/* ----------------------------------------------------------- the disc */

bool Disc_IsImage(const char *path)
{
	static const char *ends[] = { "iso", "img", "bin", "cue", "ccd", "zip", "rar", "7z", "chd" };
	const char *end = strrchr(path, '#');
	size_t n;
	int i;

	/* (or a game in one) */
	n = end && !strpbrk(end, "./\\") ? (size_t)(end - path) : strlen(path);
	for (i = 0 ; i < (int)(sizeof(ends) / sizeof(ends[0])) ; i++)
	{
		const size_t m = strlen(ends[i]);

		if (n > m && path[n - m - 1] == '.' && string_starts_with_case_insensitive(path + n - m, ends[i]))
			return true;
	}
	return false;
}

const char *Disc_Pack(void) { return pack; }
const char *Disc_Beside(void) { return beside; }

void Disc_SetHome(const char *path)
{
	strlcpy(home, path, sizeof(home));
}

static void Disc_Inner(const struct retro_vfs_interface_info *frontend)
{
	memset(&frontends, 0, sizeof(frontends));
	if (frontend && frontend->iface && frontend->required_interface_version >= 3)
	{
		frontends = *frontend;
		inner = *frontend->iface;
		return;
	}
	memset(&inner, 0, sizeof(inner));
	inner.get_path = (retro_vfs_get_path_t)retro_vfs_file_get_path_impl;
	inner.open = (retro_vfs_open_t)retro_vfs_file_open_impl;
	inner.close = (retro_vfs_close_t)retro_vfs_file_close_impl;
	inner.size = (retro_vfs_size_t)retro_vfs_file_size_impl;
	inner.tell = (retro_vfs_tell_t)retro_vfs_file_tell_impl;
	inner.seek = (retro_vfs_seek_t)retro_vfs_file_seek_impl;
	inner.read = (retro_vfs_read_t)retro_vfs_file_read_impl;
	inner.write = (retro_vfs_write_t)retro_vfs_file_write_impl;
	inner.flush = (retro_vfs_flush_t)retro_vfs_file_flush_impl;
	inner.truncate = (retro_vfs_truncate_t)retro_vfs_file_truncate_impl;
	inner.remove = retro_vfs_file_remove_impl;
	inner.rename = retro_vfs_file_rename_impl;
	inner.stat = retro_vfs_stat_impl;
	inner.mkdir = retro_vfs_mkdir_impl;
	inner.opendir = (retro_vfs_opendir_t)retro_vfs_opendir_impl;
	inner.readdir = (retro_vfs_readdir_t)retro_vfs_readdir_impl;
	inner.dirent_get_name = (retro_vfs_dirent_get_name_t)retro_vfs_dirent_get_name_impl;
	inner.dirent_is_dir = (retro_vfs_dirent_is_dir_t)retro_vfs_dirent_is_dir_impl;
	inner.closedir = (retro_vfs_closedir_t)retro_vfs_closedir_impl;
}

/* In front of the frontend's files, or away from there */
const struct retro_vfs_interface_info *Disc_Interface(void)
{
	return mounted ? &outer_info : NULL;
}

static void Disc_Install(const struct retro_vfs_interface_info *info)
{
	filestream_vfs_init(info);
	dirent_vfs_init(info);
	path_vfs_init(info);
}

static void Disc_Outer(void)
{
	memset(&outer, 0, sizeof(outer));
	outer.get_path = Disc_GetPath;
	outer.open = Disc_Open;
	outer.close = Disc_Close;
	outer.size = Disc_Size;
	outer.tell = Disc_Tell;
	outer.seek = Disc_Seek;
	outer.read = Disc_Read;
	outer.write = Disc_Write;
	outer.flush = Disc_Flush;
	outer.truncate = Disc_Truncate;
	outer.remove = Disc_Remove;
	outer.rename = Disc_Rename;
	outer.stat = Disc_Stat;
	outer.mkdir = Disc_Mkdir;
	outer.opendir = Disc_Opendir;
	outer.readdir = Disc_Readdir;
	outer.dirent_get_name = Disc_DirentName;
	outer.dirent_is_dir = Disc_DirentIsDir;
	outer.closedir = Disc_Closedir;
	outer_info.required_interface_version = 3;
	outer_info.iface = &outer;
	Disc_Install(&outer_info);
	mounted = true;
}

static void Archive_Close(void)
{
#ifdef HAVE_RAR
	if (archive == ARCHIVE_RAR)
		rrar_archive_close((rrar_archive_t *)archive_reader);
#endif
#ifdef HAVE_7ZIP
	if (archive == ARCHIVE_7Z)
		r7z_archive_close((r7z_archive_t *)archive_reader);
#endif
	archive_reader = NULL;
	archive = ARCHIVE_NONE;
}

static void Disc_Free(void)
{
	int i;

	Archive_Close();
	for (i = 0 ; i < numfiles ; i++)
	{
		free(files[i].name);
		free(files[i].blocks);
	}
	free(files);
	files = NULL;
	numfiles = roomfiles = 0;
	for (i = 0 ; i < numsources ; i++)
	{
		if (sources[i].file)
			inner.close(sources[i].file);
		if (sources[i].inflate)
			rinflate_free(sources[i].inflate);
#ifdef HAVE_CHD
		if (sources[i].chd)
			rchd_free((rchd_t *)sources[i].chd);
#endif
		free(sources[i].memory);
		free(sources[i].parts);
		free(sources[i].points);
		free(sources[i].windows);
		free(sources[i].input);
	}
	free(sources);
	sources = NULL;
	numsources = 0;
	free(raw);
	raw = NULL;
	pack[0] = beside[0] = home[0] = 0;
	beside_game = beside_quake = false;
}

void Disc_Unmount(void)
{
	if (!mounted)
		return;
	mounted = false;
	Disc_Free();
	Disc_Install(&frontends);
}

/* The cabinets among what is there now */
static void Cabs_List(void)
{
	const int last = numfiles;
	int i;

	for (i = 0 ; i < last ; i++)
	{
		const char *base = Name_Base(files[i].name);
		char name[NAME_ROOM];

		if (files[i].source < 0)
			continue;
		if (!strcmp(base, "data1.hdr"))
			Cab_List(i);
		else if (!strcmp(base, "data1.cab"))	/* (which may be there alone) */
		{
			snprintf(name, sizeof(name), "%.*shdr", (int)strlen(files[i].name) - 3, files[i].name);
			if (!File_Find(name))
				Cab_List(i);
		}
	}
}

/* A disc for Linux has the game in a .tar.gz: gone through once, as a ZIP's
 * is, and read where it lies */
static int64_t Tar_Number(const uint8_t *p)
{
	int64_t n = 0;
	int i;

	for (i = 0 ; i < 11 && p[i] == ' ' ; i++)
		;
	for ( ; i < 12 && p[i] >= '0' && p[i] <= '7' ; i++)
		n = n * 8 + (p[i] - '0');
	return n;
}

static void Gzip_List(int packed)
{
	const dfile_t z = files[packed];
	const int dirlen = (int)(Name_Base(z.name) - z.name);
	uint8_t head[1024], tail[8];
	char path[NAME_ROOM * 2];
	int64_t at = 10, have = Source_Read(z.source, head, z.begin, sizeof(head)), size;
	int n, flag;

	if (have < 18 || head[0] != 0x1f || head[1] != 0x8b || head[2] != 8
		|| !Source_All(z.source, tail, z.begin + z.size - 8, 8))
		return;
	if (head[3] & 4)
		at += 2 + (int64_t)Le16(head + 10);
	for (flag = 8 ; flag <= 16 ; flag *= 2)		/* its name, and a comment */
		if (head[3] & flag)
		{
			while (at < have && head[at])
				at++;
			at++;
		}
	if (head[3] & 2)
		at += 2;
	size = Le32(tail + 4);
	if (at >= have || at + 8 >= z.size || size / 1032 > z.size)
		return;
	n = Source_New(FROM_DEFLATE, z.source, z.begin + at, size);
	if (n < 0)
		return;
	sources[n].stored = z.size - at - 8;
	if (!Deflate_Index(&sources[n], Le32(tail)))
	{
		Disc_Say("damaged on the disc", z.name);
		return;
	}
	for (at = 0 ; Source_All(n, head, at, 512) && !memcmp(head + 257, "ustar", 5) ; at += 512 + ((size + 511) & ~(int64_t)511))
	{
		size = Tar_Number(head + 124);
		if (head[156] != '0' && head[156])
			continue;
		/* (GNU's has something else where the others have more of the name) */
		snprintf(path, sizeof(path), "%.*star/%.*s/%.*s", dirlen, z.name, head[263] == '0' ? 155 : 0, (const char *)head + 345,
			100, (const char *)head);
		if (strlen(path) < NAME_ROOM && !File_Find(path))
			File_Add(path, n, at + 512, size);
	}
}

static void Gzips_List(void)
{
	const int last = numfiles;
	int i;

	for (i = 0 ; i < last ; i++)		/* (.tar: a short name of one; and no manual, that is packed too) */
		if ((Name_Ends(files[i].name, ".gz") || Name_Ends(files[i].name, ".tgz") || Name_Ends(files[i].name, ".tar")) && files[i].source >= 0
			&& files[i].size > 1024 * 1024)
			Gzip_List(i);
}

static bool Disc_AnyGame(void)
{
	int i;

	for (i = 0 ; i < NUM_GAMES ; i++)
		if (Game_Find(i) >= 0)
			return true;
	return false;
}

/* An archive that has the disc in it, and not the game's directory */
static void Archive_Disc(void)
{
	const int last = numfiles;
	int i, n, best = -1;
	char *text;
	bool ok = false;

#ifdef HAVE_RAR
	/* (of a solid one all that is before a file is unpacked for it: the
	 * images before the .cue are taken on the way, not once more) */
	for (n = last - 1 ; n >= 0 && !(archive == ARCHIVE_RAR && Name_Ends(files[n].name, ".cue")
		&& rrar_archive_entry((rrar_archive_t *)archive_reader, files[n].index)->solid) ; n--)
		;
	for (i = 0 ; i < n ; i++)
		if (Name_Ends(files[i].name, ".bin") || Name_Ends(files[i].name, ".img"))
			(void)File_Source(&files[i]);
#endif
	for (i = 0 ; i < last && !ok ; i++)
		if (Name_Ends(files[i].name, ".cue") && File_Source(&files[i]) >= 0
			&& (text = Source_Text(files[i].source, 0, files[i].size)) != NULL)
		{
			char name[NAME_ROOM];

			strcpy(name, files[i].name);
			ok = Cue_List(name, text);
			free(text);
		}
#ifdef HAVE_CHD
	for (i = 0 ; i < last && !ok ; i++)
		if (Name_Ends(files[i].name, ".chd") && (n = File_Source(&files[i])) >= 0
			&& (n = Chd_Open(n, 0, files[i].size, files[i].name)) >= 0)
			ok = Chd_List(n);
#endif
	for (i = 0 ; i < last && !ok ; i++)
		if ((Name_Ends(files[i].name, ".iso") || Name_Ends(files[i].name, ".img") || Name_Ends(files[i].name, ".bin"))
			&& files[i].size > 64 * SECTOR && (best < 0 || files[i].size > files[best].size))
			best = i;
	if (best >= 0)
	{
		n = File_Source(&files[best]);
		if (n >= 0)
			ok = Iso_List(n, 0, SECTOR, 0);
	}
}

/* Its files are there: all of them, by any name */
static bool Disc_List(const char *path)
{
	uint8_t head[8];
	int n = -1;
	char *text;
	bool ok;

	if (Name_Ends(path, ".ccd"))
	{
		n = Cue_Namesake(path);
		return n >= 0 && Iso_List(n, 0, SECTOR, 0);
	}
#ifdef HAVE_RAR
	if (Name_Ends(path, ".rar"))
		n = Rar_Volumes(path);
#endif
	if (n < 0)
		n = Source_Open(path);
	if (n < 0 || !Source_All(n, head, 0, sizeof(head)))
		return false;
	if (Name_Ends(path, ".cue"))
	{
		text = Source_Text(n, 0, sources[n].size);
		ok = text && Cue_List(path, text);
		free(text);
		return ok;
	}
	archive_source = n;
	if (!memcmp(head, "PK\3\4", 4))
	{
		archive = ARCHIVE_ZIP;
		ok = Zip_List(n);
	}
#ifdef HAVE_RAR
	else if (!memcmp(head, "Rar!", 4))
	{
		archive = ARCHIVE_RAR;
		ok = Rar_List();
	}
#endif
#ifdef HAVE_7ZIP
	else if (!memcmp(head, "7z\274\257", 4))
	{
		archive = ARCHIVE_7Z;
		ok = Seven_List();
	}
#endif
#ifdef HAVE_CHD
	else if (!memcmp(head, "MComprHD", 8))
	{
		n = Chd_Open(n, 0, sources[n].size, path);
		return n >= 0 && Chd_List(n);
	}
#endif
	else
		return Iso_List(n, 0, SECTOR, 0);
	if (ok && !Disc_AnyGame())
		Archive_Disc();
	return ok;
}

/* The music of the disc, where a game's is looked for */
static void Music_Take(const char *dir)
{
	const int last = numfiles;
	char path[NAME_ROOM];
	dfile_t *f;
	int i;

	for (i = 0 ; i < last ; i++)
	{
		if (!files[i].track)
			continue;
		snprintf(path, sizeof(path), "%s/%s", dir, files[i].name);
		if (File_Find(path))
			continue;
		f = File_Add(path, files[i].source, files[i].begin, files[i].stored);
		if (f)
		{
			f->track = true;
			f->size = files[i].size;
		}
	}
}

static bool Beside_Has(const char *dir, const char *file)
{
	char path[2048];
	int32_t size = 0;
	int found;

	snprintf(path, sizeof(path), "%s/%s%s%s", beside, dir, file ? "/" : "", file ? file : "");
	found = inner.stat(path, &size);
	return (found & RETRO_VFS_STAT_IS_VALID) && !file == ((found & RETRO_VFS_STAT_IS_DIRECTORY) != 0);
}

bool Disc_Mount(const char *path, const struct retro_vfs_interface_info *frontend, retro_log_printf_t log)
{
	char image[2048], ask[64];
	char *mark;
	int game = -1, found = -1, quake, first, i, n;

	Disc_Unmount();
	disc_log = log;
	Disc_Inner(frontend);
	raw = (uint8_t *)malloc(RAW_AT_ONCE * CHD_FRAME);
	strlcpy(image, path, sizeof(image));
	ask[0] = 0;
	mark = strrchr(image, '#');
	if (mark && !strpbrk(mark, "./\\"))
	{
		strlcpy(ask, mark + 1, sizeof(ask));
		*mark = 0;
	}
	if (!raw || !Disc_List(image))
	{
		Disc_Say("not a disc or an archive that can be read", image);
		Disc_Free();
		return false;
	}
	Cabs_List();
	if (!Disc_AnyGame())
		Gzips_List();
	for (i = 0 ; i < NUM_GAMES && found < 0 ; i++)
		if (!ask[0] || string_is_equal_case_insensitive(ask, games[i].ask))
		{
			game = i;
			found = Game_Find(i);
		}
	first = numfiles;
	quake = Game_Find(0);
	if (found < 0)
	{
		game = Game_Guess(ask);
		found = game >= 0 ? 0 : -1;
	}
	else if (!Game_Take(found, games[game].dir))
		found = -1;
	if (found < 0 || (game > 1 && quake >= 0 && strcmp(games[game].dir, "base")
		&& !Game_Take(quake, "baseq2")))
	{
		Disc_Say("there is no game of these in it", image);
		Disc_Free();
		return false;
	}
	Music_Take(games[game].dir);

	/* What is not the game's is forgotten, and the archive with it */
	Archive_Close();
	for (i = 0 ; i < first ; i++)
	{
		free(files[i].name);
		free(files[i].blocks);
	}
	numfiles -= first;
	memmove(files, files + first, (size_t)numfiles * sizeof(*files));
	n = numsources;
	for (i = 0 ; i < n ; i++)
		if (sources[i].from == FROM_SECTORS)
			Memory_Pack(i);

	strlcpy(beside, image, sizeof(beside));
	path_basedir(beside);
	n = (int)strlen(beside);
	while (n > 1 && (beside[n - 1] == '/' || beside[n - 1] == '\\'))
		beside[--n] = 0;
	beside_quake = Beside_Has("baseq2", NULL);
	/* (another game's directory of that name is not this one's) */
	beside_game = !strcmp(games[game].dir, "baseq2") ? beside_quake : Beside_Has(games[game].dir, NULL)
		&& (strcmp(games[game].dir, "base") || (game == 1 ? !Beside_Has("base", "pak0.pak")
			: !Beside_Has("base", "Htic2-0.pak") && !Beside_Has("base", "htic2-0.pak")));
	snprintf(pack, sizeof(pack), "%s/%s/%s", DISC_ROOT, games[game].dir, games[game].pack);
	Disc_Outer();
	return true;
}
