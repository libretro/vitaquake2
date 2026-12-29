/*
 * This file is part of vitaQuakeII and is distributed under the terms of
 * the GNU General Public License, version 2 or later (see LICENSE).
 */

/* Soldier of Fortune: what is picked up. */

#include "../header/local.h"
#include "sf_models.h"

/* (its picture on the ammunition's box is a skin of the box) */
typedef struct
{
	const char *classname, *name, *model;
	int skin, count, most;
} sf_item_t;

enum
{
	KIND_AMMO, KIND_WEAPON, KIND_ARMOR, KIND_EQUIP
};

static qboolean SF_Pickup(edict_t *ent, edict_t *other);

#define SF_ITEM(classname, model, use, name, quantity, ammo, flags, kind, most) \
	{ classname, SF_Pickup, use, NULL, NULL, "weapons/gpistol/cock.wav", (char *)model, 0, NULL, \
	  "i_health", name, 3, quantity, ammo, flags, 0, NULL, (kind) * 1000 + (most), "" }

/* (tag: what kind it is, and as many as can be held; the model of a weapon's
 * is what others hold) */
static const gitem_t sf_items[] = {
	SF_ITEM("item_weapon_knife", "ghoul/enemy/bolt/w_knife.ghb", SF_UseWeapon, "Knife", 1, NULL, IT_WEAPON, KIND_WEAPON, 0),
	SF_ITEM("item_weapon_pistol1", "ghoul/enemy/bolt/w_pistol1.ghb", SF_UseWeapon, "9mm pistol", 1, NULL, IT_WEAPON, KIND_WEAPON, 0),
	SF_ITEM("item_weapon_pistol2", "ghoul/enemy/bolt/w_pistol2.ghb", SF_UseWeapon, ".44 pistol", 1, NULL, IT_WEAPON, KIND_WEAPON, 0),
	SF_ITEM("item_weapon_machinepistol", "ghoul/enemy/bolt/w_machinepistol.ghb", SF_UseWeapon, "9mm submachine gun", 1, NULL, IT_WEAPON, KIND_WEAPON, 0),
	SF_ITEM("item_weapon_assault_rifle", "ghoul/enemy/bolt/w_assault_rifle.ghb", SF_UseWeapon, "5.56mm submachine gun", 1, NULL, IT_WEAPON, KIND_WEAPON, 0),
	SF_ITEM("item_weapon_sniper_rifle", "ghoul/enemy/bolt/w_sniperrifle.ghb", SF_UseWeapon, "Sniper rifle", 1, NULL, IT_WEAPON, KIND_WEAPON, 0),
	SF_ITEM("item_weapon_shotgun", "ghoul/enemy/bolt/w_shotgun.ghb", SF_UseWeapon, "Combat shotgun", 1, NULL, IT_WEAPON, KIND_WEAPON, 0),
	SF_ITEM("item_weapon_autoshotgun", "ghoul/enemy/bolt/w_autoshotgun.ghb", SF_UseWeapon, "Slugger", 1, NULL, IT_WEAPON, KIND_WEAPON, 0),
	SF_ITEM("item_weapon_machinegun", "ghoul/enemy/bolt/w_machinegun.ghb", SF_UseWeapon, "Heavy machine gun", 1, NULL, IT_WEAPON, KIND_WEAPON, 0),
	SF_ITEM("item_weapon_rocketlauncher", "ghoul/enemy/bolt/w_rocket.ghb", SF_UseWeapon, "Rocket launcher", 1, NULL, IT_WEAPON, KIND_WEAPON, 0),
	SF_ITEM("item_ammo_sp_pistol", "ghoul/items/pick-ups/ammo/box.ghb", NULL, "9mm rounds", 30, NULL, IT_AMMO, KIND_AMMO, 250),
	SF_ITEM("item_ammo_sp_pistol2", "ghoul/items/pick-ups/ammo/box.ghb", NULL, ".44 rounds", 5, NULL, IT_AMMO, KIND_AMMO, 90),
	SF_ITEM("item_ammo_sp_auto", "ghoul/items/pick-ups/ammo/box.ghb", NULL, "5.56mm rounds", 30, NULL, IT_AMMO, KIND_AMMO, 250),
	SF_ITEM("item_ammo_sp_shotgun", "ghoul/items/pick-ups/ammo/box.ghb", NULL, "Shotgun shells", 5, NULL, IT_AMMO, KIND_AMMO, 90),
	SF_ITEM("item_ammo_sp_slug", "ghoul/items/pick-ups/ammo/box.ghb", NULL, "Slugs", 10, NULL, IT_AMMO, KIND_AMMO, 90),
	SF_ITEM("item_ammo_sp_rocket", "ghoul/items/pick-ups/ammo/box.ghb", NULL, "Rockets", 5, NULL, IT_AMMO, KIND_AMMO, 30),
	SF_ITEM("item_ammo_sp_battery", "ghoul/items/pick-ups/ammo/box.ghb", NULL, "Batteries", 30, NULL, IT_AMMO, KIND_AMMO, 250),
	SF_ITEM("item_ammo_sp_gas", "ghoul/items/pick-ups/ammo/box.ghb", NULL, "Fuel", 30, NULL, IT_AMMO, KIND_AMMO, 250),
	SF_ITEM("item_equip_armor", "ghoul/items/pick-ups/armor/armor.ghb", NULL, "Armor", 50, NULL, IT_ARMOR, KIND_ARMOR, 100),
	SF_ITEM("item_equip_medkit", "ghoul/items/pick-ups/medkit/medkit.ghb", SF_UseEquip, "Medical kit", 1, NULL, IT_POWERUP, KIND_EQUIP, 2),
	/* (what is new is at the end: a saved game knows them by their place) */
	SF_ITEM("item_weapon_flamegun", "ghoul/enemy/bolt/w_flamethrower.ghb", SF_UseWeapon, "Flamethrower", 1, NULL, IT_WEAPON, KIND_WEAPON, 0),
	SF_ITEM("item_weapon_microwavepulse", "ghoul/enemy/bolt/w_mpg.ghb", SF_UseWeapon, "Microwave pulse gun", 1, NULL, IT_WEAPON, KIND_WEAPON, 0),
	SF_ITEM("item_equip_flashpack", "ghoul/items/projectiles/flashpak.ghb", SF_UseEquip, "Flash pack", 1, NULL, IT_POWERUP, KIND_EQUIP, 6),
	SF_ITEM("item_equip_c4", "ghoul/items/projectiles/c4.ghb", SF_UseEquip, "C4", 1, NULL, IT_POWERUP, KIND_EQUIP, 4),
	SF_ITEM("item_equip_light_goggles", "ghoul/enemy/bolt/acc_goggles.ghb", SF_UseEquip, "Light amplification goggles", 100, NULL, IT_POWERUP, KIND_EQUIP, 100),
	SF_ITEM("item_equip_claymore", "ghoul/items/projectiles/claymore.ghb", SF_UseEquip, "Claymore", 1, NULL, IT_POWERUP, KIND_EQUIP, 6),
	SF_ITEM("item_equip_grenade", "ghoul/items/projectiles/grenade.ghb", SF_UseEquip, "Grenade", 1, NULL, IT_POWERUP, KIND_EQUIP, 6)
};

/* (as box.ifl lists the box's pictures) */
static int
SF_BoxSkin(const char *classname)
{
	static const char *order[] = {
		"item_ammo_sp_auto", "item_ammo_sp_battery", "item_ammo_sp_gas", "item_ammo_sp_pistol",
		"item_ammo_sp_pistol2", "item_ammo_sp_rocket", "item_ammo_sp_shotgun", "item_ammo_sp_slug"
	};
	int i;

	for (i = 0; i < 8; i++)
	{
		if (!strcmp(order[i], classname))
		{
			return i;
		}
	}

	return 0;
}

int
SF_InitItems(gitem_t *list, int first)
{
	memcpy(&list[first], sf_items, sizeof(sf_items));
	return first + (int)(sizeof(sf_items) / sizeof(sf_items[0]));
}

/* Lets go of one: it lies before him. What a weapon has in it is in its
 * dmg, and one more. */
edict_t *
SF_DropItem(edict_t *ent, const char *classname)
{
	edict_t *drop = G_Spawn();
	vec3_t way, forward, at;
	trace_t tr;

	drop->classname = (char *)classname;
	drop->spawnflags = DROPPED_ITEM;
	VectorCopy(ent->s.origin, drop->s.origin);

	if (!SF_SpawnItem(drop) || !drop->inuse)
	{
		return NULL;
	}

	VectorSet(way, 0, ent->client->v_angle[YAW], 0);
	AngleVectors(way, forward, NULL, NULL);
	VectorMA(ent->s.origin, 20, forward, at);
	tr = gi.trace(ent->s.origin, drop->mins, drop->maxs, at, ent, MASK_SOLID);
	VectorCopy(tr.endpos, drop->s.origin);
	drop->s.angles[YAW] = random() * 360;
	VectorScale(forward, 250, drop->velocity);
	drop->velocity[2] = 150;
	drop->solid = SOLID_TRIGGER;
	drop->movetype = MOVETYPE_TOSS;
	drop->touch = Touch_Item;
	drop->owner = ent;
	drop->timestamp = level.time + 2;
	/* (it stays, except where there are ever more of them) */
	drop->think = deathmatch->value ? G_FreeEdict : NULL;
	drop->nextthink = deathmatch->value ? level.time + 20 : 0;
	gi.linkentity(drop);
	gi.cprintf(ent, PRINT_HIGH, "Dropped a %s\n", drop->item->pickup_name);
	return drop;
}

/* There is one more than he can carry: the rounds in it he takes, once, and
 * is told. It stays. */
#define TOO_MUCH_TOLD(ent) ((ent)->touch_debounce_time)
#define EMPTIED 0x00100000

static void
SF_TooMuch(edict_t *ent, edict_t *other)
{
	char line[256];

	if (level.time < TOO_MUCH_TOLD(ent))
	{
		return;
	}

	TOO_MUCH_TOLD(ent) = level.time + 5;

	if (!(ent->spawnflags & EMPTIED) && (ent->dmg != 1) && SF_TakeRounds(other->client, ent->item, ent->dmg))
	{
		ent->spawnflags |= EMPTIED;
		ent->dmg = 1;
		gi.sound(other, CHAN_ITEM, gi.soundindex(ent->item->pickup_sound), 1, ATTN_NORM, 0);
	}

	/* (strip/items.sp; a game saved before it was read has not got it) */
	gi.centerprintf(other, "%s", SF_Line(0x332, line, sizeof(line)) ? line : "You can't carry any more weapons.\n");
}

static qboolean
SF_Pickup(edict_t *ent, edict_t *other)
{
	/* (of ammunition for how many come, and of armor for how tough) */
	static const float ammo_times[] = { 2, 1, 1, 1, 5 }, armor_times[] = { 2, 1, 1, 1, 0.5f };

	gclient_t *client = other->client;
	int kind = ent->item->tag / 1000, most = ent->item->tag % 1000;
	int count = ent->count ? ent->count : ent->item->quantity;
	gitem_t *store = ent->item;
	int *have;

	/* (armor is worn as the base game's is, which is what stops shots) */
	if (kind == KIND_ARMOR)
	{
		store = FindItemByClassname("item_armor_combat");
	}

	have = &client->pers.inventory[ITEM_INDEX(store)];

	/* (he has just let go of it) */
	if ((ent->owner == other) && (level.time < ent->timestamp))
	{
		return false;
	}

	if (!deathmatch->value && ((kind == KIND_AMMO) || (kind == KIND_ARMOR)))
	{
		count = (int)(count * ((kind == KIND_AMMO) ? ammo_times[SF_Spawning()] : armor_times[SF_Tough()]));
	}

	switch (kind)
	{
		case KIND_AMMO:

			if (!strcmp(ent->item->classname, "item_ammo_sp_gas"))
			{
				if (!SF_AddFuel(client, count))
				{
					return false;
				}

				break;
			}

			if (*have >= most)
			{
				return false;
			}

			*have += count;
			*have = (*have > most) ? most : *have;
			break;

		case KIND_WEAPON:

			/* (there can be more knives than one) */
			if (*have && !strcmp(ent->item->classname, "item_weapon_knife") && (*have < 6))
			{
				++*have;
				break;
			}

			if (*have)
			{
				return (ent->spawnflags & DROPPED_ITEM) && (ent->dmg != 1) && SF_TakeRounds(client, ent->item, ent->dmg);
			}

			if (SF_CarryMost() && (SF_Weight(ent->item) + SF_Carried(client) > SF_CarryMost()))
			{
				SF_TooMuch(ent, other);
				return false;
			}

			*have = 1;
			SF_FillClip(client, ent->item);

			if (ent->dmg)
			{
				SF_SetClip(client, ent->item, ent->dmg - 1);
			}

			client->newweapon = ent->item;
			g_edicts->style = 0;
			break;

		case KIND_ARMOR:

			if (*have >= most)
			{
				return false;
			}

			*have += count;
			*have = (*have > most) ? most : *have;
			break;

		default:

			if (*have >= most)
			{
				return false;
			}

			*have += count;
			*have = (*have > most) ? most : *have;
			SF_SelectEquip(client, ent->item);
			break;
	}

	if (deathmatch->value && !(ent->spawnflags & DROPPED_ITEM))
	{
		SetRespawn(ent, 30);
	}

	return true;
}

/* (it falls to the floor, and lies there as its model does) */
static void
SF_StartItem(edict_t *ent)
{
	vec3_t end;
	trace_t tr;

	VectorCopy(ent->s.origin, end);
	end[2] -= 128;
	tr = gi.trace(ent->s.origin, ent->mins, ent->maxs, end, ent, MASK_SOLID);

	if (!tr.startsolid)
	{
		VectorCopy(tr.endpos, ent->s.origin);
	}

	ent->solid = SOLID_TRIGGER;
	ent->movetype = MOVETYPE_NONE;
	ent->touch = Touch_Item;
	ent->use = NULL;
	gi.linkentity(ent);
}

void
SF_ItemThink(edict_t *self)
{
	SF_StartItem(self);

	/* (what somebody lost is not there for ever) */
	if (self->spawnflags & DROPPED_ITEM)
	{
		self->think = G_FreeEdict;
		self->nextthink = level.time + 60;
	}
}

qboolean
SF_SpawnItem(edict_t *ent)
{
	gitem_t *item;
	float ms;
	int frames;

	if (strncmp(ent->classname, "item_", 5))
	{
		return false;
	}

	item = FindItemByClassname(ent->classname);

	if (!item)
	{
		return false;
	}

	if (!SF_ModelSize(item->world_model, ent->mins, ent->maxs, &frames, &ms))
	{
		gi.dprintf("%s: no %s\n", ent->classname, item->world_model);
		G_FreeEdict(ent);
		return true;
	}

	/* (somebody's who had it from the start is loaded) */
	if (!(ent->spawnflags & DROPPED_ITEM))
	{
		SF_PrecacheWeapon(item);
	}

	SF_PrecacheEquip(item);

	gi.soundindex(item->pickup_sound);
	SF_SetModel(ent, item->world_model);
	ent->s.skinnum = SF_BoxSkin(ent->classname);
	ent->item = item;

	/* (as much room as a hand takes to find it) */
	ent->mins[0] = ent->mins[1] = -12;
	ent->maxs[0] = ent->maxs[1] = 12;
	ent->think = SF_ItemThink;
	ent->nextthink = level.time + 2 * FRAMETIME;
	gi.linkentity(ent);
	return true;
}
