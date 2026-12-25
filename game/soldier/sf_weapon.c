/*
 * This file is part of vitaQuakeII and is distributed under the terms of
 * the GNU General Public License, version 2 or later (see LICENSE).
 */

/* Soldier of Fortune: the weapons. What a weapon does when is in its model:
 * a sequence of it has the shots, the sounds and the empty shells at their
 * times, and ends when the next can begin. So a weapon here is the names of
 * its sequences, and what a shot is. */

#include "../header/local.h"
#include "sf_effects.h"

/* qcommon/ghoulkit.c */
int GhoulKit_Sequence(const char *name, const char *sequence, int *first,
		int *count, float *ms);
qboolean GhoulKit_Event(const char *name, int sequence, int n, float *ms,
		const char **type, const char **what);
qboolean GhoulKit_SequenceAt(const char *name, int sequence, int *first,
		int *count, float *ms);

typedef struct
{
	const char *classname;
	const char *dir; /* its model in the hand: ghoul/weapon/inview */
	const char *ready, *idle, *fire, *reload, *done, *dry;
	const char *ammo;
	int clip;
	int damage, pellets;
	float spread, maxspread; /* degrees: for each shot of a burst, and at most */
	float range, kick;
	const char *noise;
} sf_weapon_t;

static const sf_weapon_t sf_weapons[] = {
	{ "item_weapon_knife", "knife", "READY", "IDLE", "FIRE1_1A", NULL, "DONE", NULL,
	  NULL, 0, 22, 0, 0, 0, 64, 0, NULL },
	{ "item_weapon_pistol1", "pistol1", "READY_A", "IDLE_A", "FIRE1_A", "RELOAD_A", "DONE_A", "DRYFIRE_1HAND",
	  "item_ammo_sp_pistol", 18, 45, 0, 0.3f, 1.5f, 1536, 1, "weapons/gpistol/fire.wav" },
	{ "item_weapon_pistol2", "pistol2", "READY_A", "IDLE_A", "FIRE1_A", "RELOAD_A", "DONE_A", "DRYFIRE_LHAND",
	  "item_ammo_sp_pistol2", 9, 120, 0, 0.2f, 0.8f, 2400, 5, "weapons/dpistol/fire.wav" },
	{ "item_weapon_machinepistol", "mpistol", "READY", "IDLE", "FIRE2_1", "RELOAD", "DONE", "DRYFIRE",
	  "item_ammo_sp_pistol", 32, 40, 0, 0.6f, 3.5f, 1536, 0, "weapons/ipistol/fire.wav" },
	{ "item_weapon_assault_rifle", "assaultrifle", "READY", "IDLE_A", "FIRE1_A", "RELOAD_A", "DONE_A", "DRYFIRE_UP",
	  "item_ammo_sp_auto", 40, 45, 0, 0.4f, 1.8f, 1536, 0, "weapons/assault/fire.wav" },
	{ "item_weapon_sniper_rifle", "sniperrifle", "READY", "IDLE_A", "FIRE1", "RELOAD", "DONE_A", "DRYFIRE",
	  "item_ammo_sp_auto", 6, 80, 0, 0, 0, 4800, 2, "weapons/sniper/fire.wav" },
	{ "item_weapon_shotgun", "shotgun", "READY", "IDLE", "FIRE1", "RELOAD_LOOP", "DONE", "DRYFIRE",
	  "item_ammo_sp_shotgun", 8, 14, 12, 3.5f, 3.5f, 1024, 5, "weapons/shotgun/fire.wav" },
	{ "item_weapon_autoshotgun", "autoshotgun", "READY", "IDLE", "FIRE1", "RELOAD", "DONE", "DRYFIRE",
	  "item_ammo_sp_slug", 10, 100, 0, 1.5f, 1.5f, 1536, 4, "weapons/autoshot/fire.wav" },
	{ "item_weapon_machinegun", "machinegun", "READY", "IDLE", "FIRE1_1", "RELOAD", "DONE", "DRYFIRE",
	  "item_ammo_sp_auto", 40, 100, 0, 0.1f, 0.4f, 2400, 0, "weapons/mgun/fire.wav" },
	{ "item_weapon_rocketlauncher", "rocket", "READY", "IDLE", "FIRE1", "RELOAD", "DONE", "DRYFIRE",
	  "item_ammo_sp_rocket", 4, 250, 0, 0, 0, 0, 0, "weapons/rocket/fire.wav" }
};

#define SF_WEAPONS ((int)(sizeof(sf_weapons) / sizeof(sf_weapons[0])))

/* (what is in a weapon's magazine is held past the items there are) */
#define SF_CLIP(client, weapon) ((client)->pers.inventory[MAX_ITEMS - SF_WEAPONS + (int)((weapon) - sf_weapons)])

/* (of the client's own: the sequence the weapon is in, how far, and the
 * shots of the burst) */
#define SF_SEQUENCE(client) ((client)->silencer_shots)
#define SF_ELAPSED(client) ((client)->grenade_time)
#define SF_BURST(client) ((client)->machinegun_shots)
/* (...of the sequence) */
#define SF_SHOTS(client) ((client)->breather_sound)

static const sf_weapon_t *
SF_Weapon(const gitem_t *item)
{
	int i;

	for (i = 0; item && i < SF_WEAPONS; i++)
	{
		if (!strcmp(sf_weapons[i].classname, item->classname))
		{
			return &sf_weapons[i];
		}
	}

	return NULL;
}

static char *
SF_WeaponModel(const sf_weapon_t *weapon)
{
	return va("ghoul/weapon/inview/%s/%s.ghb", weapon->dir, weapon->dir);
}

int
SF_ClipSize(const gitem_t *item)
{
	const sf_weapon_t *weapon = SF_Weapon(item);

	return weapon ? weapon->clip : 0;
}

/* (a weapon that is found has a full magazine) */
void
SF_FillClip(gclient_t *client, const gitem_t *item)
{
	const sf_weapon_t *weapon = SF_Weapon(item);

	if (weapon)
	{
		SF_CLIP(client, weapon) = weapon->clip;
	}
}

/* (an effect as a model has it: its name, and where on it) */
static void
SF_EventEffect(const char *what)
{
	char name[MAX_QPATH];
	int n;

	for (n = 0; what[n] && (what[n] != ' ') && (n < (int)sizeof(name) - 1); n++)
	{
		name[n] = what[n];
	}

	name[n] = 0;
	SF_EffectIndex(name);
}

/* is there a flash in what it does to fire, with the sound of the shot */
static qboolean
SF_Flashes(const sf_weapon_t *weapon)
{
	const char *type, *what;
	float ms;
	int first, count, n, seq = GhoulKit_Sequence(SF_WeaponModel(weapon), weapon->fire, &first, &count, &ms);

	for (n = 0; seq >= 0 && GhoulKit_Event(SF_WeaponModel(weapon), seq, n, &ms, &type, &what); n++)
	{
		if (!strcmp(type, "effect") && !strstr(what, "/shell") && !strstr(what, "/exhaust"))
		{
			return true;
		}
	}

	return false;
}

void
SF_PrecacheWeapon(const gitem_t *item)
{
	const sf_weapon_t *weapon = SF_Weapon(item);
	const char *type, *what;
	float ms;
	int first, count, seq, n;
	const char *names[6];
	int i;

	if (!weapon)
	{
		return;
	}

	SV_GhoulIndex(SF_WeaponModel(weapon));

	if (weapon->noise)
	{
		gi.soundindex((char *)weapon->noise);
	}

	names[0] = weapon->ready;
	names[1] = weapon->idle;
	names[2] = weapon->fire;
	names[3] = weapon->reload;
	names[4] = weapon->done;
	names[5] = weapon->dry;

	for (i = 0; i < 6; i++)
	{
		seq = names[i] ? GhoulKit_Sequence(SF_WeaponModel(weapon), names[i], &first, &count, &ms) : -1;

		for (n = 0; seq >= 0 && GhoulKit_Event(SF_WeaponModel(weapon), seq, n, &ms, &type, &what); n++)
		{
			if (!strcmp(type, "sound"))
			{
				SF_EventSound(NULL, what);
			}
			else if (!strcmp(type, "effect"))
			{
				SF_EventEffect(what);
			}
		}
	}
}

/* A sound as a model has it: a name with or without its slash and with either
 * kind, and a number of others like it, one of which is taken. NULL: they
 * are made ready. */
void
SF_EventSound(edict_t *ent, const char *what)
{
	char name[MAX_QPATH];
	int n = 0, of = 0, i;

	while ((*what == '/') || (*what == '\\'))
	{
		what++;
	}

	while (*what && (*what != ' ') && (n < (int)sizeof(name) - 8))
	{
		name[n++] = (*what == '\\') ? '/' : *what;
		what++;
	}

	name[n] = 0;

	if (*what == ' ')
	{
		of = atoi(what + 1);
	}

	if (!n)
	{
		return;
	}

	if ((of < 1) || (of > 9))
	{
		strcpy(name + n, ".wav");

		if (ent)
		{
			gi.sound(ent, CHAN_WEAPON, gi.soundindex(name), 1, ATTN_NORM, 0);
		}
		else
		{
			gi.soundindex(name);
		}

		return;
	}

	for (i = ent ? (randk() % of) + 1 : 1; i <= of; i++)
	{
		Com_sprintf(name + n, sizeof(name) - n, "%d.wav", i);

		if (ent)
		{
			gi.sound(ent, CHAN_WEAPON, gi.soundindex(name), 1, ATTN_NORM, 0);
			return;
		}

		gi.soundindex(name);
	}
}

static qboolean
SF_Play(edict_t *ent, const sf_weapon_t *weapon, const char *name)
{
	gclient_t *client = ent->client;
	int first, count, seq;
	float ms;

	seq = name ? GhoulKit_Sequence(SF_WeaponModel(weapon), name, &first, &count, &ms) : -1;

	if (seq < 0)
	{
		return false;
	}

	SF_SEQUENCE(client) = seq + 1;
	SF_ELAPSED(client) = 0;
	client->ps.gunframe = first;
	return true;
}

static void
SF_Slash(edict_t *ent, const sf_weapon_t *weapon, vec3_t start, vec3_t forward)
{
	vec3_t end;
	trace_t tr;

	VectorMA(start, weapon->range, forward, end);
	tr = gi.trace(start, NULL, NULL, end, ent, MASK_SHOT);

	if (tr.fraction == 1.0)
	{
		return;
	}

	if (!tr.ent->client && !(tr.ent->svflags & SVF_MONSTER))
	{
		SF_Impact(&tr, forward, weapon->damage);
	}

	if (tr.ent->takedamage)
	{
		T_Damage(tr.ent, ent, ent, forward, tr.endpos, tr.plane.normal,
				weapon->damage, 0, 0, MOD_BLASTER);
	}
}

static void
SF_Fire(edict_t *ent, const sf_weapon_t *weapon)
{
	gclient_t *client = ent->client;
	vec3_t start, forward, right, offset;
	int spread; /* (which of the pellets) */
	float wide;

	AngleVectors(client->v_angle, forward, right, NULL);
	VectorSet(offset, 0, 0, ent->viewheight);
	VectorAdd(ent->s.origin, offset, start);

	if (!weapon->clip)
	{
		SF_Slash(ent, weapon, start, forward);
		return;
	}

	wide = (SF_BURST(client) + 1) * weapon->spread;

	if (wide > weapon->maxspread)
	{
		wide = weapon->maxspread;
	}

	SF_BURST(client)++;

	if (weapon->pellets)
	{
		for (spread = 0; spread < weapon->pellets; spread++)
		{
			SF_Bullet(ent, start, forward, weapon->damage, 4, wide * 0.01745f, 8192, MOD_SHOTGUN);
		}
	}
	else if (weapon->range)
	{
		SF_Bullet(ent, start, forward, weapon->damage, 2, wide * 0.01745f, 8192, MOD_MACHINEGUN);
	}
	else
	{
		SF_FireRocket(ent, start, forward, weapon->damage);
	}

	client->kick_angles[0] = -weapon->kick;

	/* (who sees the flash hears the shot with it) */
	if (weapon->noise && ((maxclients->value > 1) || !SF_Flashes(weapon)))
	{
		gi.sound(ent, CHAN_WEAPON, gi.soundindex((char *)weapon->noise), 1, ATTN_NORM, 0);
	}

	gi.WriteByte(svc_muzzleflash);
	gi.WriteShort(ent - g_edicts);
	gi.WriteByte(MZ_SILENCED | MZ_BLASTER2);
	gi.multicast(ent->s.origin, MULTICAST_PVS);
	PlayerNoise(ent, start, PNOISE_WEAPON);
}

/* the rounds there are besides those in the magazine */
static int *
SF_Reserve(gclient_t *client, const sf_weapon_t *weapon)
{
	gitem_t *item = weapon->ammo ? FindItemByClassname((char *)weapon->ammo) : NULL;

	return item ? &client->pers.inventory[ITEM_INDEX(item)] : NULL;
}

/* (what is in a weapon like one's own) */
qboolean
SF_TakeRounds(gclient_t *client, const gitem_t *item)
{
	const sf_weapon_t *weapon = SF_Weapon(item);
	int *reserve = weapon ? SF_Reserve(client, weapon) : NULL;
	int most = reserve ? FindItemByClassname((char *)weapon->ammo)->tag % 1000 : 0;

	if (!reserve || (*reserve >= most))
	{
		return false;
	}

	*reserve += (weapon->clip + 1) / 2;
	*reserve = (*reserve > most) ? most : *reserve;
	return true;
}

static qboolean
SF_Reload(edict_t *ent, const sf_weapon_t *weapon)
{
	gclient_t *client = ent->client;
	int *reserve = SF_Reserve(client, weapon);

	if (!reserve || (*reserve < 1) || (SF_CLIP(client, weapon) >= weapon->clip) ||
		!SF_Play(ent, weapon, weapon->reload))
	{
		return false;
	}

	SF_BURST(client) = 0;
	client->weaponstate = WEAPON_ACTIVATING;
	return true;
}

static void
SF_Reloaded(gclient_t *client, const sf_weapon_t *weapon)
{
	int *reserve = SF_Reserve(client, weapon);
	int n = weapon->clip - SF_CLIP(client, weapon);

	/* (a shotgun takes them one by one) */
	if (weapon->pellets && (n > 1))
	{
		n = 1;
	}

	if (reserve)
	{
		n = (n > *reserve) ? *reserve : n;
		*reserve -= n;
		SF_CLIP(client, weapon) += n;
	}
}

/* (the best there are rounds for) */
static void
SF_TakeAnother(edict_t *ent)
{
	gclient_t *client = ent->client;
	int i, best = 0;

	for (i = 1; i < SF_WEAPONS - 1; i++)
	{
		gitem_t *item = FindItemByClassname((char *)sf_weapons[i].classname);
		int *reserve = SF_Reserve(client, &sf_weapons[i]);

		if (item && client->pers.inventory[ITEM_INDEX(item)] &&
			(SF_CLIP(client, &sf_weapons[i]) || (reserve && *reserve)))
		{
			best = i;
		}
	}

	client->newweapon = FindItemByClassname((char *)sf_weapons[best].classname);
}

static void
SF_Draw(edict_t *ent)
{
	gclient_t *client = ent->client;
	const sf_weapon_t *weapon;

	client->pers.lastweapon = client->pers.weapon;
	client->pers.weapon = client->newweapon;
	client->newweapon = NULL;
	SF_BURST(client) = 0;
	SF_SEQUENCE(client) = 0;
	client->ps.gunindex = 0;
	client->ps.gunframe = 0;
	weapon = SF_Weapon(client->pers.weapon);

	if (weapon)
	{
		client->ps.gunindex = SV_GhoulIndex(SF_WeaponModel(weapon));
		SF_Play(ent, weapon, weapon->ready);
	}

	client->weaponstate = WEAPON_ACTIVATING;
}

void
SF_WeaponThink(edict_t *ent)
{
	gclient_t *client = ent->client;
	const sf_weapon_t *weapon = SF_Weapon(client->pers.weapon);
	const char *type, *what;
	float ms, at;
	int first, count, seq, n;
	qboolean pulled;

	if (ent->health <= 0)
	{
		client->ps.gunindex = 0;
		return;
	}

	if (!weapon)
	{
		client->ps.gunindex = 0;

		if (client->newweapon)
		{
			SF_Draw(ent);
		}

		return;
	}

	if (g_edicts->style & (SF_UNARMED | SF_HOLSTERED))
	{
		client->ps.gunindex = 0;
		client->latched_buttons &= ~BUTTON_ATTACK;
		return;
	}

	client->ps.gunindex = SV_GhoulIndex(SF_WeaponModel(weapon));
	seq = SF_SEQUENCE(client) - 1;

	if ((seq < 0) && !SF_Play(ent, weapon, weapon->idle))
	{
		return;
	}

	seq = SF_SEQUENCE(client) - 1;
	at = SF_ELAPSED(client);
	SF_ELAPSED(client) = at + 1000 * FRAMETIME;
	pulled = ((client->buttons | client->latched_buttons) & BUTTON_ATTACK) != 0;

	/* what is in the sequence between the frame before and this one */
	for (n = 0; GhoulKit_Event(SF_WeaponModel(weapon), seq, n, &ms, &type, &what); n++)
	{
		if ((ms < at) || (ms >= SF_ELAPSED(client)))
		{
			continue;
		}

		if (!strcmp(type, "sound"))
		{
			SF_EventSound(ent, what);
		}
		else if (!strcmp(type, "effect"))
		{
			gi.WriteByte(svc_temp_entity);
			gi.WriteByte(TE_SF_HELD);
			gi.WriteByte(client->ps.gunindex);
			gi.WriteShort(seq);
			gi.WriteByte(n);
			gi.unicast(ent, false);
		}
		else if (!strcmp(type, "fire") && (client->weaponstate == WEAPON_FIRING))
		{
			/* (the first is paid for when the sequence begins; one that
			 * has more goes on for as long as it is held) */
			if (SF_SHOTS(client)++ && weapon->clip)
			{
				if (!(client->buttons & BUTTON_ATTACK) || !SF_CLIP(client, weapon))
				{
					SF_SEQUENCE(client) = 0;
					client->weaponstate = WEAPON_READY;
					SF_Play(ent, weapon, weapon->idle);
					return;
				}

				SF_CLIP(client, weapon)--;
			}

			SF_Fire(ent, weapon);
		}
	}

	if (!GhoulKit_SequenceAt(SF_WeaponModel(weapon), seq, &first, &count, &ms))
	{
		SF_SEQUENCE(client) = 0;
		return;
	}

	n = (int)(SF_ELAPSED(client) / ms);
	client->ps.gunframe = first + ((n < count) ? n : count - 1);

	if (client->weaponstate == WEAPON_READY)
	{
		if (client->newweapon)
		{
			client->weaponstate = WEAPON_DROPPING;

			if (!SF_Play(ent, weapon, weapon->done))
			{
				SF_Draw(ent);
			}

			return;
		}

		if (pulled)
		{
			client->latched_buttons &= ~BUTTON_ATTACK;

			if (weapon->clip && !SF_CLIP(client, weapon))
			{
				if (!SF_Reload(ent, weapon))
				{
					SF_Play(ent, weapon, weapon->dry);
					client->weaponstate = WEAPON_ACTIVATING;
					SF_TakeAnother(ent);
				}

				return;
			}

			if (weapon->clip)
			{
				SF_CLIP(client, weapon)--;
			}

			SF_SHOTS(client) = 0;
			client->weaponstate = WEAPON_FIRING;
			SF_Play(ent, weapon, weapon->fire);
			ent->client->anim_priority = ANIM_ATTACK;
			return;
		}
	}

	if (SF_ELAPSED(client) < (count - 1) * ms)
	{
		return;
	}

	/* the sequence has ended */
	switch (client->weaponstate)
	{
		case WEAPON_DROPPING:
			SF_Draw(ent);
			return;
		case WEAPON_FIRING:

			if (weapon->clip && !SF_CLIP(client, weapon) && SF_Reload(ent, weapon))
			{
				return;
			}

			if (!pulled)
			{
				SF_BURST(client) = 0;
			}

			break;
		case WEAPON_ACTIVATING:
		{
			int was, dummy;

			was = weapon->reload ? GhoulKit_Sequence(SF_WeaponModel(weapon), weapon->reload,
					&dummy, &dummy, &ms) : -1;

			if (was == seq)
			{
				SF_Reloaded(client, weapon);

				if (weapon->pellets && !pulled && SF_Reload(ent, weapon))
				{
					return;
				}
			}

			break;
		}
		default:
			break;
	}

	client->weaponstate = WEAPON_READY;
	SF_Play(ent, weapon, weapon->idle);
}

void
SF_UseWeapon(edict_t *ent, gitem_t *item)
{
	if (!ent || !ent->client || !item || (item == ent->client->pers.weapon))
	{
		return;
	}

	ent->client->newweapon = item;
}

/* (what the status bar tells of: the magazine and what there is besides) */
void
SF_SetStats(edict_t *ent)
{
	gclient_t *client = ent->client;
	const sf_weapon_t *weapon = g_edicts->style ? NULL : SF_Weapon(client->pers.weapon);
	int *reserve = weapon ? SF_Reserve(client, weapon) : NULL;

	client->ps.stats[STAT_AMMO_ICON] = (weapon && weapon->clip) ? gi.imageindex("frame_bottom") : 0;
	client->ps.stats[STAT_AMMO] = (weapon && weapon->clip) ? SF_CLIP(client, weapon) : 0;
	client->ps.stats[STAT_SELECTED_ICON] = reserve ? *reserve : 0;
}

/* (the knife, and the pistol with as much again as is in it) */
/* (what is held as a level begins is loaded with it) */
void
SF_PrecacheHeld(void)
{
	gitem_t *item;
	int i, n;

	for (i = 0; i < SF_WEAPONS; i++)
	{
		item = FindItemByClassname((char *)sf_weapons[i].classname);

		for (n = 0; item && (n < game.maxclients); n++)
		{
			if ((i < 2) || game.clients[n].pers.inventory[ITEM_INDEX(item)])
			{
				SF_PrecacheWeapon(item);
				break;
			}
		}
	}
}

void
SF_StartKit(gclient_t *client)
{
	static const char *kit[] = { "item_weapon_knife", "item_weapon_pistol1" };
	gitem_t *item;
	int i;

	for (i = 0; i < 2; i++)
	{
		item = FindItemByClassname((char *)kit[i]);

		if (item)
		{
			client->pers.inventory[ITEM_INDEX(item)] = 1;
			SF_FillClip(client, item);
			client->pers.weapon = item;
			client->pers.selected_item = ITEM_INDEX(item);
		}
	}

	item = FindItemByClassname("item_ammo_sp_pistol");

	if (item)
	{
		client->pers.inventory[ITEM_INDEX(item)] = 36;
	}
}
