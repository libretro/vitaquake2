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

/* (the panels are the client's, client/cl_sofhud.c) */
const char *
SF_StatusBar(void)
{
	return "sofhud "
		"if 27 "
		"	xv 0 yt 52 cstring2 \"MISSION OBJECTIVES UPDATED\" "
		"endif "
		"if 26 "
		"	xv 0 yv 100 cstring2 \"Mission failed\" "
		"endif "
		"if 28 "
		"	xv 100 yt 36 string2 \"Countdown\" xv 180 time 28 "
		"endif ";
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
		ent->style = st.noweapons ? SF_UNARMED : (st.setweapons == 1) ? SF_GIVEN : 0;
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

