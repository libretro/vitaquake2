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

#include <libretro_file.h>

#include "server.h"

extern char g_save_dir[1024];

/*
===============================================================================

OPERATOR CONSOLE ONLY COMMANDS

These commands can only be entered from stdin or by a remote operator datagram
===============================================================================
*/

/*
====================
SV_SetMaster_f

Specify a list of master servers
====================
*/
void SV_SetMaster_f (void)
{
	int		i, slot;

	// only dedicated servers send heartbeats
	if (!dedicated->value)
	{
		Com_Printf ("Only dedicated servers use masters.\n");
		return;
	}

	// make sure the server is listed public
	Cvar_Set ("public", "1");

	for (i=1 ; i<MAX_MASTERS ; i++)
		memset (&master_adr[i], 0, sizeof(master_adr[i]));

	slot = 1;		// slot 0 will always contain the id master
	for (i=1 ; i<Cmd_Argc() ; i++)
	{
		if (slot == MAX_MASTERS)
			break;

		if (!NET_StringToAdr (Cmd_Argv(i), &master_adr[i]))
		{
			Com_Printf ("Bad address: %s\n", Cmd_Argv(i));
			continue;
		}
		if (master_adr[slot].port == 0)
			master_adr[slot].port = BigShort (PORT_MASTER);

		Com_Printf ("Master server at %s\n", NET_AdrToString (master_adr[slot]));

		Com_Printf ("Sending a ping.\n");

		Netchan_OutOfBandPrint (NS_SERVER, master_adr[slot], "ping");

		slot++;
	}

	svs.last_heartbeat = -9999999;
}



/*
==================
SV_SetPlayer

Sets sv_client and sv_player to the player with idnum Cmd_Argv(1)
==================
*/
qboolean SV_SetPlayer (void)
{
	client_t	*cl;
	int			i;
	int			idnum;
	char		*s;

	if (Cmd_Argc() < 2)
		return false;

	s = Cmd_Argv(1);

	// numeric values are just slot numbers
	if (s[0] >= '0' && s[0] <= '9')
	{
		idnum = atoi(Cmd_Argv(1));
		if (idnum < 0 || idnum >= maxclients->value)
		{
			Com_Printf ("Bad client slot: %i\n", idnum);
			return false;
		}

		sv_client = &svs.clients[idnum];
		sv_player = sv_client->edict;
		if (!sv_client->state)
		{
			Com_Printf ("Client %i is not active\n", idnum);
			return false;
		}
		return true;
	}

	// check for a name match
	for (i=0,cl=svs.clients ; i<maxclients->value; i++,cl++)
	{
		if (!cl->state)
			continue;
		if (!strcmp(cl->name, s))
		{
			sv_client = cl;
			sv_player = sv_client->edict;
			return true;
		}
	}

	Com_Printf ("Userid %s is not on the server\n", s);
	return false;
}


/*
===============================================================================

SAVEGAME FILES

===============================================================================
*/

/*
=====================
SV_WipeMatching

Delete every file matching a glob pattern through the libretro VFS.

The matching names are snapshotted before any file is deleted: removing
entries while the directory is still being walked is undefined and can
silently skip files on some VFS/host backends, which is what let stale
save/current state survive a wipe and get restored over a new game.
filestream_delete() routes through the same VFS the writers use, so it
removes the files that were actually created (raw remove() bypassed the
VFS and could miss them entirely on redirecting backends).
=====================
*/
#define SV_WIPE_MAX	64
static void SV_WipeMatching (char *pattern)
{
	/* Collect the matches first, then delete: mutating the directory while
	 * Sys_FindNext() is still walking it is undefined on some VFS/host
	 * backends. The name table is heap-allocated rather than a local array
	 * because MAX_OSPATH is large (4096), and SV_WIPE_MAX of them on the
	 * stack (256 KiB) overflows the small thread stacks used on consoles
	 * such as the Switch and 3DS. */
	char	(*names)[MAX_OSPATH];
	int		count;
	char	*s;

	names = (char (*)[MAX_OSPATH])malloc (SV_WIPE_MAX * sizeof(*names));
	if (!names)
		return;

	count = 0;
	s = Sys_FindFirst (pattern, 0, 0);
	while (s && count < SV_WIPE_MAX)
	{
		strncpy (names[count], s, sizeof(names[count]) - 1);
		names[count][sizeof(names[count]) - 1] = '\0';
		count++;
		s = Sys_FindNext (0, 0);
	}
	Sys_FindClose ();

	while (count > 0)
		filestream_delete (names[--count]);

	free (names);
}

/*
=====================
SV_WipeSavegame

Delete save/<XXX>/
=====================
*/
/* The autosave slot, save0, is brought up to date on every change of
 * level. While it is known to hold what save/current held at the last
 * one - nothing else has wiped or filled either since - only what has
 * been written to save/current since is copied: the server's and the
 * game's files and the level just left, four files, where the slot was
 * emptied and every level of the unit copied again each time. */
#define SV_AUTOSAVE_LEVELS 8
static qboolean	sv_autosave_synced;
static char		sv_autosave_levels[SV_AUTOSAVE_LEVELS][MAX_QPATH];
static int		sv_autosave_level_count;

void SV_AutosaveStale (void)
{
	sv_autosave_synced = false;
	sv_autosave_level_count = 0;
}

static void SV_AutosaveLevel (const char *mapname)
{
	int		i;

	for (i=0 ; i<sv_autosave_level_count ; i++)
		if (!strcmp (sv_autosave_levels[i], mapname))
			return;
	if (sv_autosave_level_count == SV_AUTOSAVE_LEVELS || strlen (mapname) >= MAX_QPATH)
	{
		SV_AutosaveStale ();
		return;
	}
	strcpy (sv_autosave_levels[sv_autosave_level_count++], mapname);
}

void SV_WipeSavegame (char *savename)
{
	char	name[MAX_OSPATH];
	char  *savedir = g_save_dir;

	if (!strcmp (savename, "current") || !strcmp (savename, "save0"))
		SV_AutosaveStale ();

	if (g_save_dir[0] == '\0')
		savedir = FS_Gamedir ();

	Com_DPrintf("SV_WipeSaveGame(%s)\n", savename);

	Com_sprintf (name, sizeof(name), "%s/save/%s/server.ssv", savedir, savename);
	filestream_delete (name);
	Com_sprintf (name, sizeof(name), "%s/save/%s/game.ssv", savedir, savename);
	filestream_delete (name);

	Com_sprintf (name, sizeof(name), "%s/save/%s/*.sav", savedir, savename);
	SV_WipeMatching (name);
	Com_sprintf (name, sizeof(name), "%s/save/%s/*.sv2", savedir, savename);
	SV_WipeMatching (name);
}


/*
================
CopyFile
================
*/
void CopyFile (char *src, char *dst)
{
	RFILE	*f1, *f2;
	int		l;
	/* 64 KiB copy buffer: keep it off the stack for low-stack consoles.
	 * The server is single-threaded and CopyFile is not re-entrant. */
	static byte	buffer[65536];

	Com_DPrintf ("CopyFile (%s, %s)\n", src, dst);

	f1 = rfopen (src, "rb");
	if (!f1)
		return;
	f2 = rfopen (dst, "wb");
	if (!f2)
	{
		rfclose (f1);
		return;
	}

	while (1)
	{
		l = rfread (buffer, 1, sizeof(buffer), f1);
		if (!l)
			break;
		rfwrite (buffer, 1, l, f2);
	}

	rfclose (f1);
	rfclose (f2);
}


/*
================
SV_CopySaveGame
================
*/
void SV_CopySaveGame (char *src, char *dst)
{
	char	name[MAX_OSPATH], name2[MAX_OSPATH];
	int		l, len;
	char	*found;
	char  *savedir = g_save_dir;

	if (g_save_dir[0] == '\0')
		savedir = FS_Gamedir ();

	Com_DPrintf("SV_CopySaveGame(%s, %s)\n", src, dst);

	SV_WipeSavegame (dst);

	// copy the savegame over
	Com_sprintf (name, sizeof(name), "%s/save/%s/server.ssv", savedir, src);
	Com_sprintf (name2, sizeof(name2), "%s/save/%s/server.ssv", savedir, dst);
	FS_CreatePath (name2);
	CopyFile (name, name2);

	Com_sprintf (name, sizeof(name), "%s/save/%s/game.ssv", savedir, src);
	Com_sprintf (name2, sizeof(name2), "%s/save/%s/game.ssv", savedir, dst);
	CopyFile (name, name2);

	Com_sprintf (name, sizeof(name), "%s/save/%s/", savedir, src);
	len = strlen(name);
	Com_sprintf (name, sizeof(name), "%s/save/%s/*.sav", savedir, src);
	found = Sys_FindFirst(name, 0, 0 );
	while (found)
	{
		strcpy (name+len, found+len);

		Com_sprintf (name2, sizeof(name2), "%s/save/%s/%s", savedir, dst, found+len);
		CopyFile (name, name2);

		// change sav to sv2
		l = strlen(name);
		strcpy (name+l-3, "sv2");
		l = strlen(name2);
		strcpy (name2+l-3, "sv2");
		CopyFile (name, name2);

		found = Sys_FindNext( 0, 0 );
	}
	Sys_FindClose ();

	if (!strcmp (src, "current") && !strcmp (dst, "save0"))
		sv_autosave_synced = true;
}

/*
================
A save file's seal

The game's two files (game.ssv, a level's .sav) are its structures as
they are in memory, and a byte of them changed is a pointer, an index or
a count changed. Each is closed with eight bytes of ours: "Q2SL" and a
checksum of all that is before them, which the game's reader does not
read. A file that ends in a seal which is not its own is damaged and is
not given to the game; one with no seal is of a build before this, and
the game's own checks are what it has.
================
*/
static unsigned SV_SaveFileSum (RFILE *f, int length)
{
	static byte	buffer[4 + 65536];
	unsigned	sum = 0;
	int			l;

	while (length > 0)
	{
		l = (length > 65536) ? 65536 : length;
		if (rfread (buffer + 4, 1, l, f) != l)
			return ~sum;
		buffer[0] = sum & 255;
		buffer[1] = (sum >> 8) & 255;
		buffer[2] = (sum >> 16) & 255;
		buffer[3] = (sum >> 24) & 255;
		sum = Com_BlockChecksum (buffer, 4 + l);
		length -= l;
	}
	return sum;
}

static void SV_SealSaveFile (char *name)
{
	RFILE		*f;
	unsigned	sum;
	byte		seal[8];

	f = rfopen (name, "rb");
	if (!f)
		return;
	sum = SV_SaveFileSum (f, (int)filestream_get_size (f));
	rfclose (f);

	f = rfopen (name, "ab");
	if (!f)
		return;
	memcpy (seal, "Q2SL", 4);
	seal[4] = sum & 255;
	seal[5] = (sum >> 8) & 255;
	seal[6] = (sum >> 16) & 255;
	seal[7] = (sum >> 24) & 255;
	rfwrite (seal, 1, 8, f);
	rfclose (f);
}

static void SV_CheckSaveFile (char *name)
{
	RFILE		*f;
	unsigned	sum;
	byte		seal[8];
	int			length;
	qboolean	sound = true;

	f = rfopen (name, "rb");
	if (!f)
		return;		/* (the game says so) */
	length = (int)filestream_get_size (f);
	if (length >= 8 && rfseek (f, length - 8, SEEK_SET) == 0
		&& rfread (seal, 1, 8, f) == 8 && !memcmp (seal, "Q2SL", 4))
	{
		rfseek (f, 0, SEEK_SET);
		sum = SV_SaveFileSum (f, length - 8);
		sound = (seal[4] | (seal[5] << 8) | (seal[6] << 16) | ((unsigned)seal[7] << 24)) == sum;
	}
	rfclose (f);

	if (!sound)
		Com_Error (ERR_DROP, "The saved game is damaged: %s", COM_SkipPath (name));
}

/*
================
SV_UpdateAutosave

save0 from save/current: all of it, or what has changed when the rest is
known to be there (above).
================
*/
static void SV_UpdateAutosave (void)
{
	static const char *const parts[] = { "server.ssv", "game.ssv" };
	static const char *const kinds[] = { "sav", "sv2" };
	char	name[MAX_OSPATH], name2[MAX_OSPATH];
	char	*savedir = g_save_dir;
	int		i, k;

	if (!sv_autosave_synced)
	{
		SV_CopySaveGame ("current", "save0");
		return;
	}
	if (g_save_dir[0] == '\0')
		savedir = FS_Gamedir ();
	for (i=0 ; i<2 ; i++)
	{
		Com_sprintf (name, sizeof(name), "%s/save/current/%s", savedir, parts[i]);
		Com_sprintf (name2, sizeof(name2), "%s/save/save0/%s", savedir, parts[i]);
		CopyFile (name, name2);
	}
	for (i=0 ; i<sv_autosave_level_count ; i++)
		for (k=0 ; k<2 ; k++)
		{
			Com_sprintf (name, sizeof(name), "%s/save/current/%s.%s", savedir, sv_autosave_levels[i], kinds[k]);
			Com_sprintf (name2, sizeof(name2), "%s/save/save0/%s.%s", savedir, sv_autosave_levels[i], kinds[k]);
			CopyFile (name, name2);
		}
	sv_autosave_level_count = 0;
}


/*
==============
SV_WriteLevelFile

==============
*/
void SV_WriteLevelFile (void)
{
	char	name[MAX_OSPATH];
	RFILE	*f;
	char  *savedir = g_save_dir;

	if (g_save_dir[0] == '\0')
		savedir = FS_Gamedir ();

	Com_DPrintf("SV_WriteLevelFile()\n");

	Com_sprintf (name, sizeof(name), "%s/save/current/%s.sv2", savedir, sv.name);
	f = rfopen(name, "wb");
	if (!f)
	{
		Com_Printf ("Failed to open %s\n", name);
		return;
	}
	rfwrite (sv.configstrings, sizeof(sv.configstrings), 1, f);
	CM_WritePortalState (f);
	rfclose (f);

	Com_sprintf (name, sizeof(name), "%s/save/current/%s.sav", savedir, sv.name);
	ge->WriteLevel (name);
	SV_SealSaveFile (name);

	/* Record that this level legitimately exists in save/current this session
	 * so SV_CheckForSavegame() will restore it on a backtrack (rather than
	 * treating it as stale leftover from a previous game and discarding it). */
	SV_NoteLevelWritten (sv.name);
	SV_AutosaveLevel (sv.name);
}

/*
==============
SV_ReadLevelFile

==============
*/
void SV_ReadLevelFile (void)
{
	char	name[MAX_OSPATH];
	RFILE	*f;
	char  *savedir = g_save_dir;

	if (g_save_dir[0] == '\0')
		savedir = FS_Gamedir ();

	Com_DPrintf("SV_ReadLevelFile()\n");

	Com_sprintf (name, sizeof(name), "%s/save/current/%s.sv2", savedir, sv.name);
	f = rfopen(name, "rb");
	if (!f)
	{
		Com_Printf ("Failed to open %s\n", name);
		return;
	}
	FS_Read (sv.configstrings, sizeof(sv.configstrings), f);
	CM_ReadPortalState (f);
	rfclose (f);

	Com_sprintf (name, sizeof(name), "%s/save/current/%s.sav", savedir, sv.name);
	SV_CheckSaveFile (name);
	ge->ReadLevel (name);
}

/*
==============
SV_WriteServerFile

==============
*/
void SV_WriteServerFile (qboolean autosave)
{
	RFILE	*f;
	cvar_t	*var;
	char	fname[MAX_OSPATH], name[MAX_OSPATH], string[128];
	char	comment[32];
	unsigned	played;
	char  *savedir = g_save_dir;

	if (g_save_dir[0] == '\0')
		savedir = FS_Gamedir ();

	Com_DPrintf("SV_WriteServerFile(%s)\n", autosave ? "true" : "false");

	Com_sprintf (fname, sizeof(fname), "%s/save/current/server.ssv", savedir);
	f = rfopen (fname, "wb");
	if (!f)
	{
		Com_Printf ("Couldn't write %s\n", fname);
		return;
	}
	// write the comment field
	memset (comment, 0, sizeof(comment));

	if (!autosave)
	{
		/* (how long the level has been played, not the time of day:
		 * the core reads no clock but its frames) */
		played = sv.time / 1000;
		Com_sprintf (comment,sizeof(comment), "%2i:%i%i:%i%i  ", (played / 3600) % 100,
			(played / 60) % 60 / 10, (played / 60) % 10,
			played % 60 / 10, played % 10);
		Q_strlcat (comment, sv.configstrings[CS_NAME], sizeof(comment));
	}
	else
	{	// autosaved
		Com_sprintf (comment, sizeof(comment), "ENTERING %s", sv.configstrings[CS_NAME]);
	}

	rfwrite (comment, 1, sizeof(comment), f);

	// write the mapcmd
	rfwrite (svs.mapcmd, 1, sizeof(svs.mapcmd), f);

	// write all CVAR_LATCH cvars
	// these will be things like coop, skill, deathmatch, etc
	for (var = cvar_vars ; var ; var=var->next)
	{
		if (!(var->flags & CVAR_LATCH))
			continue;
		if (strlen(var->name) >= sizeof(name)-1
			|| strlen(var->string) >= sizeof(string)-1)
		{
			Com_Printf ("Cvar too long: %s = %s\n", var->name, var->string);
			continue;
		}
		memset (name, 0, sizeof(name));
		memset (string, 0, sizeof(string));
		strcpy (name, var->name);
		strcpy (string, var->string);
		rfwrite (name, 1, sizeof(name), f);
		rfwrite (string, 1, sizeof(string), f);
	}

	rfclose (f);

	// write game state
	Com_sprintf (name, sizeof(name), "%s/save/current/game.ssv", savedir);
	ge->WriteGame (name, autosave);
	SV_SealSaveFile (name);
}

/*
==============
SV_ReadServerFile

==============
*/
void SV_ReadServerFile (void)
{
	RFILE	*f;
	char	fname[MAX_OSPATH], name[4096], string[128];
	char	comment[32];
	char	mapcmd[MAX_TOKEN_CHARS];
	char  *savedir = g_save_dir;
	int readsize = sizeof(char) * 128;
	int filesize;

	if (g_save_dir[0] == '\0')
		savedir = FS_Gamedir ();

	Com_DPrintf("SV_ReadServerFile()\n");

	Com_sprintf (fname, sizeof(fname), "%s/save/current/server.ssv", savedir);
	f = rfopen (fname, "rb");
	if (!f)
	{
		Com_Printf ("Couldn't read %s\n", fname);
		return;
	}

	// figure out if this is a save from PR#45.  Subtract two first read fields
	filesize = FS_filelength(f);
	filesize = filesize - sizeof(comment) - sizeof(mapcmd);

	// set readsize if divisible by two potential MAX_OSPATH sizes from PR#45 otherwise use 128
#if defined(_XBOX1) || defined(_3DS) || defined(PSP) || defined(PS2) || defined(GEKKO)|| defined(WIIU) || defined(__PSL1GHT__) || defined(__PS3__)
	if (filesize % (640 * sizeof(char)) == 0)		// 512 + 128
		readsize = sizeof(char) * 512;
#else
	if (filesize % (4224 * sizeof(char)) == 0)	// 4096 +128
		readsize = sizeof(char) * 4096;
#endif

	// read the comment field
	FS_Read (comment, sizeof(comment), f);

	// read the mapcmd
	FS_Read (mapcmd, sizeof(mapcmd), f);

	// read all CVAR_LATCH cvars
	// these will be things like coop, skill, deathmatch, etc
	while (1)
	{
		if (!rfread (name, 1, readsize, f))
			break;
		FS_Read (string, sizeof(string), f);
		Com_DPrintf ("Set %s = %s\n", name, string);
		Cvar_ForceSet (name, string);
	}

	rfclose (f);

	// start a new game fresh with new cvars
	SV_InitGame ();

	strcpy (svs.mapcmd, mapcmd);

	// read game state
	Com_sprintf (name, sizeof(name), "%s/save/current/game.ssv", savedir);
	SV_CheckSaveFile (name);
	ge->ReadGame (name);
}


//=========================================================




/*
==================
SV_DemoMap_f

Puts the server in demo mode on a specific map/cinematic
==================
*/
void SV_DemoMap_f (void)
{
	SV_Map (true, Cmd_Argv(1), false );
}

/*
==================
SV_GameMap_f

Saves the state of the map just being exited and goes to a new map.

If the initial character of the map string is '*', the next map is
in a new unit, so the current savegame directory is cleared of
map files.

Example:

*inter.cin+jail

Clears the archived maps, plays the inter.cin cinematic, then
goes to map jail.bsp.
==================
*/
void SV_GameMap_f (void)
{
	char		*map;
	int			i;
	client_t	*cl;
	qboolean	savedInuse[MAX_CLIENTS];
	char  *savedir = g_save_dir;

	if (g_save_dir[0] == '\0')
		savedir = FS_Gamedir ();

	if (Cmd_Argc() != 2)
	{
		Com_Printf ("USAGE: gamemap <map>\n");
		return;
	}

	Com_DPrintf("SV_GameMap(%s)\n", Cmd_Argv(1));

	FS_CreatePath (va("%s/save/current/", savedir));

	// check for clearing the current savegame
	map = Cmd_Argv(1);
	if (map[0] == '*')
	{
		// wipe all the *.sav files
		SV_WipeSavegame ("current");
	}
	else
	{	// save the map just exited
		if (sv.state == ss_game)
		{
			// clear all the client inuse flags before saving so that
			// when the level is re-entered, the clients will spawn
			// at spawn points instead of occupying body shells
			for (i=0,cl=svs.clients ; i<maxclients->value; i++,cl++)
			{
				savedInuse[i] = cl->edict->inuse;
				cl->edict->inuse = false;
			}

			SV_WriteLevelFile ();

			// we must restore these for clients to transfer over correctly
			for (i=0,cl=svs.clients ; i<maxclients->value; i++,cl++)
				cl->edict->inuse = savedInuse[i];
		}
	}

	// start up the next map
	SV_Map (false, Cmd_Argv(1), false );

	// archive server state
	strncpy (svs.mapcmd, Cmd_Argv(1), sizeof(svs.mapcmd)-1);

	// copy off the level to the autosave slot
	if (!dedicated->value)
	{
		SV_WriteServerFile (true);
		SV_UpdateAutosave ();
	}
}

/*
==================
SV_Map_f

Goes directly to a given map without any savegame archiving.
For development work
==================
*/
void SV_Map_f (void)
{
	char	*map;
	char	expanded[MAX_QPATH];

	// if not a pcx, demo, or cinematic, check to make sure the level exists
	map = Cmd_Argv(1);
	if (!strstr (map, "."))
	{
		Com_sprintf (expanded, sizeof(expanded), "maps/%s.bsp", map);
		if (FS_LoadFile (expanded, NULL) == -1)
		{
			Com_Printf ("Can't find %s\n", expanded);
			return;
		}
	}

	sv.state = ss_dead;		// don't save current level when changing
	SV_WipeSavegame("current");
	SV_GameMap_f ();
}

/*
=====================================================================

  SAVEGAMES

=====================================================================
*/


/*
==============
SV_Loadgame_f

==============
*/
void SV_Loadgame_f (void)
{
	char	name[MAX_OSPATH];
	RFILE	*f;
	char	*dir;
	char  *savedir = g_save_dir;

	if (g_save_dir[0] == '\0')
		savedir = FS_Gamedir ();

	if (Cmd_Argc() != 2)
	{
		Com_Printf ("USAGE: loadgame <directory>\n");
		return;
	}

	Com_Printf ("Loading game...\n");

	dir = Cmd_Argv(1);
	if (strstr (dir, "..") || strstr (dir, "/") || strstr (dir, "\\") )
	{
		Com_Printf ("Bad savedir.\n");
	}

	// make sure the server.ssv file exists
	Com_sprintf (name, sizeof(name), "%s/save/%s/server.ssv", savedir, Cmd_Argv(1));
	f = rfopen (name, "rb");
	if (!f)
	{
		Com_Printf ("No such savegame: %s\n", name);
		return;
	}
	rfclose (f);

	SV_CopySaveGame (Cmd_Argv(1), "current");

	SV_ReadServerFile ();

	// go to the map
	sv.state = ss_dead;		// don't save current level when changing
	SV_Map (false, svs.mapcmd, true);
}



/*
==============
SV_Savegame_f

==============
*/
void SV_Savegame_f (void)
{
	char	*dir;

	if (sv.state != ss_game)
	{
		Com_Printf ("You must be in a game to save.\n");
		return;
	}

	if (Cmd_Argc() != 2)
	{
		Com_Printf ("USAGE: savegame <directory>\n");
		return;
	}

	if (Cvar_VariableValue("deathmatch"))
	{
		Com_Printf ("Can't savegame in a deathmatch\n");
		return;
	}

	if (!strcmp (Cmd_Argv(1), "current"))
	{
		Com_Printf ("Can't save to 'current'\n");
		return;
	}

	if (maxclients->value == 1 && svs.clients[0].edict->client->ps.stats[STAT_HEALTH] <= 0)
	{
		Com_Printf ("\nCan't savegame while dead!\n");
		return;
	}

	dir = Cmd_Argv(1);
	if (strstr (dir, "..") || strstr (dir, "/") || strstr (dir, "\\") )
	{
		Com_Printf ("Bad savedir.\n");
		return;
	}

	if (ge->MaySave && !ge->MaySave ())
		return;		/* (the game has said why) */

	Com_Printf ("Saving game...\n");

	// archive current level, including all client edicts.
	// when the level is reloaded, they will be shells awaiting
	// a connecting client
	SV_WriteLevelFile ();

	// save server state
	SV_WriteServerFile (false);

	// copy it off
	SV_CopySaveGame ("current", dir);

	/* (Soldier of Fortune's quick saves go round: this is the last one) */
	if (!strncmp (dir, "quick", 5) && dir[5] >= '0' && dir[5] <= '9' && !dir[6])
		Cvar_Set ("sv_quicksave_index", dir + 5);

	Com_Printf ("Done.\n");
}

//===============================================================

/*
==================
SV_Kick_f

Kick a user off of the server
==================
*/
void SV_Kick_f (void)
{
	if (!svs.initialized)
	{
		Com_Printf ("No server running.\n");
		return;
	}

	if (Cmd_Argc() != 2)
	{
		Com_Printf ("Usage: kick <userid>\n");
		return;
	}

	if (!SV_SetPlayer ())
		return;

	SV_BroadcastPrintf (PRINT_HIGH, "%s was kicked\n", sv_client->name);
	// print directly, because the dropped client won't get the
	// SV_BroadcastPrintf message
	SV_ClientPrintf (sv_client, PRINT_HIGH, "You were kicked from the game\n");
	SV_DropClient (sv_client);
	sv_client->lastmessage = svs.realtime;	// min case there is a funny zombie
}


/*
================
SV_Status_f
================
*/
void SV_Status_f (void)
{
	int			i, j, l;
	client_t	*cl;
	char		*s;
	int			ping;
	if (!svs.clients)
	{
		Com_Printf ("No server running.\n");
		return;
	}
	Com_Printf ("map              : %s\n", sv.name);

	Com_Printf ("num score ping name            lastmsg address               qport \n");
	Com_Printf ("--- ----- ---- --------------- ------- --------------------- ------\n");
	for (i=0,cl=svs.clients ; i<maxclients->value; i++,cl++)
	{
		if (!cl->state)
			continue;
		Com_Printf ("%3i ", i);
		Com_Printf ("%5i ", cl->edict->client->ps.stats[STAT_FRAGS]);

		if (cl->state == cs_connected)
			Com_Printf ("CNCT ");
		else if (cl->state == cs_zombie)
			Com_Printf ("ZMBI ");
		else
		{
			ping = cl->ping < 9999 ? cl->ping : 9999;
			Com_Printf ("%4i ", ping);
		}

		Com_Printf ("%s", cl->name);
		l = 16 - strlen(cl->name);
		for (j=0 ; j<l ; j++)
			Com_Printf (" ");

		Com_Printf ("%7i ", svs.realtime - cl->lastmessage );

		s = NET_AdrToString ( cl->netchan.remote_address);
		Com_Printf ("%s", s);
		l = 22 - strlen(s);
		for (j=0 ; j<l ; j++)
			Com_Printf (" ");
		
		Com_Printf ("%5i", cl->netchan.qport);

		Com_Printf ("\n");
	}
	Com_Printf ("\n");
}

/*
==================
SV_ConSay_f
==================
*/
void SV_ConSay_f(void)
{
	client_t *client;
	int		j;
	char	*p;
	char	text[1024];

	if (Cmd_Argc () < 2)
		return;

	strcpy (text, "console: ");
	p = Cmd_Args();

	if (*p == '"')
	{
		p++;
		p[strlen(p)-1] = 0;
	}

	strcat(text, p);

	for (j = 0, client = svs.clients; j < maxclients->value; j++, client++)
	{
		if (client->state != cs_spawned)
			continue;
		SV_ClientPrintf(client, PRINT_CHAT, "%s\n", text);
	}
}


/*
==================
SV_Heartbeat_f
==================
*/
void SV_Heartbeat_f (void)
{
	svs.last_heartbeat = -9999999;
}


/*
===========
SV_Serverinfo_f

  Examine or change the serverinfo string
===========
*/
void SV_Serverinfo_f (void)
{
	Com_Printf ("Server info settings:\n");
	Info_Print (Cvar_Serverinfo());
}


/*
===========
SV_DumpUser_f

Examine all a users info strings
===========
*/
void SV_DumpUser_f (void)
{
	if (Cmd_Argc() != 2)
	{
		Com_Printf ("Usage: info <userid>\n");
		return;
	}

	if (!SV_SetPlayer ())
		return;

	Com_Printf ("userinfo\n");
	Com_Printf ("--------\n");
	Info_Print (sv_client->userinfo);

}


/*
==============
SV_ServerRecord_f

Begins server demo recording.  Every entity and every message will be
recorded, but no playerinfo will be stored.  Primarily for demo merging.
==============
*/
void SV_ServerRecord_f (void)
{
	char	name[MAX_OSPATH];
	char	buf_data[32768];
	sizebuf_t	buf;
	int		len;
	int		i;
	char  *savedir = g_save_dir;

	if (g_save_dir[0] == '\0')
		savedir = FS_Gamedir ();

	if (Cmd_Argc() != 2)
	{
		Com_Printf ("serverrecord <demoname>\n");
		return;
	}

	if (svs.demofile)
	{
		Com_Printf ("Already recording.\n");
		return;
	}

	if (sv.state != ss_game)
	{
		Com_Printf ("You must be in a level to record.\n");
		return;
	}

	//
	// open the demo file
	//
	Com_sprintf (name, sizeof(name), "%s/demos/%s.dm2", savedir, Cmd_Argv(1));

	Com_Printf ("recording to %s.\n", name);
	FS_CreatePath (name);
	svs.demofile = rfopen (name, "wb");
	if (!svs.demofile)
	{
		Com_Printf ("ERROR: couldn't open.\n");
		return;
	}

	// setup a buffer to catch all multicasts
	SZ_Init (&svs.demo_multicast, svs.demo_multicast_buf, sizeof(svs.demo_multicast_buf));

	//
	// write a single giant fake message with all the startup info
	//
	SZ_Init (&buf, (byte *)buf_data, sizeof(buf_data));

	//
	// serverdata needs to go over for all types of servers
	// to make sure the protocol is right, and to set the gamedir
	//
	// send the serverdata
	MSG_WriteByte (&buf, svc_serverdata);
	MSG_WriteLong (&buf, PROTOCOL_VERSION);
	MSG_WriteLong (&buf, svs.spawncount);
	// 2 means server demo
	MSG_WriteByte (&buf, 2);	// demos are always attract loops
	MSG_WriteString (&buf, Cvar_VariableString ("gamedir"));
	MSG_WriteShort (&buf, -1);
	// send full levelname
	MSG_WriteString (&buf, sv.configstrings[CS_NAME]);

	for (i=0 ; i<MAX_CONFIGSTRINGS ; i++)
		if (sv.configstrings[i][0])
		{
			MSG_WriteByte (&buf, svc_configstring);
			MSG_WriteShort (&buf, i);
			MSG_WriteString (&buf, sv.configstrings[i]);
		}

	// write it to the demo file
	Com_DPrintf ("signon message length: %i\n", buf.cursize);
	len = LittleLong (buf.cursize);
	rfwrite (&len, 4, 1, svs.demofile);
	rfwrite (buf.data, buf.cursize, 1, svs.demofile);

	// the rest of the demo file will be individual frames
}


/*
==============
SV_ServerStop_f

Ends server demo recording
==============
*/
void SV_ServerStop_f (void)
{
	if (!svs.demofile)
	{
		Com_Printf ("Not doing a serverrecord.\n");
		return;
	}
	rfclose (svs.demofile);
	svs.demofile = NULL;
	Com_Printf ("Recording completed.\n");
}


/*
===============
SV_KillServer_f

Kick everyone off, possibly in preparation for a new game

===============
*/
void SV_KillServer_f (void)
{
	if (!svs.initialized)
		return;
	SV_Shutdown ("Server was killed.\n", false);
	NET_Config ( false );	// close network sockets
}

/*
===============
SV_ServerCommand_f

Let the game dll handle a command
===============
*/
void SV_ServerCommand_f (void)
{
	if (!ge)
	{
		Com_Printf ("No game loaded.\n");
		return;
	}

	ge->ServerCommand();
}

//===========================================================

/*
==================
SV_InitOperatorCommands
==================
*/
void SV_InitOperatorCommands (void)
{
	Cmd_AddCommand ("heartbeat", SV_Heartbeat_f);
	Cmd_AddCommand ("kick", SV_Kick_f);
	Cmd_AddCommand ("status", SV_Status_f);
	Cmd_AddCommand ("serverinfo", SV_Serverinfo_f);
	Cmd_AddCommand ("dumpuser", SV_DumpUser_f);

	Cmd_AddCommand ("map", SV_Map_f);
	Cmd_AddCommand ("demomap", SV_DemoMap_f);
	Cmd_AddCommand ("gamemap", SV_GameMap_f);
	Cmd_AddCommand ("setmaster", SV_SetMaster_f);

	if ( dedicated->value )
		Cmd_AddCommand ("say", SV_ConSay_f);

	Cmd_AddCommand ("serverrecord", SV_ServerRecord_f);
	Cmd_AddCommand ("serverstop", SV_ServerStop_f);

	Cmd_AddCommand ("save", SV_Savegame_f);
	Cmd_AddCommand ("load", SV_Loadgame_f);

	Cmd_AddCommand ("killserver", SV_KillServer_f);

	Cmd_AddCommand ("sv", SV_ServerCommand_f);
}

