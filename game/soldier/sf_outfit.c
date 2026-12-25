/*
 * This file is part of vitaQuakeII and is distributed under the terms of
 * the GNU General Public License, version 2 or later (see LICENSE).
 */

/* Soldier of Fortune: what the menus and the game tell each other, by
 * console variables: what the player has, what he takes on a mission, and
 * how he has done. */

#include "../header/local.h"

/* qcommon/files.c */
int FS_LoadFile(char *path, void **buffer);

static const char *sf_kit[][2] = {
	{ "knife", "item_weapon_knife" },
	{ "pistol1", "item_weapon_pistol1" },
	{ "pistol2", "item_weapon_pistol2" },
	{ "shotgun", "item_weapon_shotgun" },
	{ "sniper", "item_weapon_sniper_rifle" },
	{ "assault", "item_weapon_assault_rifle" },
	{ "mpistol", "item_weapon_machinepistol" },
	{ "machinegun", "item_weapon_machinegun" },
	{ "slugger", "item_weapon_autoshotgun" },
	{ "flamegun", "item_weapon_flamegun" },
	{ "rocket", "item_weapon_rocketlauncher" },
	{ "mpg", "item_weapon_microwavepulse" },
	{ "a9mm", "item_ammo_sp_pistol" },
	{ "a44", "item_ammo_sp_pistol2" },
	{ "a556", "item_ammo_sp_auto" },
	{ "shells", "item_ammo_sp_shotgun" },
	{ "slug", "item_ammo_sp_slug" },
	{ "rockets", "item_ammo_sp_rocket" },
	{ "battery", "item_ammo_sp_battery" },
	{ "fuel", "item_ammo_sp_gas" },
	{ "armor", "item_equip_armor" },
	{ "medkit", "item_equip_medkit" },
	{ "fpak", "item_equip_flashpack" },
	{ "c4", "item_equip_c4" },
	{ "goggles", "item_equip_light_goggles" },
	{ "grenade", "item_equip_grenade" }
};

#define SF_KIT ((int)(sizeof(sf_kit) / sizeof(sf_kit[0])))
#define SF_KNIFE 0
#define SF_GUNS 12

/* the game's own menus are there for what is between two missions */
qboolean
SF_HasMenus(void)
{
	return !deathmatch->value && !coop->value && (FS_LoadFile("menus/main.rmf", NULL) > 0);
}

/* He has what was chosen, and nothing else. */
void
SF_Outfit(gclient_t *client)
{
	cvar_t *chosen = gi.cvar("sof_outfit", "0", 0);
	gitem_t *item, *best = NULL;
	int i, count;

	if (!chosen->value || deathmatch->value)
	{
		return;
	}

	gi.cvar_set("sof_outfit", "0");
	memset(client->pers.inventory, 0, sizeof(client->pers.inventory));

	for (i = 0; i < SF_KIT; i++)
	{
		count = (int)gi.cvar((char *)sf_kit[i][0], "0", 0)->value;
		item = FindItemByClassname((char *)sf_kit[i][1]);

		/* (a knife he has anyway) */
		if (!item || ((count <= 0) && (i != SF_KNIFE)))
		{
			continue;
		}

		client->pers.inventory[ITEM_INDEX(item)] = (i < SF_GUNS) ? 1 : (count > 999) ? 999 : count;

		if (i < SF_GUNS)
		{
			SF_FillClip(client, item);
			best = item;
		}
	}

	client->pers.weapon = best;
	client->pers.selected_item = best ? ITEM_INDEX(best) : 0;
	client->pers.health = client->pers.max_health;
}

/* What was counted in the levels before is in variables of the same names
 * and _base, which are saved with a game as what is latched is. They are
 * made before there is play. */
static const char *sf_stats[SF_COUNTS + 1] = {
	"stat_guyskilled", "stat_friendlieskilled", "stat_headshots", "stat_playedtime"
};

static cvar_t *
SF_Base(int stat)
{
	return gi.cvar(va("%s_base", sf_stats[stat]), "0", CVAR_LATCH);
}

void
SF_KeepCounts(void)
{
	int i;

	for (i = 0; sof_active && (i <= SF_COUNTS); i++)
	{
		SF_Base(i);
	}
}

/* how he has done until now; done: this level is over */
static void
SF_TellStats(qboolean done)
{
	sf_counts_t *counts = SF_Counts();
	cvar_t *base;
	int i, all;

	for (i = 0; i <= SF_COUNTS; i++)
	{
		base = SF_Base(i);
		all = (int)base->value + ((i < SF_COUNTS) ? counts->of[i] : (int)(level.time - counts->since));
		gi.cvar_forceset((char *)sf_stats[i], (i < SF_COUNTS) ? va("%i", all) :
				va("%i:%02i:%02i", all / 3600, all / 60 % 60, all % 60));

		if (done)
		{
			gi.cvar_forceset(base->name, va("%i", all));
		}
	}

	if (done)
	{
		memset(counts, 0, sizeof(*counts));
		counts->since = level.time;
	}
}

/* What a menu asks for. False: it is no such thing. */
qboolean
SF_MenuAsks(const char *what)
{
	edict_t *player = &g_edicts[1];
	gitem_t *item;
	int i;

	if (!sof_active)
	{
		return false;
	}

	if (!strcmp(what, "updateinven"))
	{
		for (i = 0; player->client && (i < SF_KIT); i++)
		{
			item = FindItemByClassname((char *)sf_kit[i][1]);
			gi.cvar_set((char *)sf_kit[i][0], va("%i", item ? player->client->pers.inventory[ITEM_INDEX(item)] : 0));
		}

		return true;
	}

	if (!strcmp(what, "getgamestats") || !strcmp(what, "updateinvfinal"))
	{
		SF_TellStats(!strcmp(what, "updateinvfinal"));
		return true;
	}

	return !strcmp(what, "savesleft");
}
