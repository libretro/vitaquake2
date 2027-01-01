/*
 * This file is part of vitaQuakeII and is distributed under the terms of
 * the GNU General Public License, version 2 or later (see LICENSE).
 */

/* Soldier of Fortune: what the things that stand about do (sf_props.c says
 * which there are and what they are in pieces of). Some are pushed about, or
 * fly and fall over when they are shot at; a screen or a basin is broken
 * before it is in pieces; a lamp is switched on and off, a camera looks for
 * the player, and some are heard. One that does nothing does not think. */

#include "../header/local.h"
#include "sf_models.h"
#include "sf_effects.h"

/* qcommon/ghoulkit.c */
qboolean GhoulKit_Bolt(const char *name, const char *held, const char *bolt,
		int frame, float m[4][3]);
qboolean SF_ModelSize(const char *name, float *mins, float *maxs, int *frames, float *ms);

enum { THING_NONE, THING_LIGHT, THING_PHONE, THING_BARREL, THING_CONE, THING_SIGN, THING_TRAY, THING_BASKET, THING_SOFA,
	THING_MONITOR, THING_TV_WALL, THING_TV_CEILING, THING_REGISTER, THING_GUMBALL, THING_CAMERA, THING_SINK, THING_TOILET,
	THING_URINAL, THING_HYDRANT, THING_EXTINGUISHER, THING_BANNER, THING_BOOTH, THING_LID, THING_CAR, THING_FAN, THING_FIRE,
	THING_WIRE, THING_LAMP, THING_SWINGS, THING_PARTS, THING_SEAT, THING_TRAIN,
	THING_TRUCK, THING_STAND, THING_FRUIT, THING_MEAT, THING_GONG, THING_GLOBE, THING_SEARCHES, THING_AIMED, THING_SAW,
	THING_HEAD, THING_GORE, THING_BAG, THING_TRASH, THING_TANK, THING_FISH, THING_SPEAKER };

/* (count: its model's frames, speed: how many go by in a frame of the
 * game's, wait: the one it is in) */
#define T_KIND(ent) ((ent)->noise_index2)
#define T_DOES(ent) ((ent)->gib_health) /* DOES_... */
#define T_UNTIL(ent) ((ent)->moveinfo.wait) /* what is for a while ends then */
#define T_NEXT(ent) ((ent)->moveinfo.speed)
#define T_TURNS(ent) ((ent)->move_angles) /* degrees in a frame... */
#define T_GROWS(ent) ((ent)->moveinfo.accel) /* ...so many times as much in each */
#define T_LEANS(ent) ((ent)->moveinfo.decel) /* ...and how far */
#define T_LEFT(ent) ((ent)->moveinfo.distance)
#define T_RESTS(ent) ((ent)->moveinfo.state) /* frames it has not moved */

enum { DOES_MOVE = 1, DOES_LOOP = 2, DOES_ONCE = 4, DOES_WAIT = 8, DOES_LOOK = 16, DOES_LEAK = 32, DOES_SPIN = 64, IS_BROKEN = 128,
	IS_PUSHED = 256, DOES_TURN = 512, DOES_AIM = 1024, DOES_BLEED = 2048, DOES_ROUND = 4096, DOES_SWIM = 8192, IS_LOOSE = 16384, DOES_HANG = 32768 };

typedef struct
{
	const char *classname;
	int kind;
	qboolean stays; /* nobody pushes it */
} sf_thing_t;

static const sf_thing_t sf_things[] = {
	{ "misc_bosnia_searchbeam", THING_NONE, true },
	{ "misc_bosnia_searchlight", THING_SEARCHES, true },
	{ "misc_bosnia_truck_old", THING_TRUCK, true },
	{ "misc_castle_globe", THING_GLOBE, false },
	{ "misc_castle_hedge", THING_NONE, true },
	{ "misc_castle_tree", THING_NONE, true },
	{ "misc_generic_banner", THING_BANNER, true },
	{ "misc_generic_barbwire_coil", THING_WIRE, true },
	{ "misc_generic_barrel_burning", THING_FIRE, false },
	{ "misc_generic_barrel_chemical", THING_BARREL, false },
	{ "misc_generic_car_american", THING_CAR, true },
	{ "misc_generic_car_european", THING_NONE, true },
	{ "misc_generic_car_honda", THING_NONE, true },
	{ "misc_generic_car_sports", THING_NONE, true },
	{ "misc_generic_cash_register", THING_REGISTER, false },
	{ "misc_generic_chair_office", THING_SEAT, false },
	{ "misc_generic_comp_keyboard", THING_LIGHT, false },
	{ "misc_generic_comp_monitor", THING_MONITOR, false },
	{ "misc_generic_comp_monitor2", THING_MONITOR, false },
	{ "misc_generic_desk_phone", THING_PHONE, false },
	{ "misc_generic_fan_big", THING_FAN, true },
	{ "misc_generic_faucet", THING_NONE, true },
	{ "misc_generic_fire_extinguisher", THING_EXTINGUISHER, true },
	{ "misc_generic_fire_hydrant", THING_HYDRANT, true },
	{ "misc_generic_fish", THING_FISH, true },
	{ "misc_generic_flag_pole", THING_NONE, true },
	{ "misc_generic_garbage_bag", THING_BAG, false },
	{ "misc_generic_heap", THING_NONE, true },
	{ "misc_generic_light_beam", THING_NONE, true },
	{ "misc_generic_light_flare", THING_NONE, true },
	{ "misc_generic_orange_cone", THING_CONE, false },
	{ "misc_generic_paper_blowing", THING_NONE, true },
	{ "misc_generic_phone_booth", THING_BOOTH, true },
	{ "misc_generic_radar_dish", THING_NONE, true },
	{ "misc_generic_security_camera", THING_CAMERA, true },
	{ "misc_generic_shovel", THING_NONE, true },
	{ "misc_generic_shrub", THING_NONE, true },
	{ "misc_generic_sink", THING_SINK, true },
	{ "misc_generic_sofa", THING_SOFA, false },
	{ "misc_generic_sofa_chair", THING_SOFA, true },
	{ "misc_generic_speaker", THING_SPEAKER, true },
	{ "misc_generic_tank_gas", THING_TANK, false },
	{ "misc_generic_toilet", THING_TOILET, true },
	{ "misc_generic_train", THING_TRAIN, true },
	{ "misc_generic_trash_ashtray", THING_TRAY, false },
	{ "misc_generic_trashcan_barrel", THING_TRASH, false },
	{ "misc_generic_truckcab", THING_NONE, true },
	{ "misc_generic_tv_ceiling", THING_TV_CEILING, true },
	{ "misc_generic_tv_wall", THING_TV_WALL, true },
	{ "misc_generic_urinal", THING_URINAL, true },
	{ "misc_generic_waste_basket_wire", THING_BASKET, false },
	{ "misc_generic_web_moss_animated", THING_NONE, true },
	{ "misc_generic_wet_floor_sign", THING_SIGN, false },
	{ "misc_generic_wpn_c4", THING_NONE, true },
	{ "misc_iraq_flatbed", THING_TRUCK, true },
	{ "misc_iraq_fruit_melon", THING_FRUIT, false },
	{ "misc_iraq_fruit_orange", THING_FRUIT, false },
	{ "misc_iraq_fruit_stand", THING_STAND, false },
	{ "misc_iraq_stealth", THING_NONE, true },
	{ "misc_iraq_tree_palm", THING_NONE, true },
	{ "misc_iraq_valve", THING_NONE, true },
	{ "misc_newyork_burned_car", THING_NONE, true },
	{ "misc_newyork_gumball", THING_GUMBALL, false },
	{ "misc_newyork_trashcan", THING_LID, false },
	{ "misc_siberia_flag", THING_NONE, true },
	{ "misc_siberia_searchlight", THING_AIMED, true },
	{ "misc_siberia_snowcat", THING_NONE, true },
	{ "misc_tokyo_gong", THING_GONG, false },
	{ "misc_tokyo_stone_light", THING_NONE, true },
	{ "misc_uganda_chainsaw", THING_SAW, false },
	{ "misc_uganda_cow_head", THING_HEAD, false },
	{ "misc_uganda_gore_pile", THING_GORE, false },
	{ "misc_uganda_gutted_cow", THING_MEAT, true },
	{ "misc_uganda_hook", THING_NONE, true },
	{ "misc_uganda_nuke", THING_NONE, true },
	{ "misc_uganda_rocket_core", THING_NONE, true },
	{ "misc_uganda_rocket_engine", THING_NONE, true },
	{ "misc_uganda_side_o_beef", THING_MEAT, true },
	{ "misc_uganda_train_bumper", THING_NONE, true },
	{ "misc_uganda_train_coupling", THING_NONE, true }
};

/* The lamps: each is another model when it is off (NULL: the same). Who
 * swings does when it is hit, and that does it no harm. */
typedef struct
{
	const char *classname, *on, *off;
	qboolean swings;
} sf_lamp_t;

static const sf_lamp_t sf_lamps[] = {
	{ "light_generic_alley_wall", "ghoul/objects/light/alley_wall/light.ghb", "ghoul/:alley_wall_off", false },
	{ "light_generic_caged", "ghoul/objects/light/caged/caged.ghb", "ghoul/:caged_off", false },
	{ "light_generic_chandelier", "ghoul/objects/light/chandelier/swing.ghb", "ghoul/:chandelier_off", true },
	{ "light_generic_desk_lamp", "ghoul/objects/light/desk_lamp/lamp.ghb", "ghoul/:desk_lamp_off", false },
	{ "light_generic_emergency", "ghoul/objects/light/emergency/emergency.ghb", "ghoul/objects/light/emergency/emergency_off.ghb", false },
	{ "light_generic_emergency_blue", "ghoul/objects/light/emergency_blue/emergency.ghb", "ghoul/objects/light/emergency_blue/emergency_off.ghb", false },
	{ "light_generic_hanging", "ghoul/objects/light/hanging/hanging.ghb", "ghoul/:hanging_off", true },
	{ "light_generic_lamp_hang", "ghoul/objects/light/lamp_hang/lamp.ghb", "ghoul/:lamp_hang_off", true },
	{ "light_generic_lantern", "ghoul/objects/light/lantern/lantern.ghb", "ghoul/objects/light/lantern/lantern_off.ghb", true },
	{ "light_generic_lantern2", "ghoul/objects/light/lantern2/lantern2.ghb", "ghoul/:lantern2_off", false },
	{ "light_generic_lantern3", "ghoul/objects/light/lantern3/lantern3.ghb", "ghoul/:lantern3_off", false },
	{ "light_generic_military_door_outside", "ghoul/objects/light/military_door_outside/light.ghb", "ghoul/:military_door_off", false },
	{ "light_generic_shop", "ghoul/objects/light/shop/shop.ghb", "ghoul/objects/light/shop/shop_off.ghb", true },
	{ "light_generic_street_modern", "ghoul/objects/light/street_modern/modern.ghb", "ghoul/:street_modern_off", false },
	{ "light_generic_street_old", "ghoul/objects/light/street_old/old.ghb", "ghoul/:street_old_off", false }
};

/* Meat on a hook: as it hangs, as it swings by itself (one with that flag),
 * and when it is hit from before or behind, or from a side. */
typedef struct
{
	const char *classname;
	int flag;
	const char *hangs, *slow, *ahead, *aside;
} sf_meat_t;

static const sf_meat_t sf_meat[] = {
	{ "misc_uganda_gutted_cow", 16, "ghoul/objects/uganda/gutted_cow/gutted_cow.ghb", "ghoul/objects/uganda/gutted_cow/gutted_cow.ghb",
		"ghoul/objects/uganda/gutted_cow/swing1.ghb", "ghoul/objects/uganda/gutted_cow/swing2.ghb" },
	{ "misc_uganda_side_o_beef", 4, "ghoul/objects/uganda/side_o_beef/beef.ghb", "ghoul/objects/uganda/side_o_beef/slow.ghb",
		"ghoul/objects/uganda/side_o_beef/swing2.ghb", "ghoul/objects/uganda/side_o_beef/swing1.ghb" }
};

/* (five of each, by its two axes and up) */
static const signed char sf_melons[5][3] = { { 0, 0, 20 }, { 0, -8, 20 }, { 0, -16, 20 }, { 0, -4, 27 }, { 0, -12, 27 } };
static const signed char sf_oranges[5][3] = { { 2, 8, 18 }, { -2, 8, 18 }, { 0, 12, 18 }, { 4, 12, 18 }, { -8, 18, 18 } };

#define LAMP_SHOT "ghoul/objects/light/lamp_hang/shot.ghb"
#define LAMP_SHOT_OFF "ghoul/objects/light/lamp_hang/shot_off.ghb"

#define BANNER "ghoul/objects/generic/banner_generic/banner.ghb"
#define BANNER_HIT "ghoul/objects/generic/banner_generic/pain.ghb"

static const vec3_t nowhere = { 0, 0, 0 };

void SF_ThingThink(edict_t *self);
void SF_ThingTouch(edict_t *self, edict_t *other, cplane_t *plane, csurface_t *surf);

static const sf_lamp_t *
SF_Lamp(const edict_t *ent)
{
	int i;

	for (i = 0; i < (int)(sizeof(sf_lamps) / sizeof(sf_lamps[0])); i++)
	{
		if (!strcmp(sf_lamps[i].classname, ent->classname))
		{
			return &sf_lamps[i];
		}
	}

	return NULL;
}

static void
SF_DoesToo(edict_t *self, int what)
{
	T_DOES(self) |= what;

	if (!self->nextthink || (self->think != SF_ThingThink))
	{
		self->think = SF_ThingThink;
		self->nextthink = level.time + FRAMETIME;
	}
}

/* (1 in so many, or one of so many: what is heard and seen is not by the
 * game's chance) */
static int
SF_Some(const edict_t *self, int of)
{
	return (int)(((unsigned)level.framenum * 7919u + (unsigned)(self - g_edicts) * 104729u) >> 4) % of;
}

static void
SF_PlayModel(edict_t *self, const char *name, int how)
{
	vec3_t mins, maxs;
	float ms;
	int frames;

	if (!SF_ModelSize(name, mins, maxs, &frames, &ms))
	{
		return;
	}

	SF_SetModel(self, name);
	self->count = frames;
	self->speed = 100 / ms;
	self->wait = 0;
	self->s.frame = 0;
	T_DOES(self) &= ~(DOES_LOOP | DOES_ONCE);

	if (how && (frames > 1))
	{
		SF_DoesToo(self, how);
	}
}

/* ------------------------------------------------------------- it moves */

static void
SF_FruitMoves(edict_t *stand, const vec3_t v)
{
	edict_t *it;

	for (it = stand->teamchain; it; it = it->teamchain)
	{
		VectorAdd(it->s.origin, v, it->s.origin);
		gi.linkentity(it);
	}
}

/* Once in a frame of the game's: it flies, falls, slides and turns, until it
 * lies. It is not one of the engine's kinds of movement, as nothing that
 * stands still is to cost anything. */
static void
SF_ThingMoves(edict_t *self)
{
	vec3_t end, was, left;
	trace_t tr;
	float speed, d;
	qboolean lies = false;
	int i, turns = 0;

	VectorCopy(self->s.origin, was);
	VectorScale(self->velocity, FRAMETIME, left);

	for (i = 0; i < 3; i++)
	{
		VectorAdd(self->s.origin, left, end);
		tr = gi.trace(self->s.origin, self->mins, self->maxs, end, self, MASK_MONSTERSOLID);

		if (tr.allsolid || tr.startsolid)
		{
			VectorClear(self->velocity);
			break;
		}

		VectorCopy(tr.endpos, self->s.origin);

		if (tr.fraction == 1)
		{
			break;
		}

		/* (along what it hit, and off it a little) */
		d = DotProduct(self->velocity, tr.plane.normal);
		VectorMA(self->velocity, -d * ((d < -150) ? 1.3f : 1), tr.plane.normal, self->velocity);
		VectorScale(left, 1 - tr.fraction, left);
		d = DotProduct(left, tr.plane.normal);
		VectorMA(left, -d, tr.plane.normal, left);
	}

	VectorCopy(self->s.origin, end);
	end[2] -= 1;
	tr = gi.trace(self->s.origin, self->mins, self->maxs, end, self, MASK_MONSTERSOLID);

	if (((tr.fraction < 1) && (tr.plane.normal[2] > 0.7f) && (self->velocity[2] < 60)) || tr.startsolid)
	{
		lies = true;
		self->velocity[2] = 0;
		speed = (float)sqrt(self->velocity[0] * self->velocity[0] + self->velocity[1] * self->velocity[1]);
		d = (speed > 60) ? (speed - 60) * 0.7f / speed : 0;
		self->velocity[0] *= d;
		self->velocity[1] *= d;
	}
	else
	{
		self->velocity[2] -= sv_gravity->value * FRAMETIME;
	}

	for (i = 0; i < 3; i++)
	{
		if (!T_TURNS(self)[i])
		{
			continue;
		}

		turns++;
		self->s.angles[i] += T_TURNS(self)[i];

		if (i == YAW)
		{
			T_TURNS(self)[i] = lies ? 0 : T_TURNS(self)[i];
			continue;
		}

		T_TURNS(self)[i] *= T_GROWS(self);

		if (fabs(self->s.angles[i]) >= T_LEANS(self))
		{
			self->s.angles[i] = (self->s.angles[i] < 0) ? -T_LEANS(self) : T_LEANS(self);
			T_TURNS(self)[PITCH] = T_TURNS(self)[ROLL] = 0;

			/* (it is as high now as it was wide) */
			d = (self->maxs[0] < self->maxs[1]) ? self->maxs[0] : self->maxs[1];

			if (d < -self->mins[2])
			{
				self->mins[2] = -d;
				self->maxs[2] = (self->maxs[2] > d) ? d : self->maxs[2];
			}
		}
	}

	VectorSubtract(self->s.origin, was, left);

	/* (what lies on a stand comes along) */
	if (T_KIND(self) == THING_STAND)
	{
		SF_FruitMoves(self, left);
	}

	T_RESTS(self) = (!turns && (lies || tr.startsolid) && (DotProduct(left, left) < 0.1f)) ? T_RESTS(self) + 1 : 0;

	if ((T_RESTS(self) > 2) || (self->s.origin[2] < -8192))
	{
		T_DOES(self) &= ~DOES_MOVE;
		VectorClear(self->velocity);

		if (T_KIND(self) == THING_FRUIT)
		{
			self->solid = SOLID_BBOX;
		}
	}

	if ((T_KIND(self) == THING_SEAT) && self->teamchain)
	{
		VectorCopy(self->s.origin, self->teamchain->s.origin);
		gi.linkentity(self->teamchain);
	}

	gi.linkentity(self);
}

/* is there room about it? It may have been put a little into the floor, or
 * into the wall behind it. */
static qboolean
SF_ComesLoose(edict_t *self)
{
	vec3_t at, forward;
	trace_t tr;
	int i;

	if (T_DOES(self) & DOES_MOVE)
	{
		return true;
	}

	AngleVectors(self->s.angles, forward, NULL, NULL);

	for (i = 0; i < 12; i++)
	{
		VectorMA(self->s.origin, (i / 4) * 5, forward, at);
		at[2] += (i & 3) * 2;
		tr = gi.trace(at, self->mins, self->maxs, at, self, MASK_SOLID);

		if (!tr.startsolid)
		{
			VectorCopy(at, self->s.origin);
			return true;
		}
	}

	return false;
}

static void
SF_ThingFlies(edict_t *self)
{
	if (SF_ComesLoose(self))
	{
		T_RESTS(self) = 0;
		SF_DoesToo(self, DOES_MOVE);
	}
	else
	{
		VectorClear(self->velocity);
	}
}

/* what stands on it falls, or is thrown off */
static void
SF_OnIt(edict_t *self, qboolean thrown)
{
	edict_t *found[32];
	vec3_t mins, maxs, v;
	int i, n;

	VectorCopy(self->absmin, mins);
	VectorCopy(self->absmax, maxs);
	mins[2] = maxs[2] - 2;
	maxs[2] += 4;
	n = gi.BoxEdicts(mins, maxs, found, 32, AREA_SOLID);

	for (i = 0; i < n; i++)
	{
		if ((found[i] != self) && found[i]->inuse && (found[i]->touch == SF_ThingTouch) && (T_DOES(found[i]) & IS_PUSHED) &&
			(found[i]->s.origin[2] > self->s.origin[2]))
		{
			if (thrown)
			{
				VectorSubtract(found[i]->s.origin, self->s.origin, v);
				VectorNormalize(v);
				VectorScale(v, 75 + 5 * SF_Some(found[i], 11), found[i]->velocity);
				found[i]->velocity[2] += 50;
				T_TURNS(found[i])[YAW] = (float)(SF_Some(found[i], 41) - 20);
			}

			SF_ThingFlies(found[i]);
		}
	}
}

void
SF_ThingGone(edict_t *self)
{
	SF_OnIt(self, false);
}

void
SF_ThrowsOff(edict_t *self)
{
	SF_OnIt(self, true);
}

/* (it is lower than it was) */
void
SF_ThingSinks(edict_t *self)
{
	if (!(self->spawnflags & 2))
	{
		SF_ThingFlies(self);
	}
}

/* (somebody walks into it) */
static void
SF_Pushed(edict_t *self, edict_t *by)
{
	vec3_t v;

	VectorSubtract(self->s.origin, by->s.origin, v);
	v[2] = 0;

	if ((by->groundentity == self) || (VectorNormalize(v) < 1))
	{
		return;
	}

	self->velocity[0] = v[0] * 150;
	self->velocity[1] = v[1] * 150;
	SF_ThingFlies(self);
}

static void
SF_AwayFrom(const edict_t *self, const edict_t *from, vec3_t v)
{
	VectorSubtract(self->s.origin, from->s.origin, v);
	VectorNormalize(v);
}

/* (what is light flies off...) */
static void
SF_Thrown(edict_t *self, edict_t *from, float damage)
{
	vec3_t v;

	SF_AwayFrom(self, from, v);
	VectorScale(v, (4 + random() * 6) * damage, self->velocity);
	self->velocity[2] = (4 + random() * 2) * damage;
	T_TURNS(self)[YAW] = (4 + random() * 2) * damage * FRAMETIME;
	SF_ThingFlies(self);
}

/* (...and what stands falls over, the faster the further it is, and is
 * broken by what hits it then, if it is to be) */
static void
SF_FallsOver(edict_t *self, edict_t *from, float away, float up, float leans, float grows)
{
	vec3_t v;

	SF_AwayFrom(self, from, v);
	T_TURNS(self)[PITCH] = 7 * v[0];
	T_TURNS(self)[ROLL] = -7 * v[1];
	T_LEANS(self) = leans;
	T_GROWS(self) = grows;
	VectorScale(v, away, self->velocity);
	self->velocity[2] = up;

	if (fabs(v[0]) < 0.01f && fabs(v[1]) < 0.01f)
	{
		T_TURNS(self)[PITCH] = 7;
	}

	SF_ThingFlies(self);
}

/* ------------------------------------------------------- it is broken */

static void
SF_Pieces(vec3_t at, int count, int kind, int surface)
{
	vec3_t none;

	VectorClear(none);
	SF_Chunks(at, none, count, 1, kind, surface, nowhere);
}

static void
SF_Sparks(vec3_t at)
{
	vec3_t way;
	int i;

	for (i = 0; i < 2; i++)
	{
		VectorSet(way, crandom(), crandom(), 0.3f);
		VectorNormalize(way);
		SF_Effect(SF_EffectIndex("environ/wallspark"), at, way, NULL);
	}
}

/* something is about it, and heard, for so long */
static void
SF_ThingHas(edict_t *self, const char *effect, const char *sound, float seconds)
{
	self->s.modelindex3 = effect ? SF_EffectIndex(effect) : 0;
	self->s.modelindex4 = effect ? SF_EFFECT_ENTITY : 0;
	self->s.sound = sound ? gi.soundindex((char *)sound) : 0;
	T_UNTIL(self) = level.time + seconds;

	if (seconds > 0)
	{
		SF_DoesToo(self, DOES_WAIT);
	}
}

/* (a screen) */
static void
SF_ScreenBreaks(edict_t *self, float ahead)
{
	vec3_t forward, at;

	AngleVectors(self->s.angles, forward, NULL, NULL);
	VectorMA(self->s.origin, ahead, forward, at);
	SF_Sparks(at);
	SF_Pieces(at, 3, 9, 28);
	SF_Pieces(at, 5, 7, 37);
	gi.sound(self, CHAN_ITEM, gi.soundindex("impact/glassbreak/monitor.wav"), 0.6f, ATTN_NORM, 0);
}

/* One on the ceiling turns down when it is broken, and hangs then
 * (T_LEFT: 1); hit again it comes down, and breaks some more on the floor. */
static void
SF_TvTurns(edict_t *self)
{
	int turned = (128 - self->s.frame) & 127;

	turned = (turned + 6 > 32) ? 32 : turned + 6;
	self->s.frame = 128 - turned;

	if (turned == 32)
	{
		T_LEFT(self) = 1;
		T_DOES(self) &= ~DOES_HANG;
	}
}

static void
SF_TvFalls(edict_t *self)
{
	T_LEFT(self) = 2;
	SF_Pieces(self->s.origin, 3, 9, 28);
	SF_SetModel(self, "ghoul/:tv_ceiling_fallen");
	self->s.frame = 0;
	self->s.angles[PITCH] = 90;
	self->s.event = EV_OTHER_TELEPORT;	/* (it was so before, by its frame) */
	self->mins[2] += 9;
	gi.linkentity(self);
	SF_ThingFlies(self);
	SF_DoesToo(self, IS_LOOSE);
}

static void
SF_TvLands(edict_t *self)
{
	T_DOES(self) &= ~IS_LOOSE;
	SF_Sparks(self->s.origin);
	SF_Pieces(self->s.origin, 3, 9, 32);
	SF_Pieces(self->s.origin, 5, 7, 38);
	gi.sound(self, CHAN_AUTO, gi.soundindex("impact/explosion/small.wav"), 1, ATTN_NORM, 0);
}

/* (a screen that is broken, as long as it smokes) */
static void
SF_ScreenArcs(edict_t *self)
{
	vec3_t forward, right, from, to;

	AngleVectors(self->s.angles, forward, right, NULL);
	VectorMA(self->s.origin, 10, forward, from);
	VectorMA(from, -6, right, from);
	from[2] += SF_Some(self, 12) - 6;
	VectorMA(from, 15, right, to);
	SF_Arc(from, to);
}

/* what comes out of a pipe when what was on it is gone */
static void
SF_Sprays(edict_t *self, const char *effect, qboolean back)
{
	edict_t *spray = G_Spawn();
	vec3_t way = { 0, 0, 1 };

	if (back)
	{
		AngleVectors(self->s.angles, way, NULL, NULL);
		VectorNegate(way, way);
	}

	spray->classname = "sf_spray";
	VectorCopy(self->s.origin, spray->s.origin);
	spray->s.sound = gi.soundindex("ambient/gen/wtrfx/spraybig.wav");
	spray->think = G_FreeEdict;
	spray->nextthink = level.time + 3;
	gi.linkentity(spray);
	SF_Effect(SF_EffectIndex(effect), self->s.origin, way, NULL);
}

/* ----------------------------------------------- what one level has, or two */

static const sf_meat_t *
SF_Meat(const edict_t *ent)
{
	return &sf_meat[strcmp(ent->classname, sf_meat[0].classname) != 0];
}

/* (it has swung) */
static void
SF_MeatHangs(edict_t *self)
{
	const sf_meat_t *meat = SF_Meat(self);

	SF_PlayModel(self, (self->spawnflags & meat->flag) ? meat->slow : meat->hangs, (self->spawnflags & meat->flag) ? DOES_LOOP : 0);
}

static void
SF_MeatHit(edict_t *self, const edict_t *by)
{
	const sf_meat_t *meat = SF_Meat(self);
	vec3_t v;
	float yaw;

	VectorSubtract(by->s.origin, self->s.origin, v);
	yaw = anglemod(vectoyaw(v) - self->s.angles[YAW]);
	SF_PlayModel(self, ((yaw < 30) || (yaw > 340) || ((yaw > 150) && (yaw < 210))) ? meat->ahead : meat->aside, DOES_ONCE);
}

/* a globe is turned by what hits it beside its axis: accel is how far it
 * goes round in a frame, wait how far it has */
static void
SF_GlobeHit(edict_t *self, const edict_t *by, int damage)
{
	vec3_t at, way, v, out;
	float turn = damage * 0.204f;

	SF_LastHit(at, way);
	VectorSubtract(by->s.origin, self->s.origin, v);
	VectorSubtract(at, self->s.origin, out);
	self->accel += (v[0] * out[1] - v[1] * out[0] > 0) ? turn : -turn;
	self->accel = (self->accel > 60) ? 60 : (self->accel < -60) ? -60 : self->accel;

	if (!(T_DOES(self) & DOES_ROUND))
	{
		T_NEXT(self) = level.time + 0.5f;
		SF_DoesToo(self, DOES_ROUND);
	}
}

static void
SF_GlobeTurns(edict_t *self)
{
	self->wait = (float)fmod(self->wait + self->accel + 128, 128);
	self->s.frame = (int)self->wait & 127;

	if (level.time >= T_NEXT(self))
	{
		T_NEXT(self) = level.time + 0.5f;
		self->accel *= 0.75f;

		if (fabs(self->accel) < 0.6f)
		{
			self->accel = 0;
			T_DOES(self) &= ~DOES_ROUND;
		}
	}
}

/* (its lamp hangs, and is turned up to what it is to light) */
static void
SF_LampAims(edict_t *self)
{
	edict_t *to = self->target ? G_Find(NULL, FOFS(targetname), self->target) : NULL;
	vec3_t v;
	float up;

	if (!to)
	{
		return;
	}

	VectorSubtract(to->s.origin, self->s.origin, v);
	v[2] -= 6;
	self->s.angles[YAW] = vectoyaw(v);
	up = 90 + (float)(atan2(v[2], sqrt(v[0] * v[0] + v[1] * v[1])) * 180 / M_PI);
	self->s.frame = (128 - (int)(up * 128 / 360 + 0.5f)) & 127;
	gi.linkentity(self);
}

/* what was in it: papers, and cans */
static void
SF_Trash(edict_t *self, const edict_t *by)
{
	vec3_t way;

	SF_AwayFrom(by, self, way);
	SF_Chunks(self->s.origin, way, 5 + SF_Some(self, 6), 1, CHUNKS_PAPERS, 0, nowhere);
	SF_Chunks(self->s.origin, way, 1 + SF_Some(self, 4), 1, CHUNKS_CANS, 0, nowhere);
}

/* All that lies on a stand is hit when one is, and flies off it when that
 * breaks. */
static void
SF_FruitGoes(edict_t *stand, edict_t *attacker, qboolean flies)
{
	edict_t *it = stand->teamchain, *next;

	stand->teamchain = NULL;

	for ( ; it; it = next)
	{
		next = it->teamchain;
		it->teamchain = it->teammaster = NULL;

		if (!flies)
		{
			SF_PropDie(it, attacker, attacker, 0, it->s.origin);
			continue;
		}

		/* (they lie close, and are in each other's way till they have) */
		it->solid = SOLID_TRIGGER;
		VectorSet(it->velocity, crandom() * 100, crandom() * 100, 200 + random() * 300);
		T_TURNS(it)[YAW] = crandom() * 10;
		SF_DoesToo(it, DOES_MOVE);
		gi.linkentity(it);
	}
}

static void
SF_StandHas(edict_t *stand, const char *classname, const signed char (*at)[3])
{
	vec3_t forward, right;
	edict_t *it;
	int i;

	AngleVectors(stand->s.angles, forward, right, NULL);

	for (i = 0; i < 5; i++)
	{
		it = G_Spawn();
		it->classname = (char *)classname;
		VectorCopy(stand->s.angles, it->s.angles);
		VectorMA(stand->s.origin, at[i][0], forward, it->s.origin);
		VectorMA(it->s.origin, -at[i][1], right, it->s.origin);
		it->s.origin[2] += at[i][2];
		SF_SpawnProp(it);

		if (it->inuse)
		{
			it->teammaster = stand;
			it->teamchain = stand->teamchain;
			stand->teamchain = it;
		}
	}
}

/* a fish swims to and fro: pos1, pos2, and which of them is ahead (style) */
static void
SF_FishSwims(edict_t *self)
{
	vec3_t v;
	float *to = self->style ? self->pos1 : self->pos2;

	VectorSubtract(to, self->s.origin, v);

	if (VectorLength(v) < 10)
	{
		self->style = !self->style;
		to = self->style ? self->pos1 : self->pos2;
		VectorSubtract(to, self->s.origin, v);
	}

	VectorNormalize(v);
	vectoangles(v, self->s.angles);
	VectorMA(self->s.origin, 20 * FRAMETIME, v, self->s.origin);
	gi.linkentity(self);
}

/* a basin comes off its wall, and is broken by the floor */
static void
SF_SinkFalls(edict_t *self)
{
	edict_t *it = G_Spawn();
	vec3_t forward;

	AngleVectors(self->s.angles, forward, NULL, NULL);
	it->classname = "misc_generic_sink";
	it->s.renderfx = self->s.renderfx;
	it->s.modelindex = self->s.modelindex;
	it->s.skinnum = 1;
	VectorCopy(self->s.angles, it->s.angles);
	VectorMA(self->s.origin, 5, forward, it->s.origin);
	VectorCopy(self->mins, it->mins);
	VectorCopy(self->maxs, it->maxs);
	VectorSet(it->velocity, 0, 0, 0);
	T_KIND(it) = THING_SINK;
	self->solid = SOLID_NOT;
	gi.linkentity(self);
	gi.linkentity(it);
	SF_DoesToo(it, DOES_MOVE | IS_LOOSE);
}

static void
SF_SinkBreaks(edict_t *self)
{
	gi.positioned_sound(self->s.origin, g_edicts, CHAN_AUTO, gi.soundindex("impact/break/ceramic.wav"), 0.6f, ATTN_NORM, 0);
	SF_Pieces(self->s.origin, 8, 15, 0);
	G_FreeEdict(self);
}

void
SF_ThingPain(edict_t *self, edict_t *other, float kick, int damage)
{
	vec3_t at;
	qboolean first = !(T_DOES(self) & IS_BROKEN);
	const sf_lamp_t *lamp;
	vec3_t v;

	if (self->health <= 0)
	{
		return;
	}

	T_DOES(self) |= IS_BROKEN;

	switch (T_KIND(self))
	{
		case THING_LIGHT:
			SF_Thrown(self, other, 0.8f * damage);
			break;
		case THING_PHONE:
			gi.sound(self, CHAN_ITEM, gi.soundindex("ambient/models/phone/hit.wav"), 0.6f, ATTN_NORM, 0);
			SF_Thrown(self, other, 0.9f * damage);

			if (first)
			{
				SF_Sparks(self->s.origin);
				SF_ThingHas(self, "environ/normalsmoke", NULL, 0.5f + random());
			}

			break;
		case THING_BARREL:
			if (first)
			{
				SF_FallsOver(self, other, damage * 4.0f, 150, 90, 1.6f);
			}

			break;
		case THING_CONE:
			if (first)
			{
				SF_FallsOver(self, other, 0, 250, 100, 1.5f);
				self->health = 1;
			}

			break;
		case THING_SIGN:
			if (first)
			{
				SF_FallsOver(self, other, 0, 160, 90, 1.5f);
				self->health = 1;
			}

			break;
		case THING_TRAY:
			gi.sound(self, CHAN_ITEM, gi.soundindex(va("weapons/fx/rics/ric%d.wav", 1 + SF_Some(self, 3))), 0.6f, ATTN_NORM, 0);
			/* fall through */
		case THING_BASKET:
			if (first)
			{
				SF_FallsOver(self, other, damage * 6.0f, 150, 90, 1.6f);
			}
			else
			{
				SF_AwayFrom(self, other, v);
				VectorScale(v, (10 + random() * 5) * damage * 0.4f, self->velocity);
				T_TURNS(self)[YAW] = 20 * v[1];
				SF_ThingFlies(self);
			}

			break;
		case THING_SOFA:
			self->health = self->max_health;

			if (!(self->spawnflags & 2) && strcmp(self->classname, "misc_generic_sofa_chair"))
			{
				SF_AwayFrom(self, other, v);
				VectorMA(self->velocity, 2.0f * damage, v, self->velocity);
				self->velocity[2] = 20;
				SF_ThingFlies(self);
			}

			break;
		case THING_MONITOR:
			if (first)
			{
				self->s.skinnum = 1;
				SF_ScreenBreaks(self, 10);
				SF_ThingHas(self, "environ/normalsmoke", "ambient/gen/electric/buzz.wav", 6 + random() * 6);
			}

			break;
		case THING_TV_WALL:
			if (!first)
			{
				SF_Sparks(self->s.origin);
				break;
			}

			SF_PlayModel(self, "ghoul/:tv_wall_broken", 0);
			self->s.skinnum = 1;
			SF_ScreenBreaks(self, 0);
			SF_ThingHas(self, NULL, "ambient/gen/electric/buzz.wav", 0);

			/* (it comes off the wall) */
			if (!(self->spawnflags & 2))
			{
				SF_ThingFlies(self);
			}

			break;
		case THING_TV_CEILING:
			if (first)
			{
				SF_PlayModel(self, "ghoul/:tv_ceiling_broken", 0);
				SF_ScreenBreaks(self, 10);
				SF_ThingHas(self, NULL, "ambient/gen/electric/buzz.wav", 0);
				T_LEFT(self) = 0;
				self->s.frame = 0;
				SF_DoesToo(self, DOES_HANG);
			}
			else
			{
				SF_Sparks(self->s.origin);

				if (T_LEFT(self) == 1)
				{
					SF_TvFalls(self);
				}
			}

			break;
		case THING_REGISTER:
			if (first)
			{
				SF_Sparks(self->s.origin);
				self->s.skinnum = 1;
				SF_ThingHas(self, "environ/normalsmoke", NULL, 2);
			}

			break;
		case THING_GUMBALL:
			if (first)
			{
				SF_Pieces(self->s.origin, 5, 7, 37);
				SF_Sparks(self->s.origin);
				gi.sound(self, CHAN_AUTO, gi.soundindex("impact/glassbreak/gbsmall.wav"), 0.6f, ATTN_NORM, 0);
				self->s.skinnum = 1;
				self->health = 1;
			}

			break;
		case THING_SINK:
			if (first)
			{
				gi.sound(self, CHAN_ITEM, gi.soundindex("impact/break/ceramic.wav"), 0.6f, ATTN_NORM, 0);
				SF_Pieces(self->s.origin, 5, 15, 0);
				self->s.skinnum++;
			}

			break;
		case THING_TOILET:
			self->s.skinnum = 2;
			self->health = 1;
			break;
		case THING_URINAL:
			self->s.skinnum = 2;
			break;
		case THING_EXTINGUISHER:
			if (T_DOES(self) & DOES_LEAK)
			{
				self->die(self, other, other, damage, self->s.origin);
			}

			break;
		case THING_BOOTH:
			gi.sound(self, CHAN_ITEM, gi.soundindex("ambient/models/phone/hit.wav"), 0.6f, ATTN_NORM, 0);
			break;
		case THING_LID:
			SF_LastHit(at, v);

			/* (its lid takes no harm) */
			if (at[2] <= self->s.origin[2] + 10)
			{
				break;
			}

			self->health += damage;

			if (level.time > T_NEXT(self))
			{
				T_NEXT(self) = level.time + 0.5f;
				gi.sound(self, CHAN_ITEM, gi.soundindex("ambient/models/trashcan/lidspin.wav"), 0.6f, ATTN_NORM, 0);
				self->wait = 0;
				T_DOES(self) &= ~DOES_LOOP;
				SF_DoesToo(self, DOES_ONCE);
			}

			break;
		case THING_BAG:
			SF_Chunks(self->s.origin, (float *)nowhere, 3, 1, CHUNKS_PAPERS, 0, nowhere);
			SF_AwayFrom(self, other, v);
			VectorScale(v, (10 + random() * 5) * damage, self->velocity);
			T_TURNS(self)[YAW] = 20 * v[1];
			SF_ThingFlies(self);
			break;
		case THING_TRASH:
			if (first)
			{
				SF_FallsOver(self, other, 0, 120, 85, 1.9f);
			}

			break;
		case THING_BANNER:
			self->health = self->max_health;
			SF_PlayModel(self, BANNER_HIT, DOES_ONCE);
			break;
		case THING_GONG:
			self->wait = 0;
			SF_DoesToo(self, DOES_ONCE);
			break;
		case THING_MEAT:
			SF_MeatHit(self, other);
			break;
		case THING_GLOBE:
			SF_GlobeHit(self, other, damage);
			break;
		case THING_GORE:
			if (SF_BloodSeen())
			{
				SF_LastHit(at, v);
				SF_Bleed(self, at, v);
			}

			break;
		case THING_SEARCHES:
			if (self->health > 0.85f * self->max_health)
			{
				/* (it is not broken yet) */
				if (!self->style)
				{
					T_DOES(self) &= ~IS_BROKEN;
				}

				break;
			}

			VectorCopy(self->s.origin, at);
			at[2] += 80;
			SF_Sparks(at);

			if (!self->style)
			{
				self->style = 1;
				SF_SetModel(self, "ghoul/:searchlight_broken");
				SF_Pieces(at, 5, 7, 37);
				SF_ThingHas(self, "environ/tv_smoke", NULL, 0);
			}

			break;
		case THING_PARTS:
			SF_FurnitureHit(self);
			break;
		case THING_SEAT:
			SF_SeatHit(self, other, damage);

			if (self->accel)
			{
				SF_DoesToo(self, DOES_TURN);
			}

			break;
		case THING_SWINGS:
			lamp = SF_Lamp(self);

			/* (by nothing but a hit, unless its level has it so) */
			if (!(self->spawnflags & 2))
			{
				self->health = self->max_health;
			}

			if (lamp && (!strcmp(self->classname, "light_generic_hanging") || !strcmp(self->classname, "light_generic_shop")))
			{
				gi.sound(self, CHAN_ITEM, gi.soundindex(va("weapons/fx/rics/ric%d.wav", 1 + SF_Some(self, 3))), 0.6f, ATTN_NORM, 0);
			}

			if (lamp && !strcmp(self->classname, "light_generic_lamp_hang"))
			{
				SF_PlayModel(self, (self->spawnflags & 1) ? LAMP_SHOT_OFF : LAMP_SHOT, DOES_ONCE);
			}
			else if (!(T_DOES(self) & DOES_LOOP) && (self->count > 1))
			{
				self->wait = 0;
				SF_DoesToo(self, DOES_ONCE);
			}

			break;
		default:
			break;
	}
}

void
SF_ThingDie(edict_t *self, edict_t *inflictor, edict_t *attacker, int damage, vec3_t point)
{
	switch (T_KIND(self))
	{
		case THING_SINK:
			SF_Sprays(self, "environ/k_waterspout3", true);
			SF_SinkFalls(self);
			G_UseTargets(self, attacker);

			if (self->inuse)
			{
				G_FreeEdict(self);
			}

			return;
		case THING_SPEAKER:
			/* (it comes down, and lies there) */
			self->takedamage = DAMAGE_NO;
			SF_Sparks(self->s.origin);
			SF_PlayModel(self, (self->spawnflags & 4) ? "ghoul/:speaker_down_bare" : "ghoul/objects/generic/speaker/speaker_down.ghb", 0);
			SF_AwayFrom(self, inflictor, self->velocity);
			VectorScale(self->velocity, 5.0f * damage, self->velocity);
			self->velocity[2] = 0;
			T_TURNS(self)[YAW] = 10 + 0.1f * damage + SF_Some(self, 10);
			self->mins[2] = -5;
			self->maxs[2] = 5;
			SF_ThingFlies(self);
			gi.linkentity(self);
			return;
		case THING_URINAL:
			SF_Sprays(self, "environ/k_waterspout3", true);
			break;
		case THING_TOILET:
			SF_Sprays(self, "environ/toiletspout", false);
			break;
		case THING_HYDRANT:
			SF_Sprays(self, "environ/toiletspout", false);
			break;
		case THING_SEAT:
			if (self->teamchain)
			{
				G_FreeEdict(self->teamchain);
				self->teamchain = NULL;
			}

			break;
		case THING_LID:
		case THING_BAG:
		case THING_TRASH:
			SF_Trash(self, attacker);
			break;
		case THING_STAND:
			SF_FruitGoes(self, attacker, true);
			break;
		case THING_FRUIT:
			if (self->teammaster)
			{
				SF_FruitGoes(self->teammaster, attacker, false);
				return;
			}

			break;
		case THING_MONITOR:
		case THING_TV_WALL:
		case THING_TV_CEILING:
			SF_ScreenBreaks(self, 0);
			break;
		case THING_EXTINGUISHER:
			/* (it leaks, and what hits it then makes it burst) */
			if (!(T_DOES(self) & (DOES_LEAK | IS_BROKEN)) || (!(T_DOES(self) & DOES_LEAK) && (T_LEFT(self) == 0)))
			{
				self->s.skinnum = 1;
				self->health = 50;
				self->takedamage = DAMAGE_YES;
				T_LEFT(self) = 1;
				SF_ThingHas(self, "environ/extinguisher1", "impact/exting/extingleak.wav", 0);
				SF_DoesToo(self, DOES_LEAK);
				return;
			}

			if (T_DOES(self) & DOES_LEAK)
			{
				T_DOES(self) &= ~DOES_LEAK;
				self->takedamage = DAMAGE_NO;
				damage = (self->health > 0) ? self->health : 50;
				SF_Blast(self, attacker, self, self->s.origin, (float)damage, 0, 0.5f * damage + 60, MOD_BARREL);
				SF_Shake(3, 0.3f);
				SF_Noise(self->s.origin);
			}

			break;
		default:
			break;
	}

	SF_PropDie(self, inflictor, attacker, damage, point);
}

/* ------------------------------------------------- it is used, or walked into */

/* Lamps, and what the use key is for (SF_ThingForKey). */
void
SF_ThingUse(edict_t *self, edict_t *other, edict_t *activator)
{
	const sf_lamp_t *lamp;
	qboolean off;

	switch (T_KIND(self))
	{
		case THING_LAMP:
		case THING_SWINGS:
			lamp = SF_Lamp(self);
			off = !(self->spawnflags & 1);
			self->spawnflags ^= 1;

			if (self->style >= 32)
			{
				gi.configstring(CS_LIGHTS + self->style, off ? "a" : "m");
			}

			if (lamp)
			{
				SF_PlayModel(self, off ? lamp->off : lamp->on, (!off && !lamp->swings) ? DOES_LOOP : 0);
			}

			if (!strncmp(self->classname, "light_generic_emergency", 23))
			{
				self->s.sound = off ? 0 : gi.soundindex("ambient/models/alarm/alarm1.wav");
			}

			gi.linkentity(self);
			break;
		case THING_URINAL:
			gi.sound(self, CHAN_BODY, gi.soundindex("ambient/models/urinal/flush.wav"), 1, ATTN_NORM, 0);
			break;
		case THING_EXTINGUISHER:
			if (!(T_DOES(self) & DOES_LEAK))
			{
				self->health = 100 + (int)(random() * 10);
				T_LEFT(self) = 1;
				self->s.sound = gi.soundindex("impact/exting/extingleak.wav");
				SF_DoesToo(self, DOES_LEAK);
			}

			break;
		case THING_FAN:
			/* (by so much more, or less, in each frame) */
			T_NEXT(self) = T_NEXT(self) ? 0 : self->decel;
			SF_DoesToo(self, DOES_SPIN);
			break;
		case THING_BARREL:
		case THING_TANK:
			SF_PropDie(self, self, activator ? activator : self, 100, self->s.origin);
			break;
		case THING_TV_WALL:
		case THING_TV_CEILING:
			SF_ThingPain(self, other ? other : self, 0, 1);
			break;
		default:
			break;
	}
}

qboolean
SF_ThingForKey(const edict_t *it)
{
	return (it->use == SF_ThingUse) && ((T_KIND(it) == THING_URINAL) || (T_KIND(it) == THING_EXTINGUISHER));
}

void
SF_ThingTouch(edict_t *self, edict_t *other, cplane_t *plane, csurface_t *surf)
{
	vec3_t v, up = { 0, 0, 1 };

	if ((T_KIND(self) == THING_WIRE) && other->takedamage)
	{
		SF_AwayFrom(other, self, v);

		if (level.time >= T_NEXT(self))
		{
			T_NEXT(self) = level.time + FRAMETIME;
			T_Damage(other, self, self, v, other->s.origin, v, 1, 1, 0, MOD_TRIGGER_HURT);
		}

		return;
	}

	if ((T_KIND(self) == THING_FIRE) && (self->spawnflags & 4) && other->takedamage &&
		(other->s.origin[2] + other->mins[2] > self->s.origin[2]) && (level.time >= T_NEXT(self)))
	{
		T_NEXT(self) = level.time + FRAMETIME;
		T_Damage(other, self, self, up, other->s.origin, up, 1, 0, DAMAGE_NO_ARMOR, MOD_TRIGGER_HURT);
	}

	if (other->client && (T_DOES(self) & IS_PUSHED) && !((T_KIND(self) == THING_FRUIT) && self->teammaster))
	{
		SF_Pushed(self, other);
	}
}

/* ------------------------------------------------------- it does by itself */

/* (a camera turns to and fro, and sees who is before it) */
static void
SF_CameraLooks(edict_t *self)
{
	edict_t *player = &g_edicts[1];
	vec3_t forward, v;
	trace_t tr;

	if (self->spawnflags & 4)
	{
		self->s.angles[YAW] += self->accel;

		if (--T_LEFT(self) < 1)
		{
			self->accel = -self->accel;
			T_LEFT(self) = self->decel;
		}
	}

	if (!(self->spawnflags & 8) || (level.time < T_NEXT(self)))
	{
		return;
	}

	T_NEXT(self) = level.time + 1;

	if (!player->inuse || (player->health <= 0))
	{
		return;
	}

	AngleVectors(self->s.angles, forward, NULL, NULL);
	VectorSubtract(player->s.origin, self->s.origin, v);
	v[2] = forward[2] = 0;
	VectorNormalize(v);
	VectorNormalize(forward);

	if (DotProduct(v, forward) < cos(self->attenuation * M_PI / 180))
	{
		return;
	}

	tr = gi.trace(self->s.origin, NULL, NULL, player->s.origin, self, MASK_SOLID);

	if ((tr.fraction == 1) || (tr.ent == player))
	{
		gi.sound(self, CHAN_ITEM, gi.soundindex("ambient/models/camera/alarm.wav"), 0.6f, ATTN_NORM, 0);
		G_UseTargets(self, player);
	}
}

void
SF_ThingThink(edict_t *self)
{
	int i;

	self->nextthink = level.time + FRAMETIME;

	if (T_DOES(self) & DOES_MOVE)
	{
		SF_ThingMoves(self);

		if ((T_DOES(self) & IS_LOOSE) && (T_RESTS(self) || !(T_DOES(self) & DOES_MOVE)))
		{
			if (T_KIND(self) == THING_SINK)
			{
				SF_SinkBreaks(self);
				return;
			}

			SF_TvLands(self);
		}
	}

	if (T_DOES(self) & DOES_HANG)
	{
		SF_TvTurns(self);
	}

	if ((T_KIND(self) == THING_MONITOR) && (T_DOES(self) & DOES_WAIT))
	{
		SF_ScreenArcs(self);
	}

	if (T_DOES(self) & DOES_SWIM)
	{
		SF_FishSwims(self);
	}

	if ((T_DOES(self) & DOES_TURN) && !SF_SeatTurns(self))
	{
		T_DOES(self) &= ~DOES_TURN;
	}

	if (T_DOES(self) & (DOES_LOOP | DOES_ONCE))
	{
		self->wait += self->speed;

		if (self->wait >= self->count)
		{
			if (T_DOES(self) & DOES_ONCE)
			{
				T_DOES(self) &= ~DOES_ONCE;
				self->wait = 0;

				if (!strcmp(self->classname, "light_generic_lamp_hang"))
				{
					SF_PlayModel(self, (self->spawnflags & 1) ? SF_Lamp(self)->off : SF_Lamp(self)->on, (self->spawnflags & 16) ? 0 : DOES_LOOP);
				}
				else if (T_KIND(self) == THING_MEAT)
				{
					SF_MeatHangs(self);
				}
				else if (T_KIND(self) == THING_BANNER)
				{
					SF_PlayModel(self, BANNER, (self->spawnflags & 4) ? 0 : DOES_LOOP);
				}
			}
			else
			{
				self->wait = (float)fmod(self->wait, self->count);
			}
		}

		self->s.frame = (int)self->wait;
	}

	if ((T_DOES(self) & DOES_WAIT) && (level.time >= T_UNTIL(self)))
	{
		T_DOES(self) &= ~DOES_WAIT;
		self->s.modelindex3 = self->s.modelindex4 = self->s.sound = 0;
	}

	if (T_DOES(self) & DOES_SPIN)
	{
		/* (radians in a second, as its level has it) */
		self->accel += (self->accel < T_NEXT(self)) ? self->volume : -self->volume;

		if (fabs(self->accel - T_NEXT(self)) <= self->volume)
		{
			self->accel = T_NEXT(self);
		}

		/* (about its own axis: one that lies looks up) */
		i = (fabs(fabs(self->s.angles[ROLL]) - 90) < 10) ? YAW : PITCH;
		self->s.angles[i] = (float)fmod(self->s.angles[i] + self->accel * 5.73f, 360);

		if (!self->accel)
		{
			T_DOES(self) &= ~DOES_SPIN;
		}
	}

	if ((T_DOES(self) & DOES_LEAK) && (--self->health < 1))
	{
		T_DOES(self) &= ~DOES_LEAK;
		self->health = 1;
		self->takedamage = DAMAGE_YES;
		self->s.modelindex3 = self->s.modelindex4 = self->s.sound = 0;
	}

	if (T_DOES(self) & DOES_ROUND)
	{
		SF_GlobeTurns(self);
	}

	if (T_DOES(self) & DOES_AIM)
	{
		T_DOES(self) &= ~DOES_AIM;
		SF_LampAims(self);
	}

	if ((T_DOES(self) & DOES_BLEED) && (level.time >= T_NEXT(self)))
	{
		T_DOES(self) &= ~DOES_BLEED;

		if (SF_BloodSeen())
		{
			SF_Effect(SF_EffectIndex("gore/bloodpool"), self->s.origin, tv(0, 0, 1), NULL);
		}
	}

	if (T_DOES(self) & DOES_LOOK)
	{
		SF_CameraLooks(self);

		if (!self->inuse)
		{
			return;
		}
	}

	if (!(T_DOES(self) & ~(IS_BROKEN | IS_PUSHED)))
	{
		self->nextthink = 0;
	}
}

/* ------------------------------------------------------------- as it begins */

static void
SF_Precaches(const char *sounds, const char *effects)
{
	char name[MAX_QPATH];
	int n;

	while (*sounds)
	{
		for (n = 0; *sounds && (*sounds != ' ') && (n < MAX_QPATH - 1); n++)
		{
			name[n] = *sounds++;
		}

		name[n] = 0;
		sounds += (*sounds == ' ');
		gi.soundindex(name);
	}

	while (*effects)
	{
		for (n = 0; *effects && (*effects != ' ') && (n < MAX_QPATH - 1); n++)
		{
			name[n] = *effects++;
		}

		name[n] = 0;
		effects += (*effects == ' ');
		SF_EffectIndex(name);
	}
}

/* (a model it has later) */
static void
SF_PrecacheModel(const char *name)
{
	SV_GhoulIndex((char *)name);
}

static void
SF_LampBegins(edict_t *ent, const sf_lamp_t *lamp)
{
	qboolean off = (ent->spawnflags & 1) != 0;

	T_KIND(ent) = lamp->swings ? THING_SWINGS : THING_LAMP;
	ent->nextthink = 0;
	ent->s.frame = 0;
	ent->wait = 0;

	if (ent->style >= 32)
	{
		gi.configstring(CS_LIGHTS + ent->style, off ? "a" : "m");
	}

	if (ent->targetname)
	{
		ent->use = SF_ThingUse;
		SF_PrecacheModel(lamp->off);
		SF_PrecacheModel(lamp->on);
	}

	if (off)
	{
		SF_PlayModel(ent, lamp->off, 0);
	}

	if (!strncmp(ent->classname, "light_generic_emergency", 23))
	{
		gi.soundindex("ambient/models/alarm/alarm1.wav");

		if (!off)
		{
			ent->s.sound = gi.soundindex("ambient/models/alarm/alarm1.wav");
			SF_DoesToo(ent, DOES_LOOP);
		}
	}

	if (!strcmp(ent->classname, "light_generic_lamp_hang") && !off)
	{
		if (ent->spawnflags & 8)
		{
			SF_PlayModel(ent, "ghoul/:lamp_standing", 0);
			T_KIND(ent) = THING_LAMP;
			return;
		}

		if (!(ent->spawnflags & 16))
		{
			SF_DoesToo(ent, DOES_LOOP);
			ent->wait = (float)SF_Some(ent, ent->count);
		}
	}

	if (lamp->swings || (ent->spawnflags & 2))
	{
		ent->takedamage = DAMAGE_YES;
		ent->health = ent->health ? ent->health : (ent->spawnflags & 2) ? 500 : 30000;
		ent->max_health = ent->health;
		ent->pain = SF_ThingPain;
		ent->die = SF_PropDie;
	}

	if (!strcmp(ent->classname, "light_generic_lamp_hang"))
	{
		SF_PrecacheModel(lamp->on);
		SF_PrecacheModel(lamp->off);
		SF_PrecacheModel(LAMP_SHOT);
		SF_PrecacheModel(LAMP_SHOT_OFF);
	}

	if (lamp->swings)
	{
		SF_Precaches("weapons/fx/rics/ric1.wav weapons/fx/rics/ric2.wav weapons/fx/rics/ric3.wav", "");
	}
}

/* (the fire in a barrel: at the top of it) */
static void
SF_BarrelBurns(edict_t *ent)
{
	vec3_t forward, right, up;
	edict_t *fire = G_Spawn();
	float m[4][3];

	fire->classname = "sf_barrel_fire";
	VectorCopy(ent->s.origin, fire->s.origin);
	fire->s.origin[2] += ent->maxs[2];

	if (GhoulKit_Bolt("ghoul/objects/generic/barrel_burning/barrel.ghb", NULL, "DUMMY01", 0, m))
	{
		AngleVectors(ent->s.angles, forward, right, up);
		VectorMA(ent->s.origin, m[3][0], forward, fire->s.origin);
		VectorMA(fire->s.origin, -m[3][1], right, fire->s.origin);
		VectorMA(fire->s.origin, m[3][2], up, fire->s.origin);
	}

	fire->s.modelindex4 = SF_EFFECT_ENTITY;
	fire->s.frame = SF_EffectIndex("environ/firesmall1");
	fire->s.sound = gi.soundindex("ambient/gen/firefx/firesmall.wav");
	gi.linkentity(fire);
}

/* What a prop, which has its model and all a prop has, does besides;
 * "speed", "count" are its level's. */
void
SF_Thing(edict_t *ent, float speed, int count)
{
	const sf_lamp_t *lamp = SF_Lamp(ent);
	const sf_thing_t *t = NULL;
	int i;

	if (lamp)
	{
		SF_LampBegins(ent, lamp);
		return;
	}

	for (i = 0; i < (int)(sizeof(sf_things) / sizeof(sf_things[0])); i++)
	{
		if (!strcmp(sf_things[i].classname, ent->classname))
		{
			t = &sf_things[i];
		}
	}

	T_KIND(ent) = t ? t->kind : SF_IsFurniture(ent) ? THING_PARTS : THING_NONE;

	/* (but for what is turned by somebody) */
	if (ent->nextthink && !ent->use)
	{
		/* (they do not all begin at once: it has its time) */
		ent->think = SF_ThingThink;
		T_DOES(ent) |= DOES_LOOP;
	}

	/* (who is not pushed is not even if he may be) */
	if (!strncmp(ent->classname, "misc_", 5) && !(t && t->stays) && !(ent->spawnflags & 2) &&
		(ent->solid == SOLID_BBOX))
	{
		ent->touch = SF_ThingTouch;
		T_DOES(ent) |= IS_PUSHED;
	}

	if (T_KIND(ent) == THING_NONE)
	{
		return;
	}

	if (ent->takedamage)
	{
		ent->pain = SF_ThingPain;
		ent->die = SF_ThingDie;
		ent->max_health = ent->health;
	}

	/* (these are seen larger than they are) */
	if ((T_KIND(ent) == THING_TV_WALL) || (T_KIND(ent) == THING_TV_CEILING))
	{
		VectorScale(ent->mins, 0.67f, ent->mins);
		VectorScale(ent->maxs, 0.67f, ent->maxs);
	}

	switch (T_KIND(ent))
	{
		case THING_SEAT:
			SF_Precaches("impact/chair/squeak1.wav", "");
			SF_PrecacheModel("ghoul/objects/generic/chair_office/top.ghb");
			break;
		case THING_TRAIN:
			SF_Train(ent);
			break;
		case THING_TRUCK:
			SF_Truck(ent, speed, st.distance);
			break;
		case THING_STAND:
			if (!(ent->spawnflags & 16))
			{
				if ((ent->spawnflags & 12) != 8)
				{
					SF_StandHas(ent, "misc_iraq_fruit_melon", sf_melons);
				}

				if ((ent->spawnflags & 12) != 4)
				{
					SF_StandHas(ent, "misc_iraq_fruit_orange", sf_oranges);
				}
			}

			break;
		case THING_MEAT:
		case THING_GONG:
			T_DOES(ent) &= IS_PUSHED;
			ent->nextthink = ent->wait = 0;

			if (T_KIND(ent) == THING_MEAT)
			{
				SF_PrecacheModel(SF_Meat(ent)->slow);
				SF_PrecacheModel(SF_Meat(ent)->ahead);
				SF_PrecacheModel(SF_Meat(ent)->aside);
				SF_MeatHangs(ent);
				/* (they do not swing as one) */
				ent->wait = (T_DOES(ent) & DOES_LOOP) ? (float)SF_Some(ent, ent->count) : 0;
			}

			break;
		case THING_SEARCHES:
			SF_Precaches("", "environ/tv_smoke environ/wallspark");
			SF_PrecacheModel("ghoul/:searchlight_broken");
			VectorSet(ent->mins, -40, -40, -8);
			VectorSet(ent->maxs, 40, 40, 100);
			ent->style = 0;

			/* (its arm's frames, as what that is on has none) */
			if (ent->spawnflags & 12)
			{
				ent->count = 61;
				ent->speed = 1;
				SF_DoesToo(ent, DOES_LOOP);
			}

			break;
		case THING_AIMED:
			VectorSet(ent->mins, -10, -10, -8);
			VectorSet(ent->maxs, 10, 10, 12);

			/* (when all that it may be turned to is there) */
			if (ent->target)
			{
				SF_DoesToo(ent, DOES_AIM);
			}

			break;
		case THING_SAW:
			if (ent->spawnflags & 4)
			{
				SF_ThingHas(ent, "environ/normalsmoke", NULL, 0);
			}

			break;
		case THING_HEAD:
			if (ent->spawnflags & 4)
			{
				SF_Precaches("", "gore/bloodpool");
				T_NEXT(ent) = level.time + 2;
				SF_DoesToo(ent, DOES_BLEED);
			}

			break;
		case THING_GLOBE:
			ent->accel = ent->wait = 0;
			break;
		case THING_PHONE:
			SF_Precaches("ambient/models/phone/hit.wav", "environ/normalsmoke environ/wallspark");
			break;
		case THING_BOOTH:
			SF_Precaches("ambient/models/phone/hit.wav", "");
			break;
		case THING_FISH:
			/* (its angles are a place) */
			if (ent->s.angles[0] || ent->s.angles[2])
			{
				VectorCopy(ent->s.origin, ent->pos1);
				VectorCopy(ent->s.angles, ent->pos2);
				ent->style = 0;
				SF_DoesToo(ent, DOES_SWIM);
				SF_FishSwims(ent);
			}

			break;
		case THING_SPEAKER:
			SF_Precaches("", "environ/wallspark");
			SF_PrecacheModel((ent->spawnflags & 4) ? "ghoul/:speaker_down_bare" : "ghoul/objects/generic/speaker/speaker_down.ghb");

			if (ent->spawnflags & 4)
			{
				SF_SetModel(ent, "ghoul/:speaker_bare");
				ent->mins[2] = -5;
			}

			break;
		case THING_TANK:
			SF_Precaches("", "weapons/world/airexplode environ/quickfireburst");
			/* fall through */
		case THING_BARREL:
			ent->use = ent->targetname ? SF_ThingUse : NULL;
			break;
		case THING_TRAY:
			SF_Precaches("weapons/fx/rics/ric1.wav weapons/fx/rics/ric2.wav weapons/fx/rics/ric3.wav", "");
			break;
		case THING_MONITOR:
			SF_Precaches("impact/glassbreak/monitor.wav ambient/gen/electric/buzz.wav", "environ/normalsmoke environ/wallspark");
			break;
		case THING_TV_WALL:
			SF_Precaches("impact/glassbreak/monitor.wav ambient/gen/electric/buzz.wav", "environ/wallspark");
			SF_PrecacheModel("ghoul/:tv_wall_broken");
			ent->use = ent->targetname ? SF_ThingUse : NULL;
			SF_PlayModel(ent, ent->style ? "ghoul/:tv_wall_radar" : "ghoul/:tv_wall", DOES_LOOP);
			ent->wait = (float)SF_Some(ent, ent->count);

			if (ent->style)
			{
				ent->s.sound = gi.soundindex("ambient/models/panel/panel1.wav");
			}

			break;
		case THING_TV_CEILING:
			SF_Precaches("impact/glassbreak/monitor.wav ambient/gen/electric/buzz.wav", "environ/wallspark");
			SF_PrecacheModel("ghoul/:tv_ceiling_broken");
			SF_PrecacheModel("ghoul/:tv_ceiling_fallen");
			SF_Precaches("impact/explosion/small.wav", "");
			ent->use = ent->targetname ? SF_ThingUse : NULL;
			ent->s.sound = gi.soundindex("ambient/models/monitor/static.wav");
			break;
		case THING_REGISTER:
			SF_Precaches("", "environ/normalsmoke environ/wallspark");
			break;
		case THING_GUMBALL:
			SF_Precaches("impact/glassbreak/gbsmall.wav", "environ/wallspark");
			break;
		case THING_CAMERA:
			SF_Precaches("ambient/models/camera/alarm.wav ambient/models/camera/movelp.wav", "");
			ent->attenuation = ent->attenuation ? ent->attenuation : 30;

			if (ent->spawnflags & 4)
			{
				speed = speed ? speed : 5;
				ent->accel = speed;
				ent->decel = (float)(int)(2 * (count ? count : 90) / speed);
				T_LEFT(ent) = (float)(int)(ent->decel / 2);
				ent->s.sound = gi.soundindex("ambient/models/camera/movelp.wav");
			}

			if (ent->spawnflags & 12)
			{
				T_NEXT(ent) = level.time + 1;
				SF_DoesToo(ent, DOES_LOOK);
			}

			break;
		case THING_SINK:
			SF_Precaches("ambient/gen/wtrfx/spraybig.wav impact/break/ceramic.wav", "environ/k_waterspout3");
			break;
		case THING_TOILET:
		case THING_HYDRANT:
			SF_Precaches("ambient/gen/wtrfx/spraybig.wav", "environ/toiletspout");
			break;
		case THING_URINAL:
			SF_Precaches("ambient/gen/wtrfx/spraybig.wav ambient/models/urinal/flush.wav", "environ/k_waterspout3");
			ent->use = SF_ThingUse;
			break;
		case THING_EXTINGUISHER:
			SF_Precaches("impact/exting/extingleak.wav", "environ/extinguisher1");
			ent->use = SF_ThingUse;
			break;
		case THING_BANNER:
			SF_PrecacheModel(BANNER_HIT);
			ent->health = ent->max_health = 999999;
			ent->takedamage = DAMAGE_YES;
			ent->pain = SF_ThingPain;
			ent->die = SF_ThingDie;

			if (ent->spawnflags & 4)
			{
				T_DOES(ent) = ent->nextthink = 0;
			}
			else
			{
				ent->s.sound = gi.soundindex("ambient/models/banner/banflap.wav");
			}

			break;
		case THING_LID:
			SF_Precaches("ambient/models/trashcan/lidspin.wav", "");
			T_DOES(ent) &= IS_PUSHED;
			ent->nextthink = ent->wait = 0;
			break;
		case THING_CAR:
			if (ent->spawnflags & 8)
			{
				SF_PlayModel(ent, "ghoul/objects/generic/car_american/car.ghb", DOES_LOOP);
				ent->s.sound = gi.soundindex("ambient/models/alarm/police.wav");
			}
			else if (ent->spawnflags & 4)
			{
				SF_PlayModel(ent, "ghoul/objects/generic/car_american/on.ghb", DOES_LOOP);
			}

			break;
		case THING_FAN:
			ent->use = ent->targetname ? SF_ThingUse : NULL;
			ent->volume = ent->volume ? ent->volume : 0.05f;
			ent->decel = speed ? speed : 1.5f;
			ent->decel = (ent->decel > 31) ? 31 : ent->decel;

			if (!(ent->spawnflags & 4))
			{
				ent->accel = T_NEXT(ent) = ent->decel;
				SF_DoesToo(ent, DOES_SPIN);
			}

			break;
		case THING_FIRE:
			ent->touch = SF_ThingTouch;

			if (ent->spawnflags & 4)
			{
				SF_BarrelBurns(ent);
			}

			break;
		case THING_WIRE:
			ent->touch = SF_ThingTouch;
			break;
		default:
			break;
	}
}
