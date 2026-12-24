/*
 * Heretic II in the base game's module: what is Heretic II's own, used
 * when the game's directory is its "base". The rest - the level's
 * doors, lifts and triggers, the player's movement - is the base
 * game's, which Heretic II was built from.
 *
 * This file: the player. Corvus is seen from behind, and his model's
 * frames are his own: the ranges below are the model's frame names
 * (players/male/tris.fm; the female model has the same frames).
 */

#include "../header/local.h"

qboolean h2_active;

void
H2_Init(void)
{
	cvar_t *dir = gi.cvar("game", "", 0);

	h2_active = !Q_stricmp(dir->string, "base") && !gi.cvar("sof", "0", 0)->value;
	if (h2_active)
	{
		gi.dprintf("Heretic II: the base game's module with Heretic II's player.\n");
		H2_InitMonsters();
	}
}

typedef struct
{
	short first, last;
} h2_frames_t;

static const h2_frames_t h2_breath   = { 118, 140 };	/* standing */
static const h2_frames_t h2_run      = { 1114, 1119 };
static const h2_frames_t h2_jog      = { 518, 525 };
static const h2_frames_t h2_jogback  = { 526, 531 };
static const h2_frames_t h2_strafe_l = { 821, 828 };
static const h2_frames_t h2_strafe_r = { 1092, 1099 };
static const h2_frames_t h2_creep    = { 235, 246 };	/* crouched */
static const h2_frames_t h2_falling  = { 406, 420 };
static const h2_frames_t h2_swim     = { 10, 19 };
static const h2_frames_t h2_swimidle = { 483, 497 };
static const h2_frames_t h2_death    = { 287, 300 };

/* (the next frame of a range that is run round, or its first) */
static void
H2_Loop(edict_t *ent, const h2_frames_t *range)
{
	if ((ent->s.frame >= range->first) && (ent->s.frame < range->last))
	{
		ent->s.frame++;
	}
	else
	{
		ent->s.frame = range->first;
	}
}

/* (the next frame of a range that ends on its last) */
static void
H2_Hold(edict_t *ent, const h2_frames_t *range)
{
	if ((ent->s.frame >= range->first) && (ent->s.frame < range->last))
	{
		ent->s.frame++;
	}
	else if (ent->s.frame != range->last)
	{
		ent->s.frame = range->first;
	}
}

void
H2_SetClientFrame(edict_t *ent)
{
	vec3_t forward, right, angles;
	float ahead, aside, speed;

	if (!ent || !ent->client)
	{
		return;
	}

	H2_ShrinesTime(ent);

	if (ent->deadflag)
	{
		H2_Hold(ent, &h2_death);
		return;
	}

	/* (armor comes and goes with what is left of it) */
	H2_SetHeld(ent);

	if (H2_RopeFrame(ent))
	{
		return;
	}

	/* (H2_WeaponThink has him in the weapon's pose) */
	if (ent->client->weaponstate == WEAPON_FIRING)
	{
		ent->s.frame = ent->client->ps.gunframe;
		return;
	}

	VectorSet(angles, 0, ent->client->v_angle[YAW], 0);
	AngleVectors(angles, forward, right, NULL);
	ahead = ent->velocity[0] * forward[0] + ent->velocity[1] * forward[1];
	aside = ent->velocity[0] * right[0] + ent->velocity[1] * right[1];
	speed = (float)sqrt(ahead * ahead + aside * aside);

	if (ent->waterlevel >= 2)
	{
		H2_Loop(ent, (speed > 20) ? &h2_swim : &h2_swimidle);
	}
	else if (!ent->groundentity)
	{
		H2_Hold(ent, &h2_falling);
	}
	else if (speed < 20)
	{
		if (ent->client->ps.pmove.pm_flags & PMF_DUCKED)
		{
			ent->s.frame = h2_creep.first;
		}
		else
		{
			H2_Loop(ent, &h2_breath);
		}
	}
	else if (ent->client->ps.pmove.pm_flags & PMF_DUCKED)
	{
		H2_Loop(ent, &h2_creep);
	}
	else if (fabs(aside) > fabs(ahead))
	{
		H2_Loop(ent, (aside < 0) ? &h2_strafe_l : &h2_strafe_r);
	}
	else if (ahead < 0)
	{
		H2_Loop(ent, &h2_jogback);
	}
	else
	{
		H2_Loop(ent, (speed > 180) ? &h2_run : &h2_jog);
	}
}
