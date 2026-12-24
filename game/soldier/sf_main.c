/*
 * This file is part of vitaQuakeII and is distributed under the terms of
 * the GNU General Public License, version 2 or later (see LICENSE).
 */

/* Soldier of Fortune in the base game's module: what is Soldier of Fortune's
 * own, used when the game's directory is its "base" and the files there are
 * not Heretic II's. The rest - doors, lifts, triggers, the player's
 * movement - is the base game's, which it was built from. */

#include "../header/local.h"

qboolean sof_active;

/* (its frame has room for a bar of 125 by 10) */
const char *sf_statusbar =
	"xl 4 yb -36 picn frame_health "
	"xl 35 yb -27 gauge 1 125 10 "
	"if 2 "
	"	xr -132 yb -66 pic 2 "
	"	xr -110 yb -28 snum 6 "
	"	xr -73 yb -47 num 2 3 "
	"endif "
	/* (armor) */
	"if 5 "
	"	xl 164 yb -28 snum 5 "
	"endif ";

void
SF_Init(void)
{
	cvar_t *dir = gi.cvar("game", "", 0);
	cvar_t *sof = gi.cvar("sof", "0", 0);

	sof_active = sof->value && !Q_stricmp(dir->string, "base");
	if (sof_active)
	{
		gi.dprintf("Soldier of Fortune in the base game's module.\n");
	}
}

/* An entity of the level's that is Soldier of Fortune's own. False: the base
 * game knows it, or nothing does. */
qboolean
SF_Spawn(edict_t *ent)
{
	return SF_SpawnProp(ent) || SF_SpawnPerson(ent) || SF_SpawnItem(ent) || SF_SpawnWorld(ent);
}

