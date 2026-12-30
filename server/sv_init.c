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

server_static_t	svs;				// persistant server info
server_t		sv;					// local server

/* SV_CheckForSavegame() must only restore a save/current/<map>.sav that
 * legitimately belongs to *this* game session, never a leftover from a
 * previous game. The on-disk wipe at new-game start is supposed to remove the
 * old files, but it cannot be relied on for correctness: a frontend VFS / host
 * path quirk that leaves a file behind would resurrect an entire dead level
 * (every monster already killed) and can drop a restored monster on top of the
 * player's fresh spawn point. So the restore decision is gated in memory:
 *
 *   * sv_current_from_load - the save/current contents came from loading a
 *     savegame, so every level in it is ours to restore.
 *   * sv_session_levels[]  - maps we wrote to save/current this session by
 *     *leaving* them (a real backtrack within a unit). Restoring one of these
 *     is the intended Quake II persistence; restoring anything else is stale.
 *
 * A brand-new game starts with neither set, so its first visit to every level
 * spawns fresh (and deletes the stale file defensively), while genuine
 * backtracking still restores. This also covers reaching the first level
 * through an intro cinematic ("map *ntro.cin+demo1"): the cinematic was never
 * written this session, so it spawns fresh too. */
#define SV_MAX_SESSION_LEVELS	64
static char		sv_session_levels[SV_MAX_SESSION_LEVELS][MAX_QPATH];
static int		sv_session_level_count = 0;
static qboolean	sv_current_from_load   = false;

void SV_ResetSessionLevels (void)
{
	sv_session_level_count = 0;
	sv_current_from_load   = false;
}

void SV_NoteLevelWritten (const char *mapname)
{
	int i;

	for (i = 0; i < sv_session_level_count; i++)
		if (!strcmp (sv_session_levels[i], mapname))
			return;

	if (sv_session_level_count < SV_MAX_SESSION_LEVELS)
	{
		strncpy (sv_session_levels[sv_session_level_count], mapname, MAX_QPATH - 1);
		sv_session_levels[sv_session_level_count][MAX_QPATH - 1] = '\0';
		sv_session_level_count++;
	}
}

static qboolean SV_LevelWrittenThisSession (const char *mapname)
{
	int i;

	for (i = 0; i < sv_session_level_count; i++)
		if (!strcmp (sv_session_levels[i], mapname))
			return true;

	return false;
}

/*
================
SV_FindIndex

================
*/
int SV_FindIndex (char *name, int start, int max, qboolean create)
{
	int		i;
	
	if (!name || !name[0])
		return 0;

	for (i=1 ; i<max && sv.configstrings[start+i][0] ; i++)
		if (!strcmp(sv.configstrings[start+i], name))
			return i;

	if (!create)
		return 0;

	/* (a level that names more than there is room for goes without the
	 * last of them, not down) */
	if (i == max)
	{
		Com_Printf ("*Index: overflow: no room for %s\n", name);
		return 0;
	}

	strncpy (sv.configstrings[start+i], name, sizeof(sv.configstrings[i]));

	if (sv.state != ss_loading)
	{	// send the update to everyone
		SZ_Clear (&sv.multicast);
		MSG_WriteChar (&sv.multicast, svc_configstring);
		MSG_WriteShort (&sv.multicast, start+i);
		MSG_WriteString (&sv.multicast, name);
		SV_Multicast (vec3_origin, MULTICAST_ALL_R);
	}

	return i;
}


int SV_ModelIndex (char *name)
{
	return SV_FindIndex (name, CS_MODELS, MAX_MODELS, true);
}

/* a model of Soldier of Fortune's, by the numbers of game/soldier/sf_models.h */
int SV_GhoulIndex (char *name)
{
	return SV_FindIndex (name, CS_GENERAL, 256, true);
}

int SV_SoundIndex (char *name)
{
	return SV_FindIndex (name, CS_SOUNDS, MAX_SOUNDS, true);
}

int SV_ImageIndex (char *name)
{
	return SV_FindIndex (name, CS_IMAGES, MAX_IMAGES, true);
}


/*
================
SV_CreateBaseline

Entity baselines are used to compress the update messages
to the clients -- only the fields that differ from the
baseline will be transmitted
================
*/
void SV_CreateBaseline (void)
{
	edict_t			*svent;
	int				entnum;	

	for (entnum = 1; entnum < ge->num_edicts ; entnum++)
	{
		svent = EDICT_NUM(entnum);
		if (!svent->inuse)
			continue;
		if (!svent->s.modelindex && !svent->s.sound && !svent->s.effects)
			continue;
		svent->s.number = entnum;

		//
		// take current state as baseline
		//
		VectorCopy (svent->s.origin, svent->s.old_origin);
		sv.baselines[entnum] = svent->s;
	}
}

extern char g_save_dir[1024];

/* (for a save state, which has them all in it) The levels save/current holds
 * by right: the name of the @i-th, 0 after the last. After a load that is any
 * that is there */
int SV_SessionLevel (int i, char *name, int size)
{
	char	*savedir = g_save_dir[0] ? g_save_dir : FS_Gamedir ();
	char	*found = NULL;

	if (!sv_current_from_load)
	{
		if (i >= sv_session_level_count)
			return 0;
		Q_strlcpy (name, sv_session_levels[i], size);
		return 1;
	}
	if (!i)
		found = Sys_FindFirst (va ("%s/save/current/*.sav", savedir), 0, 0);
	else
		found = Sys_FindNext (0, 0);
	if (!found)
	{
		Sys_FindClose ();
		return 0;
	}
	Q_strlcpy (name, COM_SkipPath (found), size);
	if (strrchr (name, '.'))
		*strrchr (name, '.') = 0;
	return 1;
}

/*
=================
SV_CheckForSavegame
=================
*/
void SV_CheckForSavegame (void)
{
	char     name[MAX_OSPATH];
	RFILE     *f;
	int      i;
	qboolean left;
	char     mapchecksum[MAX_QPATH];
	char     *savedir = g_save_dir;

	if (g_save_dir[0] == '\0')
		savedir = FS_Gamedir ();

	if (sv_noreload->value)
		return;

	if (Cvar_VariableValue ("deathmatch") && !SV_StateStarts ())
		return;

	Com_sprintf (name, sizeof(name), "%s/save/current/%s.sav", savedir, sv.name);

	/* Only restore this level if save/current is legitimately ours this
	 * session: a loaded savegame populated it, or we wrote this level on
	 * leaving it (a backtrack within the unit). Anything else is leftover
	 * from a previous game that the new-game wipe failed to remove -
	 * restoring it would revive the whole dead level and could spawn a
	 * monster on top of the player. Delete it so it can never be restored,
	 * then spawn fresh. */
	if (!sv.loadgame && !sv_current_from_load
		&& !SV_LevelWrittenThisSession (sv.name))
	{
		int		k;

		/* (one that is there to delete may be in the autosave slot too:
		 * the slot is then made anew, not added to) */
		for (k=0 ; k<2 ; k++)
		{
			Com_sprintf (name, sizeof(name), "%s/save/current/%s.%s", savedir, sv.name, k ? "sv2" : "sav");
			f = rfopen (name, "rb");
			if (f)
			{
				rfclose (f);
				filestream_delete (name);
				SV_AutosaveStale ();
			}
		}
		return;
	}

	f = rfopen (name, "rb");
	if (!f)
		return;		// no savegame

	rfclose (f);

	SV_ClearWorld ();

	/* (the checksum is the one of the map that was loaded just now, not
	 * the one the file was written with) */
	strcpy (mapchecksum, sv.configstrings[CS_MAPCHECKSUM]);

	// get configstrings and areaportals
	SV_ReadLevelFile ();

	strcpy (sv.configstrings[CS_MAPCHECKSUM], mapchecksum);

	/* A level file with no client in it was written as the level was left,
	 * and the autosave of the way back in holds it as it was left: loaded,
	 * it is run for the ten seconds it was run for then, or what was moving
	 * as the player left is moving where the player is put. */
	left = true;
	for (i=0 ; i<maxclients->value ; i++)
		if (EDICT_NUM(i+1)->inuse)
			left = false;

	if (!sv.loadgame || left)
	{	// coming back to a level after being in a different
		// level, so run it for ten seconds

		// rlava2 was sending too many lightstyles, and overflowing the
		// reliable data. temporarily changing the server state to loading
		// prevents these from being passed down.
		server_state_t		previousState;		// PGM

		previousState = sv.state;				// PGM
		sv.state = ss_loading;					// PGM
		for (i=0 ; i<100 ; i++)
			ge->RunFrame ();

		sv.state = previousState;				// PGM
	}
}


/*
================
SV_SpawnServer

Change the server to a new map, taking all connected
clients along with it.

================
*/
void SV_SpawnServer (char *server, char *spawnpoint, server_state_t serverstate, qboolean attractloop, qboolean loadgame)
{
	int			i;
	unsigned	checksum;

	if (attractloop)
		Cvar_Set ("paused", "0");

	Com_Printf ("------- Server Initialization -------\n");

	Com_DPrintf ("SpawnServer: %s\n",server);
	SV_StateLevel ();
	if (sv.demofile)
		rfclose (sv.demofile);

	svs.spawncount++;		// any partially connected client will be
							// restarted
	sv.state = ss_dead;
	Com_SetServerState (sv.state);

	// wipe the entire per-level structure
	memset (&sv, 0, sizeof(sv));
	svs.realtime = 0;
	sv.loadgame = loadgame;
	sv.attractloop = attractloop;

	// save name for levels that don't set message
	strcpy (sv.configstrings[CS_NAME], server);
	if (Cvar_VariableValue ("deathmatch"))
	{
		sprintf(sv.configstrings[CS_AIRACCEL], "%g", sv_airaccelerate->value);
		pm_airaccelerate = sv_airaccelerate->value;
	}
	else
	{
		strcpy(sv.configstrings[CS_AIRACCEL], "0");
		pm_airaccelerate = 0;
	}

	pm_sof = Cvar_VariableValue ("sof") != 0;
	SZ_Init (&sv.multicast, sv.multicast_buf, sizeof(sv.multicast_buf));

	strcpy (sv.name, server);

	// leave slots at start for clients only
	for (i=0 ; i<maxclients->value ; i++)
	{
		// needs to reconnect
		if (svs.clients[i].state > cs_connected)
			svs.clients[i].state = cs_connected;
		svs.clients[i].lastframe = -1;
	}

	sv.time = 1000;
	
	strcpy (sv.name, server);
	strcpy (sv.configstrings[CS_NAME], server);

	Ghoul_BeginLevel ();
	if (serverstate != ss_game)
	{
		sv.models[1] = CM_LoadMap ("", false, &checksum);	// no real map
	}
	else
	{
		Com_sprintf (sv.configstrings[CS_MODELS+1],sizeof(sv.configstrings[CS_MODELS+1]),
			"maps/%s.bsp", server);
		sv.models[1] = CM_LoadMap (sv.configstrings[CS_MODELS+1], false, &checksum);
	}
	Com_sprintf (sv.configstrings[CS_MAPCHECKSUM],sizeof(sv.configstrings[CS_MAPCHECKSUM]),
		"%i", checksum);

	//
	// clear physics interaction links
	//
	SV_ClearWorld ();
	
	for (i=1 ; i< CM_NumInlineModels() ; i++)
	{
		Com_sprintf (sv.configstrings[CS_MODELS+1+i], sizeof(sv.configstrings[CS_MODELS+1+i]),
			"*%i", i);
		sv.models[i+1] = CM_InlineModel (sv.configstrings[CS_MODELS+1+i]);
	}

	//
	// spawn the rest of the entities on the map
	//	

	// precache and static commands can be issued during
	// map initialization
	sv.state = ss_loading;
	Com_SetServerState (sv.state);

	// load and spawn all other entities
	ge->SpawnEntities ( sv.name, CM_EntityString(), spawnpoint );

	// run two frames to allow everything to settle
	ge->RunFrame ();
	ge->RunFrame ();

	// all precaches are complete
	sv.state = serverstate;
	Com_SetServerState (sv.state);
	
	// create a baseline for more efficient communications
	SV_CreateBaseline ();

	// check for a savegame
	SV_CheckForSavegame ();
	SV_StateStarted ();

	// set serverinfo variable
	Cvar_FullSet ("mapname", sv.name, CVAR_SERVERINFO | CVAR_NOSET);

	Com_Printf ("-------------------------------------\n");
}

/*
==============
SV_InitGame

A brand new game has been started
==============
*/
void SV_InitGame (void)
{
	int		i;
	edict_t	*ent;
	char	idmaster[32];

	/* "A brand new game has been started" - reset the per-session level
	 * tracking so SV_CheckForSavegame() treats every level as a fresh first
	 * visit and won't restore a stale save/current level left over from a
	 * previous game over it. */
	SV_ResetSessionLevels ();
	SV_StateNewGame ();

	if (svs.initialized)
	{
		// cause any connected clients to reconnect
		SV_Shutdown ("Server restarted\n", true);
	}
	else
	{
		// make sure the client is down
		CL_Drop ();
		SCR_BeginLoadingPlaque ();
	}

	// get any latched variable changes (maxclients, etc)
	Cvar_GetLatchedVars ();

	svs.initialized = true;

	if (Cvar_VariableValue ("coop") && Cvar_VariableValue ("deathmatch"))
	{
		Com_Printf("Deathmatch and Coop both set, disabling Coop\n");
		Cvar_FullSet ("coop", "0",  CVAR_SERVERINFO | CVAR_LATCH);
	}

	// dedicated servers are can't be single player and are usually DM
	// so unless they explicity set coop, force it to deathmatch
	if (dedicated->value)
	{
		if (!Cvar_VariableValue ("coop"))
			Cvar_FullSet ("deathmatch", "1",  CVAR_SERVERINFO | CVAR_LATCH);
	}

	// init clients
	if (Cvar_VariableValue ("deathmatch"))
	{
		if (maxclients->value <= 1)
			Cvar_FullSet ("maxclients", "8", CVAR_SERVERINFO | CVAR_LATCH);
		else if (maxclients->value > MAX_CLIENTS)
			Cvar_FullSet ("maxclients", va("%i", MAX_CLIENTS), CVAR_SERVERINFO | CVAR_LATCH);
	}
	else if (Cvar_VariableValue ("coop"))
	{
		if (maxclients->value <= 1 || maxclients->value > 4)
			Cvar_FullSet ("maxclients", "4", CVAR_SERVERINFO | CVAR_LATCH);
#ifdef COPYPROTECT
		if (!sv.attractloop && !dedicated->value)
			Sys_CopyProtect ();
#endif
	}
	else	// non-deathmatch, non-coop is one player
	{
		Cvar_FullSet ("maxclients", "1", CVAR_SERVERINFO | CVAR_LATCH);
#ifdef COPYPROTECT
		if (!sv.attractloop)
			Sys_CopyProtect ();
#endif
	}

	svs.spawncount = Com_Rand();
	svs.clients = Z_Malloc (sizeof(client_t)*maxclients->value);
	svs.num_client_entities = maxclients->value*UPDATE_BACKUP*64;
	svs.client_entities = Z_Malloc (sizeof(entity_state_t)*svs.num_client_entities);

	// init network stuff
	NET_Config ( (maxclients->value > 1) );

	// heartbeats will always be sent to the id master
	svs.last_heartbeat = -99999;		// send immediately
	Com_sprintf(idmaster, sizeof(idmaster), "192.246.40.37:%i", PORT_MASTER);
	NET_StringToAdr (idmaster, &master_adr[0]);

	// init game
	SV_InitGameProgs ();
	for (i=0 ; i<maxclients->value ; i++)
	{
		ent = EDICT_NUM(i+1);
		ent->s.number = i+1;
		svs.clients[i].edict = ent;
		memset (&svs.clients[i].lastcmd, 0, sizeof(svs.clients[i].lastcmd));
	}
}


/* Heretic II's films: what is behind one's name, "" for nothing, or NULL
 * where the level is none. Behind a "+" is the level that follows, and
 * behind an "@" the menu that does. */
static char *SV_AfterFilm (char *levelstring)
{
	size_t	n = strcspn (levelstring, "+@");

	if (n < 4 || Q_strncasecmp (levelstring + n - 4, ".smk", 4))
		return NULL;
	return levelstring + n;
}

/* The command that brings up the menu behind a film: the file that names
 * it is the game's, and no other command is taken from it */
static char *SV_MenuAfterFilm (const char *after)
{
	size_t	n;

	if (*after != '@')
		return "disconnect\nmenu_main\n";
	n = strspn (after + 1, "abcdefghijklmnopqrstuvwxyz_");
	if (after[1 + n] || strncmp (after + 1, "menu_", 5) || !Cmd_Exists ((char *)after + 1))
		return "disconnect\nmenu_main\n";
	return va("disconnect\n%s\n", after + 1);
}

static qboolean SV_HasFilm (const char *levelstring, size_t n)
{
	char	name[MAX_QPATH];
	RFILE	*file;

	Com_sprintf (name, sizeof(name), "video/%.*s", (int)n, levelstring);
	FS_FOpenFile (name, &file);
	if (!file)
		return false;
	FS_FCloseFile (file);
	return true;
}

/*
======================
SV_Map

  the full syntax is:

  map [*]<map>$<startspot>+<nextserver>

command from the console or progs.
Map can also be a.cin, .pcx, or .dm2 file
Nextserver is used to allow a cinematic to play, then proceed to
another level:

	map tram.cin+jail_e3
======================
*/
void SV_Map (qboolean attractloop, char *levelstring, qboolean loadgame)
{
	char	level[MAX_QPATH];
	char	*ch;
	int		l;
	char	spawnpoint[MAX_QPATH];
	qboolean	film = false;

	sv.loadgame = loadgame;
	sv.attractloop = attractloop;

	/* A load populated save/current from the chosen savegame, so every level
	 * in it is legitimate to restore for the rest of this session (until the
	 * next brand-new game resets the tracking via SV_InitGame). */
	if (loadgame)
		sv_current_from_load = true;

	if (sv.state == ss_dead && !sv.loadgame)
	{
		/* A brand-new game is starting (not a load, not an in-unit	*/
		/* level change). Wipe any leftover "current" persistent		*/
		/* level state so SV_CheckForSavegame() can't restore it over	*/
		/* the freshly spawned map (which would resurrect dead enemies	*/
		/* and skip the worldspawn CD-track trigger).					*/
		SV_WipeSavegame ("current");
		SV_InitGame ();	// the game is just starting
	}

	/* (one of Heretic II's films that is not there: what comes after it is
	 * gone to at once) */
	while ((ch = SV_AfterFilm (levelstring)) != NULL)
	{
		film = SV_HasFilm (levelstring, ch - levelstring);
		if (film)
			break;
		if (*ch != '+')
		{
			Cbuf_AddText (SV_MenuAfterFilm (ch));
			return;
		}
		levelstring = ch + 1;
	}

	strcpy (level, levelstring);

	// if there is a + in the map, set nextserver to the remainder
	ch = strstr(level, "+");
	if (ch)
	{
		*ch = 0;
			Cvar_Set ("nextserver", va("gamemap \"%s\"", ch+1));
	}
	else if (film)
	{
		ch = SV_AfterFilm (level);
		Cvar_Set ("nextserver", SV_MenuAfterFilm (ch));
		*ch = 0;
	}
	else
		Cvar_Set ("nextserver", "");

	//ZOID special hack for end game screen in coop mode
	if (Cvar_VariableValue ("coop") && !Q_stricmp(level, "victory.pcx"))
		Cvar_Set ("nextserver", "gamemap \"*base1\"");

	// if there is a $, use the remainder as a spawnpoint
	ch = strstr(level, "$");
	if (ch)
	{
		*ch = 0;
		strcpy (spawnpoint, ch+1);
	}
	else
		spawnpoint[0] = 0;

	// skip the end-of-unit flag if necessary
	if (level[0] == '*')
	{
		char tmp[MAX_QPATH];
		strcpy (tmp, level+1);
		strcpy (level, tmp);
	}

	l = strlen(level);
	if (film || (l > 4 && !strcmp (level+l-4, ".cin")))
	{
		SCR_BeginLoadingPlaque ();			// for local system
		SV_BroadcastCommand ("changing\n");
		SV_SpawnServer (level, spawnpoint, ss_cinematic, attractloop, loadgame);
	}
	else if (l > 4 && !strcmp (level+l-4, ".dm2") )
	{
		SCR_BeginLoadingPlaque ();			// for local system
		SV_BroadcastCommand ("changing\n");
		SV_SpawnServer (level, spawnpoint, ss_demo, attractloop, loadgame);
	}
	else if (l > 4 && !strcmp (level+l-4, ".pcx") )
	{
		SCR_BeginLoadingPlaque ();			// for local system
		SV_BroadcastCommand ("changing\n");
		SV_SpawnServer (level, spawnpoint, ss_pic, attractloop, loadgame);
	}
	else
	{
		SCR_BeginLoadingPlaque ();			// for local system
		SV_BroadcastCommand ("changing\n");
		SV_SendClientMessages ();
		SV_SpawnServer (level, spawnpoint, ss_game, attractloop, loadgame);
		Cbuf_CopyToDefer ();
	}

	SV_BroadcastCommand ("reconnect\n");
}
