/*
 * Heretic II in the base game's module: what lies in a level to be
 * picked up, the locks that ask for some of it, the shrines, and the
 * status bar that shows it.
 *
 * The items come after the base game's in the item list, and only when
 * Heretic II is played: a saved game of Quake II knows the list it had.
 * What the weapons do is in h2_weapon.c, and the defensive spells in
 * h2_defense.c.
 */

#include "../header/local.h"
#include "h2_fx.h"

extern gitem_t itemlist[];
extern int combat_armor_index;
extern int body_armor_index;
extern void InitTrigger(edict_t *self);
extern qboolean Pickup_Key(edict_t *ent, edict_t *other);

#define H2_MANA_MAX 100
#define STAT_H2_OFFENSIVE 20
#define STAT_H2_DEFENSIVE 21
#define STAT_H2_LEADER 30

static int h2_offensive, h2_defensive;	/* (the mana's places in the list) */

static qboolean H2_PickupHealth(edict_t *ent, edict_t *other);
static qboolean H2_PickupMana(edict_t *ent, edict_t *other);
static qboolean H2_PickupAmmo(edict_t *ent, edict_t *other);
static qboolean H2_PickupWeapon(edict_t *ent, edict_t *other);
static void H2_UsePuzzle(edict_t *ent, gitem_t *item);

/*
 * quantity is how much of itself one gives, ammo what comes with it. tag
 * is what each kind needs of it: which mana (1 offensive, 2 defensive),
 * the most arrows to be carried, or for a puzzle's piece the line of
 * gamemsg.txt that asks for it.
 */
static const gitem_t h2_items[] = {
	{
		"item_health_half", H2_PickupHealth, NULL, NULL, NULL,
		"player/gethealth.wav",
		"models/items/health/healthsmall/tris.fm", EF_ROTATE,
		NULL, "i_health", "Health vial", 3, 10, NULL, 0, 0, NULL, 0, ""
	},
	{
		"item_health_full", H2_PickupHealth, NULL, NULL, NULL,
		"player/gethealth.wav",
		"models/items/health/healthbig/tris.fm", EF_ROTATE,
		NULL, "i_health", "Health potion", 3, 30, NULL, 0, 0, NULL, 0, ""
	},
	{
		"item_mana_offensive_half", H2_PickupMana, NULL, NULL, NULL,
		"player/picup.wav",
		"models/items/mana/half/tris.fm", EF_ROTATE,
		NULL, "green-mana", "Offensive mana", 3, 20, NULL, 0, 0, NULL, 1, ""
	},
	{
		"item_mana_offensive_full", H2_PickupMana, NULL, NULL, NULL,
		"player/picup.wav",
		"models/items/mana/full/tris.fm", EF_ROTATE,
		NULL, "green-mana", "Large offensive mana", 3, 40, NULL, 0, 0, NULL, 1, ""
	},
	{
		"item_mana_defensive_half", H2_PickupMana, NULL, NULL, NULL,
		"player/picup.wav",
		"models/items/mana/half/tris.fm", EF_ROTATE,
		NULL, "blue-mana", "Defensive mana", 3, 20, NULL, 0, 0, NULL, 2, ""
	},
	{
		"item_mana_defensive_full", H2_PickupMana, NULL, NULL, NULL,
		"player/picup.wav",
		"models/items/mana/full/tris.fm", EF_ROTATE,
		NULL, "blue-mana", "Large defensive mana", 3, 40, NULL, 0, 0, NULL, 2, ""
	},
	{
		"item_mana_combo_half", H2_PickupMana, NULL, NULL, NULL,
		"player/picup.wav",
		"models/items/mana/combo/tris.fm", EF_ROTATE,
		NULL, "green-mana", "Combined mana", 3, 30, NULL, 0, 0, NULL, 3, ""
	},
	{
		"item_ammo_hellstaff", H2_PickupAmmo, NULL, NULL, NULL,
		"player/picup.wav",
		"models/items/Ammo/Hellstaff/tris.fm", EF_ROTATE,
		NULL, "i_ammo-hellstaff", "Hellorbs", 3, 50, NULL, 0, 0, NULL, 200, ""
	},
	{
		"item_ammo_redrain", H2_PickupAmmo, NULL, NULL, NULL,
		"player/picup.wav",
		"models/items/Ammo/RedRain/tris.fm", EF_ROTATE,
		NULL, "i_ammo-redrain", "Storm arrows", 3, 5, NULL, 0, 0, NULL, 30, ""
	},
	{
		"item_ammo_phoenix", H2_PickupAmmo, NULL, NULL, NULL,
		"player/picup.wav",
		"models/items/Ammo/Phoenix/tris.fm", EF_ROTATE,
		NULL, "i_ammo-phoen", "Phoenix arrows", 3, 5, NULL, 0, 0, NULL, 20, ""
	},
	{
		"item_weapon_hellstaff", H2_PickupWeapon, H2_UseWeapon, NULL, H2_WeaponThink,
		"player/getweapon.wav",
		"models/items/Weapons/Hellstaff/tris.fm", EF_ROTATE,
		NULL, "i_hell", "Hellstaff", 3, 1, "Hellorbs", IT_WEAPON | IT_STAY_COOP, 0, NULL, 0, ""
	},
	{
		"item_weapon_redrain_bow", H2_PickupWeapon, H2_UseWeapon, NULL, H2_WeaponThink,
		"player/getweapon.wav",
		"models/items/Weapons/Bow/tris.fm", EF_ROTATE,
		NULL, "i_rain", "Storm bow", 3, 1, "Storm arrows", IT_WEAPON | IT_STAY_COOP, 0, NULL, 0, ""
	},
	{
		"item_weapon_phoenixbow", H2_PickupWeapon, H2_UseWeapon, NULL, H2_WeaponThink,
		"player/getweapon.wav",
		"models/items/Weapons/Bow/tris.fm", EF_ROTATE,
		NULL, "i_phoen", "Phoenix bow", 3, 1, "Phoenix arrows", IT_WEAPON | IT_STAY_COOP, 0, NULL, 0, ""
	},
	{
		"item_weapon_magicmissile", H2_PickupWeapon, H2_UseWeapon, NULL, H2_WeaponThink,
		"player/getweapon.wav",
		"models/items/Weapons/array/tris.fm", EF_ROTATE,
		NULL, "i_array", "Thunder blast", 3, 3, "Offensive mana", IT_WEAPON | IT_STAY_COOP, 0, NULL, 0, ""
	},
	{
		"item_weapon_sphereofannihilation", H2_PickupWeapon, H2_UseWeapon, NULL, H2_WeaponThink,
		"player/getweapon.wav",
		"models/items/Weapons/Sphere/tris.fm", EF_ROTATE,
		NULL, "i_sphere", "Sphere of annihilation", 3, 7, "Offensive mana", IT_WEAPON | IT_STAY_COOP, 0, NULL, 0, ""
	},
	{
		"item_weapon_maceballs", H2_PickupWeapon, H2_UseWeapon, NULL, H2_WeaponThink,
		"player/getweapon.wav",
		"models/items/Weapons/Maceballs/tris.fm", EF_ROTATE,
		NULL, "i_mace", "Iron doom", 3, 12, "Offensive mana", IT_WEAPON | IT_STAY_COOP, 0, NULL, 0, ""
	},
	{
		"item_weapon_firewall", H2_PickupWeapon, H2_UseWeapon, NULL, H2_WeaponThink,
		"player/getweapon.wav",
		"models/items/Weapons/Firewall/tris.fm", EF_ROTATE,
		NULL, "i_fwall", "Firewall", 3, 5, "Offensive mana", IT_WEAPON | IT_STAY_COOP, 0, NULL, 0, ""
	},
	{
		"item_defense_ringofrepulsion", H2_PickupWeapon, H2_UseSpell, NULL, NULL,
		"player/getweapon.wav",
		"models/items/Defense/Repulsion/tris.fm", EF_ROTATE,
		NULL, "i_ring", "Ring of repulsion", 3, 5, NULL, IT_STAY_COOP, 0, NULL, 0, ""
	},
	{
		"item_defense_shield", H2_PickupWeapon, H2_UseSpell, NULL, NULL,
		"player/getweapon.wav",
		"models/items/Defense/lightshield/tris.fm", EF_ROTATE,
		NULL, "i_shield", "Lightning shield", 3, 20, NULL, IT_STAY_COOP, 0, NULL, 0, ""
	},
	{
		"item_defense_teleport", H2_PickupWeapon, H2_UseSpell, NULL, NULL,
		"player/getweapon.wav",
		"models/items/Defense/Teleport/tris.fm", EF_ROTATE,
		NULL, "i_tele", "Teleport", 3, 15, NULL, IT_STAY_COOP, 0, NULL, 0, ""
	},
	{
		"item_defense_polymorph", H2_PickupWeapon, H2_UseSpell, NULL, NULL,
		"player/getweapon.wav",
		"models/items/Defense/Polymorph/tris.fm", EF_ROTATE,
		NULL, "i_morph", "Morph ovum", 3, 30, NULL, IT_STAY_COOP, 0, NULL, 0, ""
	},
	{
		"item_defense_meteorbarrier", H2_PickupWeapon, H2_UseSpell, NULL, NULL,
		"player/getweapon.wav",
		"models/items/Defense/Meteorbarrier/tris.fm", EF_ROTATE,
		NULL, "i_meteor", "Meteor swarm", 3, 20, NULL, IT_STAY_COOP, 0, NULL, 0, ""
	},
	{
		"item_puzzle_townkey", Pickup_Key, H2_UsePuzzle, NULL, NULL,
		"player/picup.wav",
		"models/items/puzzles/townkey/tris.fm", EF_ROTATE,
		NULL, "p_townkey", "Town key", 3, 0, NULL, IT_STAY_COOP | IT_KEY, 0, NULL, 87, ""
	},
	{
		"item_puzzle_cog", Pickup_Key, H2_UsePuzzle, NULL, NULL,
		"player/picup.wav",
		"models/items/puzzles/cog/tris.fm", EF_ROTATE,
		NULL, "p_cog", "Cog", 3, 0, NULL, IT_STAY_COOP | IT_KEY, 0, NULL, 88, ""
	},
	{
		"item_puzzle_shield", Pickup_Key, H2_UsePuzzle, NULL, NULL,
		"player/picup.wav",
		"models/items/puzzles/shield/tris.fm", EF_ROTATE,
		NULL, "p_shield", "Warrior's shield", 3, 0, NULL, IT_STAY_COOP | IT_KEY, 0, NULL, 89, ""
	},
	{
		"item_puzzle_potion", Pickup_Key, H2_UsePuzzle, NULL, NULL,
		"player/picup.wav",
		"models/items/puzzles/potion/tris.fm", EF_ROTATE,
		NULL, "p_potion", "Potion", 3, 0, NULL, IT_STAY_COOP | IT_KEY, 0, NULL, 90, ""
	},
	{
		"item_puzzle_plazacontainer", Pickup_Key, H2_UsePuzzle, NULL, NULL,
		"player/picup.wav",
		"models/items/puzzles/plazajug/tris.fm", EF_ROTATE,
		NULL, "p_plazajug", "Container", 3, 0, NULL, IT_STAY_COOP | IT_KEY, 0, NULL, 91, ""
	},
	{
		"item_puzzle_slumcontainer", Pickup_Key, H2_UsePuzzle, NULL, NULL,
		"player/picup.wav",
		"models/items/puzzles/jugfull/tris.fm", EF_ROTATE,
		NULL, "p_jugfill", "Full container", 3, 0, NULL, IT_STAY_COOP | IT_KEY, 0, NULL, 92, ""
	},
	{
		"item_puzzle_crystal", Pickup_Key, H2_UsePuzzle, NULL, NULL,
		"player/picup.wav",
		"models/items/puzzles/crystalshard/tris.fm", EF_ROTATE,
		NULL, "p_crystal", "Sea crystal", 3, 0, NULL, IT_STAY_COOP | IT_KEY, 0, NULL, 93, ""
	},
	{
		"item_puzzle_canyonkey", Pickup_Key, H2_UsePuzzle, NULL, NULL,
		"player/picup.wav",
		"models/items/puzzles/hivekey/tris.fm", EF_ROTATE,
		NULL, "p_canyonkey", "Hive key", 3, 0, NULL, IT_STAY_COOP | IT_KEY, 0, NULL, 94, ""
	},
	{
		"item_puzzle_hive2amulet", Pickup_Key, H2_UsePuzzle, NULL, NULL,
		"player/picup.wav",
		"models/items/puzzles/amulet/tris.fm", EF_ROTATE,
		NULL, "p_tcheckrikbust", "Amulet", 3, 0, NULL, IT_STAY_COOP | IT_KEY, 0, NULL, 95, ""
	},
	{
		"item_puzzle_hive2spear", Pickup_Key, H2_UsePuzzle, NULL, NULL,
		"player/picup.wav",
		"models/items/puzzles/spear/tris.fm", EF_ROTATE,
		NULL, "p_spear", "Spear", 3, 0, NULL, IT_STAY_COOP | IT_KEY, 0, NULL, 96, ""
	},
	{
		"item_puzzle_hive2gem", Pickup_Key, H2_UsePuzzle, NULL, NULL,
		"player/picup.wav",
		"models/items/puzzles/tcheckrikgem/tris.fm", EF_ROTATE,
		NULL, "p_tcheckrikgem", "Heart gem", 3, 0, NULL, IT_STAY_COOP | IT_KEY, 0, NULL, 97, ""
	},
	{
		"item_puzzle_minecartwheel", Pickup_Key, H2_UsePuzzle, NULL, NULL,
		"player/picup.wav",
		"models/items/puzzles/wheel/tris.fm", EF_ROTATE,
		NULL, "p_wheel", "Mine cart wheel", 3, 0, NULL, IT_STAY_COOP | IT_KEY, 0, NULL, 98, ""
	},
	{
		"item_puzzle_ore", Pickup_Key, H2_UsePuzzle, NULL, NULL,
		"player/picup.wav",
		"models/items/puzzles/oreunrefined/tris.fm", EF_ROTATE,
		NULL, "p_oreunrefined", "Ore", 3, 0, NULL, IT_STAY_COOP | IT_KEY, 0, NULL, 99, ""
	},
	{
		"item_puzzle_refinedore", Pickup_Key, H2_UsePuzzle, NULL, NULL,
		"player/picup.wav",
		"models/items/puzzles/orerefined/tris.fm", EF_ROTATE,
		NULL, "p_orerefined", "Refined ore", 3, 0, NULL, IT_STAY_COOP | IT_KEY, 0, NULL, 100, ""
	},
	{
		"item_puzzle_dungeonkey", Pickup_Key, H2_UsePuzzle, NULL, NULL,
		"player/picup.wav",
		"models/items/puzzles/dungeonkey/tris.fm", EF_ROTATE,
		NULL, "p_dungeonkey", "Dungeon key", 3, 0, NULL, IT_STAY_COOP | IT_KEY, 0, NULL, 101, ""
	},
	{
		"item_puzzle_cloudkey", Pickup_Key, H2_UsePuzzle, NULL, NULL,
		"player/picup.wav",
		"models/items/puzzles/cloudkey/tris.fm", EF_ROTATE,
		NULL, "p_cloudkey", "Fortress key", 3, 0, NULL, IT_STAY_COOP | IT_KEY, 0, NULL, 102, ""
	},
	{
		"item_puzzle_highpriestesskey", Pickup_Key, H2_UsePuzzle, NULL, NULL,
		"player/picup.wav",
		"models/items/puzzles/queenkey/tris.fm", EF_ROTATE,
		NULL, "p_queenkey", "Key of the mothers", 3, 0, NULL, IT_STAY_COOP | IT_KEY, 0, NULL, 103, ""
	},
	{
		"item_puzzle_highpriestesssymbol", Pickup_Key, H2_UsePuzzle, NULL, NULL,
		"player/picup.wav",
		"models/items/puzzles/hiveidol/tris.fm", EF_ROTATE,
		NULL, "p_hiveidol", "Idol", 3, 0, NULL, IT_STAY_COOP | IT_KEY, 0, NULL, 104, ""
	},
	{
		"item_puzzle_tome", Pickup_Key, H2_UsePuzzle, NULL, NULL,
		"player/picup.wav",
		"models/items/puzzles/book/tris.fm", EF_ROTATE,
		NULL, "p_tomepower", "Tome", 3, 0, NULL, IT_STAY_COOP | IT_KEY, 0, NULL, 105, ""
	},
	{
		"item_puzzle_tavernkey", Pickup_Key, H2_UsePuzzle, NULL, NULL,
		"player/picup.wav",
		"models/items/puzzles/townkey/tris.fm", EF_ROTATE,
		NULL, "p_tavernkey", "Tavern key", 3, 0, NULL, IT_STAY_COOP | IT_KEY, 0, NULL, 106, ""
	},
	{
		"weapon_h2staff", NULL, H2_UseWeapon, NULL, H2_WeaponThink,
		NULL,
		NULL, 0,
		NULL, "i_staff", "Staff", 3, 0, NULL, IT_WEAPON | IT_STAY_COOP, 0, NULL, 0, ""
	},
	{
		"weapon_h2fist", NULL, H2_UseWeapon, NULL, H2_WeaponThink,
		NULL,
		NULL, 0,
		NULL, "i_fball", "Flying fist", 3, 2, "Offensive mana", IT_WEAPON | IT_STAY_COOP, 0, NULL, 0, ""
	},
	{
		"item_defense_powerup", H2_PickupWeapon, H2_UseSpell, NULL, NULL,
		"player/getweapon.wav",
		"models/spells/book/tris.fm", EF_ROTATE,
		NULL, "i_tome", "Tome of power", 3, 60, NULL, IT_STAY_COOP, 0, NULL, 0, ""
	},
};

/*
 * Puts Heretic II's items in the list from "first" on: how many there
 * are then.
 */
int
H2_InitItems(gitem_t *list, int first)
{
	int count = (int)(sizeof(h2_items) / sizeof(h2_items[0]));

	memcpy(&list[first], h2_items, sizeof(h2_items));
	/* (offensive and defensive mana are held as their smaller pickups) */
	h2_offensive = first + 2;
	h2_defensive = first + 4;
	return first + count;
}

/* ------------------------------------------------------------- pickups */

/* (in a deathmatch it is back after a while) */
static qboolean
H2_Taken(edict_t *ent)
{
	if (deathmatch->value && !(ent->spawnflags & DROPPED_ITEM))
	{
		SetRespawn(ent, 30);
	}

	return true;
}

/* (adds to what is carried, no more than the most: false if it is full) */
static qboolean
H2_Add(edict_t *player, int index, int count, int max)
{
	int *have = &player->client->pers.inventory[index];

	if (*have >= max)
	{
		return false;
	}

	*have = (*have + count > max) ? max : *have + count;
	return true;
}

static qboolean
H2_PickupHealth(edict_t *ent, edict_t *other)
{
	if (other->health >= other->max_health)
	{
		return false;
	}

	other->health += ent->item->quantity;

	if (other->health > other->max_health)
	{
		other->health = other->max_health;
	}

	return H2_Taken(ent);
}

static qboolean
H2_PickupMana(edict_t *ent, edict_t *other)
{
	qboolean taken = false;

	if (ent->item->tag & 1)
	{
		taken = H2_Add(other, h2_offensive, ent->item->quantity, H2_MANA_MAX);
	}

	if ((ent->item->tag & 2) &&
		H2_Add(other, h2_defensive, ent->item->quantity, H2_MANA_MAX))
	{
		taken = true;
	}

	return taken ? H2_Taken(ent) : false;
}

static qboolean
H2_PickupAmmo(edict_t *ent, edict_t *other)
{
	return H2_Add(other, ITEM_INDEX(ent->item), ent->item->quantity, ent->item->tag) ?
		H2_Taken(ent) : false;
}

/* (a weapon, or a spell: one is enough, but it brings its ammunition) */
static qboolean
H2_PickupWeapon(edict_t *ent, edict_t *other)
{
	gitem_t *ammo = ent->item->ammo ? FindItem(ent->item->ammo) : NULL;
	qboolean taken;

	taken = H2_Add(other, ITEM_INDEX(ent->item), 1, 1);

	/* (a new weapon is taken in hand) */
	if (taken && (ent->item->flags & IT_WEAPON))
	{
		H2_UseWeapon(other, ent->item);
	}
	/* (and a new spell is the one that is used) */
	else if (taken)
	{
		other->client->pers.selected_item = ITEM_INDEX(ent->item);
	}

	/* (a spell's is mana, which it does not bring) */
	if (ammo && strncmp(ammo->classname, "item_ammo_", 10))
	{
		ammo = NULL;
	}

	if (ammo && H2_Add(other, ITEM_INDEX(ammo), ammo->quantity, ammo->tag))
	{
		taken = true;
	}

	return taken ? H2_Taken(ent) : false;
}

/*
 * An item's start: on the floor under it, or (NO_DROP, or a place too
 * tight for it) where the level put it.
 */
void
H2_ItemStart(edict_t *ent)
{
	trace_t tr;
	vec3_t dest;
	qboolean stays;

	if (!ent)
	{
		return;
	}

	stays = (ent->spawnflags & 2) && (ent->item->flags & IT_KEY);
	ent->spawnflags = 0;
	gi.setmodel(ent, ent->item->world_model);
	VectorSet(ent->mins, -15, -15, -15);
	VectorSet(ent->maxs, 15, 15, 15);
	ent->solid = SOLID_TRIGGER;
	ent->movetype = MOVETYPE_TOSS;
	ent->touch = Touch_Item;

	if (!stays)
	{
		VectorCopy(ent->s.origin, dest);
		dest[2] -= 128;
		tr = gi.trace(ent->s.origin, ent->mins, ent->maxs, dest, ent, MASK_SOLID);

		if (tr.startsolid)
		{
			stays = true;
		}
		else
		{
			VectorCopy(tr.endpos, ent->s.origin);
		}
	}

	/* (a weapon is longer than the box is deep: it is held above the
	   floor, as far as there is room, and the box still reaches down) */
	if (!stays && !strncmp(ent->classname, "item_weapon_", 12))
	{
		VectorCopy(ent->s.origin, dest);
		dest[2] += strstr(ent->classname, "bow") ? 43 :
			strstr(ent->classname, "hellstaff") ? 27 : 10;
		tr = gi.trace(ent->s.origin, ent->mins, ent->maxs, dest, ent, MASK_SOLID);
		ent->mins[2] -= tr.endpos[2] - ent->s.origin[2];
		VectorCopy(tr.endpos, ent->s.origin);
		stays = true;
	}

	if (stays)
	{
		ent->movetype = MOVETYPE_NONE;
	}

	gi.linkentity(ent);
}

static void
H2_SetItem(edict_t *ent, gitem_t *item)
{
	ent->item = item;
	ent->s.effects = item->world_model_flags;
	ent->s.renderfx = RF_GLOW;

	/* (one model, a skin for each of two items) */
	if (strstr(item->classname, "mana_defensive") || strstr(item->classname, "phoenixbow"))
	{
		ent->s.skinnum = 1;
	}
}

/*
 * Spawns ent if it is one of Heretic II's items: false if it is not.
 */
qboolean
H2_SpawnItem(edict_t *ent)
{
	gitem_t *item;

	if (strncmp(ent->classname, "item_", 5))
	{
		return false;
	}

	item = FindItemByClassname(ent->classname);

	if (!item)
	{
		return false;
	}

	PrecacheItem(item);

	if (!strncmp(ent->classname, "item_defense_", 13))
	{
		H2_DefensePrecache();
	}

	if (deathmatch->value && ((int)dmflags->value & DF_NO_HEALTH) &&
		(item->pickup == H2_PickupHealth))
	{
		G_FreeEdict(ent);
		return true;
	}

	/* (the first is COOP_ONLY for all but a puzzle's piece) */
	if ((ent->spawnflags & 1) && !(item->flags & IT_KEY) && !coop->value)
	{
		G_FreeEdict(ent);
		return true;
	}

	H2_SetItem(ent, item);
	ent->nextthink = level.time + 2 * FRAMETIME; /* (after the solids) */
	ent->think = H2_ItemStart;
	return true;
}

/*
 * item_spitter: throws out what its target names, when it is used.
 */
void
H2_SpitterUse(edict_t *self, edict_t *other /* unused */, edict_t *activator /* unused */)
{
	gitem_t *item;
	edict_t *thing;
	int i;

	if (!self || !self->target)
	{
		return;
	}

	item = FindItemByClassname(self->target);

	if (!item)
	{
		return;
	}

	for (i = 0; i < self->count; i++)
	{
		thing = G_Spawn();
		thing->classname = item->classname;
		thing->spawnflags = DROPPED_ITEM;
		H2_SetItem(thing, item);
		gi.setmodel(thing, item->world_model);
		VectorSet(thing->mins, -8, -8, -8);
		VectorSet(thing->maxs, 8, 8, 8);
		VectorCopy(self->s.origin, thing->s.origin);
		thing->solid = SOLID_TRIGGER;
		thing->movetype = MOVETYPE_TOSS;
		thing->touch = Touch_Item;
		VectorSet(thing->velocity, crandom() * 80, crandom() * 80, 200);
		gi.linkentity(thing);
	}
}

void
H2_item_spitter(edict_t *ent)
{
	gitem_t *item = ent->target ? FindItemByClassname(ent->target) : NULL;

	if (item)
	{
		PrecacheItem(item);
	}

	if ((ent->count < 1) || (ent->count > 16))
	{
		ent->count = 1;
	}

	ent->use = H2_SpitterUse;
}

/* ------------------------------------------------------------- puzzles */

#define PUZZLE_NO_TEXT 1
#define PUZZLE_NO_TAKE 2

/*
 * trigger_puzzle: uses its targets for a player who has its item.
 */
void
H2_PuzzleUse(edict_t *self, edict_t *other /* unused */, edict_t *activator)
{
	char text[256];
	int index;

	if (!self || !self->item || !activator || !activator->client)
	{
		return;
	}

	index = ITEM_INDEX(self->item);

	if (!activator->client->pers.inventory[index])
	{
		if (!(self->spawnflags & PUZZLE_NO_TEXT) &&
			(level.time >= self->touch_debounce_time))
		{
			self->touch_debounce_time = level.time + 3.0;

			if (H2_TextLine("gamemsg.txt", self->item->tag, text, sizeof(text), NULL, 0))
			{
				gi.centerprintf(activator, "%s", text);
			}
		}

		return;
	}

	if (!(self->spawnflags & PUZZLE_NO_TAKE))
	{
		activator->client->pers.inventory[index]--;
	}

	G_UseTargets(self, activator);
}

void
H2_trigger_puzzle(edict_t *ent)
{
	ent->item = st.item ? FindItemByClassname(st.item) : NULL;

	if (!ent->item || !(ent->item->flags & IT_KEY))
	{
		gi.dprintf("trigger_puzzle at %s asks for no item of the game's\n", vtos(ent->s.origin));
		ent->item = NULL;
		return;
	}

	PrecacheItem(ent->item);
	ent->use = H2_PuzzleUse;
}

/* (whether the player has what one of the trigger's locks asks for) */
static qboolean
H2_PuzzleFits(edict_t *self, edict_t *player)
{
	edict_t *lock = NULL;

	while (self->target && (lock = G_Find(lock, FOFS(targetname), self->target)))
	{
		if ((lock->use == H2_PuzzleUse) && lock->item &&
			player->client->pers.inventory[ITEM_INDEX(lock->item)])
		{
			return true;
		}
	}

	return false;
}

static void
H2_PuzzleTry(edict_t *self, edict_t *player)
{
	qboolean fits;

	if (level.time < self->touch_debounce_time)
	{
		return;
	}

	self->touch_debounce_time = level.time + 1.0;
	fits = H2_PuzzleFits(self, player);
	G_UseTargets(self, player);

	/* (done, unless it is DONT_REMOVE; its targets may have been its end) */
	if (fits && self->inuse && !(self->spawnflags & 32))
	{
		self->solid = SOLID_NOT;
		self->touch = NULL;
		self->nextthink = level.time + FRAMETIME;
		self->think = G_FreeEdict;
	}
}

/*
 * trigger_playerusepuzzle: where a puzzle's piece is used - pushed
 * (+use), or the piece itself used from the inventory.
 */
void
H2_PuzzleTouch(edict_t *self, edict_t *other, cplane_t *plane /* unused */,
		csurface_t *surf /* unused */)
{
	if (!self || !other || !other->client || (other->health <= 0))
	{
		return;
	}

	/* (NO_INVENTORY: being there is enough) */
	if ((self->spawnflags & 16) || (other->client->buttons & BUTTON_USE))
	{
		H2_PuzzleTry(self, other);
	}
}

void
H2_trigger_playerusepuzzle(edict_t *ent)
{
	InitTrigger(ent);
	ent->touch = H2_PuzzleTouch;

	/* (TRIGGERED) */
	if (ent->spawnflags & 4)
	{
		ent->solid = SOLID_NOT;
		ent->use = H2_ToggleUse;
	}

	gi.linkentity(ent);
}

static void
H2_UsePuzzle(edict_t *ent, gitem_t *item)
{
	edict_t *near_by[64];
	int i, count;

	if (!ent || !item)
	{
		return;
	}

	count = gi.BoxEdicts(ent->absmin, ent->absmax, near_by, 64, AREA_TRIGGERS);

	for (i = 0; i < count; i++)
	{
		if (near_by[i]->inuse && (near_by[i]->touch == H2_PuzzleTouch))
		{
			H2_PuzzleTry(near_by[i], ent);
			return;
		}
	}

	gi.cprintf(ent, PRINT_HIGH, "There is nothing here to use the %s on.\n", item->pickup_name);
}

/* ------------------------------------------------------------- shrines */

typedef enum
{
	SHRINE_HEAL,
	SHRINE_MANA,
	SHRINE_SILVER,
	SHRINE_GOLD,
	SHRINE_LUNGS,
	SHRINE_LIGHT,
	SHRINE_POWER,
	SHRINE_STAFF,
	SHRINE_GHOST,
	SHRINE_REFLECT,
	SHRINE_KINDS,
	SHRINE_RANDOM = SHRINE_KINDS
} h2_shrine_t;

/* (the lines of gamemsg.txt that name them) */
static const short h2_shrine_text[SHRINE_KINDS] = { 13, 12, 14, 21, 20, 15, 16, 17, 18, 19 };

/* (how long each lasts: ten seconds before its end it may be had again) */
static qboolean
H2_ShrineTime(float *until, float lasts)
{
	if (*until > level.time + 10)
	{
		return false;
	}

	*until = level.time + lasts;
	return true;
}

/*
 * Once a frame: what the player has about him while a shrine's gift
 * lasts. Nothing that has not seen a ghost looks for him.
 */
void
H2_ShrinesTime(edict_t *ent)
{
	if (ent->health <= 0)
	{
		H2_LIGHT_TIME(ent) = H2_REFLECT_TIME(ent) = 0;

		if (H2_GHOST_TIME(ent))
		{
			H2_GHOST_TIME(ent) = level.time;
		}
	}

	if (H2_LIGHT_TIME(ent) > level.time)
	{
		ent->s.renderfx |= H2FX_LIGHT << RF_H2FX_SHIFT;
	}

	if (H2_REFLECT_TIME(ent) > level.time)
	{
		ent->s.effects |= EF_COLOR_SHELL;
		ent->s.renderfx |= RF_SHELL_BLUE | RF_SHELL_GREEN;
	}

	if (H2_GHOST_TIME(ent) > level.time)
	{
		ent->s.renderfx |= RF_TRANSLUCENT;
		ent->flags |= FL_NOTARGET;
	}
	else if (H2_GHOST_TIME(ent))
	{
		H2_GHOST_TIME(ent) = 0;
		ent->flags &= ~FL_NOTARGET;
	}
}

/*
 * What a shrine gives, given if the player can do with it: false if not.
 */
static qboolean
H2_ShrineGive(edict_t *player, int kind)
{
	int *have = player->client->pers.inventory;
	int left, i;

	switch (kind)
	{
		case SHRINE_HEAL:

			if (player->health >= player->max_health)
			{
				return false;
			}

			player->health = player->max_health;
			return true;

		case SHRINE_MANA:

			if ((have[h2_offensive] >= H2_MANA_MAX) && (have[h2_defensive] >= H2_MANA_MAX))
			{
				return false;
			}

			have[h2_offensive] = have[h2_defensive] = H2_MANA_MAX;
			return true;

		case SHRINE_SILVER:

			/* (gold is not given up for silver) */
			if (have[body_armor_index] || (have[combat_armor_index] >= 100))
			{
				return false;
			}

			have[combat_armor_index] = 100;
			return true;

		case SHRINE_GOLD:

			if (have[body_armor_index] >= 250)
			{
				return false;
			}

			have[combat_armor_index] = 0;
			have[body_armor_index] = 250;
			return true;

		case SHRINE_LUNGS:
			left = (int)(player->client->breather_framenum - level.framenum);

			if (left > 100)
			{
				return false;
			}

			player->client->breather_framenum = level.framenum + 200;
			return true;

		case SHRINE_LIGHT:
			return H2_ShrineTime(&H2_LIGHT_TIME(player), 90);

		case SHRINE_GHOST:
			return H2_ShrineTime(&H2_GHOST_TIME(player), 60);

		case SHRINE_REFLECT:
			return H2_ShrineTime(&H2_REFLECT_TIME(player), deathmatch->value ? 20 : 30);

		case SHRINE_POWER:

			/* (what the Tome of Power does) */
			if (player->client->quad_framenum > level.framenum + 100)
			{
				return false;
			}

			player->client->quad_framenum = level.framenum + 300;
			return true;

		case SHRINE_STAFF:

			/* (how many he has of his staff is how strong it is) */
			i = ITEM_INDEX(FindItemByClassname("weapon_h2staff"));

			if (have[i] >= 3)
			{
				return false;
			}

			have[i]++;
			return true;

		default:
			return false;
	}
}

void
H2_ShrineBack(edict_t *self)
{
	if (self)
	{
		self->solid = SOLID_TRIGGER;
		gi.linkentity(self);
	}
}

void
H2_ShrineTouch(edict_t *self, edict_t *other, cplane_t *plane /* unused */,
		csurface_t *surf /* unused */)
{
	char text[128];
	int i, first, kind;

	if (!self || !other || !other->client || (other->health <= 0))
	{
		return;
	}

	kind = self->style;

	if (kind == SHRINE_RANDOM)
	{
		/* (one the player can do with, from anywhere in the list) */
		first = (randk() & 0x7fff) % SHRINE_KINDS;

		for (i = 0; i < SHRINE_KINDS; i++)
		{
			kind = (first + i) % SHRINE_KINDS;

			if (H2_ShrineGive(other, kind))
			{
				break;
			}
		}

		if (i == SHRINE_KINDS)
		{
			return;
		}
	}
	else if (!H2_ShrineGive(other, kind))
	{
		return;
	}

	gi.sound(other, CHAN_ITEM, self->noise_index, 1, ATTN_NORM, 0);

	if (H2_TextLine("gamemsg.txt", h2_shrine_text[kind], text, sizeof(text), NULL, 0))
	{
		gi.centerprintf(other, "%s", text);
	}

	other->client->bonus_alpha = 0.25;
	G_UseTargets(self, other);

	if (!self->inuse)
	{
		return;
	}

	/* (once, unless it is PERMANENT or a deathmatch) */
	self->solid = SOLID_NOT;

	if ((self->spawnflags & 1) || deathmatch->value)
	{
		self->think = H2_ShrineBack;
		self->nextthink = level.time + ((self->spawnflags & 1) ? 10 : 60);
	}
}

qboolean
H2_SpawnShrine(edict_t *ent)
{
	static const struct { const char *name; int kind; } shrines[] = {
		{ "shrine_heal", SHRINE_HEAL },
		{ "shrine_mana", SHRINE_MANA },
		{ "shrine_armor", SHRINE_SILVER },
		{ "shrine_armor_gold", SHRINE_GOLD },
		{ "shrine_lung", SHRINE_LUNGS },
		{ "shrine_light", SHRINE_LIGHT },
		{ "shrine_powerup", SHRINE_POWER },
		{ "shrine_staff", SHRINE_STAFF },
		{ "shrine_ghost", SHRINE_GHOST },
		{ "shrine_reflect", SHRINE_REFLECT },
		{ "shrine_random", SHRINE_RANDOM }
	};
	int i;

	for (i = 0; i < (int)(sizeof(shrines) / sizeof(shrines[0])); i++)
	{
		if (!strcmp(shrines[i].name, ent->classname))
		{
			InitTrigger(ent);
			ent->style = shrines[i].kind;
			ent->noise_index = gi.soundindex("items/shrine1.wav");
			ent->touch = H2_ShrineTouch;
			gi.linkentity(ent);
			return true;
		}
	}

	return false;
}

/* ---------------------------------------------------------- objectives */

/*
 * trigger_mission_give and _take: what the player is to do. It is kept as
 * its line's number, and read when it is shown (the help screen).
 */
void
H2_MissionTouch(edict_t *self, edict_t *other, cplane_t *plane /* unused */,
		csurface_t *surf /* unused */)
{
	char text[128];

	if (!self || !other || !other->client || (other->health <= 0))
	{
		return;
	}

	game.helpmessage1[0] = 0;

	if (self->count)
	{
		Com_sprintf(game.helpmessage1, sizeof(game.helpmessage1), "%i", self->count);
		game.helpchanged++;

		if (H2_TextLine("gamemsg.txt", 126, text, sizeof(text), NULL, 0))
		{
			gi.centerprintf(other, "%s", text);
		}
	}

	G_UseTargets(self, other);

	if (self->inuse)
	{
		self->touch = NULL;
		self->solid = SOLID_NOT;
		self->nextthink = level.time + FRAMETIME;
		self->think = G_FreeEdict;
	}
}

void
H2_MissionUse(edict_t *self, edict_t *other /* unused */, edict_t *activator)
{
	if (self && self->touch)
	{
		H2_MissionTouch(self, activator, NULL, NULL);
	}
}

/* ("line": the message's number, 0 for one that takes the objective) */
void
H2_SpawnMission(edict_t *ent, int line)
{
	InitTrigger(ent);
	ent->count = line;
	ent->message = NULL;
	ent->touch = H2_MissionTouch;
	ent->use = H2_MissionUse;

	/* (TRIGGERED) */
	if (ent->spawnflags & 4)
	{
		ent->solid = SOLID_NOT;
	}

	gi.linkentity(ent);
}

/*
 * The help screen: the level's name and the objective, in lines of the
 * width of the screen (a layout's word is no longer than 127 letters).
 */
void
H2_HelpMessage(edict_t *ent)
{
	char text[1024], layout[1024], line[48];
	const char *p;
	size_t length, at;
	int y;

	Com_sprintf(layout, sizeof(layout), "xv 0 yv 24 cstring \"%s\" ", level.level_name);

	if (game.helpmessage1[0] &&
		H2_TextLine("levelmsg.txt", atoi(game.helpmessage1), text, sizeof(text), NULL, 0))
	{
		for (p = text, y = 48; *p && (y < 200); y += 8)
		{
			/* (as many words as there is room for, or to the line's end) */
			for (length = 0, at = 0; p[length] && (p[length] != '\n') && (length < 39); length++)
			{
				if (p[length] == ' ')
				{
					at = length;
				}
			}

			if (p[length] && (p[length] != '\n') && (p[length] != ' ') && at)
			{
				length = at;
			}

			memcpy(line, p, length);
			line[length] = 0;
			p += length;

			while ((*p == ' ') || (*p == '\n'))
			{
				if (*p++ == '\n')
				{
					break;
				}
			}

			for (at = 0; at < length; at++)
			{
				if (line[at] == '"')
				{
					line[at] = '\'';
				}
			}

			if (strlen(layout) + length + 32 > sizeof(layout))
			{
				break;
			}

			Com_sprintf(layout + strlen(layout), (int)(sizeof(layout) - strlen(layout)),
					"xv 0 yv %i cstring \"%s\" ", y, line);
		}
	}

	gi.WriteByte(svc_layout);
	gi.WriteString(layout);
}

/* ---------------------------------------------------------- status bar */

/* Mana in its two tubes (offensive is green, defensive blue), health, the
 * weapon with its arrows or orbs, armor when there is some, what was picked up, and the item in hand. */
const char *h2_statusbar =
	"xl 6 yb -70 tube 20 green-mana2 green-mana "
	"xl 24 tube 21 blue-mana2 blue-mana "
	"xl 46 yb -38 pic 0 "
	"xl 50 yb -20 snum 1 "
	"xl 84 yb -38 pic 11 "
	"if 2 "
	"	xl 122 yb -38 pic 2 "
	"	xl 126 yb -20 snum 3 "
	"endif "
	"if 5 "
	"	xl 160 yb -30 string \"armor\" "
	"	xl 164 yb -20 snum 5 "
	"endif "
	"if 6 "
	"	xr -40 yb -38 pic 6 "
	"endif "
	"if 7 "
	"	xl 46 yb -80 pic 7 "
	"	xl 84 yb -68 stat_string 8 "
	"endif "
	"if 9 "
	"	xr -80 yb -32 pic 9 "
	"	xr -68 yb -28 snum 10 "
	"endif "
	/* (how much life the leader he is up against has) */
	"if 30 "
	"	xv 58 yt 12 lifebar 30 "
	"endif "
	/* (a deathmatch's score) */
	"if 22 "
	"	xr -50 yt 2 num 3 14 "
	"endif "
;

void
H2_SetStats(edict_t *ent)
{
	short *stats = ent->client->ps.stats;
	int *have = ent->client->pers.inventory;

	stats[STAT_H2_OFFENSIVE] = have[h2_offensive];
	stats[STAT_H2_DEFENSIVE] = have[h2_defensive];
	stats[22] = deathmatch->value ? 1 : 0;
	/* (the weapon; and what it uses, but for mana, which the tubes show) */
	stats[STAT_HELPICON] = ent->client->pers.weapon ?
		gi.imageindex(ent->client->pers.weapon->icon) : 0;

	if ((ent->client->ammo_index == h2_offensive) || (ent->client->ammo_index == h2_defensive))
	{
		stats[STAT_AMMO_ICON] = 0;
	}

	/* (the Tome's time, or his breath, while a shrine's lungs last) */
	if (stats[STAT_TIMER_ICON])
	{
		stats[STAT_TIMER_ICON] = gi.imageindex((ent->client->quad_framenum > level.framenum) ? "i_tome" : "breath");
	}

	stats[STAT_H2_LEADER] = H2_LeaderLife();
}
