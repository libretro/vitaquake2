/*
 * Heretic II in the base game's module: what burns, drips, smokes and
 * hums in a level. An effect is an entity that the client draws in its
 * own way (h2_fx.h), so it is seen, saved and turned off as any other
 * is. The flame of a torch and the glow of a lantern belong to the thing
 * itself (h2_props.c).
 */

#include "../header/local.h"
#include "h2_fx.h"

extern void InitTrigger(edict_t *self);
extern void trigger_enable(edict_t *self, edict_t *other, edict_t *activator);

#define FX_START_OFF 1

/* An effect at ent: there, or (off) waiting to be. */
static void
H2_StartEffect(edict_t *ent, int effect, qboolean off)
{
	ent->movetype = MOVETYPE_NONE;
	ent->solid = SOLID_NOT;
	ent->s.renderfx = effect << RF_H2FX_SHIFT;
	ent->s.modelindex = off ? 0 : H2FX_MODEL;
	gi.linkentity(ent);
}

/* (used: there if it was not, and gone if it was, its sound with it) */
void
H2_EffectUse(edict_t *self, edict_t *other /* unused */, edict_t *activator /* unused */)
{
	if (!self)
	{
		return;
	}

	self->s.modelindex = self->s.modelindex ? 0 : H2FX_MODEL;
	self->s.sound = self->s.modelindex ? self->noise_index : 0;

	if (self->touch)
	{
		self->solid = self->s.modelindex ? SOLID_TRIGGER : SOLID_NOT;
	}

	gi.linkentity(self);
}

static int
H2_Clamp(float value, int least, int most)
{
	return (value < least) ? least : ((value > most) ? most : (int)value);
}

/* (which way "angle" has it, as angles, -1 being up and -2 down) */
static void
H2_AngleWay(edict_t *ent)
{
	G_SetMovedir(ent->s.angles, ent->movedir);
	vectoangles(ent->movedir, ent->s.angles);
}

/* --------------------------------------------------------------- fire */

#define FIRE_NODAMAGE 1
#define FIRE_OFF 2
#define FIRE_MOVES 4
#define FIRE_LIT 8

void
H2_FireTouch(edict_t *self, edict_t *other, cplane_t *plane /* unused */,
		csurface_t *surf /* unused */)
{
	if (!self || !other || !other->client || (self->touch_debounce_time > level.time))
	{
		return;
	}

	self->touch_debounce_time = level.time + 1;
	T_Damage(other, self, self, vec3_origin, other->s.origin, vec3_origin,
			self->dmg, 0, DAMAGE_NO_ARMOR, MOD_TRIGGER_HURT);
}

static void
H2_env_fire(edict_t *ent)
{
	float scale = (st.scale > 0) ? st.scale : 1;
	qboolean off = (ent->spawnflags & FIRE_OFF) != 0;

	H2_StartEffect(ent, H2FX_FIRE, off);
	ent->s.frame = H2_Clamp(scale * 16, 1, 128);
	ent->s.skinnum = (ent->spawnflags & FIRE_LIT) ? 1 : 0;
	ent->noise_index = gi.soundindex((scale < 1) ? "ambient/smallfire.wav" : "ambient/fireplace.wav");
	ent->s.sound = off ? 0 : ent->noise_index;
	ent->use = H2_EffectUse;

	if (!(ent->spawnflags & FIRE_NODAMAGE))
	{
		ent->dmg = H2_Clamp(scale * 3, 1, 24);
		VectorSet(ent->mins, -8, -8, -2);
		VectorSet(ent->maxs, 8, 8, 14);
		ent->touch = H2_FireTouch;
		ent->solid = off ? SOLID_NOT : SOLID_TRIGGER;
	}

	/* (it goes where it is pushed) */
	if (ent->spawnflags & FIRE_MOVES)
	{
		ent->movetype = MOVETYPE_NOCLIP;
	}

	gi.linkentity(ent);
}

/* --------------------------------------------------- jets of fire, steam */

#define JET_STEAM 1
#define JET_MONSTERS 2
#define JET_LASTS 10		/* frames that a burst is fed for */
#define JET_DIES 5		/* ...and those what it blew is still seen */

void
H2_JetThink(edict_t *self)
{
	edict_t *owner;

	if (!self)
	{
		return;
	}

	owner = self->owner;

	/* (its own frame says that it is fed no more) */
	if (!self->s.frame && (!owner || !owner->inuse || (owner->wait != -2)))
	{
		self->s.frame = 1;
		self->nextthink = level.time + JET_DIES * FRAMETIME;
		return;
	}

	if (self->s.frame)
	{
		self->s.modelindex = 0;
		self->think = NULL;
		return;
	}

	self->nextthink = level.time + FRAMETIME;
}

/* The jet at a flamethrower: there from its first burst on, and then for
 * as long as each lasts. */
static void
H2_Jet(edict_t *self)
{
	edict_t *jet = self->chain;

	if (!jet || !jet->inuse)
	{
		jet = G_Spawn();
		jet->classname = "jet";
		jet->owner = self;
		self->chain = jet;
		VectorCopy(self->s.origin, jet->s.origin);
		VectorCopy(self->s.angles, jet->s.angles);
		jet->s.skinnum = H2_Clamp(self->speed, 1, 2000);
		H2_StartEffect(jet, (self->spawnflags & JET_STEAM) ? H2FX_STEAM : H2FX_JET, true);
	}

	jet->s.modelindex = H2FX_MODEL;
	jet->s.frame = 0;
	jet->think = H2_JetThink;
	jet->nextthink = level.time + JET_LASTS * FRAMETIME;
	self->pain_debounce_time = level.time + ((self->wait > 0) ? self->wait : 0);
}

/* wait: -1 off and -2 on, turned by each use; else a use, or whoever is
 * in it, has it blow once and then wait so long. */
void
H2_FlameUse(edict_t *self, edict_t *other /* unused */, edict_t *activator /* unused */)
{
	if (!self || (self->pain_debounce_time > level.time))
	{
		return;
	}

	if (self->wait == -2)
	{
		self->wait = -1;
		return;
	}

	if (self->wait == -1)
	{
		self->wait = -2;
	}

	H2_Jet(self);
}

void
H2_FlameTouch(edict_t *self, edict_t *other, cplane_t *plane /* unused */,
		csurface_t *surf /* unused */)
{
	if (!self || !other || (self->wait == -1) ||
		(!other->client && (!(other->svflags & SVF_MONSTER) || !(self->spawnflags & JET_MONSTERS))))
	{
		return;
	}

	if (other->takedamage)
	{
		T_Damage(other, self, self, self->movedir, other->s.origin, vec3_origin,
				self->dmg, 0, DAMAGE_NO_ARMOR, MOD_TRIGGER_HURT);
	}

	if (self->inuse && (self->wait > 0) && (self->pain_debounce_time <= level.time))
	{
		H2_Jet(self);
	}
}

static void
H2_flamethrower(edict_t *ent)
{
	if (!ent->model)
	{
		G_FreeEdict(ent);
		return;
	}

	H2_AngleWay(ent);
	ent->solid = SOLID_TRIGGER;
	ent->movetype = MOVETYPE_NONE;
	ent->svflags |= SVF_NOCLIENT;
	gi.setmodel(ent, ent->model);

	if (!ent->wait)
	{
		ent->wait = 2;
	}

	if (!ent->dmg)
	{
		ent->dmg = 2;
	}

	if (!ent->speed)
	{
		ent->speed = 400;
	}

	ent->use = H2_FlameUse;
	ent->touch = H2_FlameTouch;
	gi.linkentity(ent);
}

/* -------------------------------------------------------------- water */

/* (how far a drop falls from ent: to the floor, or to water) */
static int
H2_Fall(edict_t *ent)
{
	vec3_t end;
	trace_t tr;

	VectorCopy(ent->s.origin, end);
	end[2] -= 2048;
	tr = gi.trace(ent->s.origin, NULL, NULL, end, ent, MASK_SOLID | MASK_WATER);
	return H2_Clamp(ent->s.origin[2] - tr.endpos[2], 1, 2048);
}

/* (what falls is measured once the level's doors and floors are there) */
void
H2_DripThink(edict_t *self)
{
	if (self)
	{
		self->s.frame = H2_Fall(self);
	}
}

/* count: drops a minute. YELLOW (1) */
static void
H2_env_water_drip(edict_t *ent)
{
	H2_StartEffect(ent, H2FX_DRIP, false);
	ent->s.frame = 1;
	ent->s.skinnum = H2_Clamp((ent->count > 0) ? ent->count : 20, 1, 255) | ((ent->spawnflags & 1) << 8);
	ent->use = H2_EffectUse;
	ent->think = H2_DripThink;
	ent->nextthink = level.time + 2 * FRAMETIME;
}

/* angles: how fast the water leaves it, along each axis; delay: how far
 * it falls. START_OFF (32) */
static void
H2_env_water_fountain(edict_t *ent)
{
	qboolean off = (ent->spawnflags & 32) != 0;

	H2_StartEffect(ent, H2FX_FOUNTAIN, off);
	ent->s.frame = H2_Clamp((ent->delay > 0) ? ent->delay : 64, 1, 2048);
	ent->s.skinnum = (H2_Clamp(ent->s.angles[0], -500, 500) + 512) |
		((H2_Clamp(ent->s.angles[1], -500, 500) + 512) << 10) |
		((H2_Clamp(ent->s.angles[2], -500, 500) + 512) << 20);
	VectorClear(ent->s.angles);
	ent->noise_index = gi.soundindex("ambient/fountainloop.wav");
	ent->s.sound = off ? 0 : ent->noise_index;
	ent->use = H2_EffectUse;
}

/* angles: half its width, which way it is turned, half its depth */
static void
H2_env_waterfall_base(edict_t *ent)
{
	ent->s.frame = H2_Clamp(ent->s.angles[0] / 2, 0, 127) | (H2_Clamp(ent->s.angles[2] / 2, 0, 127) << 7);
	ent->s.angles[0] = ent->s.angles[2] = 0;
	H2_StartEffect(ent, H2FX_WATERFALL, false);
}

static void
H2_env_mist(edict_t *ent)
{
	H2_StartEffect(ent, H2FX_MIST, false);
	ent->s.frame = H2_Clamp(((st.scale > 0) ? st.scale : 1) * 16, 1, 128);
}

/* count: bubbles a minute */
static void
H2_env_bubbler(edict_t *ent)
{
	vec3_t at;
	int height;

	H2_StartEffect(ent, H2FX_BUBBLES, false);
	ent->s.frame = H2_Clamp((ent->count > 0) ? ent->count : 120, 1, 2000);
	VectorCopy(ent->s.origin, at);

	/* (as far up as there is water) */
	for (height = 8; height < 1024; height += 8)
	{
		at[2] = ent->s.origin[2] + height;

		if (!(gi.pointcontents(at) & MASK_WATER))
		{
			break;
		}
	}

	ent->s.skinnum = height;
}

/* ------------------------------------------------------- smoke, dust */

static void
H2_env_smoke(edict_t *ent)
{
	float scale = (st.scale > 0) ? st.scale : 1;
	int range = H2_Clamp((st.distance > 0) ? st.distance : 100, 1, 255);
	int speed = H2_Clamp((ent->speed > 0) ? ent->speed : 100, 10, 2500);
	int wait = H2_Clamp(((ent->wait > 0) ? ent->wait : 5) * 10, 1, 2550);

	H2_AngleWay(ent);
	H2_StartEffect(ent, H2FX_SMOKE, (ent->spawnflags & FX_START_OFF) != 0);
	ent->s.frame = range | (H2_Clamp(scale * 8, 1, 64) << 8);
	ent->s.skinnum = speed | (wait << 12);

	if (ent->targetname)
	{
		ent->use = H2_EffectUse;
	}
}

/* A brush that dust and rock come down from when it is used. */
void
H2_DustUse(edict_t *self, edict_t *other /* unused */, edict_t *activator /* unused */)
{
	edict_t *dust;
	int count;

	if (!self)
	{
		return;
	}

	count = self->count;

	if (count <= 0)
	{
		count = H2_Clamp(self->size[0] * self->size[1] / 800, 1, 16);
	}

	dust = G_Spawn();
	dust->classname = "dust";
	VectorMA(self->absmin, 0.5f, self->size, dust->s.origin);
	H2_StartEffect(dust, H2FX_DUST, false);
	dust->s.frame = H2_Clamp(count, 1, 32);
	dust->s.skinnum = H2_Clamp(self->size[0] / 8, 1, 255) |
		(H2_Clamp(self->size[1] / 8, 1, 255) << 8) | (H2_Clamp(self->size[2] / 8, 1, 255) << 16);
	dust->think = G_FreeEdict;
	dust->nextthink = level.time + 3;
	gi.positioned_sound(dust->s.origin, self, CHAN_VOICE, gi.soundindex("world/quakeshort.wav"), 1, ATTN_NORM, 0);
}

static void
H2_env_dust(edict_t *ent)
{
	if (!ent->model)
	{
		G_FreeEdict(ent);
		return;
	}

	ent->movetype = MOVETYPE_NONE;
	ent->solid = SOLID_NOT;
	ent->svflags |= SVF_NOCLIENT;
	gi.setmodel(ent, ent->model);
	gi.soundindex("world/quakeshort.wav");
	ent->use = H2_DustUse;
	gi.linkentity(ent);
}

/* ------------------------------------------------- sparks, lightning */

/* (a second use puts it out, and so does its time: "delay") */
void
H2_SparkerUse(edict_t *self, edict_t *other /* unused */, edict_t *activator /* unused */)
{
	if (!self)
	{
		return;
	}

	if (self->s.modelindex)
	{
		G_FreeEdict(self);
		return;
	}

	self->s.modelindex = H2FX_MODEL;

	if (self->delay > 0)
	{
		self->think = G_FreeEdict;
		self->nextthink = level.time + self->delay;
	}

	gi.linkentity(self);
}

/* FIREBALL (1) */
static void
H2_misc_fire_sparker(edict_t *ent)
{
	qboolean ball = (ent->spawnflags & 1) != 0;

	H2_StartEffect(ent, ball ? H2FX_FIRE : H2FX_SPARKS, true);
	ent->movetype = MOVETYPE_NOCLIP;
	ent->s.frame = 16;
	ent->s.skinnum = ball ? 1 : 0;
	ent->use = H2_SparkerUse;
}

void
H2_LightningUse(edict_t *self, edict_t *other /* unused */, edict_t *activator /* unused */)
{
	edict_t *end = NULL;
	int width;

	if (!self || (self->pain_debounce_time > level.time))
	{
		return;
	}

	width = (self->style > 0) ? H2_Clamp(self->style, 1, 16) : 6;
	self->pain_debounce_time = level.time + self->wait;

	while (self->target && ((end = G_Find(end, FOFS(targetname), self->target)) != NULL))
	{
		if (end->classname && !strcmp(end->classname, "info_notnull"))
		{
			H2_Bolt(self->s.origin, end->s.origin, self->count ? 0x90909090 : 0x5fad5fad, width,
					(self->delay > 0.3f) ? self->delay : 0.3f);
		}
	}

	gi.positioned_sound(self->s.origin, self, CHAN_AUTO, self->noise_index, 1, ATTN_NORM, 0);
	G_UseTargets(self, self);
}

/* MONSTER (1), NOT_PLAYER (2), TRIGGERED (4), ANY (8) */
void
H2_LightningTouch(edict_t *self, edict_t *other, cplane_t *plane /* unused */,
		csurface_t *surf /* unused */)
{
	if (!self || !other)
	{
		return;
	}

	if ((other->client && !(self->spawnflags & 2)) || (self->spawnflags & 8) ||
		((other->svflags & SVF_MONSTER) && (self->spawnflags & 1)))
	{
		H2_LightningUse(self, other, other);
	}
}

static void
H2_trigger_lightning(edict_t *ent)
{
	InitTrigger(ent);
	ent->noise_index = gi.soundindex("world/lightningloop.wav");

	if (!ent->wait)
	{
		ent->wait = 10;
	}

	/* (red, not blue) */
	ent->count = st.materialtype && (atoi(st.materialtype) == 1);
	ent->touch = H2_LightningTouch;
	ent->use = H2_LightningUse;

	if (ent->spawnflags & 4)
	{
		ent->solid = SOLID_NOT;
	}

	gi.linkentity(ent);
}

/* ------------------------------------------------------------ portals */

void
H2_PortalTouch(edict_t *self, edict_t *other, cplane_t *plane /* unused */,
		csurface_t *surf /* unused */)
{
	if (!self || !other || !other->client || (other->health <= 0) ||
		(self->touch_debounce_time > level.time))
	{
		return;
	}

	self->touch_debounce_time = level.time + 4;
	G_UseTargets(self, other);
}

void
H2_PortalClose(edict_t *self)
{
	if (self && self->s.modelindex)
	{
		H2_EffectUse(self, NULL, NULL);
	}
}

void
H2_PortalUse(edict_t *self, edict_t *other, edict_t *activator)
{
	if (!self || (self->pain_debounce_time > level.time))
	{
		return;
	}

	self->pain_debounce_time = level.time + 4;
	H2_EffectUse(self, other, activator);

	if (self->s.modelindex && (self->count > 0))
	{
		self->think = H2_PortalClose;
		self->nextthink = level.time + self->count;
	}
}

/* style: blue, red, green; count: how long it is open */
static void
H2_misc_magic_portal(edict_t *ent)
{
	qboolean off = (ent->spawnflags & FX_START_OFF) != 0;

	H2_StartEffect(ent, H2FX_PORTAL, off);
	VectorSet(ent->mins, -16, -16, -32);
	VectorSet(ent->maxs, 16, 16, 32);
	ent->s.skinnum = H2_Clamp(ent->style, 0, 2);
	ent->touch = H2_PortalTouch;
	ent->use = H2_PortalUse;
	ent->solid = off ? SOLID_NOT : SOLID_TRIGGER;

	if (!off && (ent->count > 0))
	{
		ent->think = H2_PortalClose;
		ent->nextthink = level.time + ent->count;
	}

	gi.linkentity(ent);
}

static void
H2_env_sun1(edict_t *ent)
{
	H2_StartEffect(ent, H2FX_SUN, false);
	ent->svflags |= SVF_EVERYWHERE;
}

/* ------------------------------------------------------ ambient sounds */

/*
 * What each style of a sound_ambient_ class is: one that goes on (*), or
 * several of which one is heard every so often.
 */
static const char *const h2_cloud_sounds[] = {
	"*cauldronbubble", "*windeerie", "*windnoisy", "*windsofthi", "*windsoftlow",
	"*windstrong1", "*windstrong2", "*windwhistle", NULL
};

static const char *const h2_mine_sounds[] = {
	"*mudpool", "rocks1 rocks4 rocks5", "*windeerie", "*windsoftlow", "*../objects/conveyor",
	"*../objects/bucketconveyor", "cavecreak1 cavecreak2 cavecreak3", NULL
};

static const char *const h2_hive_sounds[] = {
	"gong", "*windeerie", "*windnoisy", "*windsofthi", "*windsoftlow", "*windstrong1",
	"*windstrong2", "*windwhistle", NULL
};

static const char *const h2_andoria_sounds[] = {
	"*smallfountain", "*fountainloop", "*sewerflow", "*river", "windchimes", NULL
};

static const char *const h2_canyon_sounds[] = {
	"bird5", "bird8", "*hugewaterfall", "*mudpool", "*windeerie", "*windnoisy", "*windsofthi",
	"*windsoftlow", "*windstrong1", "*windstrong2", "*windwhistle", NULL
};

static const char *const h2_spring_sounds[] = {
	"*fireplace", "*waterlap", "gull1 gull2 gull3", "*ocean",
	"bird1 bird2 bird3 bird4 bird5 bird6 bird7 bird8 bird9 bird10",
	"cricket1 cricket2 cricket3", "frog frog2", "femcry1 femcry2 kidcry1 kidcry2",
	"insects1 insects2", "bubbles", "bell", "runaway1 runaway2 sewerrun",
	"moan1 moan2 scream1 scream2 coughing", "sewerdrop1 sewerdrop2 sewerdrop3",
	"waterdrop1 waterdrop2 waterdrop3", "soliddrop1 soliddrop2 soliddrop3",
	"*cauldronbubble", "*../objects/spit", NULL
};

static const struct
{
	const char *classname;
	const char *const *sounds;
} h2_ambient[] = {
	{ "sound_ambient_andoria", h2_andoria_sounds },
	{ "sound_ambient_cloudfortress", h2_cloud_sounds },
	{ "sound_ambient_hive", h2_hive_sounds },
	{ "sound_ambient_mine", h2_mine_sounds },
	{ "sound_ambient_silverspring", h2_spring_sounds },
	{ "sound_ambient_swampcanyon", h2_canyon_sounds },
	{ NULL, NULL }
};

#define AMBIENT_AROUND 1
#define AMBIENT_OFF 2

/* The sounds that ent's class and style come to: NULL if none. */
static const char *
H2_AmbientSounds(const edict_t *ent)
{
	int i, j;

	for (i = 0; h2_ambient[i].classname; i++)
	{
		if (strcmp(h2_ambient[i].classname, ent->classname))
		{
			continue;
		}

		for (j = 1; h2_ambient[i].sounds[j - 1]; j++)
		{
			if (j == ent->style)
			{
				return h2_ambient[i].sounds[j - 1];
			}
		}
	}

	return NULL;
}

/* One of them, "which" counted from none: its number, 0 if there are not
 * so many. */
static int
H2_AmbientSound(const char *sounds, int which)
{
	char name[MAX_QPATH];
	int n;

	while (which-- && sounds)
	{
		sounds = strchr(sounds, ' ');

		if (sounds)
		{
			sounds++;
		}
	}

	if (!sounds)
	{
		return 0;
	}

	n = (int)strcspn(sounds, " ");

	if (!strncmp(sounds, "../", 3))
	{
		Com_sprintf(name, sizeof(name), "%.*s.wav", n - 3, sounds + 3);
	}
	else
	{
		Com_sprintf(name, sizeof(name), "ambient/%.*s.wav", n, sounds);
	}

	return gi.soundindex(name);
}

void
H2_AmbientThink(edict_t *self)
{
	const char *sounds;
	float wait;

	if (!self || ((sounds = H2_AmbientSounds(self)) == NULL) || (self->count <= 0))
	{
		return;
	}

	gi.positioned_sound(self->s.origin, self, CHAN_AUTO,
			H2_AmbientSound(sounds, (randk() & 0x7fff) % self->count), self->volume,
			(self->spawnflags & AMBIENT_AROUND) ? ATTN_NONE : self->attenuation, 0);

	/* (as often as it is to be, and as much as half more or less) */
	wait = self->wait * (0.5f + random());
	self->nextthink = level.time + ((wait > FRAMETIME) ? wait : FRAMETIME);
}

void
H2_AmbientUse(edict_t *self, edict_t *other /* unused */, edict_t *activator /* unused */)
{
	if (self)
	{
		self->nextthink = self->nextthink ? 0 : level.time + FRAMETIME;
	}
}

static qboolean
H2_SpawnAmbient(edict_t *ent)
{
	const char *sounds;

	if (strncmp(ent->classname, "sound_ambient_", 14))
	{
		return false;
	}

	sounds = H2_AmbientSounds(ent);

	/* (one that says nothing of which) */
	if (!sounds)
	{
		G_FreeEdict(ent);
		return true;
	}

	if (ent->attenuation <= 0)
	{
		ent->attenuation = 1;
	}

	if ((ent->volume <= 0) || (ent->volume > 1))
	{
		ent->volume = 0.5f;
	}

	if (ent->wait < 1)
	{
		ent->wait = 10;
	}

	if (*sounds == '*')
	{
		/* (its frame is how loud it is, its skin how soon it fades:
		 * nowhere, if it is all around) */
		H2_StartEffect(ent, H2FX_SOUND, (ent->spawnflags & AMBIENT_OFF) != 0);
		ent->s.frame = H2_Clamp(ent->volume * 255, 1, 255);
		ent->noise_index = H2_AmbientSound(sounds + 1, 0);
		ent->s.sound = ent->s.modelindex ? ent->noise_index : 0;
		ent->use = H2_EffectUse;

		if (ent->spawnflags & AMBIENT_AROUND)
		{
			ent->svflags |= SVF_EVERYWHERE;
		}
		else
		{
			ent->s.skinnum = H2_Clamp(ent->attenuation * 64, 1, 255);
		}

		return true;
	}

	ent->svflags |= SVF_NOCLIENT;

	for (ent->count = 0; H2_AmbientSound(sounds, ent->count); ent->count++)
	{
	}

	ent->use = H2_AmbientUse;
	ent->think = H2_AmbientThink;

	if (!(ent->spawnflags & AMBIENT_OFF))
	{
		ent->nextthink = level.time + 1 + random() * ent->wait;
	}

	gi.linkentity(ent);
	return true;
}

/* ------------------------------------------------------------------- */

/*
 * Spawns ent if it is an effect or a sound: false if it is not.
 */
qboolean
H2_SpawnEffect(edict_t *ent)
{
	static const struct
	{
		const char *name;
		void (*spawn)(edict_t *ent);
	} effects[] = {
		{ "env_bubbler", H2_env_bubbler },
		{ "env_dust", H2_env_dust },
		{ "env_fire", H2_env_fire },
		{ "env_mist", H2_env_mist },
		{ "env_smoke", H2_env_smoke },
		{ "env_sun1", H2_env_sun1 },
		{ "env_water_drip", H2_env_water_drip },
		{ "env_water_fountain", H2_env_water_fountain },
		{ "env_waterfall_base", H2_env_waterfall_base },
		{ "flamethrower", H2_flamethrower },
		{ "misc_fire_sparker", H2_misc_fire_sparker },
		{ "misc_magic_portal", H2_misc_magic_portal },
		{ "trigger_lightning", H2_trigger_lightning }
	};
	int i;

	for (i = 0; i < (int)(sizeof(effects) / sizeof(effects[0])); i++)
	{
		if (!strcmp(effects[i].name, ent->classname))
		{
			effects[i].spawn(ent);
			return true;
		}
	}

	return H2_SpawnAmbient(ent);
}
