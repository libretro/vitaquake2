/*
 * Heretic II in the base game's module: the levels' scripts, and the
 * cameras they and the levels' switches show things with.
 *
 * script_runner has a script (ds/...os): instructions of a byte, with
 * what they need after them, for a machine with a stack, numbered
 * variables and things to wait for. When it is used, it runs until it
 * waits - a time, or for things it set moving, turning or acting to be
 * done - or suspends itself until it is used again, or ends.
 *
 * What a script is at is held here, not with its entity, and saved after
 * the level's entities. Who acts in a scene - the character_* that are
 * there for nothing else, and monsters - does what a script tells it here
 * too, frame by frame (H2_Act...), and thinks nothing of its own.
 */

#include "../header/local.h"
#include "h2_actors.h"

extern void FS_FreeFile(void *buffer);
extern int FS_LoadFile(char *path, void **buffer);
extern void ED_ParseField(const char *key, const char *value, edict_t *ent);
extern void ED_CallSpawn(edict_t *ent);

#define SCRIPTS 32
#define SCRIPT_VARS 64
#define SCRIPT_STACK 32
#define SCRIPT_WAITS 16
#define SCRIPT_PARMS 5
#define SCRIPT_BUSY 96		/* what is moving, in the whole level */
#define ACT_IDLE 29
#define ACT_GIB 28
#define ACT_FREE 48		/* a monster is itself again */

#define SCRIPT_SPAN 4000	/* instructions at a time: more, and it goes on next frame */

enum { V_INT, V_FLOAT, V_VECTOR, V_ENTITY, V_STRING };

typedef struct
{
	int type;
	union
	{
		int i;			/* (an entity is its number, 0 for none) */
		float f;
		vec3_t v;
	} u;
} h2_var_t;

enum { AT_REST, AT_WORK, AT_TIME, AT_ALL, AT_ANY, AT_SUSPEND, AT_END };

typedef struct
{
	int entity;			/* whose it is, 0 for none */
	char name[MAX_QPATH];
	int state, position;
	float until;
	int waits[SCRIPT_WAITS], numwaits, clear;
	int activator, other;
	int numparms;		/* declared by now */
	char parms[SCRIPT_PARMS][MAX_QPATH];
	h2_var_t vars[SCRIPT_VARS];
} h2_script_t;

enum { BUSY_NONE, BUSY_MOVE, BUSY_TURN, BUSY_ACT, BUSY_HANG };

/* Something a script set going: where it is to be, and which variable of
 * which script hears of it (-1 for none). */
typedef struct
{
	int kind, entity, script, var;
	float speed, until;
	vec3_t end;
	/* (who acts: which act, whose frames they are, and how far it is) */
	int act, actor, at, times, over;
	float going;
} h2_busy_t;

enum { ACTOR_MONSTER = -1, ACTOR_NONE = -2 };

/* All of it is saved as it is: there is no pointer in it. */
static struct
{
	h2_script_t scripts[SCRIPTS];
	h2_busy_t busy[SCRIPT_BUSY];
	int camera;			/* the one that is seen through, 0 for none */
	int looks_at;
	int camera_for;		/* the only one who sees through it, 0 for all */
	float camera_until;	/* (0: until it is used again) */
	int cinematic;		/* the players are held where they are: by which script, and one more */
	int camera_by;		/* (and which the camera was used by) */
	float busy_time;	/* when a script was last at something */
	float scene_time;	/* when the scene began */
	int skip;			/* the scene is gone through at once */
} h2_play;

/* (the scripts' files, which are read again when a level is loaded) */
static byte *h2_code[SCRIPTS];
static int h2_size[SCRIPTS];

typedef struct
{
	h2_var_t value;
	const char *string;
	int var, field;		/* what it was read from, or -1 */
} h2_item_t;

typedef struct
{
	h2_script_t *script;
	const byte *code;
	int size, slot;
	h2_item_t stack[SCRIPT_STACK];
	int depth;
	qboolean wrong;		/* the script asks for what there is not */
	const char *fields[SCRIPT_VARS];
} h2_run_t;

void
H2_ClearScripts(void)
{
	memset(&h2_play, 0, sizeof(h2_play));
	memset(h2_code, 0, sizeof(h2_code));
	memset(h2_size, 0, sizeof(h2_size));
}

static edict_t *
H2_Entity(int number)
{
	if ((number <= 0) || (number >= globals.num_edicts) || !g_edicts[number].inuse)
	{
		return NULL;
	}

	return &g_edicts[number];
}

/* -------------------------------------------------------- reading it */

static int
H2_ReadByte(h2_run_t *run)
{
	if (run->script->position >= run->size)
	{
		run->wrong = true;
		return 0;
	}

	return run->code[run->script->position++];
}

static int
H2_ReadInt(h2_run_t *run)
{
	const byte *at = run->code + run->script->position;

	if (run->script->position > run->size - 4)
	{
		run->wrong = true;
		return 0;
	}

	run->script->position += 4;
	return (int)(at[0] | (at[1] << 8) | (at[2] << 16) | ((unsigned)at[3] << 24));
}

static float
H2_ReadFloat(h2_run_t *run)
{
	int bits = H2_ReadInt(run);
	float value;

	memcpy(&value, &bits, sizeof(value));
	return value;
}

static const char *
H2_ReadString(h2_run_t *run)
{
	const char *string = (const char *)run->code + run->script->position;

	while (H2_ReadByte(run))
	{
	}

	return run->wrong ? "" : string;
}

/* --------------------------------------------------------- the stack */

static void
H2_Push(h2_run_t *run, const h2_item_t *item)
{
	if (run->depth >= SCRIPT_STACK)
	{
		run->wrong = true;
		return;
	}

	run->stack[run->depth++] = *item;
}

static h2_item_t
H2_Pop(h2_run_t *run)
{
	h2_item_t none;

	if (run->depth > 0)
	{
		return run->stack[--run->depth];
	}

	run->wrong = true;
	memset(&none, 0, sizeof(none));
	none.var = none.field = -1;
	return none;
}

static float
H2_Float(const h2_item_t *item)
{
	return (item->value.type == V_FLOAT) ? item->value.u.f :
		(item->value.type == V_INT) ? (float)item->value.u.i : 0;
}

static int
H2_Int(const h2_item_t *item)
{
	return (item->value.type == V_FLOAT) ? (int)item->value.u.f :
		((item->value.type == V_INT) || (item->value.type == V_ENTITY)) ? item->value.u.i : 0;
}

static void
H2_Vector(const h2_item_t *item, vec3_t out)
{
	if (item->value.type == V_VECTOR)
	{
		VectorCopy(item->value.u.v, out);
	}
	else
	{
		out[0] = out[1] = out[2] = H2_Float(item);
	}
}

static edict_t *
H2_ItemEntity(const h2_item_t *item)
{
	return (item->value.type == V_ENTITY) ? H2_Entity(item->value.u.i) : NULL;
}

/* ------------------------------------------------------ what is done */

static void
H2_Signal(const h2_busy_t *busy)
{
	h2_var_t *var;

	if ((busy->script < 0) || (busy->script >= SCRIPTS) || (busy->var < 0) || (busy->var >= SCRIPT_VARS))
	{
		return;
	}

	var = &h2_play.scripts[busy->script].vars[busy->var];
	var->type = V_INT;
	var->u.i = 1;
}

/* (a place for something that is set going; what it replaces is not
 * heard of any more) */
static h2_busy_t *
H2_Busy(int kind, edict_t *ent)
{
	h2_busy_t *busy, *spare = NULL;
	int i, number = ent ? (int)(ent - g_edicts) : 0;

	for (i = 0, busy = h2_play.busy; i < SCRIPT_BUSY; i++, busy++)
	{
		if (number && (busy->kind == kind) && (busy->entity == number))
		{
			return busy;
		}

		if (!spare && (busy->kind == BUSY_NONE))
		{
			spare = busy;
		}
	}

	return spare;
}

/* (a monster thinks for itself again) */
static void
H2_ActFree(edict_t *ent)
{
	if (ent && !ent->think && !strncmp(ent->classname, "monster_", 8))
	{
		ent->think = monster_think;
		ent->nextthink = level.time + FRAMETIME;
	}
}

/* What hangs from something that turns (its owner) goes with the end of
 * it, or not any more. */
static void
H2_Hangs(edict_t *ent, qboolean on)
{
	h2_busy_t *busy = H2_Busy(BUSY_HANG, ent);

	if (busy && !ent->client)
	{
		busy->kind = on ? BUSY_HANG : BUSY_NONE;
		busy->entity = (int)(ent - g_edicts);
		busy->script = busy->var = -1;
	}
}

/* ------------------------------------------------------------ fields */

#define H2_HANGS 8

/* (the game's kinds of movement, by its own numbers; the last is to hang
 * from what turns: H2_Hang) */
static int
H2_MoveType(int type)
{
	static const int types[] = {
		MOVETYPE_NONE, MOVETYPE_NONE, MOVETYPE_NOCLIP, MOVETYPE_FLY, MOVETYPE_STEP,
		MOVETYPE_PUSH, MOVETYPE_STOP, MOVETYPE_FLYMISSILE, MOVETYPE_PUSH
	};

	return ((type >= 0) && (type < (int)(sizeof(types) / sizeof(types[0])))) ? types[type] : MOVETYPE_NONE;
}

typedef struct
{
	const char *name;
	int type;
	size_t offset;
} h2_field_t;

static const h2_field_t h2_fields[] = {
	{ "origin", V_VECTOR, FOFS(s.origin) },
	{ "angles", V_VECTOR, FOFS(s.angles) },
	{ "velocity", V_VECTOR, FOFS(velocity) },
	{ "angle_velocity", V_VECTOR, FOFS(avelocity) },
	{ "start_origin", V_VECTOR, FOFS(moveinfo.start_origin) },
	{ "start_angles", V_VECTOR, FOFS(moveinfo.start_angles) },
	{ "distance", V_FLOAT, FOFS(moveinfo.distance) },
	{ "wait", V_FLOAT, FOFS(wait) },
	{ "accel", V_FLOAT, FOFS(accel) },
	{ "yaw_speed", V_FLOAT, FOFS(yaw_speed) },
	{ "ideal_yaw", V_FLOAT, FOFS(ideal_yaw) },
	{ "state", V_INT, FOFS(moveinfo.state) },
	{ "movetype", V_INT, FOFS(movetype) },
	{ "solid", V_INT, FOFS(solid) },
	{ "modelindex", V_INT, FOFS(s.modelindex) },
	{ "skinnum", V_INT, FOFS(s.skinnum) },
	{ "count", V_INT, FOFS(count) },
	{ "takedamage", V_INT, FOFS(takedamage) },
	{ "owner", V_ENTITY, FOFS(owner) },
	{ NULL, 0, 0 }
};

static const h2_field_t *
H2_Field(const char *name)
{
	const h2_field_t *field;

	for (field = h2_fields; field->name; field++)
	{
		if (!strcmp(field->name, name))
		{
			return field;
		}
	}

	return NULL;
}

static void
H2_GetField(edict_t *ent, const char *name, h2_var_t *out)
{
	const h2_field_t *field = H2_Field(name);
	const byte *at;
	edict_t *owner;

	out->type = V_INT;
	out->u.i = 0;

	if (!strcmp(name, "p_origin"))
	{
		field = H2_Field("origin");
	}

	if (!ent || !field)
	{
		return;
	}

	at = (const byte *)ent + field->offset;
	out->type = field->type;

	switch (field->type)
	{
		case V_VECTOR:
			memcpy(out->u.v, at, sizeof(vec3_t));
			break;
		case V_FLOAT:
			memcpy(&out->u.f, at, sizeof(float));
			break;
		case V_ENTITY:
			memcpy(&owner, at, sizeof(owner));
			out->u.i = owner ? (int)(owner - g_edicts) : 0;
			break;
		default:
			memcpy(&out->u.i, at, sizeof(int));
			break;
	}
}

static void
H2_SetField(edict_t *ent, const char *name, const h2_item_t *value)
{
	const h2_field_t *field;
	byte *at;
	vec3_t v;
	float f;
	int i;
	edict_t *owner;

	/* (where a player is seen from goes where the player does) */
	field = H2_Field(strcmp(name, "p_origin") ? name : "origin");

	if (!ent || !field)
	{
		return;
	}

	at = (byte *)ent + field->offset;

	switch (field->type)
	{
		case V_VECTOR:
			H2_Vector(value, v);
			memcpy(at, v, sizeof(v));
			break;
		case V_FLOAT:
			f = H2_Float(value);
			memcpy(at, &f, sizeof(f));
			break;
		case V_ENTITY:
			owner = H2_ItemEntity(value);
			memcpy(at, &owner, sizeof(owner));
			break;
		default:
			i = H2_Int(value);

			if (field->offset == FOFS(movetype))
			{
				H2_Hangs(ent, i == H2_HANGS);
				i = H2_MoveType(i);
			}
			else if (field->offset == FOFS(solid))
			{
				/* (what has no model of the level's cannot be one's solid) */
				i = ((i < SOLID_NOT) || (i > SOLID_BSP) ||
					((i == SOLID_BSP) && !(ent->model && (ent->model[0] == '*')))) ? SOLID_NOT : i;
			}
			else if (field->offset == FOFS(s.modelindex))
			{
				i = ((i < 0) || (i >= MAX_MODELS)) ? 0 : i;
			}

			/* (a player is not made something else, but he may be out of
			 * the scene) */
			if (ent->client)
			{
				if (field->offset == FOFS(s.modelindex))
				{
					ent->svflags = i ? (ent->svflags & ~SVF_NOCLIENT) : (ent->svflags | SVF_NOCLIENT);
				}

				return;
			}

			memcpy(at, &i, sizeof(i));
			break;
	}

	gi.linkentity(ent);
}

/* ------------------------------------------------------- on the way */

/*
 * Where a hanging thing is to be when its owner has turned this frame:
 * "distance" below "start_origin" by the owner's own up, or (state 1) by
 * its left, and turned with it.
 */
static void
H2_Hang(edict_t *ent)
{
	vec3_t angles, right, up, to;
	float *axis = up;

	if (!ent->owner || !ent->owner->inuse)
	{
		return;
	}

	VectorMA(ent->owner->s.angles, FRAMETIME, ent->owner->avelocity, angles);
	VectorAdd(angles, ent->moveinfo.start_angles, angles);
	AngleVectors(angles, NULL, right, up);

	if (ent->moveinfo.state & 1)
	{
		axis = right;
		VectorSubtract(angles, ent->s.angles, ent->avelocity);
		VectorScale(ent->avelocity, 1 / FRAMETIME, ent->avelocity);
	}

	VectorMA(ent->moveinfo.start_origin, -ent->moveinfo.distance, axis, to);
	VectorSubtract(to, ent->s.origin, to);
	VectorScale(to, 1 / FRAMETIME, ent->velocity);
}

/* ------------------------------------------------------------ acting */

/* The frame of an act that comes after so many of it, or -1 past the
 * last ("0-22,25,30-28"). */
static int
H2_ActFrame(const char *frames, int at)
{
	int first, last, count;

	while (*frames)
	{
		first = last = atoi(frames);

		while ((*frames >= '0') && (*frames <= '9'))
		{
			frames++;
		}

		if (*frames == '-')
		{
			frames++;
			last = atoi(frames);

			while ((*frames >= '0') && (*frames <= '9'))
			{
				frames++;
			}
		}

		count = ((last > first) ? last - first : first - last) + 1;

		if (at < count)
		{
			return (last > first) ? first + at : first - at;
		}

		at -= count;

		if (*frames == ',')
		{
			frames++;
		}
		else if (*frames)
		{
			break;
		}
	}

	return -1;
}

/* What it is to do that act: false if it has none such. */
static qboolean
H2_FindAct(edict_t *ent, const h2_busy_t *busy, h2_act_t *out, char *frames, int size)
{
	const h2_act_t *act;
	int first, last;

	if (busy->actor == ACTOR_MONSTER)
	{
		if (!H2_MonsterAct(ent, busy->act, &first, &last, &out->step))
		{
			return false;
		}

		Com_sprintf(frames, size, "%i-%i", first, last);
		out->act = busy->act;
		out->frames = frames;
		out->flags = (out->step > 0) ? ACT_GOES : 0;
		return true;
	}

	if ((busy->actor < 0) || (busy->actor >= H2_ACTORS))
	{
		return false;
	}

	for (act = h2_actors[busy->actor].acts; act->frames; act++)
	{
		if (act->act == busy->act)
		{
			*out = *act;
			return true;
		}
	}

	return false;
}

/* (over what is on the floor and down again, as far as it can) */
static void
H2_ActStep(edict_t *ent, float distance)
{
	vec3_t from, to;
	trace_t tr;
	float yaw = ent->s.angles[YAW] * (float)(M_PI / 180);

	VectorCopy(ent->s.origin, from);
	from[2] += 18;
	VectorCopy(from, to);
	to[0] += (float)cos(yaw) * distance;
	to[1] += (float)sin(yaw) * distance;
	tr = gi.trace(from, ent->mins, ent->maxs, to, ent, MASK_SOLID);

	if (tr.startsolid)
	{
		/* (a scene is not held up by a wall it was set in) */
		ent->s.origin[0] = to[0];
		ent->s.origin[1] = to[1];
	}
	else
	{
		VectorCopy(tr.endpos, from);
		VectorCopy(from, to);
		to[2] -= 42;
		tr = gi.trace(from, ent->mins, ent->maxs, to, ent, MASK_SOLID);
		VectorCopy(tr.endpos, ent->s.origin);

		if (tr.fraction == 1)
		{
			ent->s.origin[2] += 24;
		}
	}

	gi.linkentity(ent);
}

static void
H2_ActShow(edict_t *ent, qboolean on)
{
	ent->s.modelindex = on ? ent->count : 0;
	ent->s.event = EV_PLAYER_TELEPORT;
}

/* A frame of an act. True while there is more of it, or it idles on. */
static qboolean
H2_RunAct(edict_t *ent, h2_busy_t *busy)
{
	h2_act_t act;
	char frames[32];
	int frame, turns;
	float step, turned;
	qboolean over = false, there = false;

	/* (killed, it falls as any does) */
	if ((busy->actor == ACTOR_MONSTER) && ((ent->health <= 0) || ent->deadflag))
	{
		H2_ActFree(ent);
		return false;
	}

	if (!H2_FindAct(ent, busy, &act, frames, sizeof(frames)))
	{
		/* (not one of its own: a moment, and as it was) */
		return (level.time < busy->until) && !h2_play.skip;
	}

	/* (what it did is over, and nothing else was asked of it) */
	if (busy->over && (busy->act != ACT_IDLE))
	{
		busy->act = ACT_IDLE;
		busy->at = 0;

		if (!H2_FindAct(ent, busy, &act, frames, sizeof(frames)))
		{
			return false;
		}
	}

	frame = H2_ActFrame(act.frames, busy->at);

	if (frame < 0)
	{
		busy->at = 0;
		frame = H2_ActFrame(act.frames, 0);
	}

	if ((busy->at == 0) && !busy->over)
	{
		if ((act.flags & ACT_COMES) && !ent->s.modelindex)
		{
			H2_ActShow(ent, true);
		}

		if (act.flags & ACT_BURSTS)
		{
			gi.WriteByte(svc_temp_entity);
			gi.WriteByte(TE_EXPLOSION1);
			gi.WritePosition(ent->s.origin);
			gi.multicast(ent->s.origin, MULTICAST_PHS);
		}
	}

	ent->s.frame = frame;
	busy->at++;

	/* (all of it at once, if the scene is not looked at) */
	for (turns = 0; turns < (h2_play.skip ? 200 : 1); turns++)
	{
		turned = anglemod(ent->ideal_yaw - ent->s.angles[YAW]);

		if (turned > 180)
		{
			turned -= 360;
		}

		step = (ent->yaw_speed > 0) ? ent->yaw_speed : 20;
		step = ((turned < step) && (turned > -step)) ? turned : (turned > 0) ? step : -step;
		ent->s.angles[YAW] = anglemod(ent->s.angles[YAW] + step);

		if ((busy->going == 0) || (act.step == 0))
		{
			continue;
		}

		step = (act.step < 0) ? -act.step : act.step;
		step = (step > (float)fabs(busy->going)) ? (float)fabs(busy->going) : step;
		step = (busy->going < 0) ? -step : step;
		H2_ActStep(ent, step);
		busy->going -= step;
		there = (busy->going == 0);
	}

	if (busy->over)
	{
		return true;
	}

	if (act.flags & ACT_GOES)
	{
		/* (there: at once. Turned only, or neither: when it is played) */
		over = (busy->going == 0) && (there || (H2_ActFrame(act.frames, busy->at) < 0)) &&
			(fabs(anglemod(ent->ideal_yaw - ent->s.angles[YAW])) < 0.1);
	}
	else if (H2_ActFrame(act.frames, busy->at) < 0)
	{
		over = (--busy->times <= 0);
	}

	if (over || h2_play.skip)
	{
		busy->over = true;
		H2_Signal(busy);
		busy->var = -1;

		if (act.flags & ACT_LEAVES)
		{
			H2_ActShow(ent, false);
		}

		return !(act.flags & ACT_STAYS);
	}

	return true;
}

/* Someone is told to act: how many times, how far to go and to turn. */
static h2_busy_t *
H2_Act(edict_t *ent, int act, int times, float going, float turning)
{
	h2_busy_t *busy = H2_Busy(BUSY_ACT, ent);
	int i;

	if (!busy)
	{
		return NULL;
	}

	/* (whoever waited for what it did before waits no more) */
	if (busy->kind != BUSY_NONE)
	{
		H2_Signal(busy);
	}

	memset(busy, 0, sizeof(*busy));
	busy->kind = BUSY_ACT;
	busy->entity = (int)(ent - g_edicts);
	busy->script = busy->var = -1;
	busy->act = act;
	busy->actor = ACTOR_NONE;
	busy->times = times;
	busy->going = going;
	busy->until = level.time + ((times < 1) ? 1 : (times > 30) ? 30 : times);

	if (!strncmp(ent->classname, "monster_", 8))
	{
		if (ent->health <= 0)
		{
			busy->kind = BUSY_NONE;
			return busy;
		}

		busy->actor = ACTOR_MONSTER;
		ent->think = NULL;
		ent->nextthink = 0;
	}

	for (i = 0; i < H2_ACTORS; i++)
	{
		if (!strcmp(ent->classname, h2_actors[i].classname))
		{
			busy->actor = i;
		}
	}

	if (busy->actor != ACTOR_NONE)
	{
		ent->ideal_yaw = anglemod(ent->s.angles[YAW] + turning);
	}

	return busy;
}

/* An actor of a scene: INVISIBLE (1), it is there when a script gives it
 * its model back (from "count"). */
qboolean
H2_SpawnActor(edict_t *ent)
{
	int i;
	vec3_t down;
	trace_t tr;

	for (i = 0; i < H2_ACTORS; i++)
	{
		if (!strcmp(ent->classname, h2_actors[i].classname))
		{
			break;
		}
	}

	if (i == H2_ACTORS)
	{
		return false;
	}

	VectorCopy(h2_actors[i].mins, ent->mins);
	VectorCopy(h2_actors[i].maxs, ent->maxs);
	ent->count = ent->s.modelindex = gi.modelindex((char *)h2_actors[i].model);
	ent->movetype = MOVETYPE_NONE;
	ent->solid = SOLID_BBOX;
	ent->yaw_speed = 20;
	ent->ideal_yaw = ent->s.angles[YAW];

	/* (on the floor under it, where there is one) */
	VectorCopy(ent->s.origin, down);
	down[2] -= 256;
	tr = gi.trace(ent->s.origin, ent->mins, ent->maxs, down, ent, MASK_SOLID);

	if (!tr.startsolid && (tr.fraction < 1))
	{
		VectorCopy(tr.endpos, ent->s.origin);
	}

	if (ent->spawnflags & 1)
	{
		ent->s.modelindex = 0;
		ent->solid = SOLID_NOT;
	}

	gi.linkentity(ent);
	H2_Act(ent, ACT_IDLE, 1, 0, 0);
	return true;
}

/* Every frame: each on its way, and those there said to be. */
static void
H2_RunBusy(void)
{
	h2_busy_t *busy, done;
	edict_t *ent;
	vec3_t way;
	float *now, *speed, left, step;
	int i;

	for (i = 0, busy = h2_play.busy; i < SCRIPT_BUSY; i++, busy++)
	{
		if ((busy->kind == BUSY_NONE) || ((busy->kind == BUSY_HANG) && H2_Entity(busy->entity)))
		{
			continue;
		}

		ent = H2_Entity(busy->entity);

		if (((busy->kind == BUSY_MOVE) || (busy->kind == BUSY_TURN)) && ent)
		{
			now = (busy->kind == BUSY_MOVE) ? ent->s.origin : ent->s.angles;
			speed = (busy->kind == BUSY_MOVE) ? ent->velocity : ent->avelocity;
			VectorSubtract(busy->end, now, way);
			left = VectorNormalize(way);

			/* (what pushes goes by eighths) */
			if ((left > 0.15f) && !h2_play.skip)
			{
				/* (no further than there is to go) */
				step = busy->speed * FRAMETIME;
				step = (step > left) ? left : step;
				VectorScale(way, step / FRAMETIME, speed);

				/* (in the way of something a while: it is let be) */
				if (level.time < busy->until)
				{
					continue;
				}
			}
			else
			{
				VectorCopy(busy->end, now);
			}

			VectorClear(speed);
			gi.linkentity(ent);
		}
		else if ((busy->kind == BUSY_ACT) && ent && H2_RunAct(ent, busy))
		{
			continue;
		}

		done = *busy;
		busy->kind = BUSY_NONE;
		H2_Signal(&done);
	}

	/* (after all that turns has been told how fast) */
	for (i = 0, busy = h2_play.busy; i < SCRIPT_BUSY; i++, busy++)
	{
		if (busy->kind == BUSY_HANG)
		{
			H2_Hang(H2_Entity(busy->entity));
		}
	}
}

/* ----------------------------------------------------------- cameras */

static void
H2_CameraOff(void)
{
	h2_play.camera = h2_play.looks_at = h2_play.camera_for = 0;
	h2_play.camera_until = 0;
}

/*
 * misc_remote_camera: the players see from it, at what it targets: for
 * "delay" seconds, or (SCRIPTED) until it is used again. One that has an
 * owner goes with it. One of a time is gone after it (unless NO_DELETE).
 */
void
H2_CameraUse(edict_t *self, edict_t *other /* unused */, edict_t *activator)
{
	edict_t *thing;
	int number;

	if (!self)
	{
		return;
	}

	number = (int)(self - g_edicts);

	if (h2_play.camera == number)
	{
		if (self->spawnflags & 2)
		{
			H2_CameraOff();
		}

		return;
	}

	h2_play.camera = number;
	h2_play.camera_by = (other && (other->use == H2_ScriptUse)) ? other->style + 1 : 0;
	h2_play.camera_for = ((self->spawnflags & 1) && activator && activator->client) ?
		(int)(activator - g_edicts) : 0;
	h2_play.busy_time = level.time;
	thing = self->target ? G_Find(NULL, FOFS(targetname), self->target) : NULL;
	h2_play.looks_at = thing ? (int)(thing - g_edicts) : 0;
	h2_play.camera_until = (self->spawnflags & 2) ? 0 : level.time + self->wait;
	self->owner = self->pathtarget ? G_Find(NULL, FOFS(targetname), self->pathtarget) : NULL;
}

void
H2_misc_remote_camera(edict_t *ent)
{
	ent->movetype = MOVETYPE_NONE;
	ent->solid = SOLID_NOT;
	ent->svflags |= SVF_NOCLIENT;
	ent->wait = (ent->delay > 0) ? ent->delay : 3;
	ent->delay = 0;
	ent->use = H2_CameraUse;
	gi.linkentity(ent);
}

/* Whether the players are not where they look from, or are held still. */
qboolean
H2_Held(edict_t *ent)
{
	return h2_active && !level.intermissiontime && (h2_play.cinematic || (h2_play.camera &&
		(!h2_play.camera_for || (h2_play.camera_for == (int)(ent - g_edicts)))));
}

/* What a script held, now that it is no more. */
static void
H2_LetGo(int slot)
{
	if (h2_play.cinematic == slot + 1)
	{
		h2_play.cinematic = h2_play.skip = 0;
	}

	if (h2_play.camera && (h2_play.camera_by == slot + 1))
	{
		H2_CameraOff();
	}
}

/* Whoever is not in the scene that is played waits. */
qboolean
H2_Waits(edict_t *ent)
{
	return h2_play.cinematic && (ent->svflags & SVF_MONSTER) && ent->think && (ent->health > 0);
}

/* A player who is held: he comes down to what is under him, and stands. */
void
H2_HoldPlayer(edict_t *ent)
{
	vec3_t down;
	trace_t tr;

	VectorClear(ent->velocity);

	if (ent->groundentity || ent->waterlevel || (ent->movetype != MOVETYPE_WALK))
	{
		return;
	}

	VectorCopy(ent->s.origin, down);
	down[2] -= 40;
	tr = gi.trace(ent->s.origin, ent->mins, ent->maxs, down, ent, MASK_PLAYERSOLID);

	if (tr.startsolid || tr.allsolid)
	{
		return;
	}

	VectorCopy(tr.endpos, ent->s.origin);

	if (tr.ent && (tr.fraction < 1))
	{
		ent->groundentity = tr.ent;
		ent->groundentity_linkcount = tr.ent->linkcount;
	}

	gi.linkentity(ent);
}

/* (a button pressed while a scene is played: it is seen through) */
void
H2_SkipScene(void)
{
	if (h2_play.cinematic && (level.time > h2_play.scene_time + 1))
	{
		h2_play.skip = 1;
	}
}

/* Called for each player last of all: what the camera sees. */
void
H2_CameraView(edict_t *ent)
{
	edict_t *camera = H2_Entity(h2_play.camera), *thing = H2_Entity(h2_play.looks_at);
	player_state_t *ps = &ent->client->ps;
	vec3_t at, way, angles;
	int i;

	if (!h2_play.cinematic && !h2_play.camera && (ent->movetype == MOVETYPE_WALK))
	{
		ent->svflags &= ~SVF_NOCLIENT;
	}

	ps->stats[STAT_H2_CAMERA] = 0;
	ps->pmove.pm_flags &= ~PMF_NO_PREDICTION;

	if (!camera || level.intermissiontime ||
		(h2_play.camera_for && (h2_play.camera_for != (int)(ent - g_edicts))))
	{
		return;
	}

	if (camera->owner && camera->owner->inuse)
	{
		VectorCopy(camera->owner->s.origin, camera->s.origin);
	}

	VectorCopy(camera->s.angles, angles);

	if (thing)
	{
		/* (a brush's middle: its origin is the level's) */
		if (thing->solid == SOLID_BSP)
		{
			VectorAdd(thing->absmin, thing->absmax, at);
			VectorScale(at, 0.5f, at);
		}
		else
		{
			VectorCopy(thing->s.origin, at);
		}

		VectorSubtract(at, camera->s.origin, way);

		if (VectorLength(way) > 1)
		{
			vectoangles(way, angles);
		}
	}

	for (i = 0; i < 3; i++)
	{
		ps->pmove.origin[i] = (short)(camera->s.origin[i] * 8);
		ps->pmove.velocity[i] = 0;
	}

	VectorClear(ps->viewoffset);
	VectorClear(ps->kick_angles);
	VectorCopy(angles, ps->viewangles);
	ps->pmove.pm_type = PM_FREEZE;
	ps->pmove.pm_flags |= PMF_NO_PREDICTION;
	ps->stats[STAT_H2_CAMERA] = 1;
}

/* -------------------------------------------------- the instructions */

enum
{
	OP_GLOBAL, OP_GLOBAL_SET, OP_LOCAL, OP_LOCAL_SET, OP_PARM, OP_PARM_SET, OP_FIELD,
	OP_ASSIGN, OP_ADD, OP_SUBTRACT, OP_MULTIPLY, OP_DIVIDE,
	OP_ADD_TO, OP_SUBTRACT_FROM, OP_MULTIPLY_BY, OP_DIVIDE_BY,
	OP_GOTO, OP_PUSH, OP_POP, OP_IF, OP_EXIT, OP_SUSPEND, OP_WAIT, OP_WAIT_ALL, OP_WAIT_ANY,
	OP_MOVE, OP_DEBUG, OP_USE, OP_ROTATE, OP_PRINT, OP_SOUND, OP_ENABLE, OP_DISABLE,
	OP_ANIMATE, OP_REMARK, OP_CACHE_SOUND, OP_COPY_PLAYER, OP_VIEW, OP_CACHE_SIZE
};

static void
H2_Sum(int op, const h2_item_t *a, const h2_item_t *b, h2_item_t *out)
{
	vec3_t x, y;
	float f, g;
	int i;

	memset(out, 0, sizeof(*out));
	out->var = out->field = -1;

	/* (0 is as good as anything to divide by nothing) */
#define SUM(p, q) ((op == OP_ADD) ? (p) + (q) : (op == OP_SUBTRACT) ? (p) - (q) : \
		(op == OP_MULTIPLY) ? (p) * (q) : (q) ? (p) / (q) : 0)

	if ((a->value.type == V_VECTOR) || (b->value.type == V_VECTOR))
	{
		H2_Vector(a, x);
		H2_Vector(b, y);
		out->value.type = V_VECTOR;

		for (i = 0; i < 3; i++)
		{
			out->value.u.v[i] = SUM(x[i], y[i]);
		}
	}
	else if ((a->value.type == V_FLOAT) || (b->value.type == V_FLOAT))
	{
		f = H2_Float(a);
		g = H2_Float(b);
		out->value.type = V_FLOAT;
		out->value.u.f = SUM(f, g);
	}
	else
	{
		/* (as its float: an int's own sum may be more than it holds) */
		f = (float)H2_Int(a);
		g = (float)H2_Int(b);
		f = SUM(f, g);
		out->value.type = V_INT;
		out->value.u.i = ((f > -2e9f) && (f < 2e9f)) ? (int)f : 0;
	}

#undef SUM
}

/* (what is left of a variable, or of a field of what one names) */
static void
H2_Assign(h2_run_t *run, const h2_item_t *to, const h2_item_t *value)
{
	h2_var_t *var;
	h2_item_t kept;
	const char *name;

	if ((to->var < 0) || (to->var >= SCRIPT_VARS))
	{
		run->wrong = true;
		return;
	}

	var = &run->script->vars[to->var];

	if (to->field >= 0)
	{
		name = (to->field < SCRIPT_VARS) ? run->fields[to->field] : NULL;

		if (!name)
		{
			run->wrong = true;
		}
		else if (var->type == V_ENTITY)
		{
			H2_SetField(H2_Entity(var->u.i), name, value);
		}
		else if ((var->type == V_VECTOR) && (name[0] >= 'x') && (name[0] <= 'z') && !name[1])
		{
			var->u.v[name[0] - 'x'] = H2_Float(value);
		}

		return;
	}

	/* (it stays of the kind it was declared) */
	kept = *value;

	switch (var->type)
	{
		case V_INT:
			var->u.i = H2_Int(&kept);
			break;
		case V_FLOAT:
			var->u.f = H2_Float(&kept);
			break;
		case V_VECTOR:
			H2_Vector(&kept, var->u.v);
			break;
		case V_ENTITY:
			var->u.i = (kept.value.type == V_ENTITY) ? kept.value.u.i : 0;
			break;
		default:
			break;
	}
}

static qboolean
H2_Compare(int how, const h2_item_t *a, const h2_item_t *b)
{
	float x, y;

	if ((a->value.type == V_ENTITY) || (b->value.type == V_ENTITY))
	{
		x = (float)H2_Int(a);
		y = (float)H2_Int(b);
	}
	else if ((a->value.type == V_VECTOR) && (b->value.type == V_VECTOR))
	{
		x = 0;
		y = VectorCompare((float *)a->value.u.v, (float *)b->value.u.v) ? 0 : 1;
	}
	else
	{
		x = H2_Float(a);
		y = H2_Float(b);
	}

	switch (how & 7)
	{
		case 0:
			return x == y;
		case 1:
			return x < y;
		case 2:
			return x <= y;
		case 3:
			return x > y;
		case 4:
			return x >= y;
		default:
			return x != y;
	}
}

/* (a function's name and its value, by the bytes after a push) */
static void
H2_Call(h2_run_t *run, h2_item_t *item)
{
	h2_item_t arg, value;
	edict_t *found = NULL;
	char text[64];
	int which = H2_ReadByte(run), count;

	item->value.type = V_ENTITY;

	switch (which)
	{
		case 0:		/* by targetname */
		case 3:		/* by scripttarget (H2_Spawn keeps it as combattarget, or map) */
			arg = H2_Pop(run);

			if (arg.string)
			{
				found = G_Find(NULL, (which == 0) ? FOFS(targetname) : FOFS(combattarget), (char *)arg.string);

				/* (a monster's combattarget is its own) */
				if (!found && (which == 3))
				{
					found = G_Find(NULL, FOFS(map), (char *)arg.string);
				}
			}

			break;

		case 1:
		case 2:
			arg = H2_Pop(run);
			item->value.type = V_FLOAT;
			item->value.u.f = (float)((which == 1) ? sin(H2_Float(&arg) * (M_PI / 180)) :
					cos(H2_Float(&arg) * (M_PI / 180)));
			return;

		case 4:		/* something new, of so many keys and values */
			count = H2_ReadByte(run);
			found = G_Spawn();
			memset(&st, 0, sizeof(st));

			while ((count-- > 0) && !run->wrong)
			{
				arg = H2_Pop(run);
				value = H2_Pop(run);

				if (!arg.string)
				{
					continue;
				}

				if (value.value.type == V_VECTOR)
				{
					Com_sprintf(text, sizeof(text), "%f %f %f", value.value.u.v[0],
							value.value.u.v[1], value.value.u.v[2]);
				}
				else if (value.string)
				{
					Q_strlcpy(text, value.string, sizeof(text));
				}
				else
				{
					Com_sprintf(text, sizeof(text), "%f", H2_Float(&value));
				}

				ED_ParseField(arg.string, text, found);
			}

			if (!found->classname)
			{
				G_FreeEdict(found);
				found = NULL;
				break;
			}

			ED_CallSpawn(found);
			break;

		case 5:
			found = H2_Entity(run->script->other);
			break;

		case 6:
			found = H2_Entity(run->script->activator);
			break;

		default:
			run->wrong = true;
			return;
	}

	item->value.u.i = (found && found->inuse) ? (int)(found - g_edicts) : 0;
}

static void
H2_DoPush(h2_run_t *run)
{
	h2_item_t item;
	const char *name;
	h2_var_t *var;
	int type = H2_ReadByte(run);

	memset(&item, 0, sizeof(item));
	item.var = item.field = -1;
	item.value.type = V_INT;

	switch (type)
	{
		case 0:
			item.value.u.i = H2_ReadInt(run);
			break;

		case 1:
			item.value.type = V_FLOAT;
			item.value.u.f = H2_ReadFloat(run);
			break;

		case 2:
			item.value.type = V_VECTOR;
			item.value.u.v[0] = H2_ReadFloat(run);
			item.value.u.v[1] = H2_ReadFloat(run);
			item.value.u.v[2] = H2_ReadFloat(run);
			break;

		case 3:
			item.value.type = V_ENTITY;
			item.value.u.i = H2_ReadInt(run);
			break;

		case 4:
			item.value.type = V_STRING;
			item.string = H2_ReadString(run);
			break;

		case 5:
		case 6:
			item.var = H2_ReadInt(run);

			if (type == 6)
			{
				item.field = H2_ReadInt(run);
			}

			if ((item.var < 0) || (item.var >= SCRIPT_VARS))
			{
				run->wrong = true;
				return;
			}

			var = &run->script->vars[item.var];
			item.value = *var;

			if (type == 6)
			{
				name = ((item.field >= 0) && (item.field < SCRIPT_VARS)) ? run->fields[item.field] : NULL;

				if (!name)
				{
					run->wrong = true;
					return;
				}

				if (var->type == V_ENTITY)
				{
					H2_GetField(H2_Entity(var->u.i), name, &item.value);
				}
				else if ((var->type == V_VECTOR) && (name[0] >= 'x') && (name[0] <= 'z') && !name[1])
				{
					item.value.type = V_FLOAT;
					item.value.u.f = var->u.v[name[0] - 'x'];
				}
			}

			break;

		case 7:
			H2_Call(run, &item);
			break;

		default:
			run->wrong = true;
			return;
	}

	H2_Push(run, &item);
}

/* A variable, or the name of a field: declared as it is come to. */
static void
H2_Declare(h2_run_t *run, int op)
{
	const char *name = H2_ReadString(run), *text;
	int type = H2_ReadByte(run);
	int index = H2_ReadInt(run);
	h2_var_t value;
	int i;

	if ((index < 0) || (index >= SCRIPT_VARS) || (type < V_INT) || (type > V_STRING))
	{
		run->wrong = true;
		return;
	}

	if (op == OP_FIELD)
	{
		run->fields[index] = name;
		return;
	}

	memset(&value, 0, sizeof(value));
	value.type = type;

	if ((op == OP_GLOBAL_SET) || (op == OP_LOCAL_SET) || (op == OP_PARM_SET))
	{
		if (type == V_VECTOR)
		{
			value.u.v[0] = H2_ReadFloat(run);
			value.u.v[1] = H2_ReadFloat(run);
			value.u.v[2] = H2_ReadFloat(run);
		}
		else if (type == V_FLOAT)
		{
			value.u.f = H2_ReadFloat(run);
		}
		else if (type == V_STRING)
		{
			H2_ReadString(run);
		}
		else
		{
			value.u.i = H2_ReadInt(run);
		}
	}

	/* (whatever they are called, the first is what the level gave its
	 * runner as parm1, and so on) */
	if ((op == OP_PARM) || (op == OP_PARM_SET))
	{
		i = run->script->numparms++;
		text = ((i >= 0) && (i < SCRIPT_PARMS)) ? run->script->parms[i] : "";

		if (text[0])
		{
			edict_t *found;

			switch (type)
			{
				case V_INT:
					value.u.i = atoi(text);
					break;
				case V_FLOAT:
					value.u.f = (float)atof(text);
					break;
				case V_VECTOR:
					sscanf(text, "%f %f %f", &value.u.v[0], &value.u.v[1], &value.u.v[2]);
					break;
				case V_ENTITY:
					found = G_Find(NULL, FOFS(targetname), (char *)text);
					value.u.i = found ? (int)(found - g_edicts) : 0;
					break;
				default:
					break;
			}
		}
	}

	run->script->vars[index] = value;
}

/* (who is in the way is hurt, and what is in the way and is nobody goes) */
void
H2_ScriptBlocked(edict_t *self, edict_t *other)
{
	if (!self || !other)
	{
		return;
	}

	T_Damage(other, self, self, vec3_origin, other->s.origin, vec3_origin,
			(other->client || (other->svflags & SVF_MONSTER)) ? (self->dmg ? self->dmg : 2) : 100000,
			1, 0, MOD_CRUSH);

	if (other->inuse && !other->client && !(other->svflags & SVF_MONSTER))
	{
		BecomeExplosion1(other);
	}
}

/* MOVE and ROTATE: of what, by how much (or to where), how fast or in how
 * long, and whom to tell. */
static void
H2_DoMove(h2_run_t *run, qboolean turn)
{
	h2_item_t signal, rate, time, amount, whose;
	h2_busy_t *busy;
	edict_t *ent;
	vec3_t v, way;
	float *now, length, speed;
	int flags = H2_ReadByte(run);

	memset(&signal, 0, sizeof(signal));
	signal.var = -1;
	memset(&rate, 0, sizeof(rate));
	memset(&time, 0, sizeof(time));

	if (flags & 4)
	{
		signal = H2_Pop(run);
	}

	if (flags & 2)
	{
		rate = H2_Pop(run);
	}

	if (flags & 1)
	{
		time = H2_Pop(run);
	}

	amount = H2_Pop(run);
	whose = H2_Pop(run);

	if (run->wrong)
	{
		return;
	}

	ent = H2_ItemEntity(&whose);

	if (ent && ent->client)
	{
		ent = NULL;
	}

	busy = H2_Busy(turn ? BUSY_TURN : BUSY_MOVE, ent);

	if (!busy)
	{
		/* (all there is room for is moving: what waits is not kept) */
		if ((signal.var >= 0) && (signal.var < SCRIPT_VARS))
		{
			run->script->vars[signal.var].u.i = 1;
		}

		return;
	}

	/* (what it was about is over, and whoever waits for that is told) */
	if (busy->kind != BUSY_NONE)
	{
		H2_Signal(busy);
	}

	busy->script = run->slot;
	busy->var = signal.var;

	/* (nobody there: it is done) */
	if (!ent)
	{
		busy->kind = BUSY_NONE;
		H2_Signal(busy);
		return;
	}

	now = turn ? ent->s.angles : ent->s.origin;
	H2_Vector(&amount, v);

	if (flags & 8)
	{
		VectorCopy(v, busy->end);
	}
	else
	{
		VectorAdd(now, v, busy->end);
	}

	VectorSubtract(busy->end, now, way);
	length = VectorLength(way);
	speed = (flags & 2) ? H2_Float(&rate) : 0;

	if ((speed <= 0) && (flags & 1) && (H2_Float(&time) > 0))
	{
		speed = length / H2_Float(&time);
	}

	speed = (speed < 1) ? 1 : speed;
	busy->kind = turn ? BUSY_TURN : BUSY_MOVE;
	busy->entity = (int)(ent - g_edicts);
	busy->speed = speed;
	/* (three times what it takes is long enough to be in the way of) */
	busy->until = level.time + 3 * length / speed + 1;

	if ((ent->movetype == MOVETYPE_NONE) || (ent->movetype == MOVETYPE_STOP))
	{
		ent->movetype = (ent->solid == SOLID_BSP) ? MOVETYPE_PUSH : MOVETYPE_NOCLIP;
	}

	/* (it is the script's now, whatever it was about: a door in
	 * somebody's way does not turn back) */
	if (ent->movetype == MOVETYPE_PUSH)
	{
		ent->nextthink = 0;
		ent->blocked = H2_ScriptBlocked;
	}
}

/* ANIMATE: who, which act, and (as its flags say) how many times it is
 * done, how far they turn and go, and whom to tell. */
static void
H2_DoAnimate(h2_run_t *run)
{
	h2_item_t signal, item, whose;
	h2_busy_t *busy = NULL;
	edict_t *ent;
	vec3_t v;
	int flags = H2_ReadByte(run), times = 0, act;
	float turning = 0, going = 0;

	memset(&signal, 0, sizeof(signal));
	signal.var = -1;

	if (flags & 16)
	{
		H2_Pop(run);
	}

	if (flags & 8)
	{
		signal = H2_Pop(run);
	}

	if (flags & 4)
	{
		item = H2_Pop(run);
		H2_Vector(&item, v);
		going = (float)(int)v[0];
	}

	if (flags & 2)
	{
		item = H2_Pop(run);
		H2_Vector(&item, v);
		turning = v[0];
	}

	if (flags & 1)
	{
		item = H2_Pop(run);
		times = H2_Int(&item);
	}

	item = H2_Pop(run);
	act = H2_Int(&item);
	whose = H2_Pop(run);

	if (run->wrong)
	{
		return;
	}

	ent = H2_ItemEntity(&whose);

	/* (a player does not act: another is there in his place) */
	if (ent && !ent->client)
	{
		if ((act == ACT_GIB) && !strncmp(ent->classname, "monster_", 8))
		{
			H2_ActFree(ent);
			T_Damage(ent, ent, ent, vec3_origin, ent->s.origin, vec3_origin,
					10000, 0, DAMAGE_NO_PROTECTION, MOD_UNKNOWN);
		}
		else
		{
			busy = H2_Act(ent, act, times, going, turning);
		}

		if (busy && (act == ACT_FREE))
		{
			busy->kind = BUSY_NONE;
			H2_ActFree(ent);
		}
	}

	if ((signal.var < 0) || (signal.var >= SCRIPT_VARS))
	{
		return;
	}

	if (busy && (busy->kind == BUSY_ACT))
	{
		busy->script = run->slot;
		busy->var = signal.var;
	}
	else
	{
		/* (nobody to do it: it is done) */
		run->script->vars[signal.var].type = V_INT;
		run->script->vars[signal.var].u.i = 1;
	}
}

static void
H2_DoSound(h2_run_t *run)
{
	h2_item_t name, item;
	edict_t *ent = NULL;
	float delay = 0, attenuation = ATTN_NORM, volume = 1;
	int channel = CHAN_VOICE, flags = H2_ReadByte(run);

	name = H2_Pop(run);

	if (flags & 16)
	{
		item = H2_Pop(run);
		delay = H2_Float(&item);
	}

	if (flags & 8)
	{
		item = H2_Pop(run);
		channel = H2_Int(&item) & 7;
	}

	if (flags & 4)
	{
		item = H2_Pop(run);
		attenuation = H2_Float(&item);
	}

	if (flags & 2)
	{
		item = H2_Pop(run);
		volume = H2_Float(&item);
	}

	if (flags & 1)
	{
		item = H2_Pop(run);
		ent = H2_ItemEntity(&item);
	}
	else
	{
		ent = H2_Entity(run->script->activator);
		attenuation = ATTN_NONE;
	}

	if (run->wrong || !ent || !name.string || h2_play.skip)
	{
		return;
	}

	volume = (volume < 0) ? 0 : (volume > 1) ? 1 : volume;
	attenuation = (attenuation < 0) ? 0 : (attenuation > 4) ? 4 : attenuation;
	delay = (delay < 0) ? 0 : (delay > 0.255f) ? 0.255f : delay;
	gi.sound(ent, channel, gi.soundindex((char *)name.string), volume, attenuation, delay);
}

/* A line of levelmsg.txt, to one player or all, and its voice. */
static void
H2_DoPrint(h2_run_t *run)
{
	h2_item_t text, whom;
	char line[1024], voice[MAX_QPATH];
	edict_t *ent, *only = NULL;
	int flags = H2_ReadByte(run), i;

	text = H2_Pop(run);
	voice[0] = 0;

	if (flags & 4)
	{
		H2_Pop(run);
	}

	if (flags & 1)
	{
		whom = H2_Pop(run);
		only = H2_ItemEntity(&whom);

		if (!only)
		{
			return;
		}
	}

	if (run->wrong || h2_play.skip)
	{
		return;
	}

	if (text.string)
	{
		Q_strlcpy(line, text.string, sizeof(line));
	}
	else if (!H2_TextLine("levelmsg.txt", H2_Int(&text), line, sizeof(line), voice, sizeof(voice)) && !voice[0])
	{
		return;
	}

	for (i = 1; i <= game.maxclients; i++)
	{
		ent = &g_edicts[i];

		if (!ent->inuse || !ent->client || (only && (ent != only)))
		{
			continue;
		}

		if (line[0])
		{
			gi.centerprintf(ent, "%s", line);
		}

		if (voice[0])
		{
			gi.sound(ent, CHAN_VOICE, gi.soundindex(voice), 1, ATTN_NONE, 0);
		}
	}
}

/* (what is waited for is the variables of the things that were set
 * going, each of them told when it is there) */
static void
H2_DoWait(h2_run_t *run, int state)
{
	h2_script_t *script = run->script;
	h2_item_t item;
	int count = H2_ReadByte(run);

	script->clear = count & 0x80;
	count &= 0x7f;
	script->numwaits = 0;

	while ((count-- > 0) && !run->wrong)
	{
		item = H2_Pop(run);

		if ((item.var < 0) || (item.var >= SCRIPT_VARS) || (script->numwaits >= SCRIPT_WAITS))
		{
			run->wrong = true;
			return;
		}

		script->waits[script->numwaits++] = item.var;
	}

	script->state = state;
}

static qboolean
H2_WaitOver(h2_script_t *script)
{
	int i, there = 0;

	if (script->state == AT_TIME)
	{
		return (level.time >= script->until) || h2_play.skip;
	}

	for (i = 0; i < script->numwaits; i++)
	{
		if (script->vars[script->waits[i]].u.i)
		{
			there++;
		}
	}

	if ((script->state == AT_ALL) ? (there < script->numwaits) : (there == 0))
	{
		return false;
	}

	for (i = 0; script->clear && (i < script->numwaits); i++)
	{
		script->vars[script->waits[i]].u.i = 0;
	}

	return true;
}

/*
 * The names of fields are declared before anything is done with them:
 * read anew each time the script goes on, up to where it is.
 */
static void
H2_ReadFields(h2_run_t *run)
{
	int position = run->script->position, op;

	run->script->position = 4;

	while (!run->wrong && (run->script->position < run->size))
	{
		op = run->code[run->script->position];

		if (op == OP_REMARK)
		{
			run->script->position++;
			H2_ReadString(run);
		}
		else if (op == OP_FIELD)
		{
			run->script->position++;
			H2_Declare(run, op);
		}
		else
		{
			break;
		}
	}

	run->script->position = position;
}

static void
H2_RunScript(int slot)
{
	h2_run_t run;
	h2_script_t *script = &h2_play.scripts[slot];
	h2_item_t a, b, c;
	edict_t *ent;
	int op, where, how, span;

	memset(&run, 0, sizeof(run));
	run.script = script;
	run.code = h2_code[slot];
	run.size = h2_size[slot];
	run.slot = slot;

	if (!run.code)
	{
		script->state = AT_END;
		return;
	}

	H2_ReadFields(&run);
	script->state = AT_WORK;

	for (span = 0; (script->state == AT_WORK) && !run.wrong && (span < SCRIPT_SPAN); span++)
	{
		/* (its end is an end) */
		if (script->position >= run.size)
		{
			script->state = AT_END;
			break;
		}

		op = H2_ReadByte(&run);

		switch (op)
		{
			case OP_GLOBAL:
			case OP_GLOBAL_SET:
			case OP_LOCAL:
			case OP_LOCAL_SET:
			case OP_PARM:
			case OP_PARM_SET:
			case OP_FIELD:
				H2_Declare(&run, op);
				break;

			case OP_ASSIGN:
				a = H2_Pop(&run);
				b = H2_Pop(&run);
				H2_Assign(&run, &a, &b);
				break;

			case OP_ADD:
			case OP_SUBTRACT:
			case OP_MULTIPLY:
			case OP_DIVIDE:
				b = H2_Pop(&run);
				a = H2_Pop(&run);
				H2_Sum(op, &a, &b, &c);
				H2_Push(&run, &c);
				break;

			case OP_ADD_TO:
			case OP_SUBTRACT_FROM:
			case OP_MULTIPLY_BY:
			case OP_DIVIDE_BY:
				a = H2_Pop(&run);
				b = H2_Pop(&run);
				H2_Sum(op - OP_ADD_TO + OP_ADD, &a, &b, &c);
				H2_Assign(&run, &a, &c);
				break;

			case OP_GOTO:
				where = H2_ReadInt(&run);

				if ((where < 4) || (where > run.size))
				{
					run.wrong = true;
				}
				else
				{
					script->position = where;
				}

				break;

			case OP_PUSH:
				H2_DoPush(&run);
				break;

			case OP_POP:
				H2_Pop(&run);
				break;

			case OP_IF:
				/* (to there unless it is so) */
				how = H2_ReadByte(&run);
				where = H2_ReadInt(&run);
				b = H2_Pop(&run);
				a = H2_Pop(&run);

				if ((where < 4) || (where > run.size))
				{
					run.wrong = true;
				}
				else if (!H2_Compare(how, &a, &b))
				{
					script->position = where;
				}

				break;

			case OP_EXIT:
				script->state = AT_END;
				break;

			case OP_SUSPEND:
				script->state = AT_SUSPEND;
				break;

			case OP_WAIT:
				a = H2_Pop(&run);
				script->until = level.time + H2_Float(&a);
				script->state = AT_TIME;
				break;

			case OP_WAIT_ALL:
				H2_DoWait(&run, AT_ALL);
				break;

			case OP_WAIT_ANY:
				H2_DoWait(&run, AT_ANY);
				break;

			case OP_MOVE:
				H2_DoMove(&run, false);
				break;

			case OP_ROTATE:
				H2_DoMove(&run, true);
				break;

			case OP_DEBUG:
				H2_ReadByte(&run);
				break;

			case OP_USE:
				a = H2_Pop(&run);
				ent = H2_ItemEntity(&a);

				if (ent && ent->use && !(ent->flags & FL_SUSPENDED))
				{
					edict_t *who = H2_Entity(script->activator);

					ent->use(ent, H2_Entity(script->entity), who ? who : ent);
				}

				break;

			case OP_PRINT:
				H2_DoPrint(&run);
				break;

			case OP_SOUND:
				H2_DoSound(&run);
				break;

			case OP_ENABLE:
			case OP_DISABLE:
				how = H2_ReadByte(&run);

				if (how == 0)
				{
					a = H2_Pop(&run);
					ent = H2_ItemEntity(&a);

					if (ent)
					{
						H2_Suspend(ent, op == OP_DISABLE);
					}
				}
				else if (how == 2)
				{
					h2_play.cinematic = (op == OP_ENABLE) ? slot + 1 : 0;
					h2_play.scene_time = level.time;
					h2_play.skip = 0;
				}

				break;

			case OP_ANIMATE:
				H2_DoAnimate(&run);
				break;

			case OP_REMARK:
				H2_ReadString(&run);
				break;

			case OP_CACHE_SOUND:
				a = H2_Pop(&run);

				if (a.string)
				{
					gi.soundindex((char *)a.string);
				}

				break;

			case OP_COPY_PLAYER:
				/* (another is there in his place until the scene is over) */
				b = H2_Pop(&run);
				a = H2_Pop(&run);
				ent = H2_ItemEntity(&a);

				if (ent && ent->client && H2_ItemEntity(&b))
				{
					ent->svflags |= SVF_NOCLIENT;
				}

				break;

			case OP_VIEW:
				b = H2_Pop(&run);
				a = H2_Pop(&run);
				ent = H2_ItemEntity(&a);

				if (ent && ent->client)
				{
					vec3_t angles;
					int i;

					H2_Vector(&b, angles);
					angles[ROLL] = 0;

					for (i = 0; i < 3; i++)
					{
						ent->client->ps.pmove.delta_angles[i] = ANGLE2SHORT(
								angles[i] - ent->client->resp.cmd_angles[i]);
					}

					VectorCopy(angles, ent->client->v_angle);
					VectorCopy(angles, ent->client->ps.viewangles);
				}

				break;

			case OP_CACHE_SIZE:
				H2_Pop(&run);
				break;

			default:
				run.wrong = true;
				break;
		}

		/* (it may have been the end of the script's own runner) */
		if (!script->entity)
		{
			return;
		}
	}

	if (run.wrong)
	{
		gi.dprintf("script %s: stopped at %i\n", script->name, script->position);
		script->state = AT_END;

		/* (what it held is let go) */
		H2_LetGo(slot);
	}
	else if (script->state == AT_WORK)
	{
		/* (long enough for one frame) */
		script->state = AT_TIME;
		script->until = level.time;
	}
}

/* Every frame, before the entities are run. */
void
H2_RunScripts(void)
{
	h2_script_t *script;
	int i;

	if (h2_play.camera && (!H2_Entity(h2_play.camera) ||
		(h2_play.camera_until && (level.time >= h2_play.camera_until))))
	{
		edict_t *camera = H2_Entity(h2_play.camera);

		if (camera && !(camera->spawnflags & 4))
		{
			G_FreeEdict(camera);
		}

		H2_CameraOff();
	}

	H2_RunBusy();

	for (i = 0, script = h2_play.scripts; i < SCRIPTS; i++, script++)
	{
		if (!script->entity)
		{
			continue;
		}

		/* (its runner was killed, and what it did with it) */
		if (!H2_Entity(script->entity) || (g_edicts[script->entity].use != H2_ScriptUse))
		{
			if ((script->state != AT_REST) && (script->state != AT_END))
			{
				H2_LetGo(i);
			}

			memset(script, 0, sizeof(*script));
			h2_code[i] = NULL;
			continue;
		}

		if ((script->state >= AT_TIME) && (script->state <= AT_ANY) && H2_WaitOver(script))
		{
			H2_RunScript(i);
		}

		if ((script->state != AT_REST) && (script->state != AT_SUSPEND) && (script->state != AT_END))
		{
			h2_play.busy_time = level.time;
		}
	}

	/* (nobody is held for ever by a scene that nothing goes on with) */
	if ((h2_play.camera || h2_play.cinematic) && !h2_play.camera_until &&
		(level.time > h2_play.busy_time + 20))
	{
		h2_play.cinematic = h2_play.skip = 0;
		H2_CameraOff();
	}
}

/* ------------------------------------------------------- the runners */

void
H2_ScriptUse(edict_t *self, edict_t *other, edict_t *activator)
{
	h2_script_t *script;

	if (!self || (self->style < 0) || (self->style >= SCRIPTS))
	{
		return;
	}

	script = &h2_play.scripts[self->style];

	if (script->entity != (int)(self - g_edicts))
	{
		return;
	}

	/* (at rest it begins, suspended it goes on; busy it is let be, and
	 * so it is when it has ended: what may be used again suspends itself) */
	if (script->state == AT_REST)
	{
		script->position = 4;
		script->numparms = 0;
		memset(script->vars, 0, sizeof(script->vars));
	}
	else if (script->state != AT_SUSPEND)
	{
		return;
	}

	script->activator = (activator && activator->inuse) ? (int)(activator - g_edicts) : 0;
	script->other = (other && other->inuse) ? (int)(other - g_edicts) : 0;

	/* (nobody's doing is the first player's) */
	if (!script->activator || !activator->client)
	{
		script->activator = 1;
	}

	H2_RunScript(self->style);
}

/* (the script's file, of the version there is: false if it is none) */
static qboolean
H2_LoadCode(int slot)
{
	char path[MAX_QPATH + 8];
	byte *data = NULL;
	int length;

	Com_sprintf(path, sizeof(path), "ds/%s.os", h2_play.scripts[slot].name);
	length = FS_LoadFile(path, (void **)&data);

	if (!data)
	{
		return false;
	}

	if ((length < 5) || (length > 0x10000) || (data[0] != 3) || data[1] || data[2] || data[3])
	{
		FS_FreeFile(data);
		return false;
	}

	h2_code[slot] = gi.TagMalloc(length, TAG_LEVEL);
	memcpy(h2_code[slot], data, length);
	h2_size[slot] = length;
	FS_FreeFile(data);
	return true;
}

/* (its sounds are asked for before it is run: a string ending in .wav
 * that a sound or cache instruction follows) */
static void
H2_ScriptSounds(int slot)
{
	const byte *code = h2_code[slot];
	int i, length, size = h2_size[slot];
	const char *name;

	for (i = 4; i < size - 2; i++)
	{
		if ((code[i] != OP_PUSH) || (code[i + 1] != 4))
		{
			continue;
		}

		name = (const char *)&code[i + 2];

		for (length = 0; (i + 2 + length < size) && name[length] && (length < MAX_QPATH); length++)
		{
		}

		if ((length > 4) && (length < MAX_QPATH) && (i + 3 + length < size) &&
			!name[length] && !strcmp(name + length - 4, ".wav") &&
			((code[i + 3 + length] == OP_SOUND) || (code[i + 3 + length] == OP_CACHE_SOUND)))
		{
			gi.soundindex((char *)name);
		}
	}
}

static qboolean
H2_NewScript(edict_t *ent, const char *name)
{
	h2_script_t *script;
	int slot, i;

	for (slot = 0; slot < SCRIPTS; slot++)
	{
		if (!h2_play.scripts[slot].entity)
		{
			break;
		}
	}

	if (slot == SCRIPTS)
	{
		gi.dprintf("script %s: more than %i in a level\n", name, SCRIPTS);
		return false;
	}

	script = &h2_play.scripts[slot];
	memset(script, 0, sizeof(*script));
	Q_strlcpy(script->name, name, sizeof(script->name));

	for (i = 0; script->name[i]; i++)
	{
		if (script->name[i] == '\\')
		{
			script->name[i] = '/';
		}
	}

	if (!H2_LoadCode(slot))
	{
		gi.dprintf("script %s: there is none\n", name);
		return false;
	}

	for (i = 0; i < SCRIPT_PARMS; i++)
	{
		if (st.parm[i])
		{
			Q_strlcpy(script->parms[i], st.parm[i], sizeof(script->parms[i]));
		}
	}

	script->entity = (int)(ent - g_edicts);
	ent->style = slot;
	ent->use = H2_ScriptUse;
	ent->movetype = MOVETYPE_NONE;
	ent->solid = SOLID_NOT;
	ent->svflags |= SVF_NOCLIENT;
	H2_ScriptSounds(slot);
	return true;
}

/* (a level's own script begins by itself) */
void
H2_ScriptBegin(edict_t *self)
{
	if (self)
	{
		H2_ScriptUse(self, self, H2_Entity(1));
	}
}

void
H2_script_runner(edict_t *ent)
{
	if (!st.script || !H2_NewScript(ent, st.script))
	{
		return;
	}

	/* (one that nothing uses is run as the level begins) */
	if (!ent->targetname)
	{
		ent->think = H2_ScriptBegin;
		ent->nextthink = level.time + 1;
	}
}

void
H2_LevelScript(const char *name)
{
	edict_t *ent = G_Spawn();

	ent->classname = "script_runner";

	if (!H2_NewScript(ent, name))
	{
		G_FreeEdict(ent);
		return;
	}

	ent->think = H2_ScriptBegin;
	ent->nextthink = level.time + 1;
}

/* ------------------------------------------------------------- saved */

int
H2_ScriptsSize(void)
{
	return (int)sizeof(h2_play);
}

const void *
H2_ScriptsState(void)
{
	return &h2_play;
}

/* What a saved level had: held to what there can be, for it is read from
 * a file, and with its scripts' files read again. */
void
H2_RestoreScripts(const void *state)
{
	h2_script_t *script;
	h2_busy_t *busy;
	int i, k;

	memset(h2_code, 0, sizeof(h2_code));
	memset(h2_size, 0, sizeof(h2_size));
	memcpy(&h2_play, state, sizeof(h2_play));

	for (i = 0, script = h2_play.scripts; i < SCRIPTS; i++, script++)
	{
		if (!script->entity)
		{
			continue;
		}

		script->name[MAX_QPATH - 1] = 0;

		for (k = 0; k < SCRIPT_PARMS; k++)
		{
			script->parms[k][MAX_QPATH - 1] = 0;
		}

		if ((script->entity < 0) || (script->entity >= game.maxentities) ||
			(script->numwaits < 0) || (script->numwaits > SCRIPT_WAITS) || (script->position < 4) ||
			!H2_LoadCode(i))
		{
			memset(script, 0, sizeof(*script));
			continue;
		}

		for (k = 0; k < script->numwaits; k++)
		{
			if ((script->waits[k] < 0) || (script->waits[k] >= SCRIPT_VARS))
			{
				script->waits[k] = 0;
			}
		}
	}

	for (i = 0, busy = h2_play.busy; i < SCRIPT_BUSY; i++, busy++)
	{
		if ((busy->kind < BUSY_NONE) || (busy->kind > BUSY_HANG) || (busy->at < 0))
		{
			busy->kind = BUSY_NONE;
		}
	}
}

/* What a frame changes (g_state.c) */
void
H2_VisitScripts(void (*visit)(void *, void *, int), void *ctx)
{
	visit(ctx, &h2_play, (int)sizeof(h2_play));
}
