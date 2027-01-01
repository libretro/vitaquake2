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

/* (the one level that has its own for him) */
static const struct { const char *item; int count; } sf_given[] = {
	{ "item_weapon_knife", 1 }, { "item_weapon_pistol1", 1 }, { "item_weapon_shotgun", 1 },
	{ "item_ammo_sp_pistol", 128 }, { "item_ammo_sp_shotgun", 32 }, { "item_equip_armor", 100 },
	{ "item_equip_c4", 2 }, { "item_equip_flashpack", 5 }
};

/* He has what was chosen, and nothing else. */
void
SF_Outfit(gclient_t *client)
{
	cvar_t *chosen = gi.cvar("sof_outfit", "0", 0);
	gitem_t *item, *best = NULL;
	int i, count;

	if ((g_edicts->style & SF_GIVEN) && !deathmatch->value)
	{
		gi.cvar_set("sof_outfit", "0");
		memset(client->pers.inventory, 0, sizeof(client->pers.inventory));

		for (i = 0; i < (int)(sizeof(sf_given) / sizeof(sf_given[0])); i++)
		{
			item = FindItemByClassname((char *)sf_given[i].item);

			if (!item)
			{
				continue;
			}

			client->pers.inventory[ITEM_INDEX(item)] = sf_given[i].count;

			if (i < 3)
			{
				SF_FillClip(client, item);
				best = item;
			}
		}

		client->pers.weapon = best;
		client->pers.selected_item = best ? ITEM_INDEX(best) : 0;
		return;
	}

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
	"stat_guyskilled", "stat_friendlieskilled", "stat_headshots", "stat_throatshots", "stat_nutshots",
	"stat_gibs", "stat_savesused", "stat_cashearned", "stat_playedtime"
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

/* ------------------------------------------------------------- the skill */

/* What each of the five skills is: how much they are up to, how many of
 * them come, how many saves there are in a level, whether cheating is meant
 * to be, and how little is carried. A sixth is whatever the player chose
 * (menus/m_game2.rmf). The fourth has the toughest of them: so it is. */
static const struct { int tough, spawning, saving, cheats, carried; } sf_skills[] = {
	{ 0, 0, -1, 1, 0 }, { 1, 1, 8, 1, 1 }, { 2, 2, 5, 1, 2 }, { 4, 3, 2, 0, 3 }, { 3, 4, 0, 0, 4 }
};
#define SF_SKILLS ((int)(sizeof(sf_skills) / sizeof(sf_skills[0])))

static const char *sf_chosen[] = { "sk_toughness", "sk_spawning", "sk_saving", "sk_maxencum" };

static int
SF_Chosen(int which)
{
	/* (latched: saved with a game, as the skill is) */
	return (int)gi.cvar((char *)sf_chosen[which], (which == 2) ? "-1" : "2", CVAR_LATCH)->value;
}

void
SF_SetSkill(void)
{
	int s = (int)skill->value, i;

	for (i = 0; i < 4; i++)
	{
		SF_Chosen(i);
	}

	if ((s >= 0) && (s < SF_SKILLS))
	{
		gi.cvar_forceset((char *)sf_chosen[0], va("%i", sf_skills[s].tough));
		gi.cvar_forceset((char *)sf_chosen[1], va("%i", sf_skills[s].spawning));
		gi.cvar_forceset((char *)sf_chosen[2], va("%i", sf_skills[s].saving));
		gi.cvar_forceset((char *)sf_chosen[3], va("%i", sf_skills[s].carried));
	}
}

static int
SF_FromTo(int v, int least, int most)
{
	return (v < least) ? least : (v > most) ? most : v;
}

int
SF_Tough(void)
{
	return SF_FromTo(SF_Chosen(0), 0, 4);
}

int
SF_Spawning(void)
{
	return SF_FromTo(SF_Chosen(1), 0, 4);
}

/* (a pistol is 1, and none more than 3) */
int
SF_CarryMost(void)
{
	static const int most[] = { 0, 10, 7, 5, 5 };

	return deathmatch->value ? 0 : most[SF_FromTo(SF_Chosen(3), 0, 4)];
}

/* What money is worth: more, the harder it is made */
static float
SF_Worth(void)
{
	int s = (int)skill->value, saves = SF_Chosen(2), spawning = SF_Spawning(), tough = SF_Tough();
	int carried = SF_CarryMost();
	float worth = (saves < 0) ? 0.4f : saves ? 1 - saves * 0.05f : 2;

	if (((s >= 0) && (s < SF_SKILLS)) ? sf_skills[s].cheats : (sv_cheats->value != 0))
	{
		worth *= 0.5f;
	}

	worth = !spawning ? worth * 0.3f : (spawning == 4) ? worth * 4 : worth + spawning * 0.3f;
	worth = !tough ? worth * 0.3f : (tough == 4) ? worth * 3 : worth + tough * 0.4f;
	worth *= carried ? 10.0f / carried : 0.5f;
	return (worth < 0.2f) ? 0.2f : worth;
}

void
SF_Earn(int money)
{
	*SF_Count(SF_CASH) = (int)(*SF_Count(SF_CASH) + money * SF_Worth());
}

/* ------------------------------------------------------------- his saves */

/* How many are left in this level, below nothing: as many as he likes */
static int
SF_SavesLeft(void)
{
	int all = SF_Chosen(2), left = all - *SF_Count(SF_SAVES);

	return (all < 0) ? -1 : (left < 0) ? 0 : left;
}

/* He is about to: it is counted first, so that the game that is saved has
 * it. (strip/singleplr.sp has what he is told.) */
qboolean
SF_MaySave(void)
{
	edict_t *player = &g_edicts[1];
	int left;

	if (!sof_active || !player->client)
	{
		return true;
	}

	left = SF_SavesLeft();

	if (!left)
	{
		SF_Tell(player, 0x602);
		return false;
	}

	(*SF_Count(SF_SAVES))++;

	if (left == 1)
	{
		SF_Tell(player, 0x605);
	}
	else if (left == 2)
	{
		SF_Tell(player, 0x603);
	}
	else if (left > 2)
	{
		SF_TellNumber(player, 0x604, left - 1);
	}

	return true;
}

static void
SF_TellSavesLeft(void)
{
	char line[64];
	int left = SF_SavesLeft();

	if (left >= 0)
	{
		Com_sprintf(line, sizeof(line), "%i", left);
	}
	else if (!SF_Line(0x60D, line, sizeof(line)))
	{
		Q_strlcpy(line, "Unlimited", sizeof(line));
	}

	gi.cvar("menu_savesleft", "", 0);
	gi.cvar_forceset("menu_savesleft", line);
	gi.dprintf("Saves left : %s\n", line);
}

/* How he has done: in this level and, behind the mark that a menu has its
 * other colour from, in all of them. done: this level is over. */
static void
SF_TellStats(qboolean done)
{
	cvar_t *base, *added;
	int i, here, all;

	if (done)
	{
		added = gi.cvar("stat_moneyadd", "0", 0);
		*SF_Count(SF_CASH) += (int)added->value;
		gi.cvar_forceset("stat_moneyadd", "0");
	}

	for (i = 0; i <= SF_COUNTS; i++)
	{
		base = SF_Base(i);
		here = (i < SF_COUNTS) ? *SF_Count(i) : (int)(level.time - *SF_CountedSince());
		all = (int)base->value + here;
		gi.cvar_forceset((char *)sf_stats[i], (i < SF_COUNTS) ? va("%i \x1f(%i)", here, all) :
				va("%i:%02i:%02i \x1f(%i:%02i:%02i)", here / 3600, here / 60 % 60, here % 60,
					all / 3600, all / 60 % 60, all % 60));

		if (done)
		{
			gi.cvar_forceset(base->name, va("%i", all));

			if (i < SF_COUNTS)
			{
				*SF_Count(i) = 0;
			}
		}
	}

	if (done)
	{
		*SF_CountedSince() = level.time;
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

	if (!strcmp(what, "savesleft"))
	{
		SF_TellSavesLeft();
		return true;
	}

	return false;
}
