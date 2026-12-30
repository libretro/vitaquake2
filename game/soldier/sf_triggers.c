/*
 * This file is part of vitaQuakeII and is distributed under the terms of
 * the GNU General Public License, version 2 or later (see LICENSE).
 */

/* Soldier of Fortune: what a mission is made of - what there is to do, time
 * that runs out, gates that are wound up, and what else the levels have a
 * trigger or a point for. */

#include "../header/local.h"
#include "sf_effects.h"
#include "sf_models.h"

/* (the world's own: it has no other use for these) */
#define M_STATUS (g_edicts->count)
#define M_SINCE (g_edicts->timestamp)
#define M_ENDS (g_edicts->wait) /* a countdown: when, 0 there is none */

enum { STATUS_DONE = 1, STATUS_EXIT, STATUS_NEWS, STATUS_FAILED };

#define STARTS_OFF 1

void SP_func_door(edict_t *ent);

/* qcommon/files.c */
int FS_LoadFile(char *path, void **buffer);
void FS_FreeFile(void *buffer);

/* what a level's briefing says, for the screen of it: put together when the
 * level is loaded, saved game or not */
static char sf_briefing[900];

static void
SF_Status(int status)
{
	M_STATUS = status;
	M_SINCE = level.time;
}

/* ---------------------------------------------------------- the briefing */

/* a line of the file's, as wide as the screen has room for */
static void
SF_Brief(const char *file, const char *what, qboolean space)
{
	char ref[32];
	const char *at = file, *end;
	int n = (int)strlen(sf_briefing), wide = 0, gap = -1;

	Com_sprintf(ref, sizeof(ref), "REFERENCE %s", what);

	while ((at = strstr(at, ref)) != NULL)
	{
		at += strlen(ref);

		if (*at <= ' ')
		{
			break;
		}
	}

	at = at ? strstr(at, "TEXT_ENGLISH \"") : NULL;

	if (!at)
	{
		return;
	}

	at += 14;
	end = at + strcspn(at, "\"\r\n");

	if (n && (n < (int)sizeof(sf_briefing) - 1))
	{
		sf_briefing[n++] = '\n';
	}

	if (space && n && (n < (int)sizeof(sf_briefing) - 1))
	{
		sf_briefing[n++] = '\n';
	}

	for ( ; (at < end) && (n < (int)sizeof(sf_briefing) - 1); at++)
	{
		if (*at == ' ')
		{
			gap = n;
		}

		if ((byte)*at < ' ')
		{
			continue;
		}

		sf_briefing[n++] = (*at == '\\') ? '/' : *at;

		if ((++wide > 38) && (gap > 0))
		{
			sf_briefing[gap] = '\n';
			wide = n - gap - 1;
			gap = -1;
		}
	}

	sf_briefing[n] = 0;
}

void
SF_LoadBriefing(void)
{
	char path[MAX_QPATH], *file;
	byte *data = NULL;
	int length;

	sf_briefing[0] = 0;
	Com_sprintf(path, sizeof(path), "strip/menu_%s.sp", level.mapname);
	length = FS_LoadFile(path, (void **)&data);

	if (!data)
	{
		return;
	}

	file = gi.TagMalloc(length + 1, TAG_LEVEL);
	memcpy(file, data, length);
	file[length] = 0;
	FS_FreeFile(data);

	SF_Brief(file, "MISTITLE", false);
	SF_Brief(file, "INFO1", true);
	SF_Brief(file, "INFO2", true);
	SF_Brief(file, "OBJHEADER", true);
	SF_Brief(file, "OBJ1", false);
	SF_Brief(file, "OBJ2", false);
	SF_Brief(file, "OBJ3", false);
	SF_Brief(file, "OBJ4", false);
	gi.TagFree(file);
}

/* (what the base game's help computer is: a few lines to each word of it, as
 * many as one has room for) */
void
SF_HelpMessage(edict_t *ent)
{
	char string[1000], part[120];
	const char *at = sf_briefing[0] ? sf_briefing : level.level_name;
	int y = 4, lines, n, line;

	Q_strlcpy(string, "fade xv 0 ", sizeof(string));

	while (*at)
	{
		for (n = lines = 0; at[n]; n += line)
		{
			line = (int)strcspn(at + n, "\n");
			line += (at[n + line] == '\n') ? 1 : 0;

			if (n + line >= (int)sizeof(part))
			{
				break;
			}

			lines++;
		}

		if (!n)
		{
			break; /* (a name longer than any line) */
		}

		memcpy(part, at, n);
		part[n] = 0;
		at += n;
		Q_strlcat(string, va("yv %i cstring \"%s\" ", y, part), sizeof(string));
		y += lines * 8;
	}

	gi.WriteByte(svc_layout);
	gi.WriteString(string);
}

void
SF_MissionStats(edict_t *ent)
{
	short *stats = ent->client->ps.stats;

	/* (it is there and not there by turns, for five seconds) */
	stats[STAT_SF_NEWS] = ((M_STATUS == STATUS_NEWS) && (level.time < M_SINCE + 5) &&
			((level.framenum % 10) < 6)) ? 1 : 0;
	stats[STAT_SF_FAILED] = (M_STATUS == STATUS_FAILED) ? 1 : 0;
	stats[STAT_SF_COUNTDOWN] = (M_ENDS > level.time) ? (short)ceil(M_ENDS - level.time) : 0;
}

/* -------------------------------------------------------------- triggers */

/* there, or not there, as often as it is used */
void
SF_SwitchTrigger(edict_t *self, edict_t *other, edict_t *activator)
{
	self->solid = (self->solid == SOLID_NOT) ? SOLID_TRIGGER : SOLID_NOT;
	gi.linkentity(self);
}

void
SF_NewsTouch(edict_t *self, edict_t *other, cplane_t *plane, csurface_t *surf)
{
	if (other->client)
	{
		SF_Status(STATUS_NEWS);
		G_FreeEdict(self);
	}
}

/* (nobody who does not look for him yet sees him here) */
void
SF_SafeTouch(edict_t *self, edict_t *other, cplane_t *plane, csurface_t *surf)
{
	if (other->client)
	{
		other->timestamp = level.time + 2 * FRAMETIME;
	}
}

void
SF_DownTouch(edict_t *self, edict_t *other, cplane_t *plane, csurface_t *surf)
{
	other->velocity[2] = -200;
}

void
SF_MissionFailed(void)
{
	SF_Status(STATUS_FAILED);
}

/* Time runs: (2) anybody may start it, and stop it, (4) it is there again
 * after that. */
void
SF_CountThink(edict_t *self)
{
	edict_t *who = self->activator;

	self->nextthink = 0;
	M_ENDS = 0;

	if (!(self->spawnflags & 4))
	{
		SF_Status(STATUS_FAILED);
	}

	G_UseTargets(self, (who && who->inuse) ? who : self);

	if (!self->inuse)
	{
		return;
	}

	if (!(self->spawnflags & 4))
	{
		G_FreeEdict(self);
		return;
	}

	self->solid = SOLID_TRIGGER;
	gi.linkentity(self);
}

void
SF_CountUse(edict_t *self, edict_t *other, edict_t *activator)
{
	if (!(self->spawnflags & 2) && (!activator || !activator->client))
	{
		return;
	}

	if (!self->nextthink)
	{
		self->activator = (activator && activator->client) ? activator : &g_edicts[1];
		self->solid = SOLID_NOT;
		self->nextthink = level.time + self->count;
		M_ENDS = self->nextthink;
		gi.linkentity(self);
		return;
	}

	M_ENDS = 0;
	self->nextthink = 0;

	if (!(self->spawnflags & 4))
	{
		G_FreeEdict(self);
		return;
	}

	self->solid = SOLID_TRIGGER;
	gi.linkentity(self);
}

void
SF_CountTouch(edict_t *self, edict_t *other, cplane_t *plane, csurface_t *surf)
{
	SF_CountUse(self, other, other);
}

/* A wheel that is turned for as long as somebody stays at it: count, he has
 * begun to. */
void
SF_WheelUse(edict_t *self, edict_t *other, edict_t *activator)
{
	if (activator && activator->client)
	{
		self->count = 1;
		self->timestamp = level.time;
		self->nextthink = level.time + FRAMETIME;
	}
}

void
SF_WheelTouch(edict_t *self, edict_t *other, cplane_t *plane, csurface_t *surf)
{
	self->timestamp = level.time;
}

void
SF_WheelThink(edict_t *self)
{
	if (level.time - self->timestamp > 2.5f * FRAMETIME)
	{
		self->count = 0;
		return;
	}

	self->nextthink = level.time + FRAMETIME;
	G_UseTargets(self, self);
}

/* The gate that is on it goes up (speed) while it is turned, and comes down
 * (volume) when it is not. */
void
SF_GateUse(edict_t *self, edict_t *other, edict_t *activator)
{
	self->timestamp = level.time;
}

void
SF_GateBlocked(edict_t *self, edict_t *other)
{
	/* (it waits for him) */
	VectorClear(self->velocity);
}

void
SF_GateThink(edict_t *self)
{
	qboolean worked = (self->timestamp > 0) && (level.time - self->timestamp <= 2.5f * FRAMETIME);
	const float *to = worked ? self->pos2 : self->pos1;
	float speed = worked ? self->speed : self->volume, dist;
	edict_t *t = NULL;
	vec3_t v;

	self->nextthink = level.time + FRAMETIME;
	VectorSubtract(to, self->s.origin, v);
	dist = VectorNormalize(v);

	if (dist < 0.1f)
	{
		if (!VectorCompare(self->velocity, vec3_origin))
		{
			VectorClear(self->velocity);
			self->s.sound = 0;

			if (self->moveinfo.sound_end)
			{
				gi.sound(self, CHAN_NO_PHS_ADD + CHAN_VOICE, self->moveinfo.sound_end, 1, ATTN_STATIC, 0);
			}
		}

		return;
	}

	if (!self->s.sound && self->moveinfo.sound_start)
	{
		gi.sound(self, CHAN_NO_PHS_ADD + CHAN_VOICE, self->moveinfo.sound_start, 1, ATTN_STATIC, 0);
	}

	self->s.sound = self->moveinfo.sound_middle;
	VectorScale(v, (dist < speed * FRAMETIME) ? dist / FRAMETIME : speed, self->velocity);

	/* (what is on it turns with it) */
	while (self->target && ((t = G_Find(t, FOFS(targetname), self->target)) != NULL))
	{
		if (t->use && (t != self))
		{
			t->use(t, self, self);
		}
	}
}

static void
SF_func_door_portcullis(edict_t *ent)
{
	ent->speed = ent->speed ? ent->speed : 20;
	ent->volume = ent->volume ? ent->volume : 10;
	SP_func_door(ent);
	ent->use = SF_GateUse;
	ent->blocked = SF_GateBlocked;
	ent->think = SF_GateThink;
	ent->timestamp = 0;
}

/* ---------------------------------------------------------------- brushes */

/* func_trigger_brush: what it is for happens when it is broken; (1) it is
 * not seen, (2) it is whole till it is used */
void
SF_BrushDie(edict_t *self, edict_t *inflictor, edict_t *attacker, int damage,
		vec3_t point)
{
	self->takedamage = DAMAGE_NO;
	G_UseTargets(self, self);

	if (self->inuse)
	{
		G_FreeEdict(self);
	}
}

void
SF_BrushUse(edict_t *self, edict_t *other, edict_t *activator)
{
	self->takedamage = self->takedamage ? DAMAGE_NO : DAMAGE_YES;
}

/* func_pushkillbox: a train that comes, for one */
void
SF_KillTouch(edict_t *self, edict_t *other, cplane_t *plane, csurface_t *surf)
{
	vec3_t up = { 0, 0, 1 };
	float yaw = self->count * (M_PI / 180);

	if (!other->takedamage)
	{
		return;
	}

	T_Damage(other, self, self, up, other->s.origin, up, 100000, 0, DAMAGE_NO_KNOCKBACK, MOD_CRUSH);

	if (other->inuse)
	{
		VectorSet(other->velocity, (float)cos(yaw) * self->volume, (float)sin(yaw) * self->volume, 60);
		other->groundentity = NULL;
	}
}

/* ----------------------------------------------------------------- points */

/* func_ignite: who is near enough to it burns */
void
SF_IgniteUse(edict_t *self, edict_t *other, edict_t *activator)
{
	edict_t *who = NULL;
	trace_t tr;

	while ((who = findradius(who, self->s.origin, (float)self->health)) != NULL)
	{
		if ((who == self) || !who->takedamage)
		{
			continue;
		}

		tr = gi.trace(self->s.origin, NULL, NULL, who->s.origin, self, MASK_OPAQUE | CONTENTS_WINDOW);

		if ((tr.fraction == 1.0) || (tr.ent == who))
		{
			SF_Burn(who, self, "environ/quickfireburst", 4);
		}
	}
}

/* func_player_item: he has count more of something */
void
SF_GiveUse(edict_t *self, edict_t *other, edict_t *activator)
{
	static const char *what[] = {
		"item_equip_flashpack", "item_equip_c4", "item_equip_light_goggles",
		"item_equip_claymore", "item_equip_medkit", "item_equip_grenade"
	};
	edict_t *player = &g_edicts[1];
	gitem_t *item;

	item = ((self->health >= 1) && (self->health <= (int)(sizeof(what) / sizeof(what[0])))) ?
		FindItemByClassname((char *)what[self->health - 1]) : NULL;

	if (item && player->inuse && player->client)
	{
		player->client->pers.inventory[ITEM_INDEX(item)] += self->count;
		SF_SelectEquip(player->client, item);
	}
}

/* func_snipercam_zoom: how much of it is seen (-1: as ever) */
void
SF_ZoomUse(edict_t *self, edict_t *other, edict_t *activator)
{
	edict_t *player = &g_edicts[1];

	if (player->inuse && player->client)
	{
		SF_Zoom(player, self->wait);
	}
}

/* environ_chunk_spewer: count chunks of somebody, the way its target is */
void
SF_SpewUse(edict_t *self, edict_t *other, edict_t *activator)
{
	edict_t *to = G_PickTarget(self->target);
	vec3_t dir = { 0, 0, 1 };

	if (to)
	{
		VectorSubtract(to->s.origin, self->s.origin, dir);
		VectorNormalize(dir);
	}

	SF_Effect(SF_EffectIndex("gore/hugeburst2"), self->s.origin, dir, NULL);
	SF_Effect(SF_EffectIndex("gore/gibbody"), self->s.origin, dir, NULL);
	G_FreeEdict(self);
}

/* misc_siberia_roadflare: it burns, or not (4); (8) it is a blue one */
static void
SF_misc_siberia_roadflare(edict_t *ent)
{
	ent->classname = "environ_effect_continual";
	st.soundname = (ent->spawnflags & 8) ? "environ/roadflare_blue" : "environ/roadflare";
	ent->spawnflags = (ent->spawnflags & 4) ? 1 : 0;
	ent->noise_index = gi.soundindex("ambient/gen/firefx/flarelp.wav");
	SF_SpawnEffect(ent);
}

/* what is nothing here, and what is only where somebody looks for it */
static const char *sf_marks[] = { "func_Dekker_console", "func_Dekker_diehere", "_point_", NULL };

typedef struct
{
	const char *classname;
	void (*use)(edict_t *self, edict_t *other, edict_t *activator);
	void (*touch)(edict_t *self, edict_t *other, cplane_t *plane, csurface_t *surf);
	void (*think)(edict_t *self);
} sf_trigger_t;

/* (with a brush: they are touched; without: used) */
static const sf_trigger_t sf_triggers[] = {
	{ "trigger_objectives", SF_SwitchTrigger, SF_NewsTouch, NULL },
	{ "trigger_safezone", SF_SwitchTrigger, SF_SafeTouch, NULL },
	{ "trigger_movedown", NULL, SF_DownTouch, NULL },
	{ "trigger_countdown", SF_CountUse, SF_CountTouch, SF_CountThink },
	{ "trigger_keep_using", SF_WheelUse, SF_WheelTouch, SF_WheelThink },
	{ "func_ignite", SF_IgniteUse, NULL, NULL },
	{ "func_player_item", SF_GiveUse, NULL, NULL },
	{ "func_Dekker_split", SF_SplitUse, NULL, NULL },
	{ "func_snipercam_zoom", SF_ZoomUse, NULL, NULL },
	{ "environ_chunk_spewer", SF_SpewUse, NULL, NULL },
	{ NULL, NULL, NULL, NULL }
};

qboolean
SF_SpawnTrigger(edict_t *ent)
{
	const sf_trigger_t *t;
	const char **mark;

	for (mark = sf_marks; *mark; mark++)
	{
		if (!strncmp(ent->classname, *mark, strlen(*mark)))
		{
			ent->svflags |= SVF_NOCLIENT;
			return true;
		}
	}

	if (!strcmp(ent->classname, "func_door_portcullis"))
	{
		SF_func_door_portcullis(ent);
		return true;
	}

	if (!strcmp(ent->classname, "misc_siberia_roadflare"))
	{
		SF_misc_siberia_roadflare(ent);
		return true;
	}

	if (!strcmp(ent->classname, "func_trigger_brush") || !strcmp(ent->classname, "func_pushkillbox"))
	{
		ent->movetype = MOVETYPE_NONE;
		ent->solid = SOLID_BSP;
		gi.setmodel(ent, ent->model);

		if (!strcmp(ent->classname, "func_pushkillbox"))
		{
			ent->svflags |= SVF_NOCLIENT;
			ent->touch = SF_KillTouch;
		}
		else
		{
			ent->svflags |= (ent->spawnflags & 1) ? SVF_NOCLIENT : 0;
			ent->health = ent->health ? ent->health : 100;
			ent->takedamage = (ent->spawnflags & 2) ? DAMAGE_NO : DAMAGE_YES;
			ent->die = SF_BrushDie;
			ent->use = ent->targetname ? SF_BrushUse : NULL;
		}

		gi.linkentity(ent);
		return true;
	}

	for (t = sf_triggers; t->classname && strcmp(t->classname, ent->classname); t++)
	{
	}

	if (!t->classname)
	{
		return false;
	}

	if (t->use == SF_ZoomUse)
	{
		gi.soundindex("weapons/sniper/zoom.wav");
	}

	ent->movetype = MOVETYPE_NONE;
	ent->svflags |= SVF_NOCLIENT;
	ent->use = t->use;
	ent->touch = t->touch;
	ent->think = t->think;

	if (t->touch)
	{
		ent->solid = SOLID_TRIGGER;
		gi.setmodel(ent, ent->model);

		if ((ent->spawnflags & STARTS_OFF) && ((t->use == SF_SwitchTrigger) || (t->use == SF_CountUse)))
		{
			ent->solid = SOLID_NOT;
		}

		if (t->use == SF_CountUse)
		{
			ent->count = ent->count ? ent->count : 10;
		}
	}
	else if (t->use == SF_SpewUse)
	{
		SF_EffectIndex("gore/hugeburst2");
		SF_EffectIndex("gore/gibbody");
	}
	else if (t->use == SF_IgniteUse)
	{
		SF_EffectIndex("environ/quickfireburst");
	}

	gi.linkentity(ent);
	return true;
}
