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

enum
{
	SHOOTS_BULLET, SHOOTS_ROCKET, SHOOTS_SLUG, SHOOTS_FLAME, SHOOTS_BEAM,
	ALT_NONE, ALT_THROW, ALT_SCOPE, ALT_BLAST, ALT_BURNING, ALT_SPLIT, ALT_BURST, ALT_FIREBALL
};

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
	int shoots; /* SHOOTS_... */
	/* what is played over and over for as long as it is held, and then */
	const char *loop, *end;
	/* what else it can do, what comes after that, and the rounds it takes */
	const char *alt, *after;
	int cost, other;
	/* how much each of the two raises the alarm, and what it weighs */
	float heard, alt_heard;
	int weight;
	/* how far off each is heard */
	float loud, alt_loud;
} sf_weapon_t;

static const sf_weapon_t sf_weapons[] = {
	{ "item_weapon_knife", "knife", "READY", "IDLE", "FIRE1_1A", NULL, "DONE", NULL,
	  NULL, 0, 22, 0, 0, 0, 64, 0, NULL, SHOOTS_BULLET, NULL, NULL, "FIRE2_1", "FIRE2_2", 1, ALT_THROW, 0, 0, 0, 0, 0 },
	{ "item_weapon_pistol1", "pistol1", "READY_A", "IDLE_A", "FIRE1_A", "RELOAD_A", "DONE_A", "DRYFIRE_1HAND",
	  "item_ammo_sp_pistol", 18, 45, 0, 0.3f, 1.5f, 1536, 1, "weapons/gpistol/fire.wav",
	  SHOOTS_BULLET, NULL, NULL, NULL, NULL, 0, ALT_NONE, 0.03f, 0, 1, 300, 0 },
	{ "item_weapon_pistol2", "pistol2", "READY_A", "IDLE_A", "FIRE1_A", "RELOAD_A", "DONE_A", "DRYFIRE_LHAND",
	  "item_ammo_sp_pistol2", 9, 120, 0, 0.2f, 0.8f, 2400, 5, "weapons/dpistol/fire.wav",
	  SHOOTS_BULLET, NULL, NULL, NULL, NULL, 0, ALT_NONE, 0.08f, 0, 1, 700, 0 },
	{ "item_weapon_machinepistol", "mpistol", "READY", "IDLE", "FIRE2_1", "RELOAD", "DONE", "DRYFIRE",
	  "item_ammo_sp_pistol", 32, 40, 0, 0.6f, 3.5f, 1536, 0, "weapons/ipistol/fire.wav",
	  SHOOTS_BULLET, NULL, NULL, NULL, NULL, 0, ALT_NONE, 0, 0, 2, 0, 0 },
	{ "item_weapon_assault_rifle", "assaultrifle", "READY", "IDLE_A", "FIRE1_A", "RELOAD_A", "DONE_A", "DRYFIRE_UP",
	  "item_ammo_sp_auto", 40, 45, 0, 0.4f, 1.8f, 1536, 0, "weapons/assault/fire.wav",
	  SHOOTS_BULLET, NULL, NULL, NULL, NULL, 0, ALT_NONE, 0.03f, 0, 2, 600, 0 },
	{ "item_weapon_sniper_rifle", "sniperrifle", "READY", "IDLE_A", "FIRE1", "RELOAD", "DONE_A", "DRYFIRE",
	  "item_ammo_sp_auto", 6, 80, 0, 0, 0, 4800, 2, "weapons/sniper/fire.wav",
	  SHOOTS_BULLET, NULL, NULL, "SCOPEIN", NULL, 0, ALT_SCOPE, 0, 0, 2, 0, 0 },
	{ "item_weapon_shotgun", "shotgun", "READY", "IDLE", "FIRE1", "RELOAD_LOOP", "DONE", "DRYFIRE",
	  "item_ammo_sp_shotgun", 8, 14, 12, 3.5f, 3.5f, 1024, 5, "weapons/shotgun/fire.wav",
	  SHOOTS_BULLET, NULL, NULL, NULL, NULL, 0, ALT_NONE, 0.2f, 0, 2, 800, 0 },
	{ "item_weapon_autoshotgun", "autoshotgun", "READY", "IDLE", "FIRE1", "RELOAD", "DONE", "DRYFIRE",
	  "item_ammo_sp_slug", 10, 100, 0, 1.5f, 1.5f, 1536, 4, "weapons/autoshot/fire.wav",
	  SHOOTS_SLUG, NULL, NULL, "FIRE2", NULL, 2, ALT_BLAST, 0.04f, 0.02f, 2, 400, 800 },
	{ "item_weapon_machinegun", "machinegun", "READY", "IDLE", "FIRE1_1", "RELOAD", "DONE", "DRYFIRE",
	  "item_ammo_sp_auto", 40, 100, 0, 0.1f, 0.4f, 2400, 0, "weapons/mgun/fire.wav",
	  SHOOTS_BULLET, NULL, NULL, "FIRE2", NULL, 10, ALT_BURNING, 0.08f, 0.01f, 2, 1000, 500 },
	{ "item_weapon_rocketlauncher", "rocket", "READY", "IDLE", "FIRE1", "RELOAD", "DONE", "DRYFIRE",
	  "item_ammo_sp_rocket", 4, 250, 0, 0, 0, 0, 0, "weapons/rocket/fire.wav",
	  SHOOTS_ROCKET, NULL, NULL, "FIRE2", NULL, 1, ALT_SPLIT, 0.2f, 0.1f, 3, 0, 0 },
	{ "item_weapon_flamegun", "flamegun", "READY", "IDLE", "FIRE1_1", NULL, "DONE", "DRYFIRE",
	  NULL, 60, 10, 0, 0, 0, 280, 0, "weapons/flamegun/fire.wav",
	  SHOOTS_FLAME, "FIRE1_IDLE", "FIRE1_2", "FIRE2_1", "FIRE2_2", 6, ALT_FIREBALL, 0, 0.3f, 3, 0, 0 },
	{ "item_weapon_microwavepulse", "mpg", "READY", "IDLE", "FIRE2", "RELOAD", "DONE", "DRYFIRE",
	  "item_ammo_sp_battery", 30, 20, 0, 0, 0, 1024, 0, "weapons/mpg/fire.wav",
	  SHOOTS_BEAM, "FIRE2_LOOP", "FIRE2_END", "FIRE1", "CHARGE", 10, ALT_BURST, 0, 0, 3, 0, 0 }
};

#define SF_WEAPONS ((int)(sizeof(sf_weapons) / sizeof(sf_weapons[0])))

/* (what is in a weapon's magazine is held past the items there are) */
#define SF_CLIP(client, weapon) ((client)->pers.inventory[SF_ClipAt((int)((weapon) - sf_weapons))])

/* (of the client's own: the sequence the weapon is in, how far, and the
 * shots of the burst) */
#define SF_SEQUENCE(client) ((client)->silencer_shots)
#define SF_ELAPSED(client) ((client)->grenade_time)
#define SF_BURST(client) ((client)->machinegun_shots)
/* (...of the sequence) */
#define SF_SHOTS(client) ((client)->breather_sound)
/* (it does what else it can) */
#define SF_ALT(client) ((client)->grenade_blew_up)
/* (how wide he saw through a scope before he reloaded; else 0) */
#define SF_SCOPED(client) ((client)->killer_yaw)

/* (those there were first are where they were) */
static int
SF_ClipAt(int weapon)
{
	return (weapon < 10) ? MAX_ITEMS - 10 + weapon : MAX_ITEMS - 1 - weapon;
}

/* how wide one sees with nothing before one's eye */
static float
SF_Wide(gclient_t *client)
{
	float fov = (float)atof(Info_ValueForKey(client->pers.userinfo, "fov"));

	return ((fov < 1) || deathmatch->value) ? 90 : (fov > 160) ? 160 : fov;
}

#define SF_ZOOMED(client) ((client)->ps.fov <= 60)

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

void
SF_SetClip(gclient_t *client, const gitem_t *item, int rounds)
{
	const sf_weapon_t *weapon = SF_Weapon(item);

	if (weapon)
	{
		SF_CLIP(client, weapon) = (rounds > weapon->clip) ? weapon->clip : (rounds < 0) ? 0 : rounds;
	}
}

int
SF_Weight(const gitem_t *item)
{
	const sf_weapon_t *weapon = SF_Weapon(item);

	return weapon ? weapon->weight : 0;
}

int
SF_Carried(const gclient_t *client)
{
	const gitem_t *item;
	int i, all = 0;

	for (i = 0; i < SF_WEAPONS; i++)
	{
		item = FindItemByClassname((char *)sf_weapons[i].classname);
		all += (item && client->pers.inventory[ITEM_INDEX(item)]) ? sf_weapons[i].weight : 0;
	}

	return all;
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
	const char *names[10];
	int i;

	if (!weapon)
	{
		return;
	}

	SV_GhoulIndex(SF_WeaponModel(weapon));
	/* (it may be let go of) */
	SV_GhoulIndex(item->world_model);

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
	names[6] = weapon->loop;
	names[7] = weapon->end;
	names[8] = weapon->alt;
	names[9] = weapon->after;

	switch (weapon->other)
	{
		case ALT_THROW:
			SV_GhoulIndex("ghoul/enemy/bolt/w_knife.ghb");
			gi.soundindex("weapons/knife/throwloop.wav");
			gi.soundindex("weapons/knife/impact.wav");
			break;
		case ALT_SCOPE:
			gi.soundindex("weapons/sniper/zoom.wav");
			break;
		case ALT_BLAST:
			SF_PrecacheThrown(THROWN_BLAST);
			SF_EffectIndex("weapons/world/slugexplode");
			SF_EffectIndex("weapons/world/slugthrow");
			break;
		case ALT_BURNING:
			SF_PrecacheThrown(THROWN_BURNING);
			break;
		case ALT_SPLIT:
			SF_EffectIndex("weapons/world/rockettrail_alt1");
			SF_EffectIndex("weapons/world/rockettrail_alt2");
			SF_EffectIndex("weapons/world/rocketsplit");
			SF_EffectIndex("weapons/world/rocketexplode_alt");
			SV_GhoulIndex("ghoul/weapon/projectiles/rocket/rocket.ghb");
			gi.soundindex("weapons/rocket/flylp.wav");
			break;
		case ALT_BURST:
			SF_EffectIndex("weapons/world/mpgburst");
			SF_EffectIndex("weapons/world/mpgzap");
			SF_EffectIndex("environ/pulsecook");
			SF_EffectIndex("gore/mpgsplatter");
			gi.soundindex("weapons/mpg/expand.wav");
			gi.soundindex("weapons/mpg/burst.wav");
			break;
		case ALT_FIREBALL:
			SF_EffectIndex("weapons/world/fthrower");
			SF_EffectIndex("weapons/world/flamehitwall");
			SF_EffectIndex("weapons/world/fballtrail");
			SF_EffectIndex("weapons/world/fballimpact");
			SF_EffectIndex("environ/onfireburst");
			break;
		default:
			break;
	}

	for (i = 0; i < 10; i++)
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

static qboolean
SF_Large(const sf_weapon_t *weapon)
{
	return !strcmp(weapon->dir, "sniperrifle") || !strcmp(weapon->dir, "machinegun");
}

static void
SF_Fire(edict_t *ent, const sf_weapon_t *weapon)
{
	gclient_t *client = ent->client;
	vec3_t start, forward, right;
	int spread; /* (which of the pellets) */
	float wide;

	AngleVectors(client->v_angle, forward, right, NULL);
	SF_Eye(ent, start);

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
	else if (weapon->shoots == SHOOTS_FLAME)
	{
		VectorMA(start, 24, forward, start);
		VectorMA(start, 6, right, start);
		start[2] -= 8;
		SF_FireFlame(ent, start, forward);
	}
	else if (weapon->shoots == SHOOTS_BEAM)
	{
		SF_FireBeam(ent, start, forward, false);
	}
	else if (weapon->shoots == SHOOTS_SLUG)
	{
		SF_FireSlug(ent, start, forward, weapon->damage);
	}
	else if (weapon->shoots == SHOOTS_BULLET)
	{
		SF_Bullet(ent, start, forward, weapon->damage, 2, wide * 0.01745f, 8192, MOD_MACHINEGUN);
	}
	else
	{
		SF_FireRocket(ent, start, forward, weapon->damage);
	}

	client->kick_angles[0] = -weapon->kick;

	/* (who sees the flash hears the shot with it) */
	if (weapon->shoots >= SHOOTS_FLAME)
	{
		/* (these are heard as they begin) */
		if (SF_SHOTS(client) < 2)
		{
			gi.sound(ent, CHAN_WEAPON, gi.soundindex((char *)weapon->noise), 1, ATTN_NORM, 0);
		}
	}
	else if (weapon->noise && ((maxclients->value > 1) || !SF_Flashes(weapon) || SF_ZOOMED(client)))
	{
		gi.sound(ent, CHAN_WEAPON, gi.soundindex((char *)weapon->noise), 1, ATTN_NORM, 0);
	}

	gi.WriteByte(svc_muzzleflash);
	gi.WriteShort(ent - g_edicts);
	gi.WriteByte(MZ_SILENCED | MZ_BLASTER2);
	gi.multicast(ent->s.origin, MULTICAST_PVS);
	SF_Heard(ent, start, weapon->loud, NULL);

	if (weapon->pellets)
	{
		SF_Case(ent, NOISE_CASE_SHELL, 75);
	}
	else if (weapon->shoots == SHOOTS_BULLET)
	{
		/* (a rifle's, and the large machine gun's) */
		if (SF_Large(weapon))
		{
			SF_Case(ent, NOISE_CASE_LARGE, 100);
		}
		else
		{
			SF_Case(ent, NOISE_CASE, 50);
		}
	}

	SF_Alarm(weapon->heard);
}

/* does what he holds kill without a sound */
qboolean
SF_Silent(const edict_t *who)
{
	const sf_weapon_t *weapon = who->client ? SF_Weapon(who->client->pers.weapon) : NULL;

	return weapon && (weapon->shoots == SHOOTS_BULLET) && !weapon->loud;
}

/* what else a weapon can do is done */
static void
SF_AltFire(edict_t *ent, const sf_weapon_t *weapon)
{
	gclient_t *client = ent->client;
	vec3_t start, forward;

	AngleVectors(client->v_angle, forward, NULL, NULL);
	SF_Eye(ent, start);

	switch (weapon->other)
	{
		case ALT_THROW:
			SF_FireKnife(ent, start, forward);
			break;
		case ALT_BLAST:
			SF_Throw(ent, THROWN_BLAST, start, client->v_angle);
			client->kick_angles[0] = -weapon->kick;
			break;
		case ALT_BURNING:
			SF_Throw(ent, THROWN_BURNING, start, client->v_angle);
			break;
		case ALT_SPLIT:
			SF_FireSplit(ent, start, forward);
			client->kick_angles[0] = -2;
			break;
		case ALT_BURST:
			SF_FireBeam(ent, start, forward, true);
			break;
		case ALT_FIREBALL:
			SF_FireFireball(ent, start, forward);
			break;
		default:
			return;
	}

	SF_Heard(ent, start, weapon->alt_loud, NULL);
	SF_Alarm(weapon->alt_heard);
}

/* the rounds there are besides those in the magazine */
static int *
SF_Reserve(gclient_t *client, const sf_weapon_t *weapon)
{
	gitem_t *item = weapon->ammo ? FindItemByClassname((char *)weapon->ammo) : NULL;

	return item ? &client->pers.inventory[ITEM_INDEX(item)] : NULL;
}

/* (what is in a weapon like one's own; rounds: what is told of it, and one
 * more) */
qboolean
SF_TakeRounds(gclient_t *client, const gitem_t *item, int rounds)
{
	const sf_weapon_t *weapon = SF_Weapon(item);
	int *reserve = weapon ? SF_Reserve(client, weapon) : NULL;
	int most = reserve ? FindItemByClassname((char *)weapon->ammo)->tag % 1000 : 0;

	if (!reserve || (*reserve >= most))
	{
		return false;
	}

	*reserve += rounds ? rounds - 1 : (weapon->clip + 1) / 2;
	*reserve = (*reserve > most) ? most : *reserve;
	return true;
}

/* He sees that wide through a scope: 6 to 60, or -1 for as ever. It is heard
 * when it changes, every other time. */
void
SF_Zoom(edict_t *ent, float wide)
{
	gclient_t *client = ent->client;

	wide = (wide == -1) ? SF_Wide(client) : (wide < 6) ? 6 : (wide > 60) ? 60 : wide;

	if ((wide != client->ps.fov) && !(level.framenum & 1))
	{
		gi.sound(ent, CHAN_ITEM, gi.soundindex("weapons/sniper/zoom.wav"), 0.6f, ATTN_NONE, 0);
	}

	client->ps.fov = wide;
}

static qboolean
SF_Reload(edict_t *ent, const sf_weapon_t *weapon)
{
	gclient_t *client = ent->client;
	int *reserve = SF_Reserve(client, weapon);
	float wide;

	if (!reserve || (*reserve < 1) || (SF_CLIP(client, weapon) >= weapon->clip) ||
		!SF_Play(ent, weapon, weapon->reload))
	{
		return false;
	}

	SF_BURST(client) = 0;
	SF_ALT(client) = false;
	wide = SF_ZOOMED(client) ? client->ps.fov : 0;
	SF_Unzoom(client);
	SF_SCOPED(client) = wide;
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

void
SF_Unzoom(gclient_t *client)
{
	SF_SCOPED(client) = 0;

	if (SF_ZOOMED(client))
	{
		client->ps.fov = SF_Wide(client);
	}
}

/* fuel goes into what burns it, if one has that or not */
qboolean
SF_AddFuel(gclient_t *client, int count)
{
	const sf_weapon_t *weapon = SF_Weapon(FindItemByClassname("item_weapon_flamegun"));

	if (!weapon || (SF_CLIP(client, weapon) >= weapon->clip))
	{
		return false;
	}

	SF_CLIP(client, weapon) += count;

	if (SF_CLIP(client, weapon) > weapon->clip)
	{
		SF_CLIP(client, weapon) = weapon->clip;
	}

	return true;
}

/* (the best there are rounds for) */
static void
SF_TakeAnother(edict_t *ent)
{
	gclient_t *client = ent->client;
	int i, best = 0;

	for (i = 1; i < SF_WEAPONS; i++)
	{
		gitem_t *item = FindItemByClassname((char *)sf_weapons[i].classname);
		int *reserve = SF_Reserve(client, &sf_weapons[i]);

		/* (not one that is as bad for who has it) */
		if ((sf_weapons[i].shoots != SHOOTS_ROCKET) && (sf_weapons[i].shoots != SHOOTS_FLAME) &&
			item && client->pers.inventory[ITEM_INDEX(item)] &&
			(SF_CLIP(client, &sf_weapons[i]) || (reserve && *reserve)))
		{
			best = i;
		}
	}

	client->newweapon = FindItemByClassname((char *)sf_weapons[best].classname);
}

static void SF_Draw(edict_t *ent);

/* What he has in his hand is before him, with what is in it. (The knife he
 * keeps.) */
void
SF_DropWeapon(edict_t *ent)
{
	gclient_t *client = ent->client;
	const sf_weapon_t *weapon = SF_Weapon(client->pers.weapon);
	edict_t *drop;

	if (!weapon || (weapon == sf_weapons) || (ent->health <= 0) || SF_Held(ent) ||
		(g_edicts->style & (SF_UNARMED | SF_HOLSTERED)))
	{
		return;
	}

	drop = SF_DropItem(ent, weapon->classname);

	if (!drop)
	{
		return;
	}

	drop->dmg = weapon->clip ? SF_CLIP(client, weapon) + 1 : 0;
	SF_CLIP(client, weapon) = 0;
	client->pers.inventory[ITEM_INDEX(client->pers.weapon)] = 0;
	SF_TakeAnother(ent);
	SF_Draw(ent);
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
	SF_ALT(client) = false;
	SF_Unzoom(client);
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
	int first, count, seq, n, zoom;
	qboolean pulled, other;

	if (ent->health <= 0)
	{
		/* (SF_SCOPED is what way he looks by now) */
		client->ps.fov = SF_ZOOMED(client) ? SF_Wide(client) : client->ps.fov;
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

		/* (a scene's camera has a scope of its own) */
		if (!SF_Held(ent))
		{
			SF_Unzoom(client);
		}

		client->latched_buttons &= ~(BUTTON_ATTACK | BUTTON_ALTATTACK);
		return;
	}

	/* (what is before one's eye hides it) */
	client->ps.gunindex = SF_ZOOMED(client) ? 0 : SV_GhoulIndex(SF_WeaponModel(weapon));
	seq = SF_SEQUENCE(client) - 1;

	if ((seq < 0) && !SF_Play(ent, weapon, weapon->idle))
	{
		return;
	}

	seq = SF_SEQUENCE(client) - 1;
	at = SF_ELAPSED(client);
	SF_ELAPSED(client) = at + 1000 * FRAMETIME;
	pulled = ((client->buttons | client->latched_buttons) & BUTTON_ATTACK) != 0;
	other = ((client->buttons | client->latched_buttons) & BUTTON_ALTATTACK) != 0;

	zoom = (client->buttons | client->latched_buttons) & (BUTTON_NEARER | BUTTON_FARTHER);
	client->latched_buttons &= ~(BUTTON_NEARER | BUTTON_FARTHER);

	/* (it is nearer for as long as what opened it is held, too; not a
	 * scene's camera's) */
	if ((weapon->other == ALT_SCOPE) && SF_ZOOMED(client) && !client->ps.stats[STAT_H2_CAMERA])
	{
		if (SF_ALT(client) && !(client->buttons & BUTTON_ALTATTACK))
		{
			SF_ALT(client) = false;
		}

		if ((zoom == BUTTON_NEARER) || (!zoom && SF_ALT(client)))
		{
			SF_Zoom(ent, client->ps.fov - 5);
		}
		else if (zoom == BUTTON_FARTHER)
		{
			SF_Zoom(ent, client->ps.fov + 5);
		}
	}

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
			if (!client->ps.gunindex)
			{
				continue;
			}

			gi.WriteByte(svc_temp_entity);
			gi.WriteByte(TE_SF_HELD);
			gi.WriteByte(client->ps.gunindex);
			gi.WriteShort(seq);
			gi.WriteByte(n);
			gi.unicast(ent, false);
		}
		else if (!strcmp(type, "altfire") && (client->weaponstate == WEAPON_FIRING) && SF_ALT(client))
		{
			/* (as above: each of the rockets) */
			if (SF_SHOTS(client)++)
			{
				if (!SF_CLIP(client, weapon))
				{
					continue;
				}

				SF_CLIP(client, weapon)--;
			}

			SF_AltFire(ent, weapon);
		}
		else if (weapon->loop && !strcmp(type, "fire") && (client->weaponstate == WEAPON_FIRING))
		{
			/* (these burn for as long as they are held, some of it as a
			 * sequence of it begins and some as it says) */
			if (!(client->buttons & BUTTON_ATTACK) || ((*what == '1') && !SF_CLIP(client, weapon)))
			{
				client->weaponstate = WEAPON_ACTIVATING;
				SF_SEQUENCE(client) = 0;
				SF_SHOTS(client) = 0;
				SF_Play(ent, weapon, weapon->end);
				return;
			}

			if (*what == '1')
			{
				SF_CLIP(client, weapon)--;
			}

			SF_SHOTS(client)++;
			SF_Fire(ent, weapon);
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
			SF_ALT(client) = false;
			client->weaponstate = WEAPON_FIRING;
			SF_Play(ent, weapon, weapon->fire);
			ent->client->anim_priority = ANIM_ATTACK;
			return;
		}

		if (other)
		{
			client->latched_buttons &= ~BUTTON_ALTATTACK;

			if (weapon->other == ALT_SCOPE)
			{
				if (!SF_ZOOMED(client))
				{
					client->weaponstate = WEAPON_ACTIVATING;
					SF_ALT(client) = true;
					SF_Play(ent, weapon, weapon->alt);
				}
				else if (!SF_ALT(client))
				{
					SF_Unzoom(client);
					client->weaponstate = WEAPON_ACTIVATING;
					SF_Play(ent, weapon, "SCOPEOUT");
				}

				return;
			}

			if (weapon->alt)
			{
				/* (the last knife is not thrown) */
				int *have = weapon->clip ? &SF_CLIP(client, weapon) :
					&client->pers.inventory[ITEM_INDEX(client->pers.weapon)];

				if (*have < weapon->cost + (weapon->clip ? 0 : 1))
				{
					if (!SF_Reload(ent, weapon) && weapon->dry)
					{
						SF_Play(ent, weapon, weapon->dry);
						client->weaponstate = WEAPON_ACTIVATING;
					}

					return;
				}

				if (SF_Play(ent, weapon, weapon->alt))
				{
					*have -= weapon->cost;
					SF_SHOTS(client) = 0;
					SF_ALT(client) = true;
					client->weaponstate = WEAPON_FIRING;
				}

				return;
			}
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

			/* (what comes after it) */
			if (SF_ALT(client))
			{
				int dummy;

				if (weapon->after && (seq == GhoulKit_Sequence(SF_WeaponModel(weapon), weapon->alt, &dummy, &dummy, &ms)) &&
					SF_Play(ent, weapon, weapon->after))
				{
					return;
				}

				SF_ALT(client) = false;
			}
			else if (weapon->loop && (client->buttons & BUTTON_ATTACK) && SF_CLIP(client, weapon))
			{
				SF_CLIP(client, weapon)--;
				SF_Play(ent, weapon, weapon->loop);
				return;
			}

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

			/* (it is before his eye) */
			if ((weapon->other == ALT_SCOPE) && SF_ALT(client) && !SF_ZOOMED(client) &&
				(seq == GhoulKit_Sequence(SF_WeaponModel(weapon), weapon->alt, &dummy, &dummy, &ms)))
			{
				client->ps.fov = 60;
				client->ps.gunindex = 0;
				gi.sound(ent, CHAN_ITEM, gi.soundindex("weapons/sniper/zoom.wav"), 1, ATTN_NORM, 0);
				break;
			}

			was = weapon->reload ? GhoulKit_Sequence(SF_WeaponModel(weapon), weapon->reload,
					&dummy, &dummy, &ms) : -1;

			if (was == seq)
			{
				SF_Reloaded(client, weapon);

				if ((weapon->other == ALT_SCOPE) && SF_SCOPED(client))
				{
					client->ps.fov = SF_SCOPED(client);
					client->ps.gunindex = 0;
					SF_ALT(client) = true;
				}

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
	static const byte lines[] = { 0, 1, 2, 7, 5, 4, 3, 8, 6, 10, 9, 11 };
	gclient_t *client = ent->client;
	const sf_weapon_t *weapon = g_edicts->style ? NULL : SF_Weapon(client->pers.weapon);
	int *reserve = weapon ? SF_Reserve(client, weapon) : NULL;

	/* (which it is: its line in strip/weapons.sp, and one more; and -1 for
	 * what it has none of) */
	client->ps.stats[STAT_AMMO_ICON] = weapon ? lines[weapon - sf_weapons] + 1 : 0;
	client->ps.stats[STAT_AMMO] = (weapon && weapon->clip) ? SF_CLIP(client, weapon) : -1;
	client->ps.stats[STAT_SELECTED_ICON] = reserve ? *reserve : -1;
	client->ps.stats[STAT_SF_SCOPE] = (weapon && (weapon->other == ALT_SCOPE) && SF_ZOOMED(client)) ? 1 : 0;
	client->ps.stats[STAT_SF_ALARM] = deathmatch->value ? 0 : SF_AlarmStat();
	SF_EquipStats(ent);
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
