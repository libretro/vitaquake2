/*
 * Heretic II in the base game's module: a level's doors, triggers,
 * levers and breakables, where they differ from the base game's. What
 * a class's flags and keys mean is what the level editor's own notes on
 * it say; the levels' data is what says which of them are used.
 *
 * The movers are the base game's with Heretic II's sounds. Buttons and
 * levers are not walked into: the player stands in a trigger before one
 * and pushes (+use).
 */

#include "../header/local.h"

extern void SP_func_button(edict_t *ent);
extern void SP_func_door(edict_t *ent);
extern void SP_func_door_rotating(edict_t *ent);
extern void SP_func_door_secret(edict_t *ent);
extern void SP_func_plat(edict_t *ent);
extern void SP_func_rotating(edict_t *ent);
extern void SP_func_train(edict_t *ent);
extern void SP_func_water(edict_t *ent);
extern void SP_info_null(edict_t *ent);
extern void SP_info_notnull(edict_t *ent);
extern void SP_target_changelevel(edict_t *ent);
extern void SP_trigger_hurt(edict_t *ent);
extern void SP_trigger_monsterjump(edict_t *ent);
extern void SP_trigger_multiple(edict_t *ent);
extern void SP_trigger_push(edict_t *ent);
extern void InitTrigger(edict_t *self);
extern void Use_Multi(edict_t *ent, edict_t *other, edict_t *activator);
extern void button_touch(edict_t *self, edict_t *other, cplane_t *plane, csurface_t *surf);
extern void trigger_enable(edict_t *self, edict_t *other, edict_t *activator);

/* (the engine's: the game is part of the core) */
extern int FS_LoadFile(char *path, void **buffer);
extern void FS_FreeFile(void *buffer);

#define H2_TRIGGERED 4		/* a trigger that is off until it is used */

/* ------------------------------------------------------------ messages */

/*
 * Line "line" (from 1) of one of the game's text files, in text: with an
 * @ for each line's end made one, and what comes after a # - the voice
 * that says it - in sound, if that is asked for. False if there is none.
 */
qboolean
H2_TextLine(const char *file, int line, char *text, int size, char *sound, int soundsize)
{
	char *data = NULL, *p, *end, *voice;
	int length;
	size_t n;

	text[0] = 0;

	if (sound)
	{
		sound[0] = 0;
	}

	length = FS_LoadFile((char *)file, (void **)&data);

	if (!data)
	{
		return false;
	}

	p = data;
	end = data + ((length > 0) ? length : 0);

	while ((line > 1) && (p < end))
	{
		if (*p++ == '\n')
		{
			line--;
		}
	}

	for (n = 0; (p + n < end) && (p[n] != '\n') && (p[n] != '\r') && p[n]; n++)
	{
	}

	if (line != 1)
	{
		n = 0;
	}

	if (n > (size_t)size - 1)
	{
		n = (size_t)size - 1;
	}

	memcpy(text, p, n);
	text[n] = 0;
	FS_FreeFile(data);

	voice = strchr(text, '#');

	if (voice)
	{
		*voice++ = 0;

		if (sound)
		{
			Q_strlcpy(sound, voice, soundsize);

			for (p = sound; *p; p++)
			{
				if (*p == '\\')
				{
					*p = '/';
				}
			}

			while ((p > sound) && (p[-1] == ' '))
			{
				*--p = 0;
			}
		}
	}

	for (n = strlen(text); n && (text[n - 1] == ' '); n--)
	{
		text[n - 1] = 0;
	}

	/* ($ and % are where a colour begins and ends; %d is a number's place) */
	for (p = text, voice = text; *p; p++)
	{
		if ((*p != '$') && ((*p != '%') || (p[1] == 'd')))
		{
			*voice++ = (*p == '@') ? '\n' : *p;
		}
	}

	*voice = 0;
	return text[0] != 0;
}

/*
 * A level's messages are lines of levelmsg.txt, by their numbers.
 */
static void
H2_Message(edict_t *ent)
{
	char text[1024], sound[MAX_QPATH];
	size_t n;
	int line;

	if (!ent->message || (ent->message[0] < '0') || (ent->message[0] > '9'))
	{
		return;
	}

	line = atoi(ent->message);
	ent->message = NULL;

	if (!H2_TextLine("levelmsg.txt", line, text, sizeof(text), sound, sizeof(sound)))
	{
		return;
	}

	if (sound[0])
	{
		ent->noise_index = gi.soundindex(sound);
	}

	/* (a level's name goes in a configstring) */
	if (!strcmp(ent->classname, "worldspawn"))
	{
		text[MAX_QPATH - 1] = 0;
	}

	n = strlen(text) + 1;
	ent->message = gi.TagMalloc((int)n, TAG_LEVEL);
	memcpy(ent->message, text, n);
}

/* -------------------------------------------------------------- movers */

typedef struct
{
	const char *start, *middle, *end;
} h2_sounds_t;

/* What "sounds" is on a door, plat, train or secret door: the editor's
 * notes say what each is (in brackets), these are the game's files that
 * fit it. */
static const h2_sounds_t h2_mover_sounds[] = {
	{ NULL, NULL, NULL },		/* (silent) */
	{ "doors/gendoorstart.wav", NULL, "doors/gendoorstop.wav" }, /* (generic) */
	{ "doors/stonestart.wav", "doors/stoneloop.wav", "doors/stoneend.wav" }, /* (heavy stone) */
	{ "doors/metal1.wav", "objects/winch2.wav", "doors/kchunk7.wav" }, /* (swing arm) */
	{ "doors/stonestart.wav", "doors/stoneloop.wav", "doors/thud7.wav" }, /* (stone bridge) */
	{ "doors/doorcreak.wav", NULL, "doors/doorclose1.wav" }, /* (wood, swinging) */
	{ "doors/bigcreak.wav", NULL, "doors/doorshut1.wav" }, /* (large wood, swinging) */
	{ "doors/slide2.wav", NULL, "doors/thud2.wav" }, /* (stone or wood, sliding) */
	{ "doors/stndoor.wav", NULL, "doors/thud3.wav" }, /* (large, sliding; a portcullis) */
	{ "doors/creak4.wav", NULL, "doors/kchunk1.wav" }, /* (metal, swinging) */
	{ "doors/fastdoor.wav", NULL, "doors/thud4.wav" }, /* (fast, sliding) */
	{ "doors/metal1.wav", NULL, "doors/kchunk2.wav" }, /* (the hive's, of panels) */
	{ "doors/stonestart.wav", "doors/stoneloop.wav", "doors/thud7.wav" }, /* (huge stone, swinging) */
	{ "doors/elevatorstart.wav", "doors/elevatormove.wav", "doors/elevatorstop.wav" }, /* (elevator) */
	{ NULL, "objects/winch2.wav", "doors/kchunk3.wav" }, /* (crane) */
	{ NULL, NULL, "objects/piston.wav" }, /* (hammer-like pump) */
	{ "doors/metal1.wav", NULL, "doors/kchunk5.wav" }, /* (sliding metal table) */
	{ "doors/metal1.wav", NULL, "doors/kchunk6.wav" }, /* (lab table) */
	{ NULL, NULL, "objects/piston.wav" }, /* (piston) */
	{ NULL, NULL, "doors/kchunk5.wav" }, /* (short metal clang) */
	{ "doors/watergate.wav", NULL, NULL }, /* (going under water) */
	{ NULL, NULL, "doors/thud7.wav" } /* (the bam of a big one) */
};

static int
H2_Sound(const char *name)
{
	return name ? gi.soundindex((char *)name) : 0;
}

static void
H2_SpawnMover(edict_t *ent, void (*spawn)(edict_t *ent))
{
	int sounds = ent->sounds;
	int middle;

	/* (1 is silent to the base game's) */
	ent->sounds = 1;
	spawn(ent);
	ent->sounds = sounds;

	if (!ent->inuse)
	{
		return;
	}

	if ((sounds < 0) || (sounds >= (int)(sizeof(h2_mover_sounds) / sizeof(h2_mover_sounds[0]))))
	{
		sounds = 0;
	}

	middle = ent->moveinfo.sound_middle;
	ent->moveinfo.sound_start = H2_Sound(h2_mover_sounds[sounds].start);
	ent->moveinfo.sound_end = H2_Sound(h2_mover_sounds[sounds].end);
	ent->moveinfo.sound_middle = H2_Sound(h2_mover_sounds[sounds].middle);

	/* (a train's is the level's "noise") */
	if ((spawn == SP_func_train) && middle)
	{
		ent->moveinfo.sound_middle = middle;
	}
}

static void
H2_func_door(edict_t *ent)
{
	H2_SpawnMover(ent, SP_func_door);
}

static void
H2_func_door_rotating(edict_t *ent)
{
	H2_SpawnMover(ent, SP_func_door_rotating);
}

static void
H2_func_door_secret(edict_t *ent)
{
	H2_SpawnMover(ent, SP_func_door_secret);
}

static void
H2_func_plat(edict_t *ent)
{
	H2_SpawnMover(ent, SP_func_plat);
}

static void
H2_func_water(edict_t *ent)
{
	H2_SpawnMover(ent, SP_func_water);
}

static void
H2_func_train(edict_t *ent)
{
	H2_SpawnMover(ent, SP_func_train);

	/* (NO_CLIP: in nobody's way) */
	if (ent->spawnflags & 8)
	{
		ent->solid = SOLID_NOT;
		gi.linkentity(ent);
	}
}

static void
H2_func_rotating(edict_t *ent)
{
	static const char *noise[] = {
		NULL, "objects/winch2.wav", "objects/hugewheel.wav", "objects/pizzawheel.wav", NULL
	};

	SP_func_rotating(ent);

	if ((ent->sounds > 0) && (ent->sounds < 5))
	{
		ent->moveinfo.sound_middle = H2_Sound(noise[ent->sounds]);
	}
}

static void
H2_func_button(edict_t *ent)
{
	static const char *noise[] = {
		NULL, "doors/basicbutton.wav", "doors/clankybutton.wav", "doors/steambutton.wav"
	};
	int sounds = ent->sounds;

	ent->sounds = 1;
	SP_func_button(ent);
	ent->sounds = sounds;

	if ((sounds > 0) && (sounds < 4))
	{
		ent->moveinfo.sound_start = H2_Sound(noise[sounds]);
	}

	/* (TOUCH: walking into it is enough) */
	if (ent->spawnflags & 1)
	{
		ent->touch = button_touch;
	}
}

/* ------------------------------------------------------------ triggers */

static void
H2_trigger_multiple(edict_t *ent)
{
	/* (Heretic II has none of the base game's sounds for a trigger) */
	ent->sounds = 0;
	SP_trigger_multiple(ent);
}

static void
H2_trigger_once(edict_t *ent)
{
	ent->wait = -1;
	H2_trigger_multiple(ent);
}

/*
 * trigger_Deactivate puts what it targets out of action, and
 * trigger_Activate back in it.
 */
void
H2_Suspend(edict_t *ent, qboolean off)
{
	if (off)
	{
		ent->flags |= FL_SUSPENDED;

		if (ent->solid == SOLID_TRIGGER)
		{
			ent->solid = SOLID_NOT;
			gi.linkentity(ent);
		}
		else if (!strcmp(ent->classname, "func_rotating"))
		{
			VectorClear(ent->avelocity);
			ent->s.sound = 0;
		}

		return;
	}

	ent->flags &= ~FL_SUSPENDED;

	if (ent->use == trigger_enable)
	{
		trigger_enable(ent, NULL, NULL);
	}
	else if (ent->touch && (ent->solid == SOLID_NOT) &&
			 (!strncmp(ent->classname, "trigger_", 8) ||
			  !strcmp(ent->classname, "misc_teleporter")))
	{
		ent->solid = SOLID_TRIGGER;
		gi.linkentity(ent);
	}
}

/*
 * One of ent's targets, about to be used: true if it is not to be.
 */
qboolean
H2_UseTarget(edict_t *target, edict_t *ent)
{
	if (!strcmp(ent->classname, "trigger_Deactivate"))
	{
		H2_Suspend(target, true);
		return true;
	}

	if (!strcmp(ent->classname, "trigger_Activate"))
	{
		H2_Suspend(target, false);
		return true;
	}

	return (target->flags & FL_SUSPENDED) != 0;
}

/* (used, one that starts off is on, and off again) */
void
H2_ToggleUse(edict_t *self, edict_t *other /* unused */, edict_t *activator /* unused */)
{
	if (!self)
	{
		return;
	}

	self->solid = (self->solid == SOLID_NOT) ? SOLID_TRIGGER : SOLID_NOT;
	gi.linkentity(self);
}

/*
 * Before a button or a lever: what it targets is pushed when the player
 * asks to (+use), turned to it.
 */
void
H2_PushTouch(edict_t *self, edict_t *other, cplane_t *plane /* unused */,
		csurface_t *surf /* unused */)
{
	edict_t *thing;
	vec3_t forward, angles, to;

	if (!self || !other || !other->client || (other->health <= 0))
	{
		return;
	}

	if (!(other->client->buttons & BUTTON_USE) ||
		(level.time < self->touch_debounce_time))
	{
		return;
	}

	thing = self->target ? G_Find(NULL, FOFS(targetname), self->target) : NULL;

	if (thing && (!strcmp(thing->classname, "func_button") ||
				  !strncmp(thing->classname, "obj_lever", 9)))
	{
		VectorSet(angles, 0, other->client->v_angle[YAW], 0);
		AngleVectors(angles, forward, NULL, NULL);
		VectorAdd(thing->absmin, thing->absmax, to);
		VectorMA(other->s.origin, -0.5, to, to);

		if (_DotProduct(forward, to) > 0)
		{
			return;
		}
	}

	self->touch_debounce_time = level.time + 1.0;
	G_UseTargets(self, other);
}

/* Who is in it has the fog of it, until he is in another: its target is no
 * name, but how dense that is. */
void
H2_FogTouch(edict_t *self, edict_t *other, cplane_t *plane /* unused */, csurface_t *surf /* unused */)
{
	float density;

	if (!self || !other || !other->client)
	{
		return;
	}

	density = self->target ? (float)atof(self->target) * 100000 : 0;
	other->client->ps.stats[STAT_H2_FOG] = density > 0 ? (density < 30000 ? (short)(density + 0.5f) : 30000) : 0;
}

static void
H2_trigger_fogdensity(edict_t *ent)
{
	InitTrigger(ent);
	ent->touch = H2_FogTouch;
	gi.linkentity(ent);
}

static void
H2_trigger_push_thing(edict_t *ent)
{
	InitTrigger(ent);
	ent->touch = H2_PushTouch;

	if (ent->spawnflags & H2_TRIGGERED)
	{
		ent->solid = SOLID_NOT;
		ent->use = H2_ToggleUse;
	}

	gi.linkentity(ent);
}

/* zangle: from straight up (0) to straight down (180) */
static void
H2_trigger_push(edict_t *ent)
{
	float yaw = ent->s.angles[YAW] * (M_PI / 180.0);
	float down = st.zangle * (M_PI / 180.0);

	SP_trigger_push(ent);
	VectorSet(ent->movedir, cos(yaw) * sin(down), sin(yaw) * sin(down), cos(down));
}

void
H2_QuakeThink(edict_t *self)
{
	edict_t *player;
	int i;

	if (!self)
	{
		return;
	}

	if (level.time >= self->timestamp)
	{
		G_FreeEdict(self);
		return;
	}

	for (i = 1; i <= game.maxclients; i++)
	{
		player = &g_edicts[i];

		if (!player->inuse || !player->client)
		{
			continue;
		}

		player->client->v_dmg_pitch = crandom() * self->count * 0.2f;
		player->client->v_dmg_roll = crandom() * self->count * 0.2f;
		player->client->v_dmg_time = level.time + DAMAGE_TIME;
	}

	self->nextthink = level.time + FRAMETIME;
}

/* The view shakes for a while. */
void
H2_QuakeUse(edict_t *self, edict_t *other /* unused */, edict_t *activator)
{
	edict_t *quake;

	if (!self || !activator || (self->touch_debounce_time < 0) ||
		(level.time < self->touch_debounce_time))
	{
		return;
	}

	self->touch_debounce_time = (self->wait < 0) ? -1 : level.time + self->wait;

	quake = G_Spawn();
	quake->classname = "quake";
	quake->count = self->count;
	quake->timestamp = level.time + self->random;
	quake->think = H2_QuakeThink;
	quake->nextthink = level.time + FRAMETIME;

	gi.sound(activator, CHAN_AUTO, gi.soundindex("world/quake.wav"), 1, ATTN_NORM, 0);
	G_UseTargets(self, activator);
}

void
H2_QuakeTouch(edict_t *self, edict_t *other, cplane_t *plane /* unused */,
		csurface_t *surf /* unused */)
{
	if (self && other && other->client && !(self->spawnflags & 2))
	{
		H2_QuakeUse(self, other, other);
	}
}

static void
H2_trigger_quake(edict_t *ent)
{
	InitTrigger(ent);
	gi.soundindex("world/quake.wav");

	if (!ent->count)
	{
		ent->count = 20;
	}

	if (!ent->wait)
	{
		ent->wait = 10;
	}

	/* ("time", how long) */
	ent->random = (st.time > 0) ? st.time : 2;
	ent->touch = H2_QuakeTouch;
	ent->use = H2_QuakeUse;

	if (ent->spawnflags & H2_TRIGGERED)
	{
		ent->solid = SOLID_NOT;
		ent->use = trigger_enable;
	}

	gi.linkentity(ent);
}

/* -------------------------------------------------------------- levers */

void
H2_LeverThink(edict_t *self)
{
	if (!self)
	{
		return;
	}

	if (self->s.frame != self->count)
	{
		self->s.frame += (self->s.frame < self->count) ? 1 : -1;
		self->nextthink = level.time + FRAMETIME;
		return;
	}

	G_UseTargets(self, self->activator);
}

/* It is thrown over, or back, and uses its targets when it is there. */
void
H2_LeverUse(edict_t *self, edict_t *other /* unused */, edict_t *activator)
{
	if (!self || !activator || self->nextthink)
	{
		return;
	}

	self->activator = activator;
	self->count = self->s.frame ? 0 : self->style;
	self->think = H2_LeverThink;
	self->nextthink = level.time + FRAMETIME;
	gi.sound(self, CHAN_AUTO, self->noise_index, 1, ATTN_NORM, 0);
}

static void
H2_obj_lever(edict_t *ent)
{
	if (!H2_SpawnProp(ent))
	{
		return;
	}

	/* (its last frame: obj_lever2 is a wheel of 8, the others have 6) */
	ent->style = (ent->classname[9] == '2') ? 7 : 5;
	ent->noise_index = gi.soundindex((ent->classname[9] == '2') ? "objects/lever2.wav" :
			(ent->classname[9] == '3') ? "objects/lever3.wav" : "objects/lever1.wav");
	ent->use = H2_LeverUse;
}

/* ---------------------------------------------------------- breakables */

#define BREAK_KILLALL 1		/* what touches it breaks with it */
#define BREAK_NOLINK 2		/* ...but not this */
#define BREAK_TRANSLUCENT 8
#define BREAK_INVULNERABLE 16	/* broken by its trigger only */
#define BREAK_INVISIBLE 32
#define BREAK_NOTPLAYER 128	/* the player cannot hurt it */

typedef struct
{
	const char *model;	/* (%i: 1 to 4), or none */
	int skin;
	const char *noise;
} h2_material_t;

static const h2_material_t h2_materials[] = {
	{ "models/debris/stone/schunk%i/tris.fm", 0, "misc/breakstone.wav" },
	{ "models/debris/stone/schunk%i/tris.fm", 1, "misc/breakstone.wav" }, /* (grey) */
	{ NULL, 0, "misc/bushbreak.wav" },	/* (cloth) */
	{ "models/debris/metal/mchunk%i/tris.fm", 0, "misc/metalbreak.wav" },
	{ "models/debris/flesh/chunk%i/tris.fm", 0, "misc/fleshbreak.wav" },
	{ "models/debris/pottery/pot%i/tris.fm", 0, "misc/potbreak.wav" },
	{ NULL, 0, "misc/glassbreak1.wav" },
	{ NULL, 0, "misc/bushbreak.wav" },	/* (leaves) */
	{ "models/debris/wood/splinter%i/tris.fm", 0, "misc/breakwood.wav" },
	{ "models/debris/stone/schunk%i/tris.fm", 0, "misc/breakstone.wav" }, /* (brown) */
	{ NULL, 0, NULL }			/* (none) */
};

#define H2_MATERIALS ((int)(sizeof(h2_materials) / sizeof(h2_materials[0])))

static void
H2_Debris(edict_t *self, int material)
{
	const h2_material_t *kind = &h2_materials[material];
	char name[MAX_QPATH];
	vec3_t at;
	int i, k, count;

	if (kind->noise)
	{
		VectorAdd(self->absmin, self->absmax, at);
		VectorScale(at, 0.5, at);
		gi.positioned_sound(at, self, CHAN_AUTO, H2_Sound(kind->noise), 1, ATTN_NORM, 0);
	}

	if (!kind->model)
	{
		return;
	}

	/* (a piece for each 32 units of its size, within reason) */
	count = (int)((self->size[0] + self->size[1] + self->size[2]) / 32);
	count = (count < 3) ? 3 : (count > 10) ? 10 : count;

	for (i = 0; i < count; i++)
	{
		for (k = 0; k < 3; k++)
		{
			at[k] = self->absmin[k] + self->size[k] * (0.5f + 0.4f * crandom());
		}

		Com_sprintf(name, sizeof(name), (char *)kind->model, (i & 3) + 1);
		ThrowDebris(self, name, 1, at);
	}
}

/* (a breakable is gone; those that go with it are used a frame later,
 * each in its turn: a wall of them is not one function's recursion) */
void
H2_BreakThink(edict_t *self)
{
	if (self)
	{
		H2_BreakDie(self, self, self->activator ? self->activator : self, 0, vec3_origin);
	}
}

void
H2_BreakDie(edict_t *self, edict_t *inflictor /* unused */, edict_t *attacker,
		int damage /* unused */, vec3_t point /* unused */)
{
	edict_t *other;
	int i, k;

	if (!self || !attacker)
	{
		return;
	}

	self->takedamage = DAMAGE_NO;
	self->die = NULL;
	self->use = NULL;
	self->activator = attacker;

	if (self->spawnflags & BREAK_KILLALL)
	{
		for (i = 1; i < globals.num_edicts; i++)
		{
			other = &g_edicts[i];

			if (!other->inuse || (other == self) || (other->die != H2_BreakDie) ||
				(other->spawnflags & BREAK_NOLINK) || (other->think == H2_BreakThink))
			{
				continue;
			}

			for (k = 0; k < 3; k++)
			{
				if ((other->absmin[k] > self->absmax[k] + 1) ||
					(other->absmax[k] < self->absmin[k] - 1))
				{
					break;
				}
			}

			if (k == 3)
			{
				other->activator = attacker;
				other->think = H2_BreakThink;
				other->nextthink = level.time + FRAMETIME;
			}
		}
	}

	H2_Debris(self, self->style);
	G_UseTargets(self, attacker);

	/* (a killtarget may have been this one) */
	if (self->inuse)
	{
		G_FreeEdict(self);
	}
}

void
H2_BreakUse(edict_t *self, edict_t *other /* unused */, edict_t *activator)
{
	if (self && activator)
	{
		H2_BreakDie(self, self, activator, 0, vec3_origin);
	}
}

/* (one the player cannot hurt is whole again after he has) */
void
H2_BreakPain(edict_t *self, edict_t *other, float kick /* unused */, int damage /* unused */)
{
	if (self && other && other->client && (self->spawnflags & BREAK_NOTPLAYER))
	{
		self->health = self->max_health;
	}
}

static void
H2_breakable_brush(edict_t *ent)
{
	int i;
	char name[MAX_QPATH];

	ent->movetype = MOVETYPE_PUSH;
	ent->solid = SOLID_BSP;
	gi.setmodel(ent, ent->model);

	/* (grey stone unless the level says) */
	ent->style = 1;

	if (st.materialtype && (st.materialtype[0] >= '0') && (st.materialtype[0] <= '9'))
	{
		i = atoi(st.materialtype);
		ent->style = ((i >= 0) && (i < H2_MATERIALS)) ? i : 1;
	}

	if (h2_materials[ent->style].model)
	{
		for (i = 1; i <= 4; i++)
		{
			Com_sprintf(name, sizeof(name), (char *)h2_materials[ent->style].model, i);
			gi.modelindex(name);
		}
	}

	H2_Sound(h2_materials[ent->style].noise);

	if (ent->spawnflags & BREAK_TRANSLUCENT)
	{
		ent->s.renderfx |= RF_TRANSLUCENT;
	}

	if (ent->spawnflags & BREAK_INVISIBLE)
	{
		ent->svflags |= SVF_NOCLIENT;
	}

	if (ent->health <= 0)
	{
		ent->health = 1;
	}

	ent->max_health = ent->health;
	ent->die = H2_BreakDie;
	ent->pain = H2_BreakPain;
	ent->use = H2_BreakUse;
	ent->takedamage = (ent->spawnflags & BREAK_INVULNERABLE) ? DAMAGE_NO : DAMAGE_YES;
	gi.linkentity(ent);
}

/* --------------------------------------------------------- teleporters */

void
H2_TeleportTouch(edict_t *self, edict_t *other, cplane_t *plane /* unused */,
		csurface_t *surf /* unused */)
{
	edict_t *dest;
	int i;

	if (!self || !other || !other->client || (other->health <= 0) || !self->target)
	{
		return;
	}

	/* (MULT_DEST: one of several) */
	dest = (self->spawnflags & 8) ? G_PickTarget(self->target) :
		G_Find(NULL, FOFS(targetname), self->target);

	if (!dest)
	{
		return;
	}

	/* unlink to make sure it can't possibly interfere with KillBox */
	gi.unlinkentity(other);

	VectorCopy(dest->s.origin, other->s.origin);
	other->s.origin[2] += 10;
	VectorCopy(other->s.origin, other->s.old_origin);

	/* clear the velocity and hold them in place briefly */
	VectorClear(other->velocity);
	other->client->ps.pmove.pm_time = 160 >> 3;
	other->client->ps.pmove.pm_flags |= PMF_TIME_TELEPORT;
	other->s.event = EV_OTHER_TELEPORT;
	gi.sound(other, CHAN_AUTO, self->noise_index, 1, ATTN_NORM, 0);

	for (i = 0; i < 3; i++)
	{
		other->client->ps.pmove.delta_angles[i] = ANGLE2SHORT(
				dest->s.angles[i] - other->client->resp.cmd_angles[i]);
	}

	VectorClear(other->s.angles);
	VectorCopy(dest->s.angles, other->client->ps.viewangles);
	VectorCopy(dest->s.angles, other->client->v_angle);
	KillBox(other);
	gi.linkentity(other);
}

static void
H2_misc_teleporter(edict_t *ent)
{
	if (!ent->model)
	{
		G_FreeEdict(ent);
		return;
	}

	InitTrigger(ent);
	ent->noise_index = gi.soundindex("weapons/teleport.wav");
	ent->touch = H2_TeleportTouch;
	ent->use = H2_ToggleUse;

	/* (START_OFF) */
	if (ent->spawnflags & 4)
	{
		ent->solid = SOLID_NOT;
	}

	gi.linkentity(ent);
}

/*
 * A level's starts are named for the levels they are come to from: a way
 * out that names no start leads to the one named for this level.
 */
static void
H2_target_changelevel(edict_t *ent)
{
	char *map;
	size_t size;

	if (ent->map && ent->map[0] && !strchr(ent->map, '$'))
	{
		size = strlen(ent->map) + strlen(level.mapname) + 2;
		map = gi.TagMalloc((int)size, TAG_LEVEL);
		Com_sprintf(map, (int)size, "%s$%s", ent->map, level.mapname);
		ent->map = map;
	}

	SP_target_changelevel(ent);
}

static void
H2_trigger_mission_give(edict_t *ent)
{
	H2_SpawnMission(ent, ent->message ? atoi(ent->message) : 0);
}

static void
H2_trigger_mission_take(edict_t *ent)
{
	H2_SpawnMission(ent, 0);
}

/* ----------------------------------------------------------- the end */

/* trigger_endgame: the game is played through. Its last film, who made it,
 * and the menu behind that. */
void
H2_EndgameUse(edict_t *self, edict_t *other /* unused */, edict_t *activator)
{
	if (!self || !activator || !activator->client || (activator->health <= 0))
	{
		return;
	}

	self->use = NULL;
	self->touch = NULL;
	gi.AddCommandString("map outro.smk@menu_credits\n");
}

void
H2_EndgameTouch(edict_t *self, edict_t *other, cplane_t *plane /* unused */, csurface_t *surf /* unused */)
{
	H2_EndgameUse(self, other, other);
}

static void
H2_trigger_endgame(edict_t *ent)
{
	ent->solid = SOLID_NOT;
	ent->movetype = MOVETYPE_NONE;
	ent->svflags |= SVF_NOCLIENT;

	if (ent->model)
	{
		gi.setmodel(ent, ent->model);
	}

	/* (one with a name waits for it to be called) */
	if (ent->targetname)
	{
		ent->use = H2_EndgameUse;
	}
	else
	{
		ent->solid = SOLID_TRIGGER;
		ent->touch = H2_EndgameTouch;
	}

	gi.linkentity(ent);
}

/* -------------------------------------------------------------- spawns */

/* ------------------------------------------------- the season globe */

/*
 * The globe of the palace: a button turns its upper half, another its
 * lower, and when both stand right the great door opens. "enemy" is the
 * other half, "count" whether it turns.
 */
#define GLOBE_STEP 2.5f

void
H2_GlobeThink(edict_t *self)
{
	float left;

	if (!self)
	{
		return;
	}

	left = anglemod(self->ideal_yaw - self->s.angles[YAW]);
	self->nextthink = level.time + FRAMETIME;

	if (left > GLOBE_STEP)
	{
		self->s.angles[YAW] = anglemod(self->s.angles[YAW] + GLOBE_STEP);
		return;
	}

	self->s.angles[YAW] = self->ideal_yaw;
	self->count = 2;
	self->nextthink = 0;

	if (self->enemy && self->enemy->inuse && (self->enemy->count == 2))
	{
		G_UseTargets(self, self);
	}
}

void
H2_GlobeUse(edict_t *self, edict_t *other /* unused */, edict_t *activator /* unused */)
{
	if (!self || self->count)
	{
		return;
	}

	self->count = 1;
	gi.sound(self, CHAN_BODY, self->noise_index, 1, ATTN_NORM, 0);
	self->think = H2_GlobeThink;
	self->nextthink = level.time + FRAMETIME;
}

static void
H2_GlobeHalf(edict_t *ent, char *name, const char *model, const char *noise, float yaw, float to, float height)
{
	ent->targetname = name;
	ent->movetype = MOVETYPE_NONE;
	ent->solid = SOLID_BBOX;
	VectorSet(ent->mins, -80, -80, 0);
	VectorSet(ent->maxs, 80, 80, height);
	ent->s.modelindex = gi.modelindex((char *)model);
	ent->noise_index = gi.soundindex((char *)noise);
	ent->s.angles[YAW] = yaw;
	ent->ideal_yaw = to;
	ent->use = H2_GlobeUse;
	gi.linkentity(ent);
}

static void
H2_obj_seasonglobe(edict_t *ent)
{
	edict_t *top = G_Spawn();

	top->classname = "seasonglobe_top";
	top->target = ent->target;
	VectorCopy(ent->s.origin, top->s.origin);
	top->s.origin[2] += 36;
	top->enemy = ent;
	ent->enemy = top;
	H2_GlobeHalf(ent, "globebottom", "models/objects/globe/globebottom/tris.fm",
			"objects/globebottomstart.wav", 90, 225, 36);
	H2_GlobeHalf(top, "globetop", "models/objects/globe/globetop/tris.fm",
			"objects/globetop.wav", 120, 45, 100);
}

/* ------------------------------------------------------ small things */

/* Where the player comes in, for the teleport spell, is here from now on:
 * misc_update_spawner. */
void
H2_SpawnerTouch(edict_t *self, edict_t *other, cplane_t *plane /* unused */,
		csurface_t *surf /* unused */)
{
	edict_t *spot = NULL, *any = NULL;

	if (!self || !other || !other->client)
	{
		return;
	}

	while ((spot = G_Find(spot, FOFS(classname), "info_player_start")) != NULL)
	{
		if (!any)
		{
			any = spot;
		}

		if (game.spawnpoint[0] ? (spot->targetname && !Q_stricmp(game.spawnpoint, spot->targetname)) :
			!spot->targetname)
		{
			break;
		}
	}

	spot = spot ? spot : any;

	if (spot)
	{
		/* (on the ground he stands on) */
		VectorCopy(other->s.origin, spot->s.origin);
		VectorCopy(self->s.angles, spot->s.angles);
	}

	self->touch = NULL;
	self->solid = SOLID_NOT;
	self->think = G_FreeEdict;
	self->nextthink = level.time + FRAMETIME;
}

static void
H2_misc_update_spawner(edict_t *ent)
{
	vec3_t angles;

	VectorCopy(ent->s.angles, angles);
	InitTrigger(ent);
	VectorCopy(angles, ent->s.angles);
	ent->touch = H2_SpawnerTouch;
	gi.linkentity(ent);
}

/* choose_CDTrack: style is the track */
void
H2_TrackUse(edict_t *self, edict_t *other /* unused */, edict_t *activator /* unused */)
{
	if (self)
	{
		gi.configstring(CS_CDTRACK, va("%i", self->style));
		G_FreeEdict(self);
	}
}

static void
H2_choose_CDTrack(edict_t *ent)
{
	InitTrigger(ent);
	ent->solid = SOLID_NOT;
	ent->use = H2_TrackUse;
	gi.linkentity(ent);
}

/*
 * trigger_goto_buoy sends the monster it targets, or (TOUCH) one that
 * walks into it, to a place of the level's: the buoy that its pathtarget
 * names. The levels have a hundred of those each, to find a way by; only
 * the ones that something is sent to are kept.
 */
#define BUOY_TOUCH 1
#define BUOY_UNSEEN 4		/* there at once, if nobody sees it... */
#define BUOY_AT_ONCE 8		/* ...or whoever does */
#define BUOY_FIXED 16
#define BUOY_STAND 32

extern char *CM_EntityString(void);
extern void point_combat_touch(edict_t *self, edict_t *other, cplane_t *plane, csurface_t *surf);

static void
H2_info_buoy(edict_t *ent)
{
	char wanted[MAX_QPATH];

	if (ent->targetname)
	{
		Com_sprintf(wanted, sizeof(wanted), "\"pathtarget\" \"%s\"", ent->targetname);
	}

	if (!ent->targetname || !strstr(CM_EntityString(), wanted))
	{
		G_FreeEdict(ent);
		return;
	}

	/* (a place that a monster is called to in a fight, which is what the
	 * base game has for it: its own target is only the way on) */
	ent->target = NULL;
	ent->spawnflags = 0;
	ent->solid = SOLID_TRIGGER;
	ent->movetype = MOVETYPE_NONE;
	ent->svflags = SVF_NOCLIENT;
	ent->touch = point_combat_touch;
	VectorSet(ent->mins, -16, -16, -40);
	VectorSet(ent->maxs, 16, 16, 24);
	gi.linkentity(ent);
}

static qboolean
H2_AnyPlayerSees(edict_t *thing)
{
	int i;

	for (i = 1; i <= game.maxclients; i++)
	{
		if (g_edicts[i].inuse && (g_edicts[i].health > 0) && visible(&g_edicts[i], thing))
		{
			return true;
		}
	}

	return false;
}

static void
H2_SendMonster(edict_t *self, edict_t *monster, edict_t *activator)
{
	edict_t *buoy = NULL;
	trace_t tr;
	vec3_t to;
	int i;

	if (!monster->inuse || (monster->health <= 0) || !(monster->svflags & SVF_MONSTER) || !monster->monsterinfo.run)
	{
		return;
	}

	while ((buoy = G_Find(buoy, FOFS(targetname), self->pathtarget)) != NULL)
	{
		if (!strcmp(buoy->classname, "info_buoy"))
		{
			break;
		}
	}

	if (!buoy)
	{
		return;
	}

	if (self->spawnflags & (BUOY_UNSEEN | BUOY_AT_ONCE))
	{
		if (!(self->spawnflags & BUOY_AT_ONCE) && (H2_AnyPlayerSees(monster) || H2_AnyPlayerSees(buoy)))
		{
			return;
		}

		VectorCopy(buoy->s.origin, to);

		/* (it is a point near the ground: up from there until there is room) */
		for (i = 0; i < 64; i += 8)
		{
			to[2] = buoy->s.origin[2] + i;
			tr = gi.trace(to, monster->mins, monster->maxs, to, monster, MASK_MONSTERSOLID);

			if (!tr.startsolid)
			{
				break;
			}
		}

		if (!tr.startsolid)
		{
			VectorCopy(to, monster->s.origin);
			VectorCopy(to, monster->s.old_origin);
			monster->groundentity = NULL;
			monster->s.event = EV_PLAYER_TELEPORT;
			gi.linkentity(monster);
		}

		return;
	}

	/* (it runs only if there is someone it is after: whoever set this off,
	 * or a player) */
	if (!monster->enemy && activator && activator->client)
	{
		monster->enemy = activator;
	}

	for (i = 1; !monster->enemy && (i <= game.maxclients); i++)
	{
		if (g_edicts[i].inuse && (g_edicts[i].health > 0))
		{
			monster->enemy = &g_edicts[i];
		}
	}

	if (!monster->enemy)
	{
		return;
	}

	buoy->spawnflags = (self->spawnflags & (BUOY_FIXED | BUOY_STAND)) ? 1 : 0;
	monster->goalentity = monster->movetarget = buoy;
	monster->monsterinfo.aiflags &= ~AI_STAND_GROUND;
	monster->monsterinfo.aiflags |= AI_COMBAT_POINT;
	monster->monsterinfo.pausetime = 0;
	monster->monsterinfo.run(monster);
}

void
H2_GotoThink(edict_t *self)
{
	edict_t *monster = NULL;

	if (!self)
	{
		return;
	}

	if (self->enemy)
	{
		H2_SendMonster(self, self->enemy, self->activator);
		self->enemy = NULL;
		return;
	}

	while (self->target && ((monster = G_Find(monster, FOFS(targetname), self->target)) != NULL))
	{
		H2_SendMonster(self, monster, self->activator);
	}
}

/* (in "delay", and not again for "wait") */
static void
H2_Goto(edict_t *self, edict_t *monster, edict_t *activator)
{
	if (self->touch_debounce_time > level.time)
	{
		return;
	}

	self->touch_debounce_time = level.time + ((self->wait < 0) ? 100000 : self->wait);
	self->activator = activator;
	self->enemy = monster;

	if (self->delay > 0)
	{
		self->think = H2_GotoThink;
		self->nextthink = level.time + self->delay;
		return;
	}

	H2_GotoThink(self);
}

void
H2_GotoUse(edict_t *self, edict_t *other /* unused */, edict_t *activator)
{
	if (self)
	{
		H2_Goto(self, NULL, activator);
	}
}

void
H2_GotoTouch(edict_t *self, edict_t *other, cplane_t *plane /* unused */,
		csurface_t *surf /* unused */)
{
	if (self && other && (other->svflags & SVF_MONSTER) && (other->health > 0))
	{
		H2_Goto(self, other, other->enemy);
	}
}

static void
H2_trigger_goto_buoy(edict_t *ent)
{
	if (!ent->pathtarget)
	{
		G_FreeEdict(ent);
		return;
	}

	InitTrigger(ent);
	ent->use = H2_GotoUse;

	if (ent->spawnflags & BUOY_TOUCH)
	{
		ent->touch = H2_GotoTouch;
	}
	else
	{
		ent->solid = SOLID_NOT;
	}

	gi.linkentity(ent);
}

/* The tutorial is over: back to the menu. */
void
H2_QuitTouch(edict_t *self, edict_t *other, cplane_t *plane /* unused */,
		csurface_t *surf /* unused */)
{
	if (self && other && other->client)
	{
		self->touch = NULL;
		gi.AddCommandString("killserver\nmenu_main\n");
	}
}

static void
H2_trigger_quit_to_menu(edict_t *ent)
{
	InitTrigger(ent);
	ent->touch = H2_QuitTouch;
	gi.linkentity(ent);
}

typedef struct
{
	const char *name;
	void (*spawn)(edict_t *ent);
} h2_spawn_t;

static const h2_spawn_t h2_spawns[] = {
	{ "breakable_brush", H2_breakable_brush },
	{ "choose_CDTrack", H2_choose_CDTrack },
	{ "func_button", H2_func_button },
	{ "func_door", H2_func_door },
	{ "func_door_rotating", H2_func_door_rotating },
	{ "func_door_secret", H2_func_door_secret },
	{ "func_plat", H2_func_plat },
	{ "func_rotating", H2_func_rotating },
	{ "func_train", H2_func_train },
	{ "func_water", H2_func_water },
	{ "func_monsterspawner", H2_func_monsterspawner },
	{ "info_buoy", H2_info_buoy },
	{ "item_spitter", H2_item_spitter },
	{ "misc_remote_camera", H2_misc_remote_camera },
	{ "misc_teleporter", H2_misc_teleporter },
	{ "misc_update_spawner", H2_misc_update_spawner },
	{ "misc_teleporter_dest", SP_info_notnull },
	{ "obj_lever1", H2_obj_lever },
	{ "obj_lever2", H2_obj_lever },
	{ "obj_lever3", H2_obj_lever },
	{ "obj_morcalavin_barrier", H2_obj_morcalavin_barrier },
	{ "obj_rope", H2_obj_rope },
	{ "obj_seasonglobe", H2_obj_seasonglobe },
	{ "script_runner", H2_script_runner },
	{ "trigger_endgame", H2_trigger_endgame },
	{ "target_changelevel", H2_target_changelevel },
	{ "trigger_Activate", H2_trigger_multiple },
	{ "trigger_Damage", SP_trigger_hurt },
	{ "trigger_Deactivate", H2_trigger_multiple },
	{ "trigger_MonsterJump", SP_trigger_monsterjump },
	{ "trigger_farclip", G_FreeEdict },		/* (all of a level is drawn) */
	{ "trigger_fogdensity", H2_trigger_fogdensity },
	{ "trigger_goto_buoy", H2_trigger_goto_buoy },
	{ "trigger_mappercentage", H2_trigger_once },
	{ "trigger_quit_to_menu", H2_trigger_quit_to_menu },
	{ "trigger_mission_give", H2_trigger_mission_give },
	{ "trigger_mission_take", H2_trigger_mission_take },
	{ "trigger_multiple", H2_trigger_multiple },
	{ "trigger_once", H2_trigger_once },
	{ "trigger_playerpushbutton", H2_trigger_push_thing },
	{ "trigger_playerpushlever", H2_trigger_push_thing },
	{ "trigger_playerusepuzzle", H2_trigger_playerusepuzzle },
	{ "trigger_push", H2_trigger_push },
	{ "trigger_puzzle", H2_trigger_puzzle },
	{ "trigger_quake", H2_trigger_quake },
	{ NULL, NULL }
};

/*
 * Spawns ent if its class is one of Heretic II's own, or one it has its
 * own way with: false if it is not. (Its message is made text either
 * way.)
 */
qboolean
H2_Spawn(edict_t *ent)
{
	const h2_spawn_t *s;

	/* (an objective's stays a number: it is read when it is shown) */
	if (strcmp(ent->classname, "trigger_mission_give"))
	{
		H2_Message(ent);
	}

	if (!strcmp(ent->classname, "worldspawn"))
	{
		H2_ClearScripts();

		if (st.script)
		{
			H2_LevelScript(st.script);
		}
	}

	/* (what the scripts call it, where nothing else is kept in it) */
	if (st.scripttarget && !strncmp(ent->classname, "monster_", 8))
	{
		ent->map = st.scripttarget;
	}
	else if (st.scripttarget && !ent->combattarget)
	{
		ent->combattarget = st.scripttarget;
	}

	for (s = h2_spawns; s->name; s++)
	{
		if (!strcmp(s->name, ent->classname))
		{
			s->spawn(ent);
			return true;
		}
	}

	return H2_SpawnEffect(ent) || H2_SpawnItem(ent) || H2_SpawnMonster(ent) || H2_SpawnActor(ent) || H2_SpawnShrine(ent) || H2_SpawnProp(ent);
}
