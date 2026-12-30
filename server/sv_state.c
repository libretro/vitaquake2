/*
 * The saved game in a save state the player keeps (qcommon/savestate.c): the
 * files a saved game is made of, each packed. They are written as they always
 * are, by the server and by the game module, only that no file is made of
 * them: while that goes on, the engine's file functions have files in memory.
 *
 * Loaded, they are put into save/current, which is where any saved game goes
 * before it is loaded. The player's own saved games are never touched.
 *
 * Of a game that others can be in there is more: who was in it, and its rules
 * (LINK_HOST). Loaded, each has his place kept: the game stands still until
 * they are all back in it, or five seconds, and each goes on as who he was. A
 * console that had joined another's game saves where that one is (LINK_JOIN),
 * and joins it anew. Both save the port on the link bus (LINK_PORT).
 *
 * While a film plays, or a picture or a demo is up, there is the game but no
 * level of it; there is which film it is, how far it is and what comes after it
 * (LINK_FILM). It plays again from there: a demo from its start.
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 */
#include "server.h"
#include "../qcommon/savestate.h"
#include <encodings/deflate.h>
#include <streams/file_stream.h>
#include <libretro.h>

extern	char	g_save_dir[1024];
const struct retro_vfs_interface_info *Sys_FileInterface (void);
void SV_SealSaveFile (char *name);
void SV_WriteServerFile (qboolean autosave);
void SV_ReadServerFile (void);
void SV_WipeSavegame (char *savename);
int SV_SessionLevel (int i, char *name, int size);
void CL_JoinAgain (int index);
int CL_JoinedIndex (void);
int SCR_FilmFrame (void);
const char *SCR_FilmName (void);
void SCR_FilmFrom (const char *name, int frame);
void M_ForceMenuOff (void);
extern int sv_link_lost_at;

/* ====================================================================
 * Files in memory
 * ==================================================================== */

typedef struct
{
	char	name[MAX_OSPATH];
	byte	*data;
	int		len, room;
} memfile_t;

/* The server's, the game's and the level's two, and LINK_HOST */
#define	MEM_FILES	5

/* What is not a saved game's, and no file is made of */
#define	LINK_HOST	"host.lnk"
#define	LINK_JOIN	"join.lnk"
#define	LINK_PORT	"port.lnk"
#define	LINK_FILM	"film.lnk"

typedef struct
{
	memfile_t	*file;
	int			at;
} memhandle_t;

static memfile_t	*mem;		/* MEM_FILES, made with the first state */
static int			mem_count;
static memhandle_t	mem_open[MEM_FILES];

static memhandle_t *Mem_Of (struct retro_vfs_file_handle *h) { return (memhandle_t *)(void *)h; }

static struct retro_vfs_file_handle * RETRO_CALLCONV Mem_Open (const char *path, unsigned mode, unsigned hints)
{
	int		i, k;

	(void)hints;
	for (i = 0 ; i < mem_count ; i++)
		if (!strcmp (mem[i].name, path))
			break;
	if (i == mem_count)
	{
		if (!(mode & RETRO_VFS_FILE_ACCESS_WRITE) || i == MEM_FILES || strlen (path) >= sizeof(mem[i].name))
			return NULL;
		strcpy (mem[i].name, path);
		mem[i].len = 0;
		mem_count++;
	}
	else if ((mode & RETRO_VFS_FILE_ACCESS_WRITE) && !(mode & RETRO_VFS_FILE_ACCESS_UPDATE_EXISTING))
		mem[i].len = 0;
	for (k = 0 ; k < MEM_FILES ; k++)
		if (!mem_open[k].file)
		{
			mem_open[k].file = &mem[i];
			mem_open[k].at = 0;
			return (struct retro_vfs_file_handle *)(void *)&mem_open[k];
		}
	return NULL;
}

static int RETRO_CALLCONV Mem_Close (struct retro_vfs_file_handle *h)
{
	Mem_Of (h)->file = NULL;
	return 0;
}

static const char * RETRO_CALLCONV Mem_Path (struct retro_vfs_file_handle *h) { return Mem_Of (h)->file->name; }
static int64_t RETRO_CALLCONV Mem_Size (struct retro_vfs_file_handle *h) { return Mem_Of (h)->file->len; }
static int64_t RETRO_CALLCONV Mem_Tell (struct retro_vfs_file_handle *h) { return Mem_Of (h)->at; }
static int RETRO_CALLCONV Mem_Flush (struct retro_vfs_file_handle *h) { (void)h; return 0; }

static int64_t RETRO_CALLCONV Mem_Seek (struct retro_vfs_file_handle *h, int64_t offset, int from)
{
	memhandle_t	*m = Mem_Of (h);

	if (from == RETRO_VFS_SEEK_POSITION_CURRENT)
		offset += m->at;
	else if (from == RETRO_VFS_SEEK_POSITION_END)
		offset += m->file->len;
	if (offset < 0 || offset > m->file->len)
		return -1;
	m->at = (int)offset;
	return offset;
}

static int64_t RETRO_CALLCONV Mem_Read (struct retro_vfs_file_handle *h, void *s, uint64_t len)
{
	memhandle_t	*m = Mem_Of (h);
	int			n = m->file->len - m->at;

	if ((uint64_t)n > len)
		n = (int)len;
	memcpy (s, m->file->data + m->at, n);
	m->at += n;
	return n;
}

static int64_t RETRO_CALLCONV Mem_Write (struct retro_vfs_file_handle *h, const void *s, uint64_t len)
{
	memhandle_t	*m = Mem_Of (h);
	memfile_t	*f = m->file;

	if (len > (uint64_t)(0x7fffffff - m->at) / 4)
		return -1;
	if (m->at + (int)len > f->room)
	{
		int		room = (m->at + (int)len) * 2;
		byte	*data = (byte *)realloc (f->data, room);

		if (!data)
			return -1;
		f->data = data;
		f->room = room;
	}
	memcpy (f->data + m->at, s, (size_t)len);
	m->at += (int)len;
	if (m->at > f->len)
		f->len = m->at;
	return (int64_t)len;
}

static void Mem_Begin (void)
{
	static struct retro_vfs_interface		iface;
	static struct retro_vfs_interface_info	info;

	memset (&iface, 0, sizeof(iface));
	iface.get_path = Mem_Path;
	iface.open = Mem_Open;
	iface.close = Mem_Close;
	iface.size = Mem_Size;
	iface.tell = Mem_Tell;
	iface.seek = Mem_Seek;
	iface.read = Mem_Read;
	iface.write = Mem_Write;
	iface.flush = Mem_Flush;
	info.required_interface_version = 3;
	info.iface = &iface;
	memset (mem_open, 0, sizeof(mem_open));
	mem_count = 0;
	filestream_vfs_init (&info);
}

static void Mem_End (void)
{
	filestream_vfs_init (Sys_FileInterface ());
}

/* ====================================================================
 * What is behind the image: for each file its name, how long it is and how
 * long as it is here, and that. A name that is nothing ends it.
 * ==================================================================== */

typedef struct
{
	char	name[MAX_QPATH + 8];
	int		len, packed;
} sfile_t;

static int State_Pack (byte *out, int room, const char *name, const byte *data, int len)
{
	sfile_t	f;
	void	*z;
	size_t	wrote = 0, r, w;
	int		ret;

	if (room < (int)sizeof(f) || strlen (name) >= sizeof(f.name))
		return 0;
	z = rdeflate_new (1, -15);
	if (!z)
		return 0;
	rdeflate_set_in (z, data, len);
	rdeflate_set_out (z, out + sizeof(f), room - sizeof(f));
	rdeflate_finish (z);
	do
	{
		r = w = 0;
		ret = rdeflate_process (z, &r, &w);
		wrote += w;
	} while (ret == RDEFLATE_PROCESS_NEXT && (r || w));
	rdeflate_free (z);
	if (ret != RDEFLATE_PROCESS_END)
		return 0;
	memset (&f, 0, sizeof(f));
	strcpy (f.name, name);
	f.len = len;
	f.packed = (int)wrote;
	memcpy (out, &f, sizeof(f));
	return (int)(sizeof(f) + wrote);
}

/* The next file of @data at *@at: 1, or 0 at the end, or -1 */
static int State_Next (const byte *data, int len, int *at, sfile_t *f)
{
	const char	*p;

	if (len - *at < (int)sizeof(*f))
		return -1;
	memcpy (f, data + *at, sizeof(*f));
	*at += sizeof(*f);
	if (!f->name[0])
		return 0;
	if (f->name[sizeof(f->name) - 1] || f->len < 0 || f->len > 64 * 1024 * 1024
			|| f->packed < 0 || f->packed > len - *at)
		return -1;
	/* (it becomes the name of a file) */
	for (p = f->name ; *p ; p++)
		if ((unsigned char)*p < 32 || strchr ("/\\:*?\"<>|", *p) || (*p == '.' && p[1] == '.'))
			return -1;
	*at += f->packed;
	return 1;
}

static byte *State_Unpack (const byte *data, const sfile_t *f)
{
	byte	*file = (byte *)malloc (f->len + 1);
	void	*z = rinflate_new (-15);
	size_t	r, w, got = 0;
	int		ret = RDEFLATE_PROCESS_ERROR;

	if (file && z)
	{
		rinflate_set_in (z, data, f->packed);
		rinflate_set_out (z, file, f->len + 1);
		do
		{
			r = w = 0;
			ret = rinflate_process (z, &r, &w);
			got += w;
		} while (ret == RDEFLATE_PROCESS_NEXT && (r || w));
	}
	if (z)
		rinflate_free (z);
	if (ret == RDEFLATE_PROCESS_END && got == (size_t)f->len)
	{
		file[got] = 0;
		return file;
	}
	free (file);
	return NULL;
}

/* The levels of this unit that the player has been to: their files are as
 * they were as he left. Packed once for each level that is played. */
static byte		*levels;
static int		levels_len, levels_room;
static qboolean	levels_known;

/* The last saved game that was made, and when. A frontend that rewinds asks
 * for a state every frame, as one the player keeps for all it says; it gets
 * the exact image each time, and this once in a second. */
#define	STATE_ROW	8
#define	STATE_KEEP	60
static byte		*last;
static int		last_len, last_room;
static qboolean	last_good;
static unsigned	last_made, last_asked;
static int		last_row;

static byte *State_Room (byte **data, int *room, int need)
{
	if (need > *room)
	{
		byte	*more = (byte *)realloc (*data, need);

		if (!more)
			return NULL;
		*data = more;
		*room = need;
	}
	return *data;
}

/* (what a file may come to packed) */
#define	PACKED_ROOM(len)	((len) + (len)/64 + 1024 + (int)sizeof(sfile_t))

static void State_Levels (void)
{
	static const char *const kinds[] = { "sav", "sv2" };
	char	path[MAX_OSPATH], name[MAX_QPATH + 8], level[MAX_QPATH];
	char	*savedir = g_save_dir[0] ? g_save_dir : FS_Gamedir ();
	RFILE	*f;
	byte	*data;
	int		i, k, len;

	levels_known = true;
	levels_len = 0;
	for (i = 0 ; SV_SessionLevel (i, level, sizeof(level)) ; i++)
	{
		if (!level[0] || !strcmp (level, sv.name))
			continue;		/* (this one's is written anew) */
		for (k = 0 ; k < 2 ; k++)
		{
			Com_sprintf (name, sizeof(name), "%s.%s", level, kinds[k]);
			Com_sprintf (path, sizeof(path), "%s/save/current/%s", savedir, name);
			f = rfopen (path, "rb");
			if (!f)
				continue;
			len = (int)filestream_get_size (f);
			data = len > 0 ? (byte *)malloc (len) : NULL;
			if (data && rfread (data, 1, len, f) == len
					&& State_Room (&levels, &levels_room, levels_len + PACKED_ROOM (len)))
				levels_len += State_Pack (levels + levels_len, levels_room - levels_len, name, data, len);
			free (data);
			rfclose (f);
		}
	}
}

/* ====================================================================
 * The players of a game that others can be in
 * ==================================================================== */

typedef struct
{
	char	name[MAX_QPATH];
	char	next[512];		/* "nextserver" */
	int		attractloop;
	int		frame;			/* 0: from its start */
	int		moves;			/* it is a film, and no picture or demo */
} film_t;

/* What the server has up instead of a level */
static qboolean State_Film (void)
{
	return sv.state == ss_cinematic || sv.state == ss_pic || sv.state == ss_demo;
}

typedef enum
{
	SEAT_NONE,
	SEAT_KEPT,		/* his body waits, he is not back */
	SEAT_TAKEN		/* he is, and loads the level */
} seat_kind_t;

typedef struct
{
	int		kind;
	int		index;		/* on the link bus; -1: this console's own */
	int		svflags;
	char	name[32];
} seat_t;

#define	SEATS_FRAMES	50		/* (the server's: five seconds) */

static seat_t	seats[MAX_CLIENTS];
static int		seats_open;		/* some are not NONE */
static qboolean	state_starts;	/* the level that starts is a state's */

static void State_CloseSeats (void)
{
	memset (seats, 0, sizeof(seats));
	seats_open = 0;
}

/* A game starts (SV_InitGame): it has nobody from one before it */
void SV_StateNewGame (void)
{
	state_starts = false;
	State_CloseSeats ();
}

/* The rules of the game that the menu set and that are no CVAR_LATCH, which
 * are in the server's file */
static qboolean State_IsRule (const cvar_t *var)
{
	return (var->flags & CVAR_SERVERINFO) && !(var->flags & (CVAR_LATCH | CVAR_NOSET | CVAR_ARCHIVE | CVAR_USERINFO));
}

static void State_WriteSeats (void)
{
	RFILE		*f = rfopen (va ("/%s", LINK_HOST), "wb");
	cvar_t		*var;
	client_t	*cl;
	seat_t		all[MAX_CLIENTS];
	int			i;

	if (!f)
		return;
	memset (all, 0, sizeof(all));
	for (i = 0 ; i < maxclients->value && i < MAX_CLIENTS ; i++)
	{
		cl = &svs.clients[i];
		if (seats[i].kind == SEAT_KEPT)
		{
			all[i] = seats[i];		/* (he is not back from the last one) */
			continue;
		}
		/* (nobody spawns in a film) */
		if (cl->state != cs_spawned && seats[i].kind != SEAT_TAKEN && !(State_Film () && cl->state == cs_connected))
			continue;
		all[i].kind = SEAT_KEPT;
		all[i].index = NET_IsLinkAdr (cl->netchan.remote_address) ? cl->netchan.remote_address.ip[3] : -1;
		all[i].svflags = cl->edict ? cl->edict->svflags : 0;
		Q_strlcpy (all[i].name, cl->name, sizeof(all[i].name));
	}
	rfwrite (all, sizeof(all), 1, f);
	for (var = cvar_vars ; var ; var = var->next)
		if (State_IsRule (var))
		{
			rfwrite (var->name, strlen (var->name) + 1, 1, f);
			rfwrite (var->string, strlen (var->string) + 1, 1, f);
		}
	rfclose (f);
}

/* (@data has a zero behind it) */
static void State_ReadSeats (const byte *data, int len)
{
	const char	*p = (const char *)data + sizeof(seats), *end = (const char *)data + len, *value;
	cvar_t		*var;
	int			i;

	if (len < (int)sizeof(seats))
		return;
	memcpy (seats, data, sizeof(seats));
	seats_open = 0;
	for (i = 0 ; i < MAX_CLIENTS ; i++)
	{
		seats[i].name[sizeof(seats[i].name) - 1] = 0;
		if (seats[i].kind != SEAT_KEPT || i >= maxclients->value || seats[i].index > 254)
			seats[i].kind = SEAT_NONE;
		else
			seats_open = 1;
	}
	while (p < end)
	{
		value = p + strlen (p) + 1;
		if (value >= end)
			break;
		for (var = cvar_vars ; var ; var = var->next)
			if (!strcmp (var->name, p) && State_IsRule (var))
			{
				Cvar_Set (var->name, (char *)value);
				break;
			}
		p = value + strlen (value) + 1;
	}
}

/* The place kept for who connects from @adr as @name, or -1: his console's with
 * his name; or, if the consoles have changed places, one that has his name; or
 * his console's */
int SV_StateSeat (netadr_t adr, char *name)
{
	int		i, pass, index = NET_IsLinkAdr (adr) ? adr.ip[3] : -1;

	if (!seats_open)
		return -1;
	for (pass = 0 ; pass < 3 ; pass++)
		for (i = 0 ; i < MAX_CLIENTS ; i++)
			if (seats[i].kind == SEAT_KEPT && (seats[i].index < 0) == (index < 0)
					&& (pass == 1 || seats[i].index == index)
					&& (pass == 2 || !strcmp (seats[i].name, name)))
				return i;
	return -1;
}

qboolean SV_StateSeatKept (int i)
{
	return seats[i].kind == SEAT_KEPT;
}

/* He is connected: his body is his (SV_StateBegin) once he has the level */
void SV_StateSeatTaken (int i, int svflags)
{
	seats[i].kind = SEAT_TAKEN;
	seats[i].svflags = svflags;
	seats_open = 1;
}

int SV_StateSeatFlags (int i)
{
	return seats[i].svflags;
}

/* A client comes into the level: true if he has a body in it, which goes on as
 * it was. The game module would put him somewhere anew (ClientBegin). */
qboolean SV_StateBegin (client_t *cl)
{
	int				i = (int)(cl - svs.clients), k;
	player_state_t	*ps;

	if (!seats_open || seats[i].kind != SEAT_TAKEN)
		return false;
	seats[i].kind = SEAT_NONE;
	for (seats_open = 0, k = 0 ; k < MAX_CLIENTS ; k++)
		seats_open |= seats[k].kind != SEAT_NONE;
	if (!cl->edict->inuse || !cl->edict->client)
		return false;
	/* (the client looks straight ahead as it connects) */
	ps = &cl->edict->client->ps;
	for (k = 0 ; k < 3 ; k++)
		ps->pmove.delta_angles[k] = ANGLE2SHORT(ps->viewangles[k]);
	return true;
}

static qboolean State_IsIn (int index)
{
	int		i;

	for (i = 0 ; i < maxclients->value ; i++)
		if (svs.clients[i].state >= cs_connected && NET_IsLinkAdr (svs.clients[i].netchan.remote_address)
				&& svs.clients[i].netchan.remote_address.ip[3] == index)
			return true;
	return false;
}

/* Once for each of the server's frames: whether the game stands still for
 * those who are not back. Who does not come has left it. */
qboolean SV_StateWaits (void)
{
	netadr_t	adr;
	int			i;

	if (!seats_open)
		return false;
	if (sv.framenum < SEATS_FRAMES)
	{
		/* (one whose console went back to an image is still connected to
		 * the game there was: he is told that it is another) */
		for (i = 0 ; i < MAX_CLIENTS && sv.framenum % 5 == 0 ; i++)
			if (seats[i].kind == SEAT_KEPT && seats[i].index >= 0 && !State_IsIn (seats[i].index))
			{
				NET_StringToAdr (va ("link:%i", seats[i].index), &adr);
				adr.port = BigShort (PORT_CLIENT);
				Netchan_OutOfBandPrint (NS_SERVER, adr, "again");
			}
		return true;
	}
	for (i = 0 ; i < MAX_CLIENTS && i < maxclients->value ; i++)
		if (seats[i].kind == SEAT_KEPT)
		{
			seats[i].kind = SEAT_NONE;
			/* (a cooperative game has the body wait, as its saved games do) */
			if (Cvar_VariableValue ("deathmatch") && EDICT_NUM(i+1)->inuse)
				ge->ClientDisconnect (EDICT_NUM(i+1));
		}
	for (seats_open = 0, i = 0 ; i < MAX_CLIENTS ; i++)
		seats_open |= seats[i].kind != SEAT_NONE;
	return false;
}

/* A level starts (SV_SpawnServer): nobody is waited for if it is no state's */
void SV_StateLevel (void)
{
	if (!state_starts)
		State_CloseSeats ();
}

/* ...whether it is one's, and is loaded whatever the game (SV_CheckForSavegame) */
qboolean SV_StateStarts (void)
{
	return state_starts;
}

/* ...and it is up */
void SV_StateStarted (void)
{
	state_starts = false;
}

/* ==================================================================== */

/* Whether the game could be saved now. The player may save neither a deathmatch
 * nor a game he is dead in (SV_Savegame_f): a state may, and goes on there. */
static qboolean State_MaySave (void)
{
	return (sv.state == ss_game || State_Film ()) && svs.initialized && svs.clients && ge && ge->WriteLevel
		&& (svs.clients[0].state == cs_spawned || seats[0].kind != SEAT_NONE
			|| (State_Film () && svs.clients[0].state == cs_connected));
}

static void State_WriteFiles (void)
{
	char	name[MAX_OSPATH];
	RFILE	*f;

	if (State_Film ())
	{
		/* (as the autosave has it: the players are between two levels) */
		SV_WriteServerFile (true);
		if (maxclients->value > 1)
			State_WriteSeats ();
		return;
	}
	Com_sprintf (name, sizeof(name), "/%s.sv2", sv.name);
	f = rfopen (name, "wb");
	if (!f)
		return;
	rfwrite (sv.configstrings, sizeof(sv.configstrings), 1, f);
	CM_WritePortalState (f);
	rfclose (f);
	Com_sprintf (name, sizeof(name), "/%s.sav", sv.name);
	ge->WriteLevel (name);
	SV_WriteServerFile (false);
	if (maxclients->value > 1)
		State_WriteSeats ();
}

static qboolean State_Write (void)
{
	qboolean	good;

	if (!mem)
		mem = (memfile_t *)calloc (MEM_FILES, sizeof(*mem));
	if (!mem)
		return false;
	Mem_Begin ();
	good = Com_Try (State_WriteFiles) && mem_count == (State_Film () ? 2 : 4) + (maxclients->value > 1);
	Mem_End ();
	return good;
}

/* The film and the port, which are written anew each time, and the end. Those
 * of a row are never loaded where the image is no good (SS_Load): they do
 * without. (A joiner's film is the host's: he knows it by its name.) */
static int State_Close (byte *data, int len, int room)
{
	static byte	port[128 * 1024];
	film_t		film;
	int			n;

	memset (&film, 0, sizeof(film));
	film.frame = SCR_FilmFrame ();
	if (svs.initialized && State_Film ())
	{
		Q_strlcpy (film.name, sv.name, sizeof(film.name));
		Q_strlcpy (film.next, Cvar_VariableString ("nextserver"), sizeof(film.next));
		film.attractloop = sv.attractloop;
		film.moves = sv.state == ss_cinematic;
		if (strlen (Cvar_VariableString ("nextserver")) >= sizeof(film.next))
			return 0;
	}
	else if (!svs.initialized && film.frame)
	{
		Q_strlcpy (film.name, SCR_FilmName (), sizeof(film.name));
		film.moves = true;
	}
	if (film.name[0] && last_row < STATE_ROW)
	{
		n = State_Pack (data + len, room - len, LINK_FILM, (const byte *)&film, sizeof(film));
		if (!n)
			return 0;
		len += n;
	}

	n = last_row < STATE_ROW ? Sys_LinkSave (port, sizeof(port)) : 0;

	if (n > 0)
	{
		n = State_Pack (data + len, room - len, LINK_PORT, port, n);
		if (!n)
			return 0;
		len += n;
	}
	if (room - len < (int)sizeof(sfile_t))
		return 0;
	memset (data + len, 0, sizeof(sfile_t));
	return len + (int)sizeof(sfile_t);
}

/* This console has joined another's game */
static int State_Joined (byte *data, int room)
{
	int		index = CL_JoinedIndex ();
	int		n;

	if (index < 0 || last_row >= STATE_ROW)
		return 0;
	n = State_Pack (data, room, LINK_JOIN, (const byte *)&index, sizeof(index));
	return n ? State_Close (data, n, room) : 0;
}

int SV_StateGame (unsigned char *data, int room, unsigned frame)
{
	int		i, need, n;

	last_row = frame - last_asked == 1 ? last_row + 1 : 0;
	last_asked = frame;
	if (!svs.initialized)
		return State_Joined (data, room);
	if (!State_MaySave ())
	{
		last_good = false;
		return 0;
	}
	if (last_row < STATE_ROW || frame - last_made >= STATE_KEEP)
		last_good = false;
	if (!last_good)
	{
		if (!levels_known)
			State_Levels ();
		if (!State_Write ())
			return 0;
		need = levels_len;
		for (i = 0 ; i < mem_count ; i++)
			need += PACKED_ROOM (mem[i].len);
		if (!State_Room (&last, &last_room, need))
			return 0;
		last_len = 0;
		for (i = 0 ; i < mem_count ; i++)
		{
			n = State_Pack (last + last_len, last_room - last_len, COM_SkipPath (mem[i].name), mem[i].data, mem[i].len);
			if (!n)
				return 0;
			last_len += n;
		}
		if (levels_len)
			memcpy (last + last_len, levels, levels_len);
		last_len += levels_len;
		last_made = frame;
		last_good = true;
	}
	n = 0;
	if (last_len <= room)
	{
		memcpy (data, last, last_len);
		n = State_Close (data, last_len, room);
	}
	if (!n)
		Com_Printf ("The save state holds for this level only: the game is too large for it.\n");
	return n;
}

static qboolean State_Sealed (const byte *data, int len)
{
	return len >= 8 && !memcmp (data + len - 8, "Q2SL", 4);
}

int SV_StateGameValid (const unsigned char *data, int len)
{
	sfile_t	f;
	int		at = 0, files = 0, joined = 0, ret;

	while ((ret = State_Next (data, len, &at, &f)) == 1)
		if (!strcmp (f.name, "server.ssv") || !strcmp (f.name, "game.ssv"))
			files++;
		else if (!strcmp (f.name, LINK_JOIN))
			joined++;
	return !ret && (joined ? joined == 1 && !files : files == 2);
}

static byte *State_Find (const unsigned char *data, int len, const char *name, int *size)
{
	sfile_t	f;
	int		at = 0;

	while (State_Next (data, len, &at, &f) == 1)
		if (!strcmp (f.name, name))
		{
			*size = f.len;
			return State_Unpack (data + at - f.packed, &f);
		}
	return NULL;
}

/* It is of a film, which its image does not go back in: the film is played
 * from where it was even while it is on */
int SV_StateGameFilm (const unsigned char *data, int len)
{
	film_t	film;
	int		size = 0;
	byte	*file = State_Find (data, len, LINK_FILM, &size);

	memset (&film, 0, sizeof(film));
	if (file && size == (int)sizeof(film))
		memcpy (&film, file, sizeof(film));
	free (file);
	return film.moves != 0;
}

/* In retro_unserialize: the bus is as it was when the state was saved, and so
 * is this console's port on it. The game is loaded in the next frame. */
void SV_StateGamePort (const unsigned char *data, int len)
{
	int		size = 0;
	byte	*port = State_Find (data, len, LINK_PORT, &size);

	if (port && Sys_LinkLoad (port, size, 0))
		Sys_LinkLoad (port, size, 1);
	free (port);
}

/* What LINK_HOST has, from the load of the files to the start, and LINK_JOIN */
static byte	*link_host;
static int	link_host_len;
static int	link_join;
static film_t	link_film;

int SV_StateGameLoad (const unsigned char *data, int len)
{
	char	path[MAX_OSPATH];
	char	*savedir = g_save_dir[0] ? g_save_dir : FS_Gamedir ();
	const char	*dot;
	sfile_t	f;
	RFILE	*out;
	byte	*file;
	int		at = 0, good = 1, wiped = 0;

	free (link_host);
	link_host = NULL;
	link_join = -1;
	memset (&link_film, 0, sizeof(link_film));
	while (good && State_Next (data, len, &at, &f) == 1)
	{
		if (!strcmp (f.name, LINK_PORT))
			continue;
		file = State_Unpack (data + at - f.packed, &f);
		good = file != NULL;
		if (!good)
			break;
		if (!strcmp (f.name, LINK_JOIN))
		{
			good = f.len == (int)sizeof(link_join);
			if (good)
				memcpy (&link_join, file, sizeof(link_join));
			good = good && link_join >= 0 && link_join <= 254;
			free (file);
			continue;
		}
		if (!strcmp (f.name, LINK_FILM))
		{
			good = f.len == (int)sizeof(link_film);
			if (good)
				memcpy (&link_film, file, sizeof(link_film));
			link_film.name[sizeof(link_film.name) - 1] = 0;
			link_film.next[sizeof(link_film.next) - 1] = 0;
			good = good && link_film.frame >= 0 && link_film.frame < 1000000;
			free (file);
			continue;
		}
		if (!strcmp (f.name, LINK_HOST))
		{
			free (link_host);
			link_host = file;
			link_host_len = f.len;
			continue;
		}
		if (!wiped)
		{
			SV_WipeSavegame ("current");
			FS_CreatePath (va ("%s/save/current/", savedir));
			wiped = 1;
		}
		good = 0;
		Com_sprintf (path, sizeof(path), "%s/save/current/%s", savedir, f.name);
		out = rfopen (path, "wb");
		if (out)
		{
			good = rfwrite (file, 1, f.len, out) == f.len;
			rfclose (out);
			/* (as a saved game's are; the game's own is already, and
			 * so are those of the other levels) */
			dot = strrchr (f.name, '.');
			if (good && dot && !strcmp (dot, ".sav") && !State_Sealed (file, f.len))
				SV_SealSaveFile (path);
		}
		free (file);
	}
	if (!good)
	{
		Com_Printf ("The save state's game could not be put into %s/save/current.\n", savedir);
		if (wiped)
			SV_WipeSavegame ("current");
	}
	return good;
}

void SV_StateGameStart (void)
{
	SCR_FilmFrom (link_film.name, link_film.frame);
	if (link_join >= 0)
	{
		CL_JoinAgain (link_join);
		return;
	}
	/* (as the menu's own does: it is not up over the game, nor that paused) */
	M_ForceMenuOff ();
	SCR_BeginLoadingPlaque ();
	SV_ReadServerFile ();
	if (link_host)
	{
		State_ReadSeats (link_host, link_host_len);
		free (link_host);
		link_host = NULL;
	}
	sv.state = ss_dead;		/* (what is played now is not written) */
	state_starts = true;
	if (link_film.name[0])
	{
		/* (what comes after it was behind its name, or set by who asked
		 * for it) */
		SV_Map (link_film.attractloop != 0, link_film.name, true);
		Cvar_Set ("nextserver", link_film.next);
		return;
	}
	SV_Map (false, svs.mapcmd, true);
}

/* ==================================================================== */

unsigned SV_StateWorld (unsigned hash)
{
	hash = SS_Hash (hash, &ge, sizeof(ge));
	hash = SS_Hash (hash, &svs.clients, sizeof(svs.clients));
	hash = SS_Hash (hash, &svs.client_entities, sizeof(svs.client_entities));
	hash = SS_Hash (hash, &svs.spawncount, sizeof(svs.spawncount));
	return SS_Hash (hash, sv.name, sizeof(sv.name));
}

void SV_StateForget (int all)
{
	last_good = false;
	if (all)
		levels_known = false;
}

void SV_StateShutdown (void)
{
	int		i;

	for (i = 0 ; mem && i < MEM_FILES ; i++)
		free (mem[i].data);
	free (mem);
	mem = NULL;
	mem_count = 0;
	free (levels);
	levels = NULL;
	levels_len = levels_room = 0;
	levels_known = false;
	free (last);
	last = NULL;
	last_len = last_room = 0;
	last_good = false;
	last_made = last_asked = 0;
	last_row = 0;
	free (link_host);
	link_host = NULL;
	SV_StateNewGame ();
}

/* What a frame changes of the server's. The files it may have open (a demo
 * that is played or recorded) are not a level's, and go on. */
void SV_VisitState (ss_visit_t visit, void *ctx)
{
	SS_SPAN (sv, server_t, state, demofile);
	SS_SPAN (svs, server_static_t, initialized, clients);
	SS_VAR (svs.next_client_entities);
	SS_VAR (svs.last_heartbeat);
	if (svs.clients)
	{
		visit (ctx, svs.clients, (int)(sizeof(client_t) * maxclients->value));
		visit (ctx, svs.client_entities, (int)(sizeof(entity_state_t) * svs.num_client_entities));
	}
	SS_VAR (sv_link_lost_at);
	SS_VAR (seats);
	SS_VAR (seats_open);
	SV_VisitWorld (visit, ctx);
	if (ge && ge->VisitState)
		ge->VisitState (visit, ctx);
}
