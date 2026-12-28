/*
 * This file is part of vitaQuakeII and is distributed under the terms of
 * the GNU General Public License, version 2 or later (see LICENSE).
 */

/* Soldier of Fortune: helicopters, tanks and snowcats. They do what a script
 * tells them, one thing after another; between whiles their guns look after
 * themselves. What each is at is with the scripts' state (sf_script.h), so
 * that it is saved with that. */

#include "../header/local.h"
#include "sf_effects.h"
#include "sf_models.h"
#include "sf_script.h"

int SV_GhoulIndex(char *name);

#define PARKED 1	/* a tank: it does nothing; a helicopter: in the air */
#define ROCKETS_ALL 4
#define TURNS_HIND 16

#define F_GUN 1
#define F_ROCKETS 2
#define F_HIND 4
#define F_DOWN 8		/* it falls */
#define F_WRECK 16
#define F_THIN 32		/* it finds its way as if it were a point */

#define SECOND_LEG 8	/* the phases of who goes round something */

typedef struct
{
	const char *classname;
	int kind;
	const char *model, *turret;
	vec3_t mins, maxs;
	vec3_t pivot;	/* what the turret turns about */
	float turn, drive, aim;
} sf_vehicle_t;

static const sf_vehicle_t sf_vehicles[] = {
	{ "m_x_chopper_black", RIDE_HELICOPTER, "ghoul/:chopper_black", NULL,
		{ -90, -70, -50 }, { 90, 70, 60 }, { 0, 0, 0 }, 9, 80, 0 },
	{ "m_x_chopper_green", RIDE_HELICOPTER, "ghoul/:chopper_green", NULL,
		{ -90, -70, -50 }, { 90, 70, 60 }, { 0, 0, 0 }, 9, 80, 0 },
	{ "m_x_chopper_white", RIDE_HELICOPTER, "ghoul/:chopper_white", NULL,
		{ -90, -70, -50 }, { 90, 70, 60 }, { 0, 0, 0 }, 9, 80, 0 },
	{ "m_x_hind", RIDE_HELICOPTER, "ghoul/:hind", NULL,
		{ -90, -70, -89 }, { 90, 70, 60 }, { 0, 0, 0 }, 9, 80, 0 },
	{ "m_x_tank", RIDE_TANK, "ghoul/:tank", "ghoul/:tank_top",
		{ -80, -80, -44 }, { 80, 80, 61 }, { -5, 0, 22 }, 2, 5, 2.3f },
	{ "m_x_snowcat", RIDE_SNOWCAT, "ghoul/:snowcat", "ghoul/:snowcat_top",
		{ -67, -67, -34 }, { 67, 67, 58 }, { 26, 0, 34 }, 3, 7, 4 }
};

/* What is on a turret, and tilts: a tank's cannon and its machine gun, that
 * turns by itself as well, and a snowcat's two guns. They are the turret's
 * mynoise and mynoise2. */
typedef struct
{
	char *model;
	vec3_t place, pivot;	/* where on the turret, and what of it that is */
	vec3_t muzzle;
	int back;				/* its model looks the other way */
} sf_barrel_t;

static const sf_barrel_t sf_tank_barrels[2] = {
	{ "ghoul/:tank_canon", { 46.6f, -0.2f, 37.2f }, { 25.1f, -0.2f, 37.2f }, { 250, -0.5f, 37.2f }, 0 },
	{ "ghoul/:tank_machine_gun", { -42.5f, 24.5f, 60.6f }, { -42.5f, 24.4f, 59.5f }, { -80.7f, 24.2f, 61.1f }, 1 }
};

static const sf_barrel_t sf_snowcat_barrels[2] = {
	{ "ghoul/:snowcat_gun", { 47, -9, 47.1f }, { 47, -9, 47.1f }, { 89.1f, -9, 47.1f }, 0 },
	{ "ghoul/:snowcat_gun", { 47, 11, 47.1f }, { 47, -9, 47.1f }, { 89.1f, -9, 47.1f }, 0 }
};

/* What of a helicopter looks at something: its gun, its gunner's head and
 * its pilot's. The gun is what a turret is for a tank, and has the two others
 * as its mynoise and mynoise2. */
#define LOOKS_GUN 0
#define LOOKS_GUNNER 1
#define LOOKS_PILOT 2

static char *sf_looks[3] = { "ghoul/:chopper_barrel", "ghoul/:chopper_head", "ghoul/:chopper_head" };

/* (where on the hull; a hind's are elsewhere) */
static const vec3_t sf_look_places[2][3] = {
	{ { 96.3f, 0.6f, -24.9f }, { 84.8f, 0.5f, 6.4f }, { 44.2f, 0.5f, 12.9f } },
	{ { 257.6f, -2, -63.9f }, { 224, -2, -39.9f }, { 185, -2, -20.5f } }
};

/* (what of its own is there, and the gun's end) */
static const vec3_t sf_gun_pivot = { 137.4f, 0.2f, 27.1f };
static const vec3_t sf_gun_muzzle = { 42, 0, 0 };

#define TILT(part) ((part)->speed)		/* how far down it looks, on its turret */
#define ASIDE(part) ((part)->accel)		/* and to a side, a tank's machine gun */

#define SF_VEHICLES ((int)(sizeof(sf_vehicles) / sizeof(sf_vehicles[0])))

static const sf_vehicle_t *
SF_Vehicle(const edict_t *ent)
{
	int i;

	for (i = 0; ent->classname && (i < SF_VEHICLES); i++)
	{
		if (!strcmp(ent->classname, sf_vehicles[i].classname))
		{
			return &sf_vehicles[i];
		}
	}

	return NULL;
}

/* (0 to 4: how much they are up to) */
int
SF_Tough(void)
{
	int s = (int)skill->value;

	return (s < 0) ? 0 : (s >= 3) ? 4 : s;
}

/* what a bullet does to it: a helicopter's hull has it a tenth */
int
SF_VehicleTakes(const edict_t *ent, int damage)
{
	const sf_vehicle_t *is = SF_Vehicle(ent);

	return (!is || (is->kind != RIDE_HELICOPTER)) ? damage : (damage < 10) ? 1 : damage / 10;
}

qboolean
SF_IsVehicle(const edict_t *ent)
{
	return SF_Vehicle(ent) != NULL;
}

/* a point of a model's, where that is */
void
SF_PointOf(const vec3_t origin, vec3_t angles, const vec3_t point, vec3_t at)
{
	vec3_t forward, right, up;
	int i;

	AngleVectors(angles, forward, right, up);

	for (i = 0; i < 3; i++)
	{
		at[i] = origin[i] + forward[i] * point[0] - right[i] * point[1] + up[i] * point[2];
	}
}

float
SF_YawOff(float want, float is)
{
	float d = anglemod(want - is);

	return (d > 180) ? d - 360 : d;
}

/* so far at once, and no further; true: it is there */
qboolean
SF_Toward(float *is, float want, float step)
{
	float d = want - *is;

	if ((d <= step) && (d >= -step))
	{
		*is = want;
		return true;
	}

	*is += (d > 0) ? step : -step;
	return false;
}

static qboolean
SF_TurnTo(edict_t *self, float yaw, float step)
{
	float d = SF_YawOff(yaw, self->s.angles[YAW]);

	if ((d <= step) && (d >= -step))
	{
		self->s.angles[YAW] = anglemod(yaw);
		return true;
	}

	self->s.angles[YAW] = anglemod(self->s.angles[YAW] + ((d > 0) ? step : -step));
	return false;
}

/* ------------------------------------------------------------------ guns */

static edict_t *
SF_RideFoe(edict_t *self, vec3_t from)
{
	edict_t *player = &g_edicts[1];
	vec3_t eye;
	trace_t tr;

	if (!player->inuse || !player->client || (player->health <= 0) || (player->flags & FL_NOTARGET) ||
		SF_Held(player))
	{
		return NULL;
	}

	VectorCopy(player->s.origin, eye);
	eye[2] += player->viewheight;
	tr = gi.trace(from, NULL, NULL, eye, self, MASK_OPAQUE | CONTENTS_WINDOW);
	return ((tr.fraction == 1.0) || (tr.ent == player)) ? player : NULL;
}

/* (one shot of a gun that has many) */
static void
SF_RideShot(edict_t *self, vec3_t start, vec3_t dir, float spread, int damage, const char *flash)
{
	SF_Effect(SF_EffectIndex(flash), start, dir, NULL);
	SF_Bullet(self, start, dir, damage, 4, spread, 6000, MOD_MACHINEGUN);
	gi.sound(self, CHAN_WEAPON, gi.soundindex("weapons/assault/fire.wav"), 0.9f, 0.5f, 0);
	SF_Danger(&g_edicts[1]);
}

static void
SF_RideShoots(edict_t *self, vec3_t start, const vec3_t at, float spread, int damage,
		const char *flash)
{
	vec3_t dir;

	VectorSubtract(at, start, dir);
	VectorNormalize(dir);
	SF_RideShot(self, start, dir, spread, damage, flash);
}

/* ---------------------------------------------------- tanks and snowcats */

static const sf_barrel_t *
SF_Barrels(const sf_vehicle_t *is)
{
	return (is->kind == RIDE_TANK) ? sf_tank_barrels : sf_snowcat_barrels;
}

static qboolean
SF_Armed(const sf_ride_t *ride)
{
	const edict_t *turret = &g_edicts[ride->turret];

	return ride->turret && turret->inuse && turret->mynoise && turret->mynoise2 &&
		   turret->mynoise->inuse && turret->mynoise2->inuse;
}

/* true: it looks there */
static qboolean
SF_TurnTurret(edict_t *turret, const vec3_t at, float step)
{
	vec3_t v;

	VectorSubtract(at, turret->s.origin, v);
	return SF_TurnTo(turret, vectoyaw(v), step);
}

/* (its turret is a thing of its own, that goes where it does, and what is on
 * the turret goes where that does) */
static void
SF_PlaceTurret(edict_t *self, edict_t *turret, const sf_vehicle_t *is)
{
	const sf_barrel_t *barrels = SF_Barrels(is);
	edict_t *part;
	vec3_t back, at;
	int i;

	turret->s.angles[PITCH] = self->s.angles[PITCH];
	turret->s.angles[ROLL] = self->s.angles[ROLL];
	SF_PointOf(self->s.origin, self->s.angles, is->pivot, at);
	VectorNegate(is->pivot, back);
	SF_PointOf(at, turret->s.angles, back, turret->s.origin);
	gi.linkentity(turret);

	for (i = 0; i < 2; i++)
	{
		part = i ? turret->mynoise2 : turret->mynoise;

		if (!part || !part->inuse)
		{
			continue;
		}

		VectorCopy(turret->s.angles, part->s.angles);
		part->s.angles[PITCH] += TILT(part);
		part->s.angles[YAW] = anglemod(part->s.angles[YAW] + ASIDE(part));

		if (barrels[i].back)
		{
			part->s.angles[PITCH] = -part->s.angles[PITCH];
			part->s.angles[YAW] = anglemod(part->s.angles[YAW] + 180);
			part->s.angles[ROLL] = -part->s.angles[ROLL];
		}

		SF_PointOf(turret->s.origin, turret->s.angles, barrels[i].place, at);
		VectorNegate(barrels[i].pivot, back);
		SF_PointOf(at, part->s.angles, back, part->s.origin);
		gi.linkentity(part);
	}
}

static edict_t *
SF_NewPart(edict_t *self, char *classname, char *model)
{
	edict_t *part = G_Spawn();

	part->classname = classname;
	part->s.renderfx |= RF_MINLIGHT;
	part->solid = SOLID_NOT;
	part->movetype = MOVETYPE_NONE;
	part->owner = self;
	/* (its origin may be in a floor: it is seen where the rest of it is) */
	VectorSet(part->mins, -180, -180, -180);
	VectorSet(part->maxs, 180, 180, 180);

	if (model)
	{
		SF_SetModel(part, model);
	}

	return part;
}

static void
SF_GiveBarrels(edict_t *self, edict_t *turret, const sf_vehicle_t *is)
{
	edict_t *part;
	int i;

	SF_SetModel(turret, is->turret);

	for (i = 0; i < 2; i++)
	{
		part = SF_NewPart(self, "sf_barrel", SF_Barrels(is)[i].model);

		if (i)
		{
			turret->mynoise2 = part;
		}
		else
		{
			turret->mynoise = part;
		}
	}
}

static edict_t *
SF_LookPart(const sf_ride_t *ride, int which)
{
	edict_t *gun = &g_edicts[ride->turret];

	return (which == LOOKS_GUN) ? gun : (which == LOOKS_GUNNER) ? gun->mynoise : gun->mynoise2;
}

/* (a direction of the hull's own in the world) */
static void
SF_ByHull(vec3_t hull[3], const vec3_t v, vec3_t out)
{
	int i;

	for (i = 0; i < 3; i++)
	{
		out[i] = hull[0][i] * v[0] - hull[1][i] * v[1] + hull[2][i] * v[2];
	}
}

/* Which way a part looks, what is to its left and over it. */
static void
SF_LookAxes(edict_t *self, const edict_t *part, vec3_t axes[3])
{
	vec3_t hull[3], own[3], angles, v;
	int i;

	AngleVectors(self->s.angles, hull[0], hull[1], hull[2]);
	VectorSet(angles, TILT(part), ASIDE(part), 0);
	AngleVectors(angles, own[0], own[1], own[2]);

	for (i = 0; i < 3; i++)
	{
		VectorCopy(own[i], v);
		SF_ByHull(hull, v, axes[i]);
	}

	VectorNegate(axes[1], axes[1]);
}

/* (their models look to their left) */
static void
SF_PlaceLooks(edict_t *self, const sf_ride_t *ride)
{
	const vec3_t *places = sf_look_places[(ride->flags & F_HIND) ? 1 : 0];
	vec3_t axes[3], at;
	edict_t *part;
	int i;

	for (i = 0; i < 3; i++)
	{
		part = SF_LookPart(ride, i);
		SF_LookAxes(self, part, axes);
		SF_PointOf(self->s.origin, self->s.angles, places[i], at);

		if (i == LOOKS_GUN)
		{
			VectorMA(at, -sf_gun_pivot[0], axes[0], at);
			VectorMA(at, -sf_gun_pivot[1], axes[1], at);
			VectorMA(at, -sf_gun_pivot[2], axes[2], at);
		}

		VectorCopy(at, part->s.origin);
		part->s.angles[YAW] = anglemod((float)(atan2(-axes[1][1], -axes[1][0]) * 180 / M_PI));
		part->s.angles[PITCH] = (float)(asin((axes[1][2] > 1) ? 1 : (axes[1][2] < -1) ? -1 : axes[1][2]) * 180 / M_PI);
		part->s.angles[ROLL] = (float)(atan2(axes[0][2], axes[2][2]) * 180 / M_PI);
		gi.linkentity(part);
	}
}

static void
SF_GiveLooks(edict_t *self, sf_ride_t *ride)
{
	edict_t *gun = SF_NewPart(self, "sf_turret", sf_looks[LOOKS_GUN]);

	gun->mynoise = SF_NewPart(self, "sf_barrel", sf_looks[LOOKS_GUNNER]);
	gun->mynoise2 = SF_NewPart(self, "sf_barrel", sf_looks[LOOKS_PILOT]);
	ride->turret = (int)(gun - g_edicts);
	SF_PlaceLooks(self, ride);
}

/* One of them turns to a point, no further than it goes: a head only to a
 * side, the gun up and down as well. True: it looks there. */
static qboolean
SF_LookAt(edict_t *self, const sf_ride_t *ride, int which, const vec3_t to)
{
	edict_t *part = SF_LookPart(ride, which);
	vec3_t from, v, hull[3];
	float x, y, z, aside, down;
	qboolean there;

	SF_PointOf(self->s.origin, self->s.angles, sf_look_places[(ride->flags & F_HIND) ? 1 : 0][which], from);
	VectorSubtract(to, from, v);
	AngleVectors(self->s.angles, hull[0], hull[1], hull[2]);
	x = DotProduct(v, hull[0]);
	y = -DotProduct(v, hull[1]);
	z = DotProduct(v, hull[2]);
	aside = (float)(atan2(y, x) * 180 / M_PI);
	down = (float)(-atan2(z, sqrt(x * x + y * y)) * 180 / M_PI);

	down = (which == LOOKS_GUN) ? down : 0;
	x = (aside < -57.3f) ? -57.3f : (aside > 57.3f) ? 57.3f : aside;
	z = (down < -45) ? -45 : (down > 45) ? 45 : down;
	there = SF_Toward(&ASIDE(part), x, 18);
	there = SF_Toward(&TILT(part), z, 18) && there;
	return there && (x == aside) && (z == down);
}

static qboolean
SF_GunAt(edict_t *self, const sf_ride_t *ride, const vec3_t to)
{
	SF_LookAt(self, ride, LOOKS_GUNNER, to);
	return SF_LookAt(self, ride, LOOKS_GUN, to);
}

/* where the gun ends, and which way it looks */
static void
SF_GunEnd(edict_t *self, const sf_ride_t *ride, vec3_t start, vec3_t dir)
{
	vec3_t axes[3];

	SF_LookAxes(self, SF_LookPart(ride, LOOKS_GUN), axes);
	SF_PointOf(self->s.origin, self->s.angles, sf_look_places[(ride->flags & F_HIND) ? 1 : 0][LOOKS_GUN], start);
	VectorMA(start, sf_gun_muzzle[0], axes[0], start);
	VectorCopy(axes[0], dir);
}

/* nobody to look at: its gun looks before it, and who flies it to where it
 * goes */
static void
SF_LooksAhead(edict_t *self, const sf_ride_t *ride)
{
	edict_t *part;
	vec3_t forward, to;
	int i;

	for (i = 0; i < ((ride->speed > 0) ? LOOKS_PILOT : LOOKS_PILOT + 1); i++)
	{
		part = SF_LookPart(ride, i);
		SF_Toward(&ASIDE(part), 0, 18);
		SF_Toward(&TILT(part), 0, 18);
	}

	if (ride->speed > 0)
	{
		VectorSubtract(ride->to, ride->from, forward);
		VectorNormalize(forward);
		VectorCopy(ride->to, to);
		VectorMA(to, 200, forward, to);
		SF_LookAt(self, ride, LOOKS_PILOT, to);
	}
}

static void
SF_FreeTurret(sf_ride_t *ride)
{
	edict_t *turret = &g_edicts[ride->turret];

	if (ride->turret && turret->inuse)
	{
		if (turret->mynoise)
		{
			G_FreeEdict(turret->mynoise);
		}

		if (turret->mynoise2)
		{
			G_FreeEdict(turret->mynoise2);
		}

		G_FreeEdict(turret);
	}

	ride->turret = 0;
}

/* where a barrel ends, and which way it looks */
static void
SF_Muzzle(const edict_t *turret, const sf_vehicle_t *is, int which, vec3_t start, vec3_t dir)
{
	const sf_barrel_t *barrel = &SF_Barrels(is)[which];
	edict_t *part = which ? turret->mynoise2 : turret->mynoise;

	SF_PointOf(part->s.origin, part->s.angles, barrel->muzzle, start);
	AngleVectors(part->s.angles, dir, NULL, NULL);

	if (barrel->back)
	{
		VectorNegate(dir, dir);
	}
}

/* A barrel up or down to a point, so far at once, and no further than it
 * goes. True: it looks there, or (@most) as near to it as it can. */
static qboolean
SF_Tilt(edict_t *turret, const sf_vehicle_t *is, int which, const vec3_t at, float up, float down, float step, qboolean most)
{
	edict_t *part = which ? turret->mynoise2 : turret->mynoise;
	vec3_t from, v;
	float want, held;

	SF_PointOf(turret->s.origin, turret->s.angles, SF_Barrels(is)[which].place, from);
	VectorSubtract(at, from, v);
	want = -(float)(atan2(v[2], sqrt(v[0] * v[0] + v[1] * v[1])) * 180 / M_PI) - turret->s.angles[PITCH];
	held = (want < -up) ? -up : (want > down) ? down : want;
	return SF_Toward(&TILT(part), held, step) && (most || (held == want));
}

/* A tank's machine gun and a snowcat's pair: in bursts, at the player. */
static void
SF_RideGun(edict_t *self, sf_ride_t *ride, const sf_vehicle_t *is)
{
	edict_t *turret = &g_edicts[ride->turret], *player = &g_edicts[1];
	int tough = SF_Tough();
	float since, yaw, down;
	vec3_t start, dir, at, v;
	qboolean there, first = true;

	/* (where it is easy, never) */
	if (!(ride->flags & F_GUN) || !tough || !SF_Armed(ride) || !player->inuse)
	{
		return;
	}

	VectorCopy(player->s.origin, at);
	at[2] += 20;

	if (is->kind == RIDE_SNOWCAT)
	{
		there = SF_TurnTurret(turret, at, 3.4f + 0.6f * tough);
		yaw = (float)fabs(SF_YawOff(turret->s.angles[YAW], self->s.angles[YAW]));
		/* (clear of its hull) */
		down = (yaw < 29) ? 17.2f : ((yaw > 57) && (yaw < 95)) ? 11.5f : 5.7f;
		SF_Tilt(turret, is, 0, at, 45, down, 3.4f + 0.6f * tough, false);
		there = SF_Tilt(turret, is, 1, at, 45, down, 3.4f + 0.6f * tough, false) && there;
	}
	else
	{
		SF_PointOf(turret->s.origin, turret->s.angles, sf_tank_barrels[1].place, start);
		VectorSubtract(at, start, v);
		yaw = SF_YawOff(vectoyaw(v) - turret->s.angles[YAW], ASIDE(turret->mynoise2));
		there = fabs(yaw) <= 2.9f;
		ASIDE(turret->mynoise2) = anglemod(ASIDE(turret->mynoise2) + (there ? yaw : (yaw > 0) ? 2.9f : -2.9f));
		there = SF_Tilt(turret, is, 1, at, 45, 18, 2.9f, false) && there;
	}

	SF_PlaceTurret(self, turret, is);

	if (!there)
	{
		return;
	}

	SF_Muzzle(turret, is, 1, start, dir);

	if (is->kind == RIDE_SNOWCAT)
	{
		SF_Muzzle(turret, is, 0, v, dir);
		first = SF_RideFoe(self, v) != NULL;
	}

	if (!SF_RideFoe(self, start) && ((is->kind != RIDE_SNOWCAT) || !first))
	{
		return;
	}

	since = level.time - ride->burst;

	if (since <= 0)
	{
		return;
	}

	if (since >= 0.2f + random() * 0.2f * tough)
	{
		ride->burst = level.time + (0.3f + random() * 0.3f) * (5 - tough);
		return;
	}

	if (is->kind == RIDE_SNOWCAT)
	{
		/* (one of the two is held steady) */
		SF_Muzzle(turret, is, first ? 0 : 1, start, dir);
		SF_RideShot(self, start, dir, (5 - tough) * 0.05f, 100, "weapons/othermz/machinegun");
		SF_Muzzle(turret, is, 1, start, dir);
		SF_RideShot(self, start, dir, 0, 100, "weapons/othermz/machinegun");
		return;
	}

	SF_RideShot(self, start, dir, (5 - tough) * 0.03f, 100, "weapons/othermz/machinegun");
}

/* After whatever moved them this time. */
void
SF_FollowVehicles(void)
{
	sf_ride_t *ride;
	edict_t *self, *turret;
	const sf_vehicle_t *is;
	float turned;
	int i;

	for (i = 0; (ride = SF_RideAt(i)) != NULL; i++)
	{
		if (!ride->entity)
		{
			continue;
		}

		self = &g_edicts[ride->entity];
		is = self->inuse ? SF_Vehicle(self) : NULL;
		turret = &g_edicts[ride->turret];

		if (!is)
		{
			SF_FreeTurret(ride);
			memset(ride, 0, sizeof(*ride));
			continue;
		}

		if (!ride->turret || !turret->inuse)
		{
			continue;
		}

		if (is->kind == RIDE_HELICOPTER)
		{
			if (SF_Armed(ride))
			{
				SF_PlaceLooks(self, ride);
			}

			continue;
		}

		turned = SF_YawOff(self->s.angles[YAW], ride->yaw);
		turret->s.angles[YAW] = anglemod(turret->s.angles[YAW] + turned);

		/* (its treads run when it goes) */
		if (turned || !VectorCompare(self->s.origin, ride->was))
		{
			self->s.frame = (self->s.frame + 1) % 21;
		}

		ride->yaw = self->s.angles[YAW];
		VectorCopy(self->s.origin, ride->was);
		SF_PlaceTurret(self, turret, is);
	}
}

static void
SF_RideTargets(edict_t *self, edict_t *killer)
{
	edict_t *t = NULL;
	char *name = self->killtarget;

	self->killtarget = NULL;

	while (name && ((t = G_Find(t, FOFS(targetname), name)) != NULL))
	{
		if (t->use && (t != self))
		{
			t->use(t, self, killer ? killer : self);
		}

		if (!self->inuse)
		{
			return;
		}
	}
}

static void
SF_RideBlast(vec3_t point, const char *effect)
{
	vec3_t up = { 0, 0, 1 };

	SF_Effect(SF_EffectIndex(effect), point, up, NULL);
	gi.positioned_sound(point, g_edicts, CHAN_AUTO, gi.soundindex("impact/explosion/exp1.wav"), 1, ATTN_NORM, 0);
	SF_Noise(point);
}

/* (what is left of it stands there and smokes) */
static void
SF_Wreck(edict_t *self, sf_ride_t *ride, const sf_vehicle_t *is)
{
	if (ride)
	{
		SF_FreeTurret(ride);
	}

	if (is->kind == RIDE_TANK)
	{
		SF_SetModel(self, "ghoul/:tank_wreck");
	}

	self->s.frame = 0;
	self->s.sound = 0;
	self->s.modelindex3 = SF_EffectIndex("environ/helismoke");
	self->s.modelindex4 = SF_EFFECT_ENTITY;
	self->deadflag = DEAD_DEAD;
	self->takedamage = DAMAGE_NO;
	self->think = NULL;
	self->nextthink = 0;
	SF_RideBlast(self->s.origin, "weapons/world/rocketexplode");
	SF_Shake(6, 0.5f);

	if (ride)
	{
		SF_RideForget(ride);
		memset(ride, 0, sizeof(*ride));
	}

	gi.linkentity(self);
}

/* so far on its way to a point; true: it is there */
static qboolean
SF_Drive(edict_t *self, const sf_vehicle_t *is, const vec3_t to, qboolean back)
{
	vec3_t v;
	float left, step;
	trace_t tr;

	VectorSubtract(to, self->s.origin, v);
	v[2] = 0;
	left = VectorNormalize(v);

	if (left < 5)
	{
		return true;
	}

	self->s.sound = gi.soundindex("ambient/models/tank/tanklp.wav");

	if (!SF_TurnTo(self, vectoyaw(v) + (back ? 180 : 0), is->turn))
	{
		gi.linkentity(self);
		return false;
	}

	step = (left < is->drive) ? left : is->drive;
	VectorMA(self->s.origin, step, v, v);
	tr = gi.trace(self->s.origin, self->mins, self->maxs, v, self, MASK_SOLID);

	/* (it waits for who is in its way) */
	if ((tr.fraction == 1.0) || (tr.ent == g_edicts))
	{
		VectorCopy(v, self->s.origin);
		gi.linkentity(self);
	}

	return false;
}

/* The turret turns to a point and its barrels tilt to it, as far as they go,
 * and the shell goes where the cannon looks as far as there is nothing.
 * True: that was it. */
static qboolean
SF_Cannon(edict_t *self, sf_ride_t *ride, const sf_vehicle_t *is, const vec3_t to, qboolean fire)
{
	edict_t *turret = &g_edicts[ride->turret];
	vec3_t v, at, start, end;
	float yaw;
	qboolean there;
	trace_t tr;

	if (!SF_Armed(ride))
	{
		return true;
	}

	if (ride->phase == 0)
	{
		VectorCopy(to, at);
		at[2] += 12;
		there = SF_TurnTurret(turret, at, is->aim);
		yaw = (float)fabs(SF_YawOff(turret->s.angles[YAW], self->s.angles[YAW]));

		if (is->kind == RIDE_TANK)
		{
			/* (over its hull it does not go down so far) */
			there = SF_Tilt(turret, is, 0, at, 11.5f, ((yaw < 7.4f) || ((yaw > 46) && (yaw < 137))) ? 2.9f : 1.15f, 1.7f, true) && there;
		}
		else
		{
			SF_Tilt(turret, is, 0, at, 45, 17.2f, is->aim, true);
			there = SF_Tilt(turret, is, 1, at, 45, 17.2f, is->aim, true) && there;
		}

		SF_PlaceTurret(self, turret, is);

		if (!there)
		{
			return false;
		}

		if (!fire || (is->kind != RIDE_TANK))
		{
			return true;
		}

		SF_Muzzle(turret, is, 0, start, v);
		SF_Effect(SF_EffectIndex("weapons/othermz/tank"), start, v, NULL);
		gi.sound(self, CHAN_WEAPON, gi.soundindex("impact/explosion/exp1.wav"), 1, 0.5f, 0);
		VectorMA(start, 4096, v, end);
		tr = gi.trace(start, NULL, NULL, end, self, MASK_SHOT);

		if (tr.fraction == 1.0)
		{
			return true;
		}

		turret->s.frame = turret->mynoise->s.frame = 1; /* (it goes back, and comes again) */
		VectorCopy(tr.endpos, ride->at);
		ride->until = level.time + tr.fraction * 0.8f;
		ride->phase = 1;
	}

	if (level.time < ride->until)
	{
		return false;
	}

	SF_RideBlast(ride->at, "weapons/world/rocketexplode");
	SF_Blast(self, self, self, ride->at, 130, 0, 150, MOD_EXPLOSIVE);
	SF_Shake(5, 0.4f);
	return true;
}

/* ----------------------------------------------------------- helicopters */

/* where they may fly, by what a script said */
static void
SF_FlyLimits(vec3_t least, vec3_t most)
{
	const sf_flight_t *flight = SF_Flight();

	VectorSet(least, -10000, -10000, -10000);
	VectorSet(most, 10000, 10000, 10000);

	if (flight->least_set)
	{
		VectorCopy(flight->least, least);
	}

	if (flight->most_set)
	{
		VectorCopy(flight->most, most);
	}
}

/* What is in its way: with room for its blades, but where a script says it
 * has none to spare, or where it has none as it is. */
static trace_t
SF_Way(edict_t *self, const sf_ride_t *ride, const vec3_t from, const vec3_t to)
{
	vec3_t mins = { -140, -140, -70 }, maxs = { 140, 140, 70 }, start, end;
	trace_t tr;

	VectorCopy(from, start);
	VectorCopy(to, end);

	if (!(ride->flags & F_THIN))
	{
		tr = gi.trace(start, mins, maxs, end, self, MASK_SOLID);

		if (!tr.startsolid)
		{
			return tr;
		}
	}

	return gi.trace(start, NULL, NULL, end, self, MASK_SOLID);
}

/* So far to its right, or as much of that as is within where it may fly and
 * not behind something. False: nothing of it is. */
static qboolean
SF_ToSide(edict_t *self, const sf_ride_t *ride, float apart, vec3_t to)
{
	vec3_t right, least, most;
	trace_t tr;
	int i, k;

	SF_FlyLimits(least, most);
	AngleVectors(self->s.angles, NULL, right, NULL);

	for (i = 0; i <= 10; i++, apart /= 2)
	{
		VectorMA(self->s.origin, apart, right, to);

		for (k = 0; (k < 3) && (to[k] >= least[k]) && (to[k] <= most[k]); k++)
		{
		}

		if (k == 3)
		{
			tr = SF_Way(self, ride, self->s.origin, to);
			VectorCopy(tr.endpos, to);
			return true;
		}
	}

	return false;
}

/* one of the points it was told of, and of what is about that, any of it */
static void
SF_APoint(edict_t *self, sf_ride_t *ride, vec3_t to)
{
	int which = randk() % ride->numpoints, k;
	const float *about = SF_RideZone(ride, which);
	vec3_t least, most;
	float lo, hi;

	SF_FlyLimits(least, most);
	VectorCopy(ride->points[which], to);

	for (k = 0; k < 3; k++)
	{
		/* (all of it stays inside) */
		lo = -about[k] - self->mins[k];
		hi = about[k] - self->maxs[k];

		if (about[k] && (lo < hi))
		{
			to[k] += lo + random() * (hi - lo);
			to[k] = (to[k] < least[k]) ? least[k] : (to[k] > most[k]) ? most[k] : to[k];
		}
	}
}

static qboolean
SF_Level(edict_t *self)
{
	qboolean pitch = SF_Toward(&self->s.angles[PITCH], 0, 1.5f);

	return SF_Toward(&self->s.angles[ROLL], 0, 4) && pitch;
}

/* It goes to a point: faster to half way there, its nose down, then slower.
 * True: it is there. */
static qboolean
SF_Leg(edict_t *self, sf_ride_t *ride, qboolean face)
{
	vec3_t v, w;
	float left, all, part, yaw;

	VectorSubtract(ride->to, self->s.origin, v);
	left = VectorNormalize(v);

	if (left <= ((ride->speed > 2) ? ride->speed : 2))
	{
		VectorCopy(ride->to, self->s.origin);
		ride->speed = 0;
		gi.linkentity(self);
		return true;
	}

	VectorSubtract(ride->to, ride->from, w);
	all = VectorLength(w);
	part = (all > 0) ? 1 - left / all : 1;

	if (part < 0.5f)
	{
		ride->speed += 8.0f / 3;
		ride->speed = (ride->speed > 80) ? 80 : ride->speed;
		SF_Toward(&self->s.angles[PITCH], 45 * (1 - part * 2) * ((fabs(v[2]) > 0.9f) ? 0 : 1), 1.5f);
	}
	else
	{
		ride->speed -= 8.0f / 3;
		ride->speed = (ride->speed < 2) ? 2 : ride->speed;
		SF_Toward(&self->s.angles[PITCH], (ride->speed < 4) ? 0 : -15 * (2 * part - 1), 0.75f);
	}

	if (face && ((v[0] * v[0] + v[1] * v[1]) * left * left > 64))
	{
		yaw = SF_YawOff(vectoyaw(v), self->s.angles[YAW]);
		SF_Toward(&self->s.angles[ROLL], (yaw > 20) ? -15 : (yaw < -20) ? 15 : 0, 2);
		SF_TurnTo(self, vectoyaw(v), 9);
	}

	VectorMA(self->s.origin, ride->speed, v, self->s.origin);
	gi.linkentity(self);
	return false;
}

/* (from where it is to there: over what is between, if that is as well) */
static void
SF_SetOff(edict_t *self, sf_ride_t *ride, const vec3_t to)
{
	vec3_t over, end, least, most;
	trace_t tr;
	int up;

	VectorCopy(self->s.origin, ride->from);
	VectorCopy(to, ride->to);
	VectorCopy(to, ride->then);
	ride->phase = 0;
	ride->speed = 0;
	VectorCopy(to, end);
	tr = SF_Way(self, ride, self->s.origin, end);

	SF_FlyLimits(least, most);

	for (up = 200; (tr.fraction < 1.0) && (up <= 1600); up *= 2)
	{
		VectorCopy(self->s.origin, over);
		over[2] += up;

		/* (as high as it may, and that is the last there is) */
		if (over[2] > most[2])
		{
			over[2] = most[2];
			up = 1600;

			if (over[2] <= self->s.origin[2])
			{
				break;
			}
		}

		if (SF_Way(self, ride, self->s.origin, over).fraction < 1.0)
		{
			break;
		}

		VectorSet(end, to[0], to[1], over[2]);

		if (SF_Way(self, ride, over, end).fraction == 1.0)
		{
			VectorCopy(over, ride->to);
			ride->phase = SECOND_LEG;
			break;
		}
	}
}

/* the whole way; true: it is there, and level */
static qboolean
SF_Fly(edict_t *self, sf_ride_t *ride, qboolean face)
{
	if (ride->phase == 1)
	{
		return SF_Level(self);
	}

	if (!SF_Leg(self, ride, face))
	{
		return false;
	}

	if (ride->phase >= SECOND_LEG)
	{
		VectorCopy(self->s.origin, ride->from);
		VectorCopy(ride->then, ride->to);
		ride->to[2] = (ride->phase == SECOND_LEG) ? self->s.origin[2] : ride->then[2];
		ride->phase = (ride->phase == SECOND_LEG) ? SECOND_LEG + 1 : 0;
		return false;
	}

	ride->phase = 1;
	return SF_Level(self);
}

static void
SF_HeliRocket(edict_t *self, sf_ride_t *ride, const vec3_t at)
{
	static const vec3_t pods[2][2] = {
		{ { 40, 46, -25 }, { 40, -46, -25 } },
		{ { 58, -81, -41 }, { 58, 77, -41 } }
	};
	vec3_t start, dir;
	edict_t *rocket = NULL;

	if (!(ride->flags & F_ROCKETS) || (level.time < ride->next_rocket))
	{
		return;
	}

	if (ride->rockets <= 0)
	{
		if (!(self->spawnflags & ROCKETS_ALL))
		{
			return;
		}

		ride->rockets = 8;
	}

	ride->next_rocket = level.time + 1.5f - 0.2f * SF_Tough();
	SF_PointOf(self->s.origin, self->s.angles, pods[(ride->flags & F_HIND) ? 1 : 0][ride->rockets & 1], start);
	ride->rockets--;
	VectorSubtract(at, start, dir);
	VectorNormalize(dir);
	gi.sound(self, CHAN_ITEM, gi.soundindex("weapons/rocket/fire.wav"), 1, 0.5f, 0);
	SF_FireRocket(self, start, dir, 20 + 10 * SF_Tough());

	/* (it goes off less than one of the launcher's) */
	while ((rocket = G_Find(rocket, FOFS(classname), "rocket")) != NULL)
	{
		if (rocket->owner == self)
		{
			rocket->radius_dmg = 25 + 15 * SF_Tough();
			rocket->dmg_radius = 150;
		}
	}
}

/* its nose to a point, and what it has at it */
static void
SF_HeliShoots(edict_t *self, sf_ride_t *ride, const vec3_t at, float spread)
{
	vec3_t v, start;
	qboolean there;

	VectorSubtract(at, self->s.origin, v);
	SF_TurnTo(self, vectoyaw(v), 9);
	there = SF_GunAt(self, ride, at);
	SF_LookAt(self, ride, LOOKS_PILOT, at);

	if (fabs(SF_YawOff(vectoyaw(v), self->s.angles[YAW])) > 25)
	{
		return;
	}

	if (ride->flags & F_GUN)
	{
		SF_GunEnd(self, ride, start, v);

		if (there)
		{
			SF_RideShoots(self, start, at, spread, 60, "weapons/othermz/heli");
		}
		else
		{
			SF_RideShot(self, start, v, spread, 60, "weapons/othermz/heli");
		}
	}

	SF_HeliRocket(self, ride, at);
}

/* it stays there, and looks for who is about */
static void
SF_Hover(edict_t *self, sf_ride_t *ride, qboolean fight)
{
	edict_t *foe = fight ? SF_RideFoe(self, self->s.origin) : NULL;
	vec3_t at;

	SF_Level(self);

	if (!foe)
	{
		SF_LooksAhead(self, ride);

		if (fight)
		{
			if (!(randk() % 20))
			{
				ride->yaw = anglemod(self->s.angles[YAW] + crandom() * 90);
			}

			SF_TurnTo(self, ride->yaw, 3);
		}

		return;
	}

	VectorCopy(foe->s.origin, at);
	at[2] += 10;
	ride->yaw = self->s.angles[YAW];

	/* (a second of it, then it has another look) */
	if (fmod(level.time, 2.5f) < 0.6f + 0.3f * SF_Tough())
	{
		SF_HeliShoots(self, ride, at, 0.1f);
	}
	else
	{
		SF_GunAt(self, ride, at);
		SF_LookAt(self, ride, LOOKS_PILOT, at);
		VectorSubtract(at, self->s.origin, at);
		SF_TurnTo(self, vectoyaw(at), 9);
	}
}

/* (who hovers looks at whom he sees, and who was told to look does that) */
static qboolean
SF_Looking(const sf_ride_t *ride)
{
	int id = ride->numtold ? ride->told[0].id : 0;

	return ((id >= 16) && (id <= 21)) || (id == 34) || ((id == 41) && (ride->mode == 2));
}

/* It fights: from one of the points it was told of to another, or to one
 * side and the other, and stays a while at each. */
static void
SF_HeliFights(edict_t *self, sf_ride_t *ride)
{
	vec3_t to;

	if (ride->mode == 0)
	{
		if (ride->numpoints && (randk() % 3))
		{
			SF_APoint(self, ride, to);
		}
		else if (!SF_ToSide(self, ride, (randk() & 1) ? 400 : -400, to))
		{
			VectorCopy(self->s.origin, to);
		}

		SF_SetOff(self, ride, to);
		ride->mode = 1;
		return;
	}

	if (ride->mode == 1)
	{
		if (SF_Fly(self, ride, true))
		{
			ride->mode = 2;
			ride->fight = level.time + 1.5f + random() * 2;
		}

		return;
	}

	SF_Hover(self, ride, true);

	if (level.time > ride->fight)
	{
		ride->mode = 0;
	}
}

static void
SF_HeliGone(edict_t *self, sf_ride_t *ride)
{
	SF_RideForget(ride);
	SF_RideBlast(self->s.origin, "heli_expl");
	SF_Shake(6, 0.6f);
	SF_RideTargets(self, self->enemy);

	if (self->inuse)
	{
		self->deadflag = DEAD_DEAD;
		SF_FreeTurret(ride);
		memset(ride, 0, sizeof(*ride));
		G_FreeEdict(self);
	}
}

/* (it spins down) */
static void
SF_HeliFalls(edict_t *self, sf_ride_t *ride)
{
	vec3_t to, forward;
	float since = level.time - ride->until;
	trace_t tr;

	self->s.angles[PITCH] += (self->s.angles[PITCH] < 20) ? 2 : -2;
	ride->speed += (-4 * since < -10) ? -10 : -4 * since;
	ride->spin += (ride->spin < 18) ? 4.5f : 0;
	self->s.angles[YAW] = anglemod(self->s.angles[YAW] + ride->spin);
	AngleVectors(self->s.angles, forward, NULL, NULL);
	VectorCopy(self->s.origin, to);
	to[0] -= forward[0] * 4;
	to[1] -= forward[1] * 4;
	to[2] += ride->speed * FRAMETIME;
	tr = gi.trace(self->s.origin, NULL, NULL, to, self, MASK_SOLID);
	VectorCopy(tr.endpos, self->s.origin);
	gi.linkentity(self);

	if ((tr.fraction < 1.0) || (since > 12))
	{
		SF_HeliGone(self, ride);
	}
}

static void
SF_HeliDown(edict_t *self, sf_ride_t *ride)
{
	if (ride->flags & F_DOWN)
	{
		return;
	}

	ride->flags = (ride->flags & F_HIND) | F_DOWN;
	ride->until = level.time + 1; /* (it goes up a little before) */
	ride->speed = 0;
	ride->spin = 0;
	SF_RideForget(ride);
	SF_Effect(SF_EffectIndex("weapons/world/autogundeath"), self->s.origin, vec3_origin, NULL);
}

/* What it is told, a frame of it. True: that was it. */
static qboolean
SF_HeliDoes(edict_t *self, sf_ride_t *ride, sf_told_t *told)
{
	qboolean new = !ride->begun;
	edict_t *who = (told->target > 0) ? &g_edicts[told->target] : NULL;
	vec3_t to;

	ride->begun = 1;
	VectorCopy(told->to, to);

	if (new)
	{
		ride->mode = 0;
		ride->phase = 0;
		ride->yaw = self->s.angles[YAW];
		ride->until = level.time + told->number;
	}

	if (who && who->inuse)
	{
		VectorAdd(who->s.origin, to, to);
	}

	switch (told->id)
	{
		case 1:
		case 2:
		case 5:
		case 6:
		case 7:
		case 8:
		case 9:
		case 10:

			if (new)
			{
				if (((told->id == 1) || (told->id == 2)) && (self->spawnflags & PARKED))
				{
					return true;
				}

				if ((told->id >= 6) && (told->id <= 9) && !who)
				{
					return true;
				}

				if (told->id == 1)
				{
					SF_SetModel(self, SF_Vehicle(self)->model);
					self->s.sound = gi.soundindex("enemy/helicopter/blade.wav");
					VectorCopy(self->s.origin, to);
					to[2] += 224;
				}
				else if (told->id == 2)
				{
					VectorCopy(ride->home, to);
				}
				else if (told->id == 10)
				{
					VectorAdd(self->s.origin, told->to, to);
				}
				else if (told->id >= 7)
				{
					to[told->id - 7] += told->number;
				}

				SF_SetOff(self, ride, to);
			}

			return SF_Fly(self, ride, told->id != 1);

		case 3:
			self->health += self->max_health / 50;
			self->health = (self->health > self->max_health) ? self->max_health : self->health;
			return self->health == self->max_health;

		case 4:
			ride->rockets = 8;
			return true;

		case 12:
		case 13:

			if ((told->id == 12) && !who)
			{
				return true;
			}

			VectorSubtract(to, self->s.origin, to);
			/* fall through */
		case 14:
		case 15:

			if (!to[0] && !to[1])
			{
				return true;
			}

			return SF_TurnTo(self, vectoyaw(to), 9);

		case 16:
		case 17:
		case 18:
		case 19:
		case 20:
		case 21:

			if (((told->id == 16) || (told->id == 19)) && !who)
			{
				return true;
			}

			if ((told->id == 17) || (told->id == 20))
			{
				VectorAdd(self->s.origin, to, to);
			}

			/* (as far as it goes will do) */
			if (told->id <= 18)
			{
				return SF_LookAt(self, ride, LOOKS_PILOT, to) || (level.time > ride->until + 1);
			}

			return SF_GunAt(self, ride, to) || (level.time > ride->until + 1);

		case 22:
		case 23:

			if (new)
			{
				if (!SF_ToSide(self, ride, (told->id == 22) ? fabs(told->number) : -fabs(told->number), to))
				{
					return true;
				}

				SF_SetOff(self, ride, to);
			}

			SF_Toward(&self->s.angles[ROLL], (ride->phase == 1) ? 0 : (told->id == 22) ? 20 : -20, 3.5f);
			return SF_Fly(self, ride, false);

		case 24:
		case 25:
			ride->flags = (told->id == 24) ? (ride->flags | F_ROCKETS) : (ride->flags & ~F_ROCKETS);
			return true;

		case 26:
			ride->flags |= F_GUN;
			return true;

		case 28:
		case 29:
		case 30:

			if ((told->id == 28) && !who)
			{
				return true;
			}

			if (told->id == 30)
			{
				VectorAdd(self->s.origin, to, to);
			}

			VectorCopy(to, ride->at);
			ride->attack = level.time + ((told->number > 0) ? told->number : FRAMETIME);
			ride->exact = (told->number == 1337);
			return true;

		case 33:
		case 34:
			SF_Hover(self, ride, told->id == 34);
			return level.time > ride->until;

		case 37:
			self->max_health = (int)(0.33f * (SF_Tough() + 1) * told->number) + 1000;
			return true;

		case 38:
			self->health = (told->number < 1) ? 1 : (int)(0.33f * (SF_Tough() + 1) * told->number) + 1000;
			return true;

		case 41:

			/* (till there is something else for it) */
			if ((level.time >= ride->until) && (ride->numtold > 1))
			{
				return true;
			}

			SF_HeliFights(self, ride);
			return false;

		case 49:
			SF_HeliDown(self, ride);
			return true;

		default:
			return true;
	}
}

/* What cannot wait for what it is at. False: it can. */
static qboolean
SF_ToldNow(edict_t *self, sf_ride_t *ride, const sf_told_t *told)
{
	static char *paints[] = { "ghoul/:chopper_white", "ghoul/:chopper_black", "ghoul/:chopper_green" };

	if (ride->kind != RIDE_HELICOPTER)
	{
		return false;
	}

	switch (told->id)
	{
		case 27:
			ride->flags &= ~F_GUN;
			ride->attack = 0;
			return true;

		case 35:
			VectorCopy(told->to, SF_Flight()->least);
			SF_Flight()->least_set = 1;
			return true;

		case 36:
			VectorCopy(told->to, SF_Flight()->most);
			SF_Flight()->most_set = 1;
			return true;

		case 40:
			ride->flags = told->number ? (ride->flags & ~F_THIN) : (ride->flags | F_THIN);
			return true;

		case 42:

			if (ride->numpoints < RIDE_POINTS)
			{
				VectorCopy(told->to, ride->points[ride->numpoints]);
				ride->numpoints++;
			}

			return true;

		case 43:

			/* (not a point, but what is so far about it) */
			if (ride->numpoints)
			{
				VectorCopy(told->to, SF_RideZone(ride, ride->numpoints - 1));
			}

			return true;

		case 44:
		case 45:
			return true;

		case 47:
			SF_SetModel(self, paints[((told->number == 1) || (told->number == 2)) ? (int)told->number : 0]);
			return true;

		case 48:

			if (told->number == 1)
			{
				SF_SetModel(self, "ghoul/:hind");
				ride->flags = (ride->flags & F_THIN) | F_HIND;
				ride->rockets = 8;
				ride->attack = 0;
			}

			return true;

		default:
			return false;
	}
}

/* ------------------------------------------------------------- all of them */

/* (a script says so; false: nobody here does what it says) */
qboolean
SF_TellVehicle(edict_t *ent, const sf_told_t *told)
{
	sf_ride_t *ride = SF_Ride(ent);

	if (!ride || (ride->flags & F_DOWN) || SF_ToldNow(ent, ride, told) || (ride->numtold >= RIDE_TOLD))
	{
		return false;
	}

	ride->told[ride->numtold] = *told;
	ride->numtold++;
	return true;
}

static qboolean
SF_GroundDoes(edict_t *self, sf_ride_t *ride, const sf_vehicle_t *is, sf_told_t *told)
{
	if (!ride->begun)
	{
		ride->begun = 1;
		ride->phase = 0;
	}

	switch (told->id)
	{
		case 1:
			return SF_Drive(self, is, told->to, told->number == 1);

		case 2:
		case 5:
			return SF_Cannon(self, ride, is, told->to, told->id == 2);

		case 3:
			ride->flags = told->number ? (ride->flags | F_GUN) : (ride->flags & ~F_GUN);
			ride->burst = level.time + 1;
			return true;

		case 4:
			ride->flags |= F_WRECK;
			return true;

		default:
			return true;
	}
}

void
SF_VehicleThink(edict_t *self)
{
	const sf_vehicle_t *is = SF_Vehicle(self);
	sf_ride_t *ride = SF_Ride(self);
	edict_t *turret;
	qboolean done;

	if (!is || !ride)
	{
		return;
	}

	self->nextthink = level.time + FRAMETIME;

	/* (in a game that was saved when they were of one piece with it) */
	if ((is->kind == RIDE_HELICOPTER) && !ride->turret)
	{
		SF_GiveLooks(self, ride);
	}

	if ((is->kind != RIDE_HELICOPTER) && ride->turret && g_edicts[ride->turret].inuse && !g_edicts[ride->turret].mynoise)
	{
		SF_GiveBarrels(self, &g_edicts[ride->turret], is);
	}

	if (ride->flags & F_DOWN)
	{
		self->s.frame = (self->s.frame + 1) % 99;
		SF_HeliFalls(self, ride);
		return;
	}

	if ((is->kind == RIDE_HELICOPTER) && (ride->attack <= level.time) && !SF_Looking(ride))
	{
		SF_LooksAhead(self, ride);
	}

	if (ride->numtold)
	{
		done = (is->kind == RIDE_HELICOPTER) ? SF_HeliDoes(self, ride, &ride->told[0]) :
			SF_GroundDoes(self, ride, is, &ride->told[0]);

		if (done && ride->numtold)
		{
			sf_told_t was = ride->told[0];

			ride->numtold--;
			memmove(&ride->told[0], &ride->told[1], ride->numtold * sizeof(ride->told[0]));
			ride->begun = 0;
			SF_ToldDone(&was);
		}
	}

	if (is->kind == RIDE_HELICOPTER)
	{
		/* (its blades) */
		self->s.frame = (self->s.frame + 1) % 99;

		if (ride->attack > level.time)
		{
			SF_HeliShoots(self, ride, ride->at, ride->exact ? 0 : 0.1f);
		}

		if ((self->health < self->max_health / 3) && !self->s.modelindex4)
		{
			self->s.modelindex3 = SF_EffectIndex("environ/helismoke");
			self->s.modelindex4 = SF_EFFECT_ENTITY;
		}

		return;
	}

	if (ride->flags & F_WRECK)
	{
		SF_RideTargets(self, &g_edicts[1]);
		SF_Wreck(self, ride, is);
		return;
	}

	if (!ride->numtold || (ride->told[0].id != 1))
	{
		self->s.sound = 0;
	}

	turret = &g_edicts[ride->turret];

	if (ride->turret && turret->inuse && turret->s.frame)
	{
		turret->s.frame = (turret->s.frame + 1) % 5;

		if (SF_Armed(ride) && (is->kind == RIDE_TANK))
		{
			turret->mynoise->s.frame = turret->s.frame;
		}
	}

	SF_RideGun(self, ride, is);
}

void
SF_VehicleDie(edict_t *self, edict_t *inflictor, edict_t *attacker, int damage,
		vec3_t point)
{
	const sf_vehicle_t *is = SF_Vehicle(self);
	sf_ride_t *ride = SF_Ride(self);

	self->enemy = attacker;

	if (is && (is->kind == RIDE_HELICOPTER))
	{
		self->takedamage = DAMAGE_NO;

		if (ride)
		{
			SF_HeliDown(self, ride);
		}

		return;
	}

	/* (a script has the end of it) */
	if (is && ride && self->killtarget)
	{
		self->health = 1;
		SF_RideTargets(self, attacker);
		return;
	}

	if (is)
	{
		SF_Wreck(self, ride, is);
	}
}

/* (a helicopter that is told nothing fires as long as it is switched on) */
void
SF_VehicleUse(edict_t *self, edict_t *other, edict_t *activator)
{
	sf_ride_t *ride = SF_Ride(self);

	if (ride && (ride->kind != RIDE_HELICOPTER))
	{
		self->nextthink = self->nextthink ? 0 : level.time + FRAMETIME;
	}
}

qboolean
SF_SpawnVehicle(edict_t *ent)
{
	static const char *effects[] = {
		"heli_expl", "environ/helismoke", "weapons/world/rocketexplode", "weapons/world/rockettrail2",
		"weapons/world/autogundeath", "weapons/othermz/heli", "weapons/othermz/tank",
		"weapons/othermz/machinegun", NULL
	};
	const sf_vehicle_t *is = SF_Vehicle(ent);
	edict_t *turret = NULL;
	sf_ride_t *ride;
	float ms;
	int frames, i;
	vec3_t mins, maxs, down;
	trace_t tr;

	if (!is)
	{
		return false;
	}

	if (!SF_ModelSize(is->model, mins, maxs, &frames, &ms))
	{
		gi.dprintf("%s: no %s\n", ent->classname, is->model);
		G_FreeEdict(ent);
		return true;
	}

	SF_SetModel(ent, is->model);
	VectorCopy(is->mins, ent->mins);
	VectorCopy(is->maxs, ent->maxs);
	ent->s.renderfx |= RF_MINLIGHT;
	ent->movetype = MOVETYPE_NONE;
	ent->solid = SOLID_BBOX;
	ent->clipmask = MASK_SOLID;
	ent->flags |= FL_NO_KNOCKBACK;
	ent->takedamage = DAMAGE_YES;
	ent->die = SF_VehicleDie;
	ent->health = (is->kind == RIDE_TANK) ? 500 * (SF_Tough() + 1) : 1000;
	ent->max_health = ent->health;
	ent->mass = 10000;

	for (i = 0; effects[i]; i++)
	{
		SF_EffectIndex(effects[i]);
	}

	gi.soundindex("impact/explosion/exp1.wav");
	gi.soundindex("weapons/assault/fire.wav");

	if (is->turret)
	{
		gi.soundindex("ambient/models/tank/tanklp.wav");
		turret = SF_NewPart(ent, "sf_turret", NULL);
		VectorCopy(ent->s.angles, turret->s.angles);
		SF_GiveBarrels(ent, turret, is);
		SF_PlaceTurret(ent, turret, is);
		SV_GhoulIndex((is->kind == RIDE_TANK) ? "ghoul/:tank_wreck" : (char *)is->model);

		if (ent->spawnflags & PARKED)
		{
			ent->takedamage = DAMAGE_NO;
			gi.linkentity(ent);
			return true;
		}
	}
	else
	{
		SV_GhoulIndex(sf_looks[LOOKS_GUN]);
		SV_GhoulIndex(sf_looks[LOOKS_PILOT]);
		SV_GhoulIndex("ghoul/weapon/projectiles/rocket/rocket.ghb");
		gi.soundindex("weapons/rocket/fire.wav");
		gi.soundindex("weapons/rocket/flylp.wav");

		if (ent->spawnflags & TURNS_HIND)
		{
			SV_GhoulIndex("ghoul/:hind");
		}

		if (ent->spawnflags & PARKED)
		{
			ent->s.sound = gi.soundindex("enemy/helicopter/blade.wav");
		}
		else
		{
			/* (on the ground, its blades still) */
			gi.soundindex("enemy/helicopter/blade.wav");
			VectorCopy(ent->s.origin, down);
			down[2] -= 600;
			tr = gi.trace(ent->s.origin, NULL, NULL, down, ent, MASK_SOLID);
			VectorCopy(tr.endpos, ent->s.origin);
			ent->s.origin[2] += 50;
			SF_SetModel(ent, va("%s_off", is->model));
		}
	}

	ride = SF_NewRide(ent);

	if (ride)
	{
		ride->kind = is->kind;
		ride->turret = turret ? (int)(turret - g_edicts) : 0;
		ride->rockets = 8;
		ride->flags = strcmp(ent->classname, "m_x_hind") ? 0 : F_HIND;
		ride->yaw = ent->s.angles[YAW];
		VectorCopy(ent->s.origin, ride->home);
		VectorCopy(ent->s.origin, ride->was);
		ent->use = SF_VehicleUse;
		ent->think = SF_VehicleThink;
		ent->nextthink = level.time + FRAMETIME;

		if (is->kind == RIDE_HELICOPTER)
		{
			SF_GiveLooks(ent, ride);
		}
	}

	gi.linkentity(ent);
	return true;
}
