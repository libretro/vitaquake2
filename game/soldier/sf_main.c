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

/* (how much of health and armor there is, is how much is seen of a picture) */
static const char *sf_bar_left =
	"xl 7 yb -38 part frame_health 3 1 155 27 "
	"xl 33 yb -27 gauge 1 health 2 3 124 9 "
	"xl 23 yb -38 gauge 5 armor 57 1 141 12 "
	"blink 1 1 24 "
	"	xl 19 yb -29 part frame_health 181 10 7 7 "
	"endif "
	/* (the alarm: how far it is up, of 115, and that it is all up) */
	"if 25 "
	"	xl 7 yb -11 part frame_stealth 3 0 152 10 "
	"	xl 28 yb -8 meter 25 frame_stealth 24 19 115 4 "
	"endif "
	"blink 25 101 101 "
	"	xl 144 yb -8 part frame_stealth 140 19 12 5 "
	"endif ";
static const char *sf_bar_rest =
	"if 2 "
	"	xr -132 yb -66 pic 2 "
	"	xr -110 yb -28 snum 6 "
	"	xr -73 yb -47 num 2 3 "
	"endif "
	"if 27 "
	"	xv 0 yt 52 cstring2 \"MISSION OBJECTIVES UPDATED\" "
	"endif "
	"if 26 "
	"	xv 0 yv 100 cstring2 \"Mission failed\" "
	"endif "
	"if 28 "
	"	xv 100 yt 36 string2 \"Countdown\" xv 180 time 28 "
	"endif "
	/* (what is used next, and how many) */
	"if 9 "
	"	xr -205 yb -68 pic 9 "
	"	xr -170 yb -28 snum 10 "
	"endif ";

const char *
SF_StatusBar(void)
{
	static char bar[1024];

	Com_sprintf(bar, sizeof(bar), "%s%s", sf_bar_left, sf_bar_rest);
	return bar;
}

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
	if (!strcmp(ent->classname, "worldspawn"))
	{
		SF_ClearScripts();
		SF_ClearEffects();
		SF_PrecacheEffects();
		SF_LevelSounds(st.musicset, st.startmusic);
		SF_AlarmLevel(st.spawns);
		SF_LevelScript(st.script);
		SF_MayLose(st.maxdeadhostages);
		ent->style = st.noweapons ? SF_UNARMED : 0;
		return false;
	}

	if (st.sp_message && !ent->message)
	{
		ent->message = SF_Message(st.sp_message);
	}

	/* (what the scripts call it) */
	if (st.scripttarget && !ent->map)
	{
		ent->map = st.scripttarget;
	}

	/* (how somebody goes to a corner, and what he does there: these two
	 * have no other use for the fields) */
	if (!strcmp(ent->classname, "path_corner") || !strcmp(ent->classname, "point_combat"))
	{
		char does[6 * 64];
		int i;

		ent->deathtarget = st.does[0];
		does[0] = 0;

		for (i = 1; i < 7; i++)
		{
			if (st.does[i])
			{
				Q_strlcat(does, does[0] ? " " : "", sizeof(does));
				Q_strlcat(does, st.does[i], sizeof(does));
			}
		}

		ent->combattarget = does[0] ? G_CopyString(does) : NULL;
		return false;
	}

	return SF_SpawnTrigger(ent) || SF_SpawnVehicle(ent) || SF_SpawnScript(ent) || SF_SpawnSound(ent) || SF_SpawnEffect(ent) || SF_SpawnGun(ent) || SF_SpawnProp(ent) || SF_SpawnPerson(ent) || SF_SpawnItem(ent) || SF_SpawnWorld(ent);
}

