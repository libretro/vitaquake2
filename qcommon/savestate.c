/*
 * The frontend's save states.
 *
 * A state is an image: everything a frame changes, copied as it is in memory,
 * pointers too. It goes back where it came from, and so it is good for as long
 * as what it points to is where it was - while the same level is up. That is
 * what run-ahead and rewind need, and it is exact: what is run from it again
 * is the same to the sample and the pixel.
 *
 * One the player keeps has the game's own saved game behind the image
 * (server/sv_state.c). It is loaded where the image is good for nothing: on
 * another level, or by another run of the core. One of a console that joined
 * another's game has where that is, and it is joined again.
 *
 * What is not in it: the renderer, which draws what it is told; what a level
 * loaded; films and music, which go on; the menus.
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 */
#include "qcommon.h"
#include "savestate.h"
#include <encodings/deflate.h>

#define	SS_MAGIC	0x32535156	/* "VQS2" */
#define	SS_VERSION	1

/* The most an image is, and a saved game behind it */
#define	SS_IMAGE_ROOM	(4 * 1024 * 1024)
#define	SS_GAME_ROOM	(2 * 1024 * 1024)

/* qcommon/cmd.c */
#define	DEFER_TEXT	(32768 * 4)
extern	sizebuf_t	cmd_text;
extern	byte		defer_text_buf[DEFER_TEXT];
extern	int			curtime;
/* How light it is where the player stands is found out as he is drawn, which
 * is in the frames that are taken back alone while the frontend runs ahead */
extern	cvar_t		*cl_lightlevel;

typedef struct
{
	unsigned	magic, version;
	unsigned	head;			/* sizeof(ss_header_t) */
	unsigned	world;			/* what the image's pointers are good for */
	unsigned	image;			/* bytes */
	unsigned	game;			/* bytes, 0: none */
	unsigned	sum;			/* of both; SS_KEEP */
	unsigned	use;
} ss_header_t;

/* ====================================================================
 * Memory of the game modules
 * ==================================================================== */

#define	SS_CHUNK	(256 * 1024)
#define	SS_ALIGN	16

typedef struct ss_chunk_s
{
	struct ss_chunk_s	*next;
	int			size, used;
	double		align[1];		/* (...and what follows is at SS_CHUNK_HEAD) */
} ss_chunk_t;

#define	SS_CHUNK_HEAD	((int)((sizeof(ss_chunk_t) + SS_ALIGN - 1) & ~(size_t)(SS_ALIGN - 1)))
#define	SS_CHUNK_DATA(c)	((byte *)(c) + SS_CHUNK_HEAD)

/* (the game's, and the level's) */
static ss_chunk_t	*ss_chunks[2];

static unsigned	ss_world;		/* 0: not worked out since what it is of changed */
static unsigned	ss_worlds;		/* (how often that was) */

/* The saved game a state had, until the frame that loads it */
static byte		*ss_pending;
static int		ss_pending_len;

static unsigned	ss_frames;		/* (run so far) */

static ss_chunk_t **SS_Chunks (int tag)
{
	return &ss_chunks[tag & 1];		/* TAG_GAME 765, TAG_LEVEL 766 */
}

void *SS_GameAlloc (int size, int tag)
{
	ss_chunk_t	**list = SS_Chunks (tag), *c;
	byte		*p;
	int			room;

	if (size < 0)
		Com_Error (ERR_DROP, "SS_GameAlloc: %i bytes", size);
	size = (size + SS_ALIGN - 1) & ~(SS_ALIGN - 1);
	for (c = *list ; c ; c = c->next)
		if (c->size - c->used >= size)
			break;
	if (!c)
	{
		room = size > SS_CHUNK ? size : SS_CHUNK;
		c = (ss_chunk_t *)malloc ((size_t)SS_CHUNK_HEAD + room);
		if (!c)
			Com_Error (ERR_FATAL, "SS_GameAlloc: failed on allocation of %i bytes", room);
		c->size = room;
		c->used = 0;
		c->next = NULL;
		/* (at the end: those before it are where they were in the list) */
		while (*list)
			list = &(*list)->next;
		*list = c;
	}
	p = SS_CHUNK_DATA (c) + c->used;
	c->used += size;
	memset (p, 0, size);
	return p;
}

void SS_GameFree (int tag)
{
	ss_chunk_t	**list = SS_Chunks (tag), *c;

	while ((c = *list) != NULL)
	{
		*list = c->next;
		free (c);
	}
	SS_NewWorld ();
}

/* ====================================================================
 * The image
 * ==================================================================== */

typedef struct
{
	byte	*data;
	size_t	pos, size;
	int		failed;
} ss_stream_t;

/* Most of the large tables are zero where nothing is: a block of more than a
 * page or two is written as the pages that are not, behind a byte for each */
#define	SS_PAGE		1024
#define	SS_PAGED(len)	((len) >= SS_PAGE * 4)

static int SS_IsZero (const byte *p, int len)
{
	static const byte	zero[SS_PAGE];

	/* (what is not shows it at once) */
	if (p[0] || p[len - 1] || p[len / 2])
		return 0;
	return !memcmp (p, zero, len);
}

static byte *SS_Take (ss_stream_t *s, int len)
{
	byte	*p;

	if (s->failed || len < 0 || (size_t)len > s->size - s->pos)
	{
		s->failed = 1;
		return NULL;
	}
	p = s->data + s->pos;
	s->pos += len;
	return p;
}

static void SS_Put (void *ctx, void *ptr, int len)
{
	ss_stream_t	*s = (ss_stream_t *)ctx;
	const byte	*from = (const byte *)ptr;
	byte		*to, *map;
	int			i, n, pages;

	if (!SS_PAGED (len))
	{
		to = SS_Take (s, len);
		if (to)
			memcpy (to, from, len);
		return;
	}
	pages = (len + SS_PAGE - 1) / SS_PAGE;
	map = SS_Take (s, pages);
	if (!map)
		return;
	for (i = 0 ; i < pages ; i++, from += n, len -= n)
	{
		n = len < SS_PAGE ? len : SS_PAGE;
		map[i] = (byte)!SS_IsZero (from, n);
		if (!map[i])
			continue;
		to = SS_Take (s, n);
		if (!to)
			return;
		memcpy (to, from, n);
	}
}

static void SS_Get (void *ctx, void *ptr, int len)
{
	ss_stream_t	*s = (ss_stream_t *)ctx;
	byte		*to = (byte *)ptr;
	const byte	*from, *map;
	int			i, n, pages;

	if (!SS_PAGED (len))
	{
		from = SS_Take (s, len);
		if (from)
			memcpy (to, from, len);
		return;
	}
	pages = (len + SS_PAGE - 1) / SS_PAGE;
	map = SS_Take (s, pages);
	if (!map)
		return;
	for (i = 0 ; i < pages ; i++, to += n, len -= n)
	{
		n = len < SS_PAGE ? len : SS_PAGE;
		if (!map[i])
		{
			if (!SS_IsZero (to, n))
				memset (to, 0, n);
			continue;
		}
		from = SS_Take (s, n);
		if (!from)
			return;
		memcpy (to, from, n);
	}
}

/* (what an image is read by before any of it is put back) */
static void SS_Pass (void *ctx, void *ptr, int len)
{
	ss_stream_t	*s = (ss_stream_t *)ctx;
	const byte	*map;
	int			i, pages;

	(void)ptr;
	if (!SS_PAGED (len))
	{
		SS_Take (s, len);
		return;
	}
	pages = (len + SS_PAGE - 1) / SS_PAGE;
	map = SS_Take (s, pages);
	for (i = 0 ; map && i < pages ; i++, len -= SS_PAGE)
		if (map[i])
			SS_Take (s, len < SS_PAGE ? len : SS_PAGE);
}

/* ---------------------------------------------------------- the console's */

/* A console variable's value, never where it is: what has looked it up keeps
 * a pointer to it, and one that was made since stays. The player's settings
 * (CVAR_ARCHIVE) are his: a state that is loaded leaves them, unless it is one
 * that takes back frames nobody saw. */
static void SS_PutCvars (ss_stream_t *s)
{
	cvar_t	*var;
	int		k[5];

	for (var = cvar_vars ; var ; var = var->next)
	{
		k[0] = var->flags;
		k[1] = var->modified;
		k[2] = (int)strlen (var->string) + 1;
		k[3] = var->latched_string ? (int)strlen (var->latched_string) + 1 : 0;
		k[4] = 1;
		SS_Put (s, k, sizeof(k));
		SS_Put (s, &var, sizeof(var));
		/* (not always what the text says: the renderer tells how light it is
		 * where the player stands by the value alone) */
		SS_Put (s, &var->value, sizeof(var->value));
		SS_Put (s, var->string, k[2]);
		if (k[3])
			SS_Put (s, var->latched_string, k[3]);
	}
	memset (k, 0, sizeof(k));
	SS_Put (s, k, sizeof(k));
}

static void SS_GetCvars (ss_stream_t *s, ss_use_t use, int put)
{
	cvar_t	*var;
	int		*k, words[5];
	byte	*p;
	char	*string, *latched;
	float	value;

	k = words;
	for (;;)
	{
		p = SS_Take (s, sizeof(words));
		if (!p)
			return;
		memcpy (words, p, sizeof(words));
		if (!k[4])
			return;
		p = SS_Take (s, sizeof(var));
		if (!p)
			return;
		memcpy (&var, p, sizeof(var));
		p = SS_Take (s, sizeof(value));
		if (!p)
			return;
		memcpy (&value, p, sizeof(value));
		string = (char *)SS_Take (s, k[2]);
		latched = k[3] ? (char *)SS_Take (s, k[3]) : NULL;
		if (s->failed)
			return;
		if (!put || (use != SS_AHEAD && (var->flags & CVAR_ARCHIVE)))
			continue;
		if (strcmp (var->string, string))
		{
			Z_Free (var->string);
			var->string = CopyString (string);
			/* (whoever acts on a change has one to act on) */
			k[1] |= (use != SS_AHEAD);
		}
		if (var->latched_string && (!latched || strcmp (var->latched_string, latched)))
		{
			Z_Free (var->latched_string);
			var->latched_string = NULL;
		}
		if (latched && !var->latched_string)
			var->latched_string = CopyString (latched);
		if (!(use == SS_AHEAD && var == cl_lightlevel))
			var->value = value;
		var->flags = k[0];
		var->modified = k[1] || (use != SS_AHEAD && var->modified);
	}
}

/* The commands there are to run, and those put off while a level starts */
static void SS_PutText (ss_stream_t *s)
{
	int		n[2];

	n[0] = cmd_text.cursize;
	n[1] = (int)strlen ((char *)defer_text_buf) + 1;
	SS_Put (s, n, sizeof(n));
	SS_Put (s, cmd_text.data, n[0]);
	SS_Put (s, defer_text_buf, n[1]);
}

static void SS_GetText (ss_stream_t *s, int put)
{
	int		n[2];
	byte	*p = SS_Take (s, sizeof(n));

	if (!p)
		return;
	memcpy (n, p, sizeof(n));
	if (n[0] < 0 || n[0] > cmd_text.maxsize || n[1] < 1 || n[1] > DEFER_TEXT)
	{
		s->failed = 1;
		return;
	}
	(put ? SS_Get : SS_Pass) (s, cmd_text.data, n[0]);
	(put ? SS_Get : SS_Pass) (s, defer_text_buf, n[1]);
	if (put)
		cmd_text.cursize = n[0];
}

/* What the port on the link bus is at, and what came over it and is not read */
static void SS_PutLink (ss_stream_t *s)
{
	int		len = 0;
	byte	*p = SS_Take (s, sizeof(len));

	if (!p)
		return;
	len = Sys_LinkSave (s->data + s->pos, (int)(s->size - s->pos));
	memcpy (p, &len, sizeof(len));
	SS_Take (s, len);
}

static void SS_GetLink (ss_stream_t *s, int put)
{
	int		len;
	byte	*p = SS_Take (s, sizeof(len));

	if (!p)
		return;
	memcpy (&len, p, sizeof(len));
	p = SS_Take (s, len);
	if (!p || !Sys_LinkLoad (p, len, put))
		s->failed = 1;
}

/* ------------------------------------------------------------------------- */

/* A block that was added since is at the end of its list, and empty again: what
 * was given out of it is of a time that has not been. (Its bytes past what is
 * used are cleared as they are given out.) */
static void SS_PutChunks (ss_stream_t *s)
{
	ss_chunk_t	*c;
	int			i, end = -1;

	for (i = 0 ; i < 2 ; i++)
	{
		for (c = ss_chunks[i] ; c ; c = c->next)
		{
			SS_Put (s, &c->used, sizeof(c->used));
			SS_Put (s, SS_CHUNK_DATA (c), c->used);
		}
		SS_Put (s, &end, sizeof(end));
	}
}

static void SS_GetChunks (ss_stream_t *s, int put)
{
	ss_chunk_t	*c;
	byte		*p;
	int			i, used;

	for (i = 0 ; i < 2 ; i++)
		for (c = ss_chunks[i], used = 0 ; ; c = c->next)
		{
			if (used >= 0)
			{
				p = SS_Take (s, sizeof(used));
				if (!p)
					return;
				memcpy (&used, p, sizeof(used));
			}
			if (!c)
			{
				if (used >= 0)
					s->failed = 1;
				break;
			}
			if (used > c->size)
			{
				s->failed = 1;
				return;
			}
			if (used >= 0)
				(put ? SS_Get : SS_Pass) (s, SS_CHUNK_DATA (c), used);
			if (put)
				c->used = used < 0 ? 0 : used;
		}
}

static void SS_VisitAll (ss_visit_t visit, void *ctx)
{
	CL_VisitState (visit, ctx);
	CL_MainVisitState (visit, ctx);
	CL_FxVisitState (visit, ctx);
	CL_EntsVisitState (visit, ctx);
	CL_TentVisitState (visit, ctx);
	CL_EffectsVisitState (visit, ctx);
	CL_ChunksVisitState (visit, ctx);
	CL_InputVisitState (visit, ctx);
	SCR_VisitState (visit, ctx);
	Con_VisitState (visit, ctx);
	M_VisitState (visit, ctx);
	Key_VisitState (visit, ctx);
	S_VisitState (visit, ctx);
	S_MixVisitState (visit, ctx);
	S_SetsVisitState (visit, ctx);
	S_DitherVisitState (visit, ctx);
	SV_VisitState (visit, ctx);
	CM_VisitState (visit, ctx);
	Com_VisitState (visit, ctx);
	Cbuf_VisitState (visit, ctx);
	Sys_VisitState (visit, ctx);
}

/* FNV-1a, a pointer or a number at a time */
unsigned SS_Hash (unsigned hash, const void *p, size_t len)
{
	const byte	*b = (const byte *)p;

	while (len--)
		hash = (hash ^ *b++) * 16777619u;
	return hash;
}

/* What the pointers of an image are good for: where everything is that they
 * may point to, and which time it is that something is there. It is worked out
 * as the first state is saved after a change; another run of the core that
 * has everything where this one has comes to another. */
static unsigned SS_World (void)
{
	ss_chunk_t	*c;
	unsigned	hash = 2166136261u;
	void		(*code) (void) = SS_NewWorld;
	const void	*data = ss_chunks;
	cvar_t		*var;
	int			i;

	if (ss_world)
		return ss_world;
	hash = SS_Hash (hash, &ss_worlds, sizeof(ss_worlds));
	hash = SS_Hash (hash, &code, sizeof(code));
	hash = SS_Hash (hash, &data, sizeof(data));
	hash = SS_Hash (hash, &curtime, sizeof(curtime));
	for (i = 0 ; i < 2 ; i++)
		for (c = ss_chunks[i] ; c ; c = c->next)
		{
			hash = SS_Hash (hash, &c, sizeof(c));
			hash = SS_Hash (hash, &c->size, sizeof(c->size));
		}
	for (var = cvar_vars ; var ; var = var->next)
		hash = SS_Hash (hash, &var, sizeof(var));
	hash = SV_StateWorld (hash);
	hash = CL_StateWorld (hash);
	ss_world = hash ? hash : 1;
	return ss_world;
}

void SS_NewWorld (void)
{
	ss_world = 0;
	ss_worlds++;
	SV_StateForget (1);
}

void SS_Shutdown (void)
{
	SS_GameFree (0);
	SS_GameFree (1);
	SV_StateShutdown ();
	free (ss_pending);
	ss_pending = NULL;
	ss_pending_len = 0;
	Com_SetAhead (0);
}

size_t SS_Size (ss_use_t use)
{
	return sizeof(ss_header_t) + SS_IMAGE_ROOM + (use == SS_KEEP ? SS_GAME_ROOM : 0);
}

int SS_Save (void *data, size_t size, ss_use_t use)
{
	ss_header_t	h;
	ss_stream_t	s;

	/* (while a level starts there is nothing yet that could be kept) */
	if (size < sizeof(h) || (use == SS_KEEP && CL_Starting ()))
		return 0;
	memset (&h, 0, sizeof(h));
	h.magic = SS_MAGIC;
	h.version = SS_VERSION;
	h.head = sizeof(h);
	h.use = use;

	s.data = (byte *)data;
	s.size = size;
	s.pos = sizeof(h);
	s.failed = 0;
	SS_PutChunks (&s);
	SS_VisitAll (SS_Put, &s);
	SS_PutCvars (&s);
	SS_PutText (&s);
	SS_PutLink (&s);
	if (s.failed)
	{
		Com_DPrintf ("SS_Save: the state does not fit\n");
		return 0;
	}
	h.world = SS_World ();
	h.image = (unsigned)(s.pos - sizeof(h));
	if (use == SS_KEEP)
	{
		h.game = (unsigned)SV_StateGame (s.data + s.pos, (int)(size - s.pos), ss_frames);
		/* (writing it, the game puts what it knows of a player where the next
		 * level looks for it: not for this one, which goes on) */
		s.pos = sizeof(h);
		SS_GetChunks (&s, 1);
		s.pos = sizeof(h) + h.image + h.game;
		memset (s.data + s.pos, 0, size - s.pos);
		h.sum = encoding_adler32 (1, s.data + sizeof(h), s.pos - sizeof(h));
	}
	memcpy (data, &h, sizeof(h));
	return 1;
}

ss_result_t SS_Load (const void *data, size_t size, ss_use_t use, int rewinding)
{
	ss_header_t	h;
	ss_stream_t	s;
	int			put, film;

	if (size < sizeof(h))
		return SS_REFUSED;
	memcpy (&h, data, sizeof(h));
	if (h.magic != SS_MAGIC || h.version != SS_VERSION || h.head != sizeof(h)
			|| h.image > size - sizeof(h) || h.game > size - sizeof(h) - h.image)
		return SS_REFUSED;
	/* (one with no sum is of a kind that is never kept) */
	if (use == SS_KEEP && h.use != SS_KEEP)
		return SS_REFUSED;
	if (h.use == SS_KEEP
			&& encoding_adler32 (1, (const byte *)data + sizeof(h), (size_t)h.image + h.game) != h.sum)
		return SS_REFUSED;

	film = h.game && use == SS_KEEP && !rewinding
		&& SV_StateGameFilm ((const byte *)data + sizeof(h) + h.image, (int)h.game);
	if (h.world == SS_World () && !film)
	{
		/* (once to see that it is whole) */
		for (put = 0 ; put < 2 ; put++)
		{
			s.data = (byte *)data;
			s.size = sizeof(h) + h.image;
			s.pos = sizeof(h);
			s.failed = 0;
			SS_GetChunks (&s, put);
			SS_VisitAll (put ? SS_Get : SS_Pass, &s);
			SS_GetCvars (&s, use, put);
			SS_GetText (&s, put);
			SS_GetLink (&s, put);
			if (!put && (s.failed || s.pos != s.size))
				return SS_REFUSED;
			if (!put && use != SS_AHEAD)
				CL_StateLoading ();
		}
		/* (one that was to be loaded is not, now) */
		free (ss_pending);
		ss_pending = NULL;
		ss_pending_len = 0;
		CM_StateLoaded ();
		CL_StateLoaded (use);
		SV_StateForget (0);
		return SS_RESTORED;
	}

	/* (a level is not loaded for each frame that is gone back) */
	if (!h.game || use != SS_KEEP || rewinding
			|| !SV_StateGameValid ((const byte *)data + sizeof(h) + h.image, (int)h.game))
		return SS_REFUSED;
	free (ss_pending);
	ss_pending_len = 0;
	ss_pending = (byte *)malloc (h.game);
	if (!ss_pending)
		return SS_REFUSED;
	memcpy (ss_pending, (const byte *)data + sizeof(h) + h.image, h.game);
	ss_pending_len = (int)h.game;
	SV_StateGamePort (ss_pending, ss_pending_len);
	return SS_LOADING;
}

/* The saved game of a state is loaded: within the frame, where an error of it
 * has somewhere to go */
void SS_Frame (void)
{
	byte	*data = ss_pending;
	int		len = ss_pending_len;

	ss_frames++;
	if (!data)
		return;
	ss_pending = NULL;
	ss_pending_len = 0;
	len = SV_StateGameLoad (data, len);
	free (data);
	if (len)
		SV_StateGameStart ();
}

/* ====================================================================
 * Frames that are run ahead
 * ==================================================================== */

static int	com_ahead, com_ahead_held;

void Com_SetAhead (int ahead)
{
	com_ahead = ahead;
	if (!ahead)
		com_ahead_held = 0;
}

int Com_Ahead (void)
{
	return com_ahead;
}

void Com_AheadHold (void)
{
	if (com_ahead)
		com_ahead_held = 1;
}

int Com_AheadShows (void)
{
	return com_ahead && (com_ahead_held || !CL_InPlay ());
}
