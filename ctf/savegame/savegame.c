/*
 * Copyright (C) 1997-2001 Id Software, Inc.
 * Copyright (C) 2011 Knightmare
 * Copyright (C) 2011 Yamagi Burmeister
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or (at
 * your option) any later version.
 *
 * This program is distributed in the hope that it will be useful, but
 * WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 *
 * See the GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 59 Temple Place - Suite 330, Boston, MA
 * 02111-1307, USA.
 *
 * =======================================================================
 *
 * The saved game of Capture the Flag. The player makes none: it is what is
 * behind the image of a save state (server/sv_state.c), for where that is
 * loaded on another level or by another run of the core. What an entity or a
 * client points to is written behind it: an entity, a client or an item by its
 * number, a function by its name, a text as it is.
 *
 * =======================================================================
 */

#include <libretro_file.h>

#include "../header/local.h"

void CTF_WriteState(RFILE *f); /* g_ctf.c */
int CTF_ReadState(RFILE *f);
int CTF_GhostNum(const struct ghost_s *ghost);
struct ghost_s *CTF_GhostOf(int num);

#ifndef BUILD_DATE
#define BUILD_DATE __DATE__
#endif

field_t fields[] = {
	#include "tables/fields.h"
};

#include "tables/gamefunc_decs.h"

static const struct
{
	const char *name;
	byte *func;
} functions[] = {
	#include "tables/gamefunc_list.h"
};

#define NUM_FUNCTIONS ((int)(sizeof(functions) / sizeof(functions[0])))

/* Changed with what is written */
#define SAVE_ID "CTF-1"

typedef enum
{
	P_TEXT,
	P_EDICT,
	P_ITEM,
	P_FUNCTION,
	P_GHOST
} pointer_kind_t;

typedef struct
{
	size_t ofs;
	pointer_kind_t kind;
} pointer_t;

static const pointer_t edict_pointers[] = {
	{FOFS(classname), P_TEXT},
	{FOFS(model), P_TEXT},
	{FOFS(message), P_TEXT},
	{FOFS(target), P_TEXT},
	{FOFS(targetname), P_TEXT},
	{FOFS(killtarget), P_TEXT},
	{FOFS(team), P_TEXT},
	{FOFS(pathtarget), P_TEXT},
	{FOFS(deathtarget), P_TEXT},
	{FOFS(combattarget), P_TEXT},
	{FOFS(map), P_TEXT},
	{FOFS(target_ent), P_EDICT},
	{FOFS(goalentity), P_EDICT},
	{FOFS(movetarget), P_EDICT},
	{FOFS(chain), P_EDICT},
	{FOFS(enemy), P_EDICT},
	{FOFS(oldenemy), P_EDICT},
	{FOFS(activator), P_EDICT},
	{FOFS(groundentity), P_EDICT},
	{FOFS(teamchain), P_EDICT},
	{FOFS(teammaster), P_EDICT},
	{FOFS(mynoise), P_EDICT},
	{FOFS(mynoise2), P_EDICT},
	{FOFS(owner), P_EDICT},
	{FOFS(item), P_ITEM},
	{FOFS(prethink), P_FUNCTION},
	{FOFS(think), P_FUNCTION},
	{FOFS(blocked), P_FUNCTION},
	{FOFS(touch), P_FUNCTION},
	{FOFS(use), P_FUNCTION},
	{FOFS(pain), P_FUNCTION},
	{FOFS(die), P_FUNCTION},
	{FOFS(moveinfo.endfunc), P_FUNCTION},
	{FOFS(monsterinfo.stand), P_FUNCTION},
	{FOFS(monsterinfo.idle), P_FUNCTION},
	{FOFS(monsterinfo.search), P_FUNCTION},
	{FOFS(monsterinfo.walk), P_FUNCTION},
	{FOFS(monsterinfo.run), P_FUNCTION},
	{FOFS(monsterinfo.dodge), P_FUNCTION},
	{FOFS(monsterinfo.attack), P_FUNCTION},
	{FOFS(monsterinfo.melee), P_FUNCTION},
	{FOFS(monsterinfo.sight), P_FUNCTION},
	{FOFS(monsterinfo.checkattack), P_FUNCTION}
};

static const pointer_t client_pointers[] = {
	{CLOFS(pers.weapon), P_ITEM},
	{CLOFS(pers.lastweapon), P_ITEM},
	{CLOFS(resp.coop_respawn.weapon), P_ITEM},
	{CLOFS(resp.coop_respawn.lastweapon), P_ITEM},
	{CLOFS(newweapon), P_ITEM},
	{CLOFS(resp.ghost), P_GHOST},
	{CLOFS(ctf_grapple), P_EDICT},
	{CLOFS(chase_target), P_EDICT}
};

static const pointer_t level_pointers[] = {
	{LLOFS(changemap), P_TEXT},
	{LLOFS(sight_client), P_EDICT},
	{LLOFS(sight_entity), P_EDICT},
	{LLOFS(sound_entity), P_EDICT},
	{LLOFS(sound2_entity), P_EDICT},
	{LLOFS(current_entity), P_EDICT}
};

#define COUNT(list) ((int)(sizeof(list) / sizeof(list[0])))

/*
 * This will be called when the dll is first loaded,
 * which only happens when a new game is started or
 * a save game is loaded.
 */
void
InitGame(void)
{
	gi.dprintf("Game is starting up.\n");
	gi.dprintf("Game is ctf built on %s.\n", GAMEVERSION, BUILD_DATE);

	gun_x = gi.cvar("gun_x", "0", 0);
	gun_y = gi.cvar("gun_y", "0", 0);
	gun_z = gi.cvar("gun_z", "0", 0);
	sv_rollspeed = gi.cvar("sv_rollspeed", "200", 0);
	sv_rollangle = gi.cvar("sv_rollangle", "2", 0);
	sv_maxvelocity = gi.cvar("sv_maxvelocity", "2000", 0);
	sv_gravity = gi.cvar("sv_gravity", "800", 0);

	/* noset vars */
	dedicated = gi.cvar("dedicated", "0", CVAR_NOSET);

	/* latched vars */
	sv_cheats = gi.cvar("cheats", "0", CVAR_SERVERINFO | CVAR_LATCH);
	gi.cvar("gamename", GAMEVERSION, CVAR_SERVERINFO | CVAR_LATCH);
	gi.cvar("gamedate", BUILD_DATE, CVAR_SERVERINFO | CVAR_LATCH);
	maxclients = gi.cvar("maxclients", "4", CVAR_SERVERINFO | CVAR_LATCH);
	deathmatch = gi.cvar("deathmatch", "0", CVAR_LATCH);
	coop = gi.cvar("coop", "0", CVAR_LATCH);
	skill = gi.cvar("skill", "1", CVAR_LATCH);
	maxentities = gi.cvar("maxentities", "1024", CVAR_LATCH);

	/* This game.dll only supports deathmatch */
	if (!deathmatch->value)
	{
		gi.dprintf("Forcing deathmatch.\n");
		gi.cvar_set("deathmatch", "1");
	}

	/* force coop off */
	if (coop->value)
	{
		gi.cvar_set("coop", "0");
	}

	/* change anytime vars */
	dmflags = gi.cvar("dmflags", "0", CVAR_SERVERINFO);
	fraglimit = gi.cvar("fraglimit", "0", CVAR_SERVERINFO);
	timelimit = gi.cvar("timelimit", "0", CVAR_SERVERINFO);
	capturelimit = gi.cvar("capturelimit", "0", CVAR_SERVERINFO);
	instantweap = gi.cvar("instantweap", "0", CVAR_SERVERINFO);
	password = gi.cvar("password", "", CVAR_USERINFO);
	filterban = gi.cvar("filterban", "1", 0);
	g_select_empty = gi.cvar("g_select_empty", "0", CVAR_ARCHIVE);
	run_pitch = gi.cvar("run_pitch", "0.002", 0);
	run_roll = gi.cvar("run_roll", "0.005", 0);
	bob_up = gi.cvar("bob_up", "0.005", 0);
	bob_pitch = gi.cvar("bob_pitch", "0.002", 0);
	bob_roll = gi.cvar("bob_roll", "0.002", 0);

	/* flood control */
	flood_msgs = gi.cvar("flood_msgs", "4", 0);
	flood_persecond = gi.cvar("flood_persecond", "4", 0);
	flood_waitdelay = gi.cvar("flood_waitdelay", "10", 0);

	/* dm map list */
	sv_maplist = gi.cvar("sv_maplist", "", 0);

	/* others */
	aimfix = gi.cvar("aimfix", "0", CVAR_ARCHIVE);

	memset(&game, 0, sizeof(game));

	/* items */
	InitItems();

	Com_sprintf(game.helpmessage1, sizeof(game.helpmessage1), "");
	Com_sprintf(game.helpmessage2, sizeof(game.helpmessage2), "");

	/* initialize all entities for this game */
	game.maxentities = maxentities->value;
	g_edicts = gi.TagMalloc(game.maxentities * sizeof(g_edicts[0]), TAG_GAME);
	globals.edicts = g_edicts;
	globals.max_edicts = game.maxentities;

	/* initialize all clients for this game */
	game.maxclients = maxclients->value;
	game.clients = gi.TagMalloc(game.maxclients * sizeof(game.clients[0]), TAG_GAME);
	PMenu_Init();
	globals.num_edicts = game.maxclients + 1;

	CTFInit();
}

/* ========================================================= */

static void
SaveBad(RFILE *f, const char *what)
{
	rfclose(f);
	gi.error("Savegame %s.\n", what);
}

static void
SaveRead(RFILE *f, void *p, size_t size)
{
	if (rfread(p, size, 1, f) != 1)
	{
		SaveBad(f, "is cut short");
	}
}

static RFILE *
SaveOpen(const char *filename, const char *mode)
{
	RFILE *f = rfopen(filename, mode);

	if (!f)
	{
		gi.error("Couldn't open %s", filename);
	}

	return f;
}

/* A structure, and what it points to. A pointer's number is 0 for none, the
 * length of what follows, or one more than the number of what it points to. */
static void
WriteStruct(RFILE *f, const void *base, size_t size, const pointer_t *list,
		int count)
{
	const char *text;
	const byte *p;
	int i, k, n;

	rfwrite((void *)base, size, 1, f);

	for (i = 0; i < count; i++)
	{
		memcpy(&p, (const byte *)base + list[i].ofs, sizeof(p));
		text = NULL;
		n = 0;

		if (p)
		{
			switch (list[i].kind)
			{
				case P_TEXT:
					text = (const char *)p;
					break;
				case P_EDICT:
					n = (int)((const edict_t *)p - g_edicts) + 1;
					break;
				case P_ITEM:
					n = (int)((const gitem_t *)p - itemlist) + 1;
					break;
				case P_GHOST:
					n = CTF_GhostNum((const struct ghost_s *)p) + 1;
					break;
				case P_FUNCTION:

					for (k = 0; (k < NUM_FUNCTIONS) && (functions[k].func != p); k++)
					{
					}

					if (k == NUM_FUNCTIONS)
					{
						rfclose(f);
						gi.error("WriteStruct: function not in list, can't save game");
					}

					text = functions[k].name;
					break;
			}
		}

		if (text)
		{
			n = (int)strlen(text) + 1;
		}

		rfwrite(&n, sizeof(n), 1, f);

		if (text)
		{
			rfwrite((void *)text, n, 1, f);
		}
	}
}

static void
ReadStruct(RFILE *f, void *base, size_t size, const pointer_t *list, int count)
{
	char name[128];
	void *p;
	int i, k, n;

	SaveRead(f, base, size);

	for (i = 0; i < count; i++)
	{
		SaveRead(f, &n, sizeof(n));
		p = NULL;

		if (n)
		{
			switch (list[i].kind)
			{
				case P_TEXT:

					if ((n < 0) || (n > 0x10000))
					{
						SaveBad(f, "has a string of no length a string has");
					}

					p = gi.TagMalloc(n, TAG_LEVEL);
					SaveRead(f, p, n);
					((char *)p)[n - 1] = 0;
					break;
				case P_EDICT:

					if ((n < 0) || (n > game.maxentities))
					{
						SaveBad(f, "names an entity there is not");
					}

					p = &g_edicts[n - 1];
					break;
				case P_ITEM:

					if ((n < 0) || (n > game.num_items))
					{
						SaveBad(f, "names an item there is not");
					}

					p = &itemlist[n - 1];
					break;
				case P_GHOST:
					p = CTF_GhostOf(n - 1);

					if (!p)
					{
						SaveBad(f, "names a player there was not");
					}

					break;
				case P_FUNCTION:

					if ((n < 0) || (n > (int)sizeof(name)))
					{
						SaveBad(f, "names a function there is not");
					}

					SaveRead(f, name, n);
					name[n - 1] = 0;

					for (k = 0; (k < NUM_FUNCTIONS) && strcmp(functions[k].name, name); k++)
					{
					}

					if (k == NUM_FUNCTIONS)
					{
						SaveBad(f, "names a function there is not");
					}

					p = functions[k].func;
					break;
			}
		}

		memcpy((byte *)base + list[i].ofs, &p, sizeof(p));
	}
}

/* ========================================================= */

/*
 * The game: what lasts from level to level, and
 * the clients.
 */
void
WriteGame(const char *filename, qboolean autosave)
{
	qboolean was = game.autosaved;
	RFILE *f;
	char id[32];
	int i;

	if (!autosave)
	{
		SaveClientData();
	}

	f = SaveOpen(filename, "wb");

	memset(id, 0, sizeof(id));
	Q_strlcpy(id, SAVE_ID, sizeof(id));
	rfwrite(id, sizeof(id), 1, f);
	i = sizeof(gclient_t);
	rfwrite(&i, sizeof(i), 1, f);
	i = sizeof(edict_t);
	rfwrite(&i, sizeof(i), 1, f);

	game.autosaved = autosave;
	rfwrite(&game, sizeof(game), 1, f);
	/* (a save state is made while the game goes on: nothing of it changes) */
	game.autosaved = was;

	for (i = 0; i < game.maxclients; i++)
	{
		WriteStruct(f, &game.clients[i], sizeof(gclient_t), client_pointers,
				COUNT(client_pointers));
	}

	rfclose(f);
}

void
ReadGame(const char *filename)
{
	RFILE *f;
	char id[32];
	int sizes[2];
	int i;
	game_locals_t saved;

	f = SaveOpen(filename, "rb");

	SaveRead(f, id, sizeof(id));
	SaveRead(f, sizes, sizeof(sizes));
	id[sizeof(id) - 1] = 0;

	if (strcmp(id, SAVE_ID) || (sizes[0] != (int)sizeof(gclient_t)) ||
		(sizes[1] != (int)sizeof(edict_t)))
	{
		SaveBad(f, "from another version or architecture");
	}

	SaveRead(f, &saved, sizeof(saved));

	if ((saved.maxclients != game.maxclients) ||
		(saved.maxentities != game.maxentities) ||
		(saved.num_items != game.num_items))
	{
		SaveBad(f, "from another version or architecture");
	}

	/* (the entities, the clients and their menus are where the start of the
	 * game put them: empty) */
	saved.clients = game.clients;
	game = saved;

	for (i = 0; i < game.maxclients; i++)
	{
		ReadStruct(f, &game.clients[i], sizeof(gclient_t), client_pointers,
				COUNT(client_pointers));

		/* (a menu is opened anew; one has the scores' place) */
		if (game.clients[i].inmenu)
		{
			game.clients[i].showscores = false;
		}

		game.clients[i].menu = NULL;
		game.clients[i].inmenu = false;

		if ((game.clients[i].pers.selected_item < -1) ||
			(game.clients[i].pers.selected_item >= game.num_items))
		{
			game.clients[i].pers.selected_item = -1;
		}

		if ((game.clients[i].ammo_index < 0) ||
			(game.clients[i].ammo_index >= game.num_items))
		{
			game.clients[i].ammo_index = 0;
		}
	}

	rfclose(f);
}

/* ========================================================== */

/*
 * The level: its entities, the players' too, and
 * the match on it (which a level that starts clears).
 */
void
WriteLevel(const char *filename)
{
	RFILE *f;
	int i;

	f = SaveOpen(filename, "wb");

	WriteStruct(f, &level, sizeof(level), level_pointers, COUNT(level_pointers));

	for (i = 0; i < globals.num_edicts; i++)
	{
		if (!g_edicts[i].inuse)
		{
			continue;
		}

		rfwrite(&i, sizeof(i), 1, f);
		WriteStruct(f, &g_edicts[i], sizeof(edict_t), edict_pointers,
				COUNT(edict_pointers));
	}

	i = -1;
	rfwrite(&i, sizeof(i), 1, f);
	CTF_WriteState(f);
	rfclose(f);
}

/*
 * SpawnEntities was called on the level as it was when it was started, the
 * server has cleared the world links since, and no clients are connected.
 */
void
ReadLevel(const char *filename)
{
	RFILE *f;
	edict_t *ent;
	int i;

	f = SaveOpen(filename, "rb");

	gi.FreeTags(TAG_LEVEL);
	memset(g_edicts, 0, game.maxentities * sizeof(g_edicts[0]));
	globals.num_edicts = game.maxclients + 1;

	ReadStruct(f, &level, sizeof(level), level_pointers, COUNT(level_pointers));

	for ( ; ; )
	{
		SaveRead(f, &i, sizeof(i));

		if (i == -1)
		{
			break;
		}

		if ((i < 0) || (i >= game.maxentities))
		{
			SaveBad(f, "names an entity there is not");
		}

		if (i >= globals.num_edicts)
		{
			globals.num_edicts = i + 1;
		}

		ent = &g_edicts[i];
		ReadStruct(f, ent, sizeof(*ent), edict_pointers, COUNT(edict_pointers));
		ent->client = NULL;

		if ((i > 0) && (i <= game.maxclients))
		{
			ent->client = game.clients + i - 1;
		}

		/* let the server rebuild world links for this ent */
		memset(&ent->area, 0, sizeof(ent->area));
		gi.linkentity(ent);
	}

	if (!CTF_ReadState(f))
	{
		SaveBad(f, "is cut short");
	}

	rfclose(f);

	/* mark all clients as unconnected */
	for (i = 0; i < game.maxclients; i++)
	{
		g_edicts[i + 1].client = game.clients + i;
		game.clients[i].pers.connected = false;
	}
}
