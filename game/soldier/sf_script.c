/*
 * This file is part of vitaQuakeII and is distributed under the terms of
 * the GNU General Public License, version 2 or later (see LICENSE).
 */

/* Soldier of Fortune: the levels' scripts, the cameras they show things
 * with, and the lines that are read.
 *
 * script_runner has a script (ds/...os): instructions of a byte and what
 * they need, for a machine with a stack, numbered variables, and things to
 * wait for. The files are of the same make as Heretic II's (h2_script.c),
 * and mean other things from the middle on: what is subtracted from what,
 * who is meant by a function, conditions that are watched, movements that
 * come from a file, and people who are told what to do. */

#include "../header/local.h"
#include "sf_script.h"

extern void FS_FreeFile(void *buffer);
extern int FS_LoadFile(char *path, void **buffer);
extern void ED_ParseField(const char *key, const char *value, edict_t *ent);
extern void ED_CallSpawn(edict_t *ent);
void Use_Multi(edict_t *ent, edict_t *other, edict_t *activator);
void BeginIntermission(edict_t *targ);

#define SCRIPTS 72
#define SCRIPT_VARS 100
#define SCRIPT_STACK 32
#define SCRIPT_WAITS 16
#define SCRIPT_WATCHES 8
#define SCRIPT_GLOBALS 32
#define SCRIPT_BUSY 128
#define SCRIPT_SPAN 1000	/* (instructions at a time) */
#define PATHS 64			/* movements from files, in a level */
#define PACKAGES 12			/* files of lines */
#define ORDERS 192

enum { V_INT, V_FLOAT, V_VECTOR, V_ENTITY, V_STRING, V_SHARED };

typedef struct
{
	int type;
	union
	{
		int i; /* (an entity is its number, 0 for none; V_SHARED: which) */
		float f;
		vec3_t v;
	} u;
} sf_var_t;

enum { AT_REST, AT_WORK, AT_TIME, AT_ALL, AT_ANY, AT_END };

typedef struct
{
	int entity; /* whose it is, 0 for none */
	char name[MAX_QPATH];
	int state, position;
	float until;
	int waits[SCRIPT_WAITS], numwaits, clear;
	int watches[SCRIPT_WATCHES], numwatches;
	int activator, numparms;
	char parms[SF_PARMS][32];
	sf_var_t vars[SCRIPT_VARS];
} sf_script_t;

enum { BUSY_NONE, BUSY_MOVE, BUSY_TURN, BUSY_PATH };

typedef struct
{
	int kind, entity, script, var;
	int path, at;
	float speed, until;
	vec3_t end;
} sf_busy_t;

/* All of it is saved as it is: there is no pointer in it. */
static struct
{
	sf_script_t scripts[SCRIPTS];
	sf_busy_t busy[SCRIPT_BUSY];
	sf_order_t orders[ORDERS];
	int ordered;
	struct
	{
		char name[32];
		sf_var_t value;
	} globals[SCRIPT_GLOBALS];
	char paths[PATHS][40];
	char packages[PACKAGES][32];
	int camera, camera_for; /* (0: none; and 0: all) */
	int looks_at;
	float old_fov;
	int cinematic, skip;
	float scene_time, busy_time;
	vec3_t fade;
	float fade_alpha, fade_rate;
	float credit_until; /* a picture is up for who made it */
	float shake_until, shake;
	char nextmap[32];
	sf_ride_t rides[RIDES]; /* (later than the rest: saved games had none) */
	struct
	{
		int of[SF_COUNTS_FIRST];
		float since;
	} counts;
	float camera_time; /* (since when; new at the end, for saved games) */
	int lost, may_lose; /* (those who were not to die) */
	sf_flight_t flight;
	vec3_t zones[RIDES][RIDE_POINTS];
	int more[SF_COUNTS - SF_COUNTS_FIRST]; /* (more of counts.of) */
	sf_alarm_t alarm;
} sf_play;

/* (what is read from files, again when a level is loaded) */
static byte *sf_code[SCRIPTS];
static int sf_size[SCRIPTS];
static float *sf_path[PATHS];
static int sf_pathframes[PATHS];
static char *sf_package[PACKAGES];
static int sf_packageid[PACKAGES];

typedef struct
{
	sf_var_t value;
	const char *string;
	int var, field; /* what it was read from, or -1 */
} sf_value_t;

typedef struct
{
	sf_script_t *script;
	const byte *code;
	int size, slot;
	sf_value_t stack[SCRIPT_STACK];
	int depth;
	qboolean wrong;
	const char *fields[SCRIPT_VARS];
} sf_run_t;

int *
SF_Count(int of)
{
	return (of < SF_COUNTS_FIRST) ? &sf_play.counts.of[of] : &sf_play.more[of - SF_COUNTS_FIRST];
}

sf_alarm_t *
SF_AlarmState(void)
{
	return &sf_play.alarm;
}

float *
SF_CountedSince(void)
{
	return &sf_play.counts.since;
}

void
SF_ClearScripts(void)
{
	memset(&sf_play, 0, sizeof(sf_play));
	SF_KeepCounts();
	memset(sf_code, 0, sizeof(sf_code));
	memset(sf_size, 0, sizeof(sf_size));
	memset(sf_path, 0, sizeof(sf_path));
	memset(sf_pathframes, 0, sizeof(sf_pathframes));
	memset(sf_package, 0, sizeof(sf_package));
}

static edict_t *
SF_Entity(int number)
{
	return ((number > 0) && (number < globals.num_edicts) && g_edicts[number].inuse) ?
		&g_edicts[number] : NULL;
}

/* (times are of the game's own tenths) */
static float
SF_Tenth(float t)
{
	return (float)floor((t + 0.05f) * 10) * 0.1f;
}

/* ---------------------------------------------------------- vehicles */

static void SF_Signal(int slot, int var);

sf_ride_t *
SF_RideAt(int i)
{
	return ((i >= 0) && (i < RIDES)) ? &sf_play.rides[i] : NULL;
}

sf_ride_t *
SF_Ride(const edict_t *ent)
{
	int i, number = (int)(ent - g_edicts);

	for (i = 0; i < RIDES; i++)
	{
		if (number && (sf_play.rides[i].entity == number))
		{
			return &sf_play.rides[i];
		}
	}

	return NULL;
}

sf_ride_t *
SF_NewRide(edict_t *ent)
{
	int i;

	for (i = 0; i < RIDES; i++)
	{
		if (!sf_play.rides[i].entity)
		{
			memset(&sf_play.rides[i], 0, sizeof(sf_play.rides[i]));
			memset(sf_play.zones[i], 0, sizeof(sf_play.zones[i]));
			sf_play.rides[i].entity = (int)(ent - g_edicts);
			return &sf_play.rides[i];
		}
	}

	return NULL;
}

sf_flight_t *
SF_Flight(void)
{
	return &sf_play.flight;
}

float *
SF_RideZone(const sf_ride_t *ride, int point)
{
	return sf_play.zones[ride - sf_play.rides][point];
}

void
SF_ToldDone(const sf_told_t *told)
{
	SF_Signal(told->script, told->var);
}

/* (it does none of it any more, and nobody waits for that) */
void
SF_RideForget(sf_ride_t *ride)
{
	int i, n = ride->numtold;

	ride->numtold = ride->begun = 0;

	for (i = 0; i < n; i++)
	{
		SF_ToldDone(&ride->told[i]);
	}
}

/* ------------------------------------------------------------ orders */

sf_order_t *
SF_Orders(const edict_t *ent)
{
	sf_order_t *first = NULL;
	int i, number = (int)(ent - g_edicts);

	for (i = 0; i < ORDERS; i++)
	{
		if ((sf_play.orders[i].entity == number) &&
			(!first || (sf_play.orders[i].number < first->number)))
		{
			first = &sf_play.orders[i];
		}
	}

	return first;
}

void
SF_Forget(const edict_t *ent)
{
	int i, number = (int)(ent - g_edicts);

	for (i = 0; i < ORDERS; i++)
	{
		if (sf_play.orders[i].entity == number)
		{
			sf_play.orders[i].entity = 0;
		}
	}
}

/* (a variable by its number: of the script's own, or one that the level's
 * scripts share) */
static sf_var_t *
SF_Var(sf_script_t *script, int var)
{
	sf_var_t *v = ((var >= 0) && (var < SCRIPT_VARS)) ? &script->vars[var] : NULL;

	if (v && (v->type == V_SHARED))
	{
		v = ((v->u.i >= 0) && (v->u.i < SCRIPT_GLOBALS)) ? &sf_play.globals[v->u.i].value : NULL;
	}

	return v;
}

static void
SF_Signal(int slot, int var)
{
	sf_var_t *v;

	if ((slot < 0) || (slot >= SCRIPTS) || !sf_play.scripts[slot].entity)
	{
		return;
	}

	v = SF_Var(&sf_play.scripts[slot], var);

	if (v && (v->type == V_INT))
	{
		v->u.i++;
	}
}

void
SF_OrderDone(sf_order_t *order)
{
	order->entity = 0;
	SF_Signal(order->script, order->var);
}

/* (he cannot: who waits for it is not to wait for ever) */
void
SF_OrdersEnd(const edict_t *ent)
{
	sf_order_t *order;

	while ((order = SF_Orders(ent)) != NULL)
	{
		SF_OrderDone(order);
	}
}

/* Who shoots in a scene shoots for the look of it: somebody else in it, who
 * has something to do yet, is hurt only if he is whom it is meant for. */
qboolean
SF_Spared(const edict_t *targ, const edict_t *attacker)
{
	const sf_order_t *order;

	if (!sf_play.cinematic || (targ == attacker) || !(attacker->svflags & SVF_MONSTER) || !SF_Orders(targ))
	{
		return false;
	}

	order = SF_Orders(attacker);
	return !order || (order->target != (int)(targ - g_edicts));
}

qboolean
SF_InScene(void)
{
	return sf_play.cinematic != 0;
}

/* ------------------------------------------------------------- lines */

/* The line of a number of a file's (strip/...sp): what it says in English.
 * They are kept as they are in the file. */
qboolean
SF_Line(int id, char *out, int size)
{
	const char *at = NULL, *end;
	char word[32];
	int i, n = 0;

	for (i = 0; i < PACKAGES; i++)
	{
		if (sf_package[i] && (sf_packageid[i] == (id >> 8)))
		{
			at = sf_package[i];
			break;
		}
	}

	Com_sprintf(word, sizeof(word), "\nINDEX %d", id & 255);

	while (at && (at = strstr(at, word)) != NULL)
	{
		at += strlen(word);

		if (*at <= ' ')
		{
			break;
		}
	}

	at = at ? strstr(at, "TEXT_ENGLISH") : NULL;
	at = at ? strchr(at, '"') : NULL;

	if (!at)
	{
		return false;
	}

	at++;
	end = strchr(at, '\n');
	end = end ? end : at + strlen(at);

	while ((end > at) && (*end != '"'))
	{
		end--;
	}

	for ( ; (at < end) && (n < size - 1); at++)
	{
		if ((at[0] == '\\') && (at[1] == 'n'))
		{
			out[n++] = '\n';
			at++;
		}
		else if (!strncmp(at, "$P_", 3))
		{
			static const char *colors[] = { "RED", "GREEN", "YELLOW", "CYAN" };

			for (i = 0; (i < 4) && strncmp(at + 3, colors[i], strlen(colors[i])); i++)
			{
			}

			at += 2 + ((i < 4) ? strlen(colors[i]) : 0);
		}
		else if ((byte)*at >= ' ')
		{
			out[n++] = *at;
		}
	}

	out[n] = 0;
	return n > 0;
}

/* (what a thing of the level's says, for as long as the level is) */
char *
SF_Message(int id)
{
	char line[512];

	return SF_Line(id, line, sizeof(line)) ? G_CopyString(line) : NULL;
}

void
SF_Tell(edict_t *who, int id)
{
	char line[256];

	if (SF_Line(id, line, sizeof(line)))
	{
		gi.centerprintf(who, "%s", line);
	}
}

/* (one that has a number in it, as "%d") */
void
SF_TellNumber(edict_t *who, int id, int number)
{
	char line[256];
	char *at;

	if (SF_Line(id, line, sizeof(line)) && ((at = strstr(line, "%d")) != NULL))
	{
		*at = 0;
		gi.centerprintf(who, "%s%i%s", line, number, at + 2);
	}
}

/* Who is not to die: those a level is about, and who is with him or has
 * nothing to do with it. When it was too many of them - for every level says
 * how many, three if it does not - he has failed. */
void
SF_MayLose(int friends)
{
	sf_play.lost = 0;
	sf_play.may_lose = friends ? friends : 3;
}

void
SF_FriendLost(void)
{
	sf_play.lost++;
}

void
SF_AllLost(void)
{
	sf_play.may_lose = (sf_play.may_lose < 0) ? 1 : sf_play.may_lose;
	sf_play.lost = sf_play.may_lose;
}

/* A credit is no text but "x;y;hold;in;out;r;g;b;picture", x and y in
 * hundredths of the screen: it is put up as a layout is. */
static const char *
SF_CreditPicture(const char *line, float v[8])
{
	const char *at = line;
	char *end;
	int i;

	for (i = 0; i < 8; i++)
	{
		v[i] = (float)strtod(at, &end);

		if ((end == at) || (*end != ';'))
		{
			return NULL;
		}

		at = end + 1;
	}

	return at;
}

static void
SF_LoadPackage(int slot)
{
	char path[MAX_QPATH];
	byte *data = NULL;
	const char *id;
	int length;

	Com_sprintf(path, sizeof(path), "strip/%s.sp", sf_play.packages[slot]);
	length = FS_LoadFile(path, (void **)&data);

	if (!data)
	{
		return;
	}

	sf_package[slot] = gi.TagMalloc(length + 1, TAG_LEVEL);
	memcpy(sf_package[slot], data, length);
	sf_package[slot][length] = 0;
	FS_FreeFile(data);
	id = strstr(sf_package[slot], "\nID ");
	sf_packageid[slot] = id ? atoi(id + 4) : -1;

	/* (its pictures are loaded with the level) */
	for (id = sf_package[slot]; (id = strstr(id, "TEXT_ENGLISH \"")) != NULL; )
	{
		float v[8];
		const char *picture;

		id += 14;
		picture = SF_CreditPicture(id, v);

		if (picture)
		{
			Q_strlcpy(path, picture, sizeof(path));
			path[strcspn(path, "\"\r\n")] = 0;
			gi.imageindex(path);
		}
	}
}

static void
SF_AddPackage(const char *name)
{
	int i;

	for (i = 0; i < PACKAGES; i++)
	{
		if (!Q_stricmp(sf_play.packages[i], name))
		{
			return;
		}

		if (!sf_play.packages[i][0])
		{
			Q_strlcpy(sf_play.packages[i], name, sizeof(sf_play.packages[i]));
			SF_LoadPackage(i);
			return;
		}
	}
}

/* --------------------------------------------- movements from a file */

/* ds/roff: for every tenth of a second, how far and by how much */
static void
SF_LoadPath(int slot)
{
	char path[MAX_QPATH];
	byte *data = NULL;
	int length, count, i;
	float f;

	Com_sprintf(path, sizeof(path), "ds/roff/%s", sf_play.paths[slot]);
	length = FS_LoadFile(path, (void **)&data);

	if (!data)
	{
		gi.dprintf("Could not open .ROF file '%s'\n", sf_play.paths[slot]);
		return;
	}

	if ((length >= 12) && !memcmp(data, "ROFF", 4) && (data[4] == 1))
	{
		memcpy(&i, data + 8, 4);
		i = LittleLong(i);
		memcpy(&f, &i, 4);
		count = ((f > 0) && (f < 10000)) ? (int)f : 0;
		i = (length - 12) / 24;
		count = (count > i) ? i : count;

		if (count > 0)
		{
			sf_path[slot] = gi.TagMalloc(count * 24, TAG_LEVEL);

			for (i = 0; i < count * 6; i++)
			{
				int bits;

				memcpy(&bits, data + 12 + i * 4, 4);
				bits = LittleLong(bits);
				memcpy(&sf_path[slot][i], &bits, 4);
			}

			sf_pathframes[slot] = count;
		}
	}

	FS_FreeFile(data);
}

static int
SF_Path(const char *name)
{
	int i;

	for (i = 0; i < PATHS; i++)
	{
		if (!Q_stricmp(sf_play.paths[i], name))
		{
			return i;
		}

		if (!sf_play.paths[i][0])
		{
			Q_strlcpy(sf_play.paths[i], name, sizeof(sf_play.paths[i]));
			SF_LoadPath(i);
			return i;
		}
	}

	return -1;
}

/* -------------------------------------------------------- reading it */

static int
SF_ReadByte(sf_run_t *run)
{
	if (run->script->position >= run->size)
	{
		run->wrong = true;
		return 0;
	}

	return run->code[run->script->position++];
}

static int
SF_ReadInt(sf_run_t *run)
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
SF_ReadFloat(sf_run_t *run)
{
	int bits = SF_ReadInt(run);
	float value;

	memcpy(&value, &bits, sizeof(value));
	return value;
}

static const char *
SF_ReadString(sf_run_t *run)
{
	const char *string = (const char *)run->code + run->script->position;

	while (SF_ReadByte(run))
	{
	}

	return run->wrong ? "" : string;
}

static void
SF_Push(sf_run_t *run, const sf_value_t *value)
{
	if (run->depth >= SCRIPT_STACK)
	{
		run->wrong = true;
		return;
	}

	run->stack[run->depth++] = *value;
}

static sf_value_t
SF_Pop(sf_run_t *run)
{
	sf_value_t none;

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
SF_Float(const sf_value_t *value)
{
	return (value->value.type == V_FLOAT) ? value->value.u.f :
		(value->value.type == V_INT) ? (float)value->value.u.i : 0;
}

static int
SF_Int(const sf_value_t *value)
{
	return (value->value.type == V_FLOAT) ?
		((value->value.u.f > -2e9f) && (value->value.u.f < 2e9f) ? (int)value->value.u.f : 0) :
		((value->value.type == V_INT) || (value->value.type == V_ENTITY)) ? value->value.u.i : 0;
}

static void
SF_Vector(const sf_value_t *value, vec3_t out)
{
	if (value->value.type == V_VECTOR)
	{
		VectorCopy(value->value.u.v, out);
	}
	else
	{
		VectorClear(out);
	}
}

static edict_t *
SF_ValueEntity(const sf_value_t *value)
{
	return (value->value.type == V_ENTITY) ? SF_Entity(value->value.u.i) : NULL;
}

/* ------------------------------------------------------------ fields */

typedef struct
{
	const char *name;
	int type;
	size_t offset;
} sf_field_t;

static const sf_field_t sf_fields[] = {
	{ "origin", V_VECTOR, FOFS(s.origin) },
	{ "origin_x", V_FLOAT, FOFS(s.origin[0]) },
	{ "origin_y", V_FLOAT, FOFS(s.origin[1]) },
	{ "origin_z", V_FLOAT, FOFS(s.origin[2]) },
	{ "angles", V_VECTOR, FOFS(s.angles) },
	{ "velocity", V_VECTOR, FOFS(velocity) },
	{ "angle_velocity", V_VECTOR, FOFS(avelocity) },
	{ "start_origin", V_VECTOR, FOFS(moveinfo.start_origin) },
	{ "start_angles", V_VECTOR, FOFS(moveinfo.start_angles) },
	{ "distance", V_FLOAT, FOFS(moveinfo.distance) },
	{ "wait", V_FLOAT, FOFS(wait) },
	{ "yaw_speed", V_FLOAT, FOFS(yaw_speed) },
	{ "state", V_INT, FOFS(moveinfo.state) },
	{ "movetype", V_INT, FOFS(movetype) },
	{ "solid", V_INT, FOFS(solid) },
	{ "modelindex", V_INT, FOFS(s.modelindex) },
	{ "count", V_INT, FOFS(count) },
	{ "health", V_INT, FOFS(health) },
	{ "owner", V_ENTITY, FOFS(owner) },
	{ "team_chain", V_ENTITY, FOFS(teamchain) },
	{ NULL, 0, 0 }
};

static const sf_field_t *
SF_Field(const char *name)
{
	const sf_field_t *field;

	for (field = sf_fields; field->name && strcmp(field->name, name); field++)
	{
	}

	return field->name ? field : NULL;
}

static void
SF_GetField(edict_t *ent, const char *name, sf_var_t *out)
{
	const sf_field_t *field = SF_Field(name);
	const byte *at = (const byte *)ent;
	edict_t *other;

	memset(out, 0, sizeof(*out));
	out->type = field ? field->type : V_INT;

	if (!ent || !field)
	{
		return;
	}

	at += field->offset;

	switch (field->type)
	{
		case V_VECTOR:
			memcpy(out->u.v, at, sizeof(vec3_t));
			break;
		case V_ENTITY:
			memcpy(&other, at, sizeof(other));
			out->u.i = other ? (int)(other - g_edicts) : 0;
			break;
		default:
			memcpy(&out->u, at, sizeof(int));
			break;
	}
}

static void
SF_SetField(edict_t *ent, const char *name, const sf_value_t *value)
{
	const sf_field_t *field = SF_Field(name);
	byte *at = (byte *)ent;
	edict_t *other;
	vec3_t v;
	float f;
	int i;

	if (!ent || !field)
	{
		return;
	}

	at += field->offset;

	switch (field->type)
	{
		case V_VECTOR:
			SF_Vector(value, v);
			memcpy(at, v, sizeof(v));

			/* (where a player looks is not his model's) */
			if (ent->client && (field->offset == FOFS(s.angles)))
			{
				for (i = 0; i < 2; i++)
				{
					ent->client->ps.pmove.delta_angles[i] = ANGLE2SHORT(v[i] - ent->client->resp.cmd_angles[i]);
				}

				VectorCopy(v, ent->client->v_angle);
			}

			break;
		case V_FLOAT:
			f = SF_Float(value);
			memcpy(at, &f, sizeof(f));
			break;
		case V_ENTITY:

			if (field->offset != FOFS(teamchain))
			{
				other = SF_ValueEntity(value);
				memcpy(at, &other, sizeof(other));
			}

			break;
		default:
			i = SF_Int(value);

			if (field->offset == FOFS(health))
			{
				/* (who has none left dies of it) */
				if ((i <= 0) && ent->takedamage && (ent->health > 0) && (ent->client || (ent->svflags & SVF_MONSTER)))
				{
					T_Damage(ent, ent, ent, vec3_origin, ent->s.origin, vec3_origin,
							ent->health + 1 - i, 0, DAMAGE_NO_PROTECTION | DAMAGE_NO_ARMOR, MOD_TRIGGER_HURT);
				}
				else if (i > 0)
				{
					ent->health = ((ent->health <= 0) && ent->client) ? ent->health : i;
				}

				return;
			}

			if (ent->client || (ent->svflags & SVF_MONSTER))
			{
				return;
			}

			if (field->offset == FOFS(movetype))
			{
				i = (i == MOVETYPE_PUSH) ? MOVETYPE_PUSH : (i == MOVETYPE_NOCLIP) ? MOVETYPE_NOCLIP : MOVETYPE_NONE;
				i = ((i == MOVETYPE_PUSH) && (ent->solid != SOLID_BSP)) ? MOVETYPE_NOCLIP : i;
			}
			else if (field->offset == FOFS(solid))
			{
				i = ((i < SOLID_NOT) || (i > SOLID_BSP) ||
					((i == SOLID_BSP) && !(ent->model && (ent->model[0] == '*')))) ? SOLID_NOT : i;
			}
			else if (field->offset == FOFS(s.modelindex))
			{
				i = ((i < 0) || (i >= MAX_MODELS)) ? 0 : i;
			}

			memcpy(at, &i, sizeof(i));
			break;
	}

	gi.linkentity(ent);
}

/* ------------------------------------------------------- on the way */

static sf_busy_t *
SF_Busy(int kind, const edict_t *ent)
{
	sf_busy_t *busy, *spare = NULL;
	int i, number = (int)(ent - g_edicts);

	for (i = 0, busy = sf_play.busy; i < SCRIPT_BUSY; i++, busy++)
	{
		if ((kind != BUSY_PATH) && (busy->kind == kind) && (busy->entity == number))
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

/* (false: it is there) */
static qboolean
SF_OnTheWay(sf_busy_t *busy, edict_t *ent)
{
	vec3_t way;
	float *now, *speed, left, step;
	const float *frame;
	int i;

	if (busy->kind == BUSY_PATH)
	{
		if ((busy->path < 0) || (busy->path >= PATHS) || !sf_path[busy->path])
		{
			return false;
		}

		do
		{
			if (busy->at >= sf_pathframes[busy->path])
			{
				return false;
			}

			frame = sf_path[busy->path] + busy->at * 6;
			busy->at++;

			for (i = 0; i < 3; i++)
			{
				ent->s.origin[i] += frame[i];
				ent->s.angles[i] += frame[i + 3];
			}
		}
		while (sf_play.skip);

		gi.linkentity(ent);
		return true;
	}

	now = (busy->kind == BUSY_MOVE) ? ent->s.origin : ent->s.angles;
	speed = (busy->kind == BUSY_MOVE) ? ent->velocity : ent->avelocity;
	VectorSubtract(busy->end, now, way);
	left = VectorNormalize(way);

	/* (what pushes goes by eighths) */
	if ((left > 0.15f) && !sf_play.skip && (level.time < busy->until))
	{
		step = busy->speed * FRAMETIME;
		step = (step > left) ? left : step;

		if (ent->movetype == MOVETYPE_PUSH)
		{
			VectorScale(way, step / FRAMETIME, speed);
		}
		else
		{
			VectorMA(now, step, way, now);
			gi.linkentity(ent);
		}

		return true;
	}

	VectorCopy(busy->end, now);
	VectorClear(speed);
	gi.linkentity(ent);
	return false;
}

static void
SF_RunBusy(void)
{
	sf_busy_t *busy;
	edict_t *ent;
	int i;

	for (i = 0, busy = sf_play.busy; i < SCRIPT_BUSY; i++, busy++)
	{
		if (busy->kind == BUSY_NONE)
		{
			continue;
		}

		ent = SF_Entity(busy->entity);

		if (ent && SF_OnTheWay(busy, ent))
		{
			continue;
		}

		busy->kind = BUSY_NONE;
		SF_Signal(busy->script, busy->var);
	}
}

/* ----------------------------------------------------------- cameras */

/* (its volume: what is seen through) */
#define CAMERA_MONITOR 4
#define CAMERA_SCOPE 16

static void
SF_CameraOff(void)
{
	edict_t *camera = SF_Entity(sf_play.camera);
	int i;

	sf_play.camera = sf_play.looks_at = 0;

	for (i = 1; i <= game.maxclients; i++)
	{
		if (sf_play.old_fov && g_edicts[i].inuse && g_edicts[i].client)
		{
			g_edicts[i].client->ps.fov = sf_play.old_fov;
		}
	}

	sf_play.old_fov = 0;

	/* (unless it is to be there again, it is not) */
	if (camera && !(camera->spawnflags & 4))
	{
		G_FreeEdict(camera);
	}
}

/* func_remote_camera: the players, or who set it off, see from it, at what
 * it targets, until it is used again or another one is. */
void
SF_CameraUse(edict_t *self, edict_t *other, edict_t *activator)
{
	edict_t *thing;
	int number = (int)(self - g_edicts);

	if (sf_play.camera)
	{
		qboolean mine = sf_play.camera == number;

		SF_CameraOff();

		if (mine)
		{
			return;
		}
	}

	sf_play.camera = number;
	sf_play.camera_for = ((self->spawnflags & 1) && activator && activator->client) ?
		(int)(activator - g_edicts) : 0;
	sf_play.busy_time = sf_play.camera_time = level.time;
	thing = self->target ? G_Find(NULL, FOFS(targetname), self->target) : NULL;
	sf_play.looks_at = thing ? (int)(thing - g_edicts) : 0;

	/* (he does not look through his own scope then) */
	if (g_edicts[1].inuse && g_edicts[1].client && (g_edicts[1].health > 0))
	{
		SF_Unzoom(g_edicts[1].client);
	}

	if (self->style || (self->volume == CAMERA_SCOPE))
	{
		sf_play.old_fov = g_edicts[1].client->ps.fov;
	}
}

qboolean
SF_Held(const edict_t *ent)
{
	return sof_active && !level.intermissiontime && (sf_play.cinematic || (sf_play.camera &&
		(!sf_play.camera_for || (sf_play.camera_for == (int)(ent - g_edicts)))));
}

/* (a button pressed: a scene is seen through at once, a camera is left) */
void
SF_SkipScene(void)
{
	if (sf_play.cinematic)
	{
		sf_play.skip = sf_play.skip || (level.time > sf_play.scene_time + 1);
	}
	else if (sf_play.camera && (level.time > sf_play.camera_time + 0.3f))
	{
		SF_CameraOff();
	}
}

/* He is hurt: he does not look at a monitor any longer. False: it is a
 * scene he looks at, and nothing hurts him. */
qboolean
SF_LooksUp(void)
{
	edict_t *camera = SF_Entity(sf_play.camera);

	if (sf_play.cinematic || !camera || (camera->volume != CAMERA_MONITOR))
	{
		return false;
	}

	SF_CameraOff();
	return true;
}

/* Called for each player last of all: what a camera sees, and what is over
 * the view. */
void
SF_View(edict_t *ent)
{
	edict_t *camera = SF_Entity(sf_play.camera), *thing = SF_Entity(sf_play.looks_at);
	player_state_t *ps = &ent->client->ps;
	vec3_t at, way, angles;
	float a;
	int i;

	SF_SoundsFrame(ent);
	SF_GogglesFrame(ent);

	if ((sf_play.may_lose > 0) && (sf_play.lost >= sf_play.may_lose) && !deathmatch->value &&
		!level.intermissiontime && !sf_play.cinematic && (ent->health > 0))
	{
		SF_MissionFailed();
		T_Damage(ent, ent, ent, vec3_origin, ent->s.origin, vec3_origin, 100000, 0, DAMAGE_NO_PROTECTION, MOD_TRIGGER_HURT);
	}
	ps->stats[STAT_H2_CAMERA] = 0;
	ps->pmove.pm_flags &= ~PMF_NO_PREDICTION;

	if (sf_play.fade_rate && (sf_play.fade_alpha > 0))
	{
		/* (over whatever is there) */
		a = sf_play.fade_alpha > 1 ? 1 : sf_play.fade_alpha;

		for (i = 0; i < 3; i++)
		{
			ps->blend[i] = ps->blend[i] * (1 - a) + sf_play.fade[i] * a;
		}

		ps->blend[3] = ps->blend[3] * (1 - a) + a;
	}

	if (level.time < sf_play.credit_until)
	{
		ps->stats[STAT_LAYOUTS] |= 1;
	}

	/* (nobody sees himself, but in a scene there is a camera) */
	ent->s.modelindex = camera ? 0 : 255;
	SF_Body(ent);

	if (level.time < sf_play.shake_until)
	{
		for (i = 0; i < 3; i++)
		{
			ps->kick_angles[i] += crandom() * sf_play.shake;
		}
	}

	if (!camera || level.intermissiontime ||
		(sf_play.camera_for && (sf_play.camera_for != (int)(ent - g_edicts))))
	{
		/* (in a scene without one, only what is held is not seen) */
		ps->stats[STAT_H2_CAMERA] = 0;
		return;
	}

	VectorCopy(camera->s.angles, angles);
	VectorCopy(camera->s.origin, at);

	if (thing && !strncmp(thing->classname, "misc_generic_security_camera", 28))
	{
		VectorCopy(thing->s.angles, angles);
		VectorCopy(thing->s.origin, at);
	}
	else if (thing && !(camera->spawnflags & 8))
	{
		VectorSubtract(thing->s.origin, camera->s.origin, way);

		if (thing->solid == SOLID_BSP)
		{
			VectorAdd(thing->absmin, thing->absmax, way);
			VectorScale(way, 0.5f, way);
			VectorSubtract(way, camera->s.origin, way);
		}

		if (VectorLength(way) > 1)
		{
			vectoangles(way, angles);
			VectorCopy(angles, camera->s.angles);
		}
	}

	for (i = 0; i < 3; i++)
	{
		ps->pmove.origin[i] = (short)(at[i] * 8);
		ps->pmove.velocity[i] = 0;
	}

	VectorClear(ps->viewoffset);
	VectorCopy(angles, ps->viewangles);
	ps->pmove.pm_type = PM_FREEZE;
	ps->pmove.pm_flags |= PMF_NO_PREDICTION;
	ps->stats[STAT_H2_CAMERA] = 1;
	ps->stats[STAT_SF_SCOPE] = (camera->volume == CAMERA_SCOPE) ? 2 : 0;

	if (camera->style)
	{
		ps->fov = (float)camera->style;
	}
}

void
SF_Fade(const vec3_t color, float seconds, qboolean from)
{
	VectorCopy(color, sf_play.fade);
	sf_play.fade_rate = (from ? -FRAMETIME : FRAMETIME) / ((seconds > 0) ? seconds : 5);
	sf_play.fade_alpha = from ? 1 : 0;
}

/* (a flash: only so much of it, and not in the way of a scene's) */
void
SF_FadeFrom(const vec3_t color, float much, float seconds)
{
	if ((sf_play.fade_rate > 0) || (sf_play.fade_alpha > much))
	{
		return;
	}

	VectorCopy(color, sf_play.fade);
	sf_play.fade_alpha = much;
	sf_play.fade_rate = -FRAMETIME * much / ((seconds > 0.1f) ? seconds : 0.1f);
}

void
SF_Shake(float much, float seconds)
{
	sf_play.shake = much;
	sf_play.shake_until = level.time + seconds;
}

/* -------------------------------------------------- the instructions */

enum
{
	OP_GLOBAL, OP_GLOBAL_SET, OP_LOCAL, OP_LOCAL_SET, OP_PARM, OP_PARM_SET, OP_FIELD,
	OP_ASSIGN, OP_ADD, OP_SUBTRACT, OP_MULTIPLY, OP_DIVIDE,
	OP_ADD_TO, OP_SUBTRACT_FROM, OP_MULTIPLY_BY, OP_DIVIDE_BY,
	OP_GOTO, OP_PUSH, OP_POP, OP_IF, OP_EXIT, OP_SUSPEND, OP_WAIT, OP_WAIT_ALL, OP_WAIT_ANY,
	OP_MOVE, OP_DEBUG, OP_USE, OP_ROTATE, OP_PRINT, OP_SOUND, OP_ENABLE, OP_DISABLE,
	OP_ACT, OP_REMARK, OP_CACHE_SOUND, OP_NOTHING2, OP_VIEW, OP_NOTHING1, OP_REMOVE,
	OP_HELICOPTER, OP_PATH, OP_MUSIC, OP_CVAR, OP_DROP_SOUND, OP_VEHICLE, OP_NONE,
	OP_CACHE_PATH, OP_PACKAGE, OP_CONSOLE, OP_DROP_PATH, OP_WATCH, OP_RESUME, OP_RESET
};

/* (the left one says of what kind the sum is) */
static void
SF_Sum(sf_run_t *run, int op, const sf_value_t *a, const sf_value_t *b, sf_value_t *out)
{
	vec3_t x, y;
	float f, g;
	int i;

	memset(out, 0, sizeof(*out));
	out->var = out->field = -1;

#define SUM(p, q) ((op == OP_ADD) ? (p) + (q) : (op == OP_SUBTRACT) ? (p) - (q) : \
		(op == OP_MULTIPLY) ? (p) * (q) : (q) ? (p) / (q) : 0)

	switch (a->value.type)
	{
		case V_VECTOR:
			SF_Vector(a, x);
			SF_Vector(b, y);

			if (b->value.type != V_VECTOR)
			{
				y[0] = y[1] = y[2] = SF_Float(b);
			}

			out->value.type = V_VECTOR;

			for (i = 0; i < 3; i++)
			{
				out->value.u.v[i] = SUM(x[i], y[i]);
			}

			break;
		case V_FLOAT:
			f = SF_Float(a);
			g = SF_Float(b);
			out->value.type = V_FLOAT;
			out->value.u.f = SUM(f, g);
			break;
		case V_INT:
			/* (as its float: an int's own sum may be more than it holds) */
			f = (float)SF_Int(a);
			g = (float)SF_Int(b);
			f = SUM(f, g);
			out->value.type = V_INT;
			out->value.u.i = ((f > -2e9f) && (f < 2e9f)) ? (int)f : 0;
			break;
		default:
			run->wrong = true;
			break;
	}

#undef SUM
}

static void
SF_Assign(sf_run_t *run, const sf_value_t *to, const sf_value_t *value)
{
	sf_var_t *var = SF_Var(run->script, to->var);
	const char *name;

	if (!var)
	{
		run->wrong = true;
		return;
	}

	if (to->field >= 0)
	{
		name = (to->field < SCRIPT_VARS) ? run->fields[to->field] : NULL;

		if (!name)
		{
			run->wrong = true;
		}
		else if (var->type == V_ENTITY)
		{
			SF_SetField(SF_Entity(var->u.i), name, value);
		}
		else if ((var->type == V_VECTOR) && (name[0] >= 'x') && (name[0] <= 'z') && !name[1])
		{
			var->u.v[name[0] - 'x'] = SF_Float(value);
		}

		return;
	}

	/* (it stays of the kind it was declared) */
	switch (var->type)
	{
		case V_INT:
			var->u.i = SF_Int(value);
			break;
		case V_FLOAT:
			var->u.f = SF_Float(value);
			break;
		case V_VECTOR:
			SF_Vector(value, var->u.v);
			break;
		case V_ENTITY:
			var->u.i = (value->value.type == V_ENTITY) ? value->value.u.i : 0;
			break;
		default:
			break;
	}
}

static qboolean
SF_Compare(int how, const sf_value_t *a, const sf_value_t *b)
{
	float x, y;

	switch (a->value.type)
	{
		case V_ENTITY:

			if (((b->value.type != V_ENTITY) && (b->value.type != V_INT)) || ((how != 0) && (how != 5)))
			{
				return false;
			}

			x = (float)a->value.u.i;
			y = (float)((b->value.type == V_INT) && (b->value.u.i == -1) ? 0 : b->value.u.i);
			break;
		case V_VECTOR:
			x = VectorLength((float *)a->value.u.v);

			if (b->value.type == V_VECTOR)
			{
				if ((how == 0) || (how == 5))
				{
					return VectorCompare((float *)a->value.u.v, (float *)b->value.u.v) ? (how == 0) : (how == 5);
				}

				y = VectorLength((float *)b->value.u.v);
			}
			else
			{
				y = SF_Float(b);
			}

			break;
		case V_FLOAT:
			x = SF_Float(a);
			y = SF_Float(b);
			break;
		case V_INT:
			x = (float)SF_Int(a);
			y = (float)SF_Int(b);
			break;
		default:
			return false;
	}

	switch (how)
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
		case 5:
			return x != y;
		default:
			return false;
	}
}

/* (something new, of so many keys and values) */
static edict_t *
SF_Make(sf_run_t *run, int count)
{
	edict_t *found = G_Spawn();
	sf_value_t key, value;
	char text[64];

	memset(&st, 0, sizeof(st));

	while ((count-- > 0) && !run->wrong)
	{
		key = SF_Pop(run);
		value = SF_Pop(run);

		if (!key.string)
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
			Com_sprintf(text, sizeof(text), "%f", SF_Float(&value));
		}

		ED_ParseField(key.string, text, found);
	}

	if (run->wrong || !found->classname)
	{
		G_FreeEdict(found);
		return NULL;
	}

	ED_CallSpawn(found);
	return found->inuse ? found : NULL;
}

static void
SF_Call(sf_run_t *run, sf_value_t *out)
{
	sf_value_t a, b;
	edict_t *found = NULL;
	int which = SF_ReadByte(run);

	out->value.type = V_ENTITY;

	switch (which)
	{
		case 0: /* by targetname */
		case 3: /* by scripttarget, which SF_Spawn keeps as map */
			a = SF_Pop(run);
			found = a.string ? G_Find(NULL, (which == 0) ? FOFS(targetname) : FOFS(map), (char *)a.string) : NULL;
			break;
		case 1:
		case 2:
			a = SF_Pop(run);
			out->value.type = V_FLOAT;
			out->value.u.f = (float)((which == 1) ? sin(SF_Float(&a) * (M_PI / 180)) :
					cos(SF_Float(&a) * (M_PI / 180)));
			return;
		case 4:
			found = SF_Entity(1);
			break;
		case 5:
			found = SF_Make(run, SF_ReadByte(run));
			break;
		case 6:
			found = SF_Entity(run->script->entity);
			break;
		case 7:
			found = SF_Entity(run->script->activator);
			break;
		case 8:
			b = SF_Pop(run);
			a = SF_Pop(run);
			out->value.type = V_FLOAT;
			out->value.u.f = (float)(int)(SF_Float(&a) + 1 + random() * (SF_Float(&b) - SF_Float(&a) - 1));
			return;
		case 9:
			a = SF_Pop(run);
			found = ((SF_Int(&a) >= 0) && (SF_Int(&a) < game.maxclients)) ? SF_Entity(SF_Int(&a) + 1) : NULL;
			break;
		default:
			run->wrong = true;
			return;
	}

	out->value.u.i = found ? (int)(found - g_edicts) : 0;
}

static void
SF_DoPush(sf_run_t *run)
{
	sf_value_t item;
	const char *name;
	sf_var_t *var;
	int type = SF_ReadByte(run);

	memset(&item, 0, sizeof(item));
	item.var = item.field = -1;

	switch (type)
	{
		case 0:
			item.value.u.i = SF_ReadInt(run);
			break;
		case 1:
			item.value.type = V_FLOAT;
			item.value.u.f = SF_ReadFloat(run);
			break;
		case 2:
			item.value.type = V_VECTOR;
			item.value.u.v[0] = SF_ReadFloat(run);
			item.value.u.v[1] = SF_ReadFloat(run);
			item.value.u.v[2] = SF_ReadFloat(run);
			break;
		case 3:
			item.value.type = V_ENTITY;
			item.value.u.i = SF_ReadInt(run);
			break;
		case 4:
			item.value.type = V_STRING;
			item.string = SF_ReadString(run);
			break;
		case 5:
		case 6:
			item.var = SF_ReadInt(run);
			item.field = (type == 6) ? SF_ReadInt(run) : -1;
			var = SF_Var(run->script, item.var);

			if (!var)
			{
				run->wrong = true;
				return;
			}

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
					SF_GetField(SF_Entity(var->u.i), name, &item.value);
				}
				else if ((var->type == V_VECTOR) && (name[0] >= 'x') && (name[0] <= 'z') && !name[1])
				{
					item.value.type = V_FLOAT;
					item.value.u.f = var->u.v[name[0] - 'x'];
				}
			}

			break;
		case 7:
			SF_Call(run, &item);
			break;
		default:
			run->wrong = true;
			return;
	}

	SF_Push(run, &item);
}

static void
SF_Declare(sf_run_t *run, int op)
{
	const char *name = SF_ReadString(run), *text;
	int type = SF_ReadByte(run);
	int index = SF_ReadInt(run);
	sf_var_t value;
	edict_t *found;
	int i;

	if ((index < 0) || (index >= SCRIPT_VARS) || (type > V_STRING))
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
			value.u.v[0] = SF_ReadFloat(run);
			value.u.v[1] = SF_ReadFloat(run);
			value.u.v[2] = SF_ReadFloat(run);
		}
		else if (type == V_FLOAT)
		{
			value.u.f = SF_ReadFloat(run);
		}
		else if (type == V_STRING)
		{
			SF_ReadString(run);
		}
		else
		{
			value.u.i = SF_ReadInt(run);
		}
	}

	if ((op == OP_GLOBAL) || (op == OP_GLOBAL_SET))
	{
		for (i = 0; (i < SCRIPT_GLOBALS) && sf_play.globals[i].name[0] &&
			strncmp(sf_play.globals[i].name, name, sizeof(sf_play.globals[i].name) - 1); i++)
		{
		}

		if (i < SCRIPT_GLOBALS)
		{
			if (!sf_play.globals[i].name[0])
			{
				Q_strlcpy(sf_play.globals[i].name, name, sizeof(sf_play.globals[i].name));
				sf_play.globals[i].value = value;
			}

			value.type = V_SHARED;
			value.u.i = i;
		}
	}
	else if ((op == OP_PARM) || (op == OP_PARM_SET))
	{
		i = run->script->numparms++;
		text = ((i >= 0) && (i < SF_PARMS)) ? run->script->parms[i] : "";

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
				found = text[0] ? G_Find(NULL, FOFS(targetname), (char *)text) : NULL;
				value.u.i = found ? (int)(found - g_edicts) : 0;
				break;
			default:
				break;
		}
	}

	run->script->vars[index] = value;
}

/* (who is in the way is hurt, and what is in the way and is nobody goes) */
void
SF_ScriptBlocked(edict_t *self, edict_t *other)
{
	if (!self || !other)
	{
		return;
	}

	T_Damage(other, self, self, vec3_origin, other->s.origin, vec3_origin,
			(other->client || (other->svflags & SVF_MONSTER)) ? 2 : 100000, 1, 0, MOD_CRUSH);
}

static void
SF_DoMove(sf_run_t *run, qboolean turn)
{
	sf_value_t signal, rate, time, amount, whose;
	sf_busy_t *busy;
	edict_t *ent;
	vec3_t v, way;
	float *now, length, speed;
	int flags = SF_ReadByte(run);

	signal.var = -1;
	memset(&rate, 0, sizeof(rate));
	memset(&time, 0, sizeof(time));

	if (flags & 4)
	{
		signal = SF_Pop(run);
	}

	if (flags & 2)
	{
		rate = SF_Pop(run);
	}

	if (flags & 1)
	{
		time = SF_Pop(run);
	}

	amount = SF_Pop(run);
	whose = SF_Pop(run);
	ent = SF_ValueEntity(&whose);

	if (run->wrong)
	{
		return;
	}

	if (!ent)
	{
		SF_Signal(run->slot, signal.var);
		return;
	}

	now = turn ? ent->s.angles : ent->s.origin;
	SF_Vector(&amount, v);

	if (!(flags & 8))
	{
		VectorAdd(now, v, v);
	}

	/* (at once) */
	if (!(flags & 3))
	{
		VectorCopy(v, now);
		gi.linkentity(ent);
		return;
	}

	busy = ent->client ? NULL : SF_Busy(turn ? BUSY_TURN : BUSY_MOVE, ent);

	if (!busy)
	{
		SF_Signal(run->slot, signal.var);
		return;
	}

	if (busy->kind != BUSY_NONE)
	{
		SF_Signal(busy->script, busy->var);
	}

	VectorSubtract(v, now, way);
	length = VectorLength(way);
	speed = (flags & 2) ? (float)fabs(SF_Float(&rate)) : 0;

	if ((speed <= 0) && (SF_Float(&time) > 0))
	{
		speed = length / SF_Float(&time);
	}

	speed = (speed < 1) ? 1 : speed;
	memset(busy, 0, sizeof(*busy));
	busy->kind = turn ? BUSY_TURN : BUSY_MOVE;
	busy->entity = (int)(ent - g_edicts);
	busy->script = run->slot;
	busy->var = signal.var;
	busy->speed = speed;
	VectorCopy(v, busy->end);
	busy->until = level.time + 3 * length / speed + 1;

	if (ent->movetype == MOVETYPE_STOP)
	{
		ent->movetype = MOVETYPE_PUSH;
	}

	/* (it is the script's now, whatever it was about) */
	if (ent->movetype == MOVETYPE_PUSH)
	{
		ent->nextthink = 0;
		ent->blocked = SF_ScriptBlocked;
	}
}

/* what somebody is to do: which, and as its flags say how long, how often,
 * where, whom to tell, and to whom */
static void
SF_DoAct(sf_run_t *run)
{
	sf_value_t item, whose, signal;
	sf_order_t order, *slot = NULL;
	edict_t *ent, *target;
	int flags = SF_ReadInt(run), face = 0, id, i;

	memset(&order, 0, sizeof(order));
	signal.var = -1;
	order.seconds = -1;
	order.times = 1;

	if (flags & 0x400)
	{
		item = SF_Pop(run);
		face = SF_Int(&item);
	}

	if (flags & 0x200)
	{
		SF_Pop(run);
	}

	if (flags & 0x80)
	{
		item = SF_Pop(run);
		target = SF_ValueEntity(&item);
		order.target = target ? item.value.u.i : 0;
	}

	if (flags & 0x10)
	{
		SF_Pop(run);
	}

	if (flags & 8)
	{
		signal = SF_Pop(run);
	}

	if (flags & 4)
	{
		item = SF_Pop(run);
		SF_Vector(&item, order.to);
		order.goes = 1;
		order.absolute = (flags & 0x20) ? ORDER_THERE : 0;
	}

	if (flags & 2)
	{
		SF_Pop(run);
	}

	if (flags & 1)
	{
		item = SF_Pop(run);
		order.times = SF_Int(&item);
	}

	if (flags & 0x40)
	{
		item = SF_Pop(run);
		order.seconds = SF_Float(&item);
	}

	item = SF_Pop(run);
	id = SF_Int(&item);
	whose = SF_Pop(run);
	ent = SF_ValueEntity(&whose);

	if (run->wrong)
	{
		return;
	}

	for (i = 0; sf_acts[i].id && (sf_acts[i].id != id); i++)
	{
	}

	order.act = i;
	order.absolute |= ((flags & 0x100) && order.target) ? ORDER_KILLS : 0;
	order.script = run->slot;
	order.var = signal.var;

	/* (a face he makes is not waited for; and nobody is told who cannot) */
	if (face || (order.times <= 0) || !ent || !SF_CanBeTold(ent))
	{
		SF_Signal(run->slot, signal.var);
		return;
	}

	for (i = 0; !slot && (i < ORDERS); i++)
	{
		slot = sf_play.orders[i].entity ? NULL : &sf_play.orders[i];
	}

	if (!slot)
	{
		SF_Signal(run->slot, signal.var);
		return;
	}

	order.entity = (int)(ent - g_edicts);
	order.number = ++sf_play.ordered;
	*slot = order;
	SF_Told(ent);
}

static void
SF_DoSound(sf_run_t *run)
{
	sf_value_t name, item;
	edict_t *ent = NULL;
	float delay = 0, attenuation = ATTN_NORM, volume = 1;
	int channel = CHAN_VOICE, flags = SF_ReadByte(run);

	name = SF_Pop(run);

	if (flags & 16)
	{
		item = SF_Pop(run);
		delay = SF_Float(&item);
	}

	if (flags & 8)
	{
		item = SF_Pop(run);
		channel = SF_Int(&item) & 7;
	}

	if (flags & 4)
	{
		item = SF_Pop(run);
		attenuation = SF_Float(&item);
	}

	if (flags & 2)
	{
		item = SF_Pop(run);
		volume = SF_Float(&item);
	}

	if (flags & 1)
	{
		item = SF_Pop(run);
		ent = SF_ValueEntity(&item);
	}

	if (run->wrong || !name.string || sf_play.skip)
	{
		return;
	}

	/* (in a scene everybody is heard where he is seen from) */
	if (!ent || (sf_play.cinematic && (channel == CHAN_VOICE)))
	{
		ent = SF_Entity(1);
		attenuation = ATTN_NONE;
	}

	if (!ent)
	{
		return;
	}

	volume = (volume < 0) ? 0 : (volume > 1) ? 1 : volume;
	attenuation = (attenuation < 0) ? 0 : (attenuation > 4) ? 4 : attenuation;
	delay = (delay < 0) ? 0 : (delay > 0.255f) ? 0.255f : delay;
	gi.sound(ent, channel, gi.soundindex((char *)name.string), volume, attenuation, delay);
}

static qboolean
SF_Credit(const char *line)
{
	float v[8];
	const char *picture = SF_CreditPicture(line, v);

	if (!picture)
	{
		return false;
	}

	gi.WriteByte(svc_layout);
	gi.WriteString(va("picp %d %d %s", (int)v[0], (int)v[1], picture));
	gi.multicast(vec3_origin, MULTICAST_ALL_R);
	sf_play.credit_until = level.time + v[2] + v[3] + v[4];
	return true;
}

/* What is said is longer than the forty letters a line shows. */
static void
SF_Wrap(char *line)
{
	char *at, *space = NULL;
	int n = 0;

	for (at = line; *at; at++, n++)
	{
		if (*at == '\n')
		{
			space = NULL;
			n = -1;
		}
		else if (*at == ' ')
		{
			space = at;
		}

		if ((n >= 38) && space)
		{
			*space = '\n';
			n = (int)(at - space) - 1;
			space = NULL;
		}
	}
}

static void
SF_DoPrint(sf_run_t *run)
{
	sf_value_t text, whom;
	char line[512];
	edict_t *only = NULL;
	int flags = SF_ReadByte(run), i;

	text = SF_Pop(run);

	if (flags & 4)
	{
		SF_Pop(run);
	}

	if (flags & 1)
	{
		whom = SF_Pop(run);
		only = SF_ValueEntity(&whom);

		if (!only)
		{
			return;
		}
	}

	if (run->wrong || sf_play.skip)
	{
		return;
	}

	if (text.string)
	{
		Q_strlcpy(line, text.string, sizeof(line));
	}
	else if (!SF_Line(SF_Int(&text), line, sizeof(line)))
	{
		return;
	}

	if (SF_Credit(line))
	{
		return;
	}

	SF_Wrap(line);

	for (i = 1; i <= game.maxclients; i++)
	{
		if (g_edicts[i].inuse && g_edicts[i].client && (!only || (only == &g_edicts[i])))
		{
			gi.centerprintf(&g_edicts[i], "%s", line);
		}
	}
}

static void
SF_DoWait(sf_run_t *run, int state)
{
	sf_script_t *script = run->script;
	sf_value_t item;
	int count = SF_ReadByte(run);

	script->clear = count & 0x80;
	count &= 0x7f;
	script->numwaits = 0;

	while ((count-- > 0) && !run->wrong)
	{
		item = SF_Pop(run);

		if (!SF_Var(script, item.var) || (script->numwaits >= SCRIPT_WAITS))
		{
			run->wrong = true;
			return;
		}

		script->waits[script->numwaits++] = item.var;
	}

	script->state = state;
}

static qboolean
SF_WaitOver(sf_script_t *script)
{
	sf_var_t *var;
	int i, there = 0;

	if (script->state == AT_TIME)
	{
		return (level.time >= script->until - 0.01f) || (sf_play.skip && sf_play.cinematic);
	}

	for (i = 0; i < script->numwaits; i++)
	{
		var = SF_Var(script, script->waits[i]);
		there += var && var->u.i;
	}

	if ((script->state == AT_ALL) ? (there < script->numwaits) : (there == 0))
	{
		return false;
	}

	for (i = 0; script->clear && (i < script->numwaits); i++)
	{
		var = SF_Var(script, script->waits[i]);

		if (var)
		{
			var->u.i = 0;
		}
	}

	return true;
}

static qboolean
SF_Jump(sf_run_t *run, int where)
{
	if ((where < 4) || (where > run->size))
	{
		run->wrong = true;
		return false;
	}

	run->script->position = where;
	return true;
}

/* (a condition that is watched: its two sides come after it, then how they
 * are compared, and where it goes on when that is so) */
static qboolean
SF_Condition(sf_run_t *run, int *where)
{
	sf_value_t a, b;
	int side, how;

	for (side = 0; (side < 2) && !run->wrong; side++)
	{
		if (SF_ReadByte(run) != OP_PUSH)
		{
			run->wrong = true;
			return false;
		}

		SF_DoPush(run);
	}

	how = SF_ReadByte(run);
	*where = SF_ReadInt(run);
	b = SF_Pop(run);
	a = SF_Pop(run);
	return !run->wrong && SF_Compare(how, &a, &b);
}

static void
SF_ReadFields(sf_run_t *run)
{
	int position = run->script->position;

	run->script->position = 4;

	while (!run->wrong && (run->script->position < run->size) &&
		(run->code[run->script->position] == OP_FIELD))
	{
		run->script->position++;
		SF_Declare(run, OP_FIELD);
	}

	run->script->position = position;
}

/* (the only things a script may say to the console are those there are
 * here: that the level is over, and that the player is) */
static void
SF_Console(const char *text)
{
	edict_t *end;

	if (!strcmp(text, "kill"))
	{
		end = SF_Entity(1);

		if (end && (end->health > 0))
		{
			T_Damage(end, end, end, vec3_origin, end->s.origin, vec3_origin, 10000, 0,
					DAMAGE_NO_PROTECTION, MOD_TRIGGER_HURT);
		}
	}
	else if (!strcmp(text, "disconnect;intermission endgame"))
	{
		/* (the end of the last level, and of the game) */
		gi.AddCommandString(SF_HasMenus() ? "disconnect\nintermission endgame\n" : "disconnect\nmenu_main\n");
	}
	else if ((!strncmp(text, "menu ", 5) || !strncmp(text, "intermission ", 13)) && !strpbrk(text, ";\n\"$") &&
		SF_HasMenus())
	{
		/* (those know what comes next by themselves) */
		gi.AddCommandString(va("%s\n", text));
		sf_play.nextmap[0] = 0;
	}
	else if (!strcmp(text, "intermission endgame") || !strcmp(text, "menu game"))
	{
		/* (there is no level after it, nor after the training one) */
		gi.AddCommandString("disconnect\nmenu_main\n");
	}
	else if ((!strncmp(text, "menu ", 5) || !strncmp(text, "intermission ", 13)) && sf_play.nextmap[0] &&
		!level.intermissiontime)
	{
		end = G_Spawn();
		end->classname = "target_changelevel";
		end->map = G_CopyString(sf_play.nextmap);
		sf_play.nextmap[0] = 0;
		BeginIntermission(end);
	}
}

/* (what an instruction has no use for here, by its flags) */
/* What a helicopter, a tank or a snowcat is to do. Nobody waits for one that
 * is not there. */
static void
SF_DoVehicle(sf_run_t *run)
{
	sf_value_t item, whose, signal;
	sf_told_t told;
	edict_t *ent;
	int flags = SF_ReadByte(run);

	memset(&told, 0, sizeof(told));
	signal.var = -1;

	if (flags & 8)
	{
		signal = SF_Pop(run);
	}

	if (flags & 4)
	{
		item = SF_Pop(run);
		told.number = SF_Float(&item);
	}

	if (flags & 2)
	{
		item = SF_Pop(run);
		SF_Vector(&item, told.to);
	}

	if (flags & 1)
	{
		item = SF_Pop(run);
		told.target = SF_ValueEntity(&item) ? item.value.u.i : 0;
	}

	item = SF_Pop(run);
	told.id = SF_Int(&item);
	whose = SF_Pop(run);
	ent = SF_ValueEntity(&whose);
	told.script = run->slot;
	told.var = signal.var;

	if (run->wrong || !ent || !SF_TellVehicle(ent, &told))
	{
		SF_Signal(run->slot, signal.var);
	}
}

static void
SF_DoPath(sf_run_t *run)
{
	sf_value_t signal, name, whose;
	sf_busy_t *busy;
	edict_t *ent;
	int path, flags = SF_ReadByte(run);

	signal.var = -1;

	if (flags & 1)
	{
		signal = SF_Pop(run);
	}

	name = SF_Pop(run);
	whose = SF_Pop(run);
	ent = SF_ValueEntity(&whose);
	path = name.string ? SF_Path(name.string) : -1;
	busy = (ent && !ent->client && (path >= 0) && sf_path[path]) ? SF_Busy(BUSY_PATH, ent) : NULL;

	if (run->wrong || !busy)
	{
		SF_Signal(run->slot, signal.var);
		return;
	}

	memset(busy, 0, sizeof(*busy));
	busy->kind = BUSY_PATH;
	busy->entity = (int)(ent - g_edicts);
	busy->script = run->slot;
	busy->var = signal.var;
	busy->path = path;

	if (ent->movetype == MOVETYPE_PUSH)
	{
		VectorClear(ent->velocity);
		VectorClear(ent->avelocity);
		ent->nextthink = 0;
	}
}

static void
SF_Scene(qboolean on, int slot)
{
	edict_t *player = SF_Entity(1);

	sf_play.cinematic = on ? slot + 1 : 0;
	sf_play.scene_time = level.time;
	sf_play.skip = 0;

	if (on && player && player->client)
	{
		player->client->buttons = player->client->latched_buttons = 0;
	}
}

static void
SF_Open(sf_run_t *run, int slot)
{
	memset(run, 0, sizeof(*run));
	run->script = &sf_play.scripts[slot];
	run->code = sf_code[slot];
	run->size = sf_size[slot];
	run->slot = slot;

	if (run->code)
	{
		SF_ReadFields(run);
	}
}

static void
SF_RunScript(int slot)
{
	sf_run_t run;
	sf_script_t *script = &sf_play.scripts[slot];
	sf_value_t a, b, c;
	edict_t *ent;
	vec3_t v;
	int op, where, how, span;

	SF_Open(&run, slot);

	if (!run.code)
	{
		script->state = AT_END;
		return;
	}

	script->state = AT_WORK;

	for (span = 0; (script->state == AT_WORK) && !run.wrong && (span < SCRIPT_SPAN); span++)
	{
		if (script->position >= run.size)
		{
			script->state = AT_END;
			break;
		}

		op = SF_ReadByte(&run);

		switch (op)
		{
			case OP_GLOBAL:
			case OP_GLOBAL_SET:
			case OP_LOCAL:
			case OP_LOCAL_SET:
			case OP_PARM:
			case OP_PARM_SET:
			case OP_FIELD:
				SF_Declare(&run, op);
				break;
			case OP_ASSIGN:
				a = SF_Pop(&run);
				b = SF_Pop(&run);
				SF_Assign(&run, &a, &b);
				break;
			case OP_ADD:
			case OP_SUBTRACT:
			case OP_MULTIPLY:
			case OP_DIVIDE:
				a = SF_Pop(&run);
				b = SF_Pop(&run);
				SF_Sum(&run, op, &a, &b, &c);
				SF_Push(&run, &c);
				break;
			case OP_ADD_TO:
			case OP_SUBTRACT_FROM:
			case OP_MULTIPLY_BY:
			case OP_DIVIDE_BY:
				a = SF_Pop(&run);
				b = SF_Pop(&run);
				SF_Sum(&run, op - OP_ADD_TO + OP_ADD, &a, &b, &c);
				SF_Assign(&run, &a, &c);
				break;
			case OP_GOTO:
				SF_Jump(&run, SF_ReadInt(&run));
				break;
			case OP_PUSH:
				SF_DoPush(&run);
				break;
			case OP_POP:
			case OP_NOTHING1:
			case OP_DROP_SOUND:
			case OP_DROP_PATH:
				SF_Pop(&run);
				break;
			case OP_MUSIC:
				a = SF_Pop(&run);
				SF_Music(SF_Int(&a));
				break;
			case OP_NOTHING2:
				SF_Pop(&run);
				SF_Pop(&run);
				break;
			case OP_IF:
				/* (to there unless it is so) */
				how = SF_ReadByte(&run);
				where = SF_ReadInt(&run);
				b = SF_Pop(&run);
				a = SF_Pop(&run);

				if (!run.wrong && !SF_Compare(how, &a, &b))
				{
					SF_Jump(&run, where);
				}

				break;
			case OP_EXIT:
				script->state = AT_END;
				break;
			case OP_SUSPEND:
			case OP_NONE:
				script->state = AT_REST;
				break;
			case OP_WAIT:
				a = SF_Pop(&run);

				if (SF_Float(&a) > 0)
				{
					script->until = SF_Tenth(level.time + SF_Float(&a));
					script->state = AT_TIME;
				}

				break;
			case OP_WAIT_ALL:
				SF_DoWait(&run, AT_ALL);
				break;
			case OP_WAIT_ANY:
				SF_DoWait(&run, AT_ANY);
				break;
			case OP_MOVE:
				SF_DoMove(&run, false);
				break;
			case OP_ROTATE:
				SF_DoMove(&run, true);
				break;
			case OP_DEBUG:
				SF_ReadByte(&run);
				break;
			case OP_USE:
				a = SF_Pop(&run);
				ent = SF_ValueEntity(&a);

				if (ent && ent->use)
				{
					edict_t *who = SF_Entity(script->activator);

					SF_Alone(ent);
					ent->use(ent, SF_Entity(script->entity), who ? who : ent);
				}

				break;
			case OP_PRINT:
				SF_DoPrint(&run);
				break;
			case OP_SOUND:
				SF_DoSound(&run);
				break;
			case OP_ENABLE:
			case OP_DISABLE:
				how = SF_ReadByte(&run);

				if (how == 0)
				{
					a = SF_Pop(&run);
					ent = SF_ValueEntity(&a);

					if (ent && !ent->client)
					{
						ent->solid = (op == OP_ENABLE) ? SOLID_TRIGGER : SOLID_NOT;
						ent->use = (op == OP_ENABLE) ? Use_Multi : NULL;
						gi.linkentity(ent);
					}
				}
				else if (how == 2)
				{
					SF_Scene(op == OP_ENABLE, slot);
				}

				break;
			case OP_ACT:
				SF_DoAct(&run);
				break;
			case OP_REMARK:
				SF_ReadString(&run);
				break;
			case OP_CACHE_SOUND:
				a = SF_Pop(&run);

				if (a.string)
				{
					gi.soundindex((char *)a.string);
				}

				break;
			case OP_VIEW:
				b = SF_Pop(&run);
				a = SF_Pop(&run);
				ent = SF_ValueEntity(&a);

				if (ent && ent->client)
				{
					SF_Vector(&b, v);
					v[0] = v[2] = 0;
					c = b;
					c.value.type = V_VECTOR;
					VectorCopy(v, c.value.u.v);
					SF_SetField(ent, "angles", &c);
				}

				break;
			case OP_REMOVE:
				a = SF_Pop(&run);
				ent = SF_ValueEntity(&a);

				if (ent && !ent->client && (script->entity != a.value.u.i))
				{
					SF_Forget(ent);
					G_FreeEdict(ent);
				}

				break;
			case OP_HELICOPTER:
			case OP_VEHICLE:
				SF_DoVehicle(&run);
				break;
			case OP_PATH:
				SF_DoPath(&run);
				break;
			case OP_CVAR:
				b = SF_Pop(&run);
				a = SF_Pop(&run);

				/* (a number or a text) */
				if (a.string && (!strncmp(a.string, "menu_", 5) || !strcmp(a.string, "ai_spawnfrequency") ||
						!strcmp(a.string, "stat_moneyadd")))
				{
					gi.cvar_set((char *)a.string, b.string ? (char *)b.string : va("%g", SF_Float(&b)));
				}

				if (a.string && b.string && !strcmp(a.string, "menu_nextmap"))
				{
					Q_strlcpy(sf_play.nextmap, b.string, sizeof(sf_play.nextmap));
				}

				break;
			case OP_CACHE_PATH:
				a = SF_Pop(&run);

				if (a.string)
				{
					SF_Path(a.string);
				}

				break;
			case OP_PACKAGE:
				a = SF_Pop(&run);

				if (a.string)
				{
					SF_AddPackage(a.string);
				}

				break;
			case OP_CONSOLE:
				a = SF_Pop(&run);

				if (a.string)
				{
					SF_Console(a.string);
				}

				break;
			case OP_WATCH:
				how = script->position;
				SF_Condition(&run, &where);

				if (!run.wrong && (script->numwatches < SCRIPT_WATCHES))
				{
					script->watches[script->numwatches++] = how;
				}

				break;
			case OP_RESET:
				a = SF_Pop(&run);
				ent = SF_ValueEntity(&a);

				if (ent)
				{
					SF_Forget(ent);
					SF_Released(ent);
				}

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

		if (sf_play.cinematic == slot + 1)
		{
			SF_Scene(false, slot);
		}
	}
	else if (script->state == AT_WORK)
	{
		/* (long enough for one frame) */
		script->state = AT_TIME;
		script->until = level.time;
	}
}

/* (the first that is so goes on where it says, whatever the script was at,
 * and is not watched any more) */
static void
SF_RunWatches(int slot)
{
	sf_script_t *script = &sf_play.scripts[slot];
	sf_run_t run;
	int i, was, where = 0;

	if (!script->numwatches)
	{
		return;
	}

	SF_Open(&run, slot);

	for (i = 0; run.code && (i < script->numwatches); i++)
	{
		was = script->position;
		script->position = script->watches[i];

		if (SF_Condition(&run, &where) && (where >= 4) && (where <= run.size))
		{
			script->position = where;
			script->numwatches--;
			memmove(&script->watches[i], &script->watches[i + 1],
					(script->numwatches - i) * sizeof(script->watches[0]));
			SF_RunScript(slot);
			return;
		}

		script->position = was;
		run.wrong = false;
		run.depth = 0;
	}
}

/* Every frame, after the entities are run. */
void
SF_RunScripts(void)
{
	sf_script_t *script;
	int i;

	if (sf_play.camera && !SF_Entity(sf_play.camera))
	{
		SF_CameraOff();
	}

	if (sf_play.fade_rate)
	{
		sf_play.fade_alpha += sf_play.fade_rate;
		sf_play.fade_alpha = (sf_play.fade_alpha > 1) ? 1 : sf_play.fade_alpha;

		if (sf_play.fade_alpha <= 0)
		{
			sf_play.fade_alpha = sf_play.fade_rate = 0;
		}
	}

	SF_RunBusy();
	SF_FollowVehicles();

	for (i = 0, script = sf_play.scripts; i < SCRIPTS; i++, script++)
	{
		if (!script->entity)
		{
			continue;
		}

		/* (its runner was killed) */
		if (!SF_Entity(script->entity) || (g_edicts[script->entity].use != SF_ScriptUse))
		{
			if (sf_play.cinematic == i + 1)
			{
				SF_Scene(false, i);
			}

			memset(script, 0, sizeof(*script));
			sf_code[i] = NULL;
			continue;
		}

		SF_RunWatches(i);

		if ((script->state >= AT_TIME) && (script->state <= AT_ANY) && SF_WaitOver(script))
		{
			SF_RunScript(i);
		}

		if ((script->state >= AT_TIME) && (script->state <= AT_ANY))
		{
			sf_play.busy_time = level.time;
		}
	}

	/* (nobody is held for ever by a scene that nothing goes on with, or
	 * that a dead man is in) */
	if ((sf_play.camera || sf_play.cinematic) &&
		((level.time > sf_play.busy_time + 20) || (g_edicts[1].inuse && (g_edicts[1].health <= 0))))
	{
		SF_Scene(false, 0);

		if (sf_play.camera)
		{
			SF_CameraOff();
		}
	}
}

/* ------------------------------------------------------- the runners */

void
SF_ScriptUse(edict_t *self, edict_t *other, edict_t *activator)
{
	sf_script_t *script;

	if (!self || (self->style < 0) || (self->style >= SCRIPTS))
	{
		return;
	}

	script = &sf_play.scripts[self->style];

	/* (busy it is let be, and when it has ended: what may be used again
	 * suspends itself) */
	if ((script->entity != (int)(self - g_edicts)) || (script->state != AT_REST))
	{
		return;
	}

	script->activator = (activator && activator->inuse) ? (int)(activator - g_edicts) : 1;
	SF_RunScript(self->style);
}

static qboolean
SF_LoadCode(int slot)
{
	char path[MAX_QPATH + 8];
	byte *data = NULL;
	int length;

	Com_sprintf(path, sizeof(path), "ds/%s.os", sf_play.scripts[slot].name);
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

	sf_code[slot] = gi.TagMalloc(length, TAG_LEVEL);
	memcpy(sf_code[slot], data, length);
	sf_size[slot] = length;
	FS_FreeFile(data);
	return true;
}

/* (what it names is loaded before it is run: sounds, movements, lines) */
static void
SF_ScriptFiles(int slot)
{
	const byte *code = sf_code[slot];
	int i, n, next, size = sf_size[slot];
	const char *name;

	for (i = 4; i < size - 7; i++)
	{
		if ((code[i] != OP_PUSH) || (code[i + 1] != 4))
		{
			continue;
		}

		name = (const char *)&code[i + 2];

		for (n = 0; (i + 2 + n < size - 1) && (name[n] >= ' ') && (n < MAX_QPATH); n++)
		{
		}

		if (name[n] || (n < 2) || (n >= MAX_QPATH))
		{
			continue;
		}

		next = code[i + 3 + n];

		if ((n > 4) && !Q_stricmp((char *)name + n - 4, ".rof"))
		{
			SF_Path(name);
		}
		else if ((n > 4) && ((next == OP_SOUND) || (next == OP_CACHE_SOUND)))
		{
			gi.soundindex((char *)name);
		}
		else if (next == OP_PACKAGE)
		{
			SF_AddPackage(name);
		}
	}
}

static qboolean
SF_NewScript(edict_t *ent, const char *name)
{
	sf_script_t *script;
	int slot, i;

	for (slot = 0; (slot < SCRIPTS) && sf_play.scripts[slot].entity; slot++)
	{
	}

	if (slot == SCRIPTS)
	{
		gi.dprintf("script %s: more than %i in a level\n", name, SCRIPTS);
		return false;
	}

	script = &sf_play.scripts[slot];
	memset(script, 0, sizeof(*script));
	script->position = 4;
	Q_strlcpy(script->name, name, sizeof(script->name));

	for (i = 0; script->name[i]; i++)
	{
		if (script->name[i] == '\\')
		{
			script->name[i] = '/';
		}
	}

	if (!SF_LoadCode(slot))
	{
		gi.dprintf("Could not open script %s\n", name);
		return false;
	}

	for (i = 0; (i < SF_PARMS) && st.parm[i]; i++)
	{
		Q_strlcpy(script->parms[i], st.parm[i], sizeof(script->parms[i]));
	}

	script->entity = (int)(ent - g_edicts);
	ent->style = slot;
	ent->use = SF_ScriptUse;
	ent->movetype = MOVETYPE_NONE;
	ent->solid = SOLID_NOT;
	ent->svflags |= SVF_NOCLIENT;
	SF_ScriptFiles(slot);
	return true;
}

void
SF_ScriptBegin(edict_t *self)
{
	SF_ScriptUse(self, self, SF_Entity(1));
}

qboolean
SF_SpawnScript(edict_t *ent)
{
	if (!strcmp(ent->classname, "script_runner"))
	{
		if (!st.script || !SF_NewScript(ent, st.script))
		{
			G_FreeEdict(ent);
		}

		return true;
	}

	if (!strcmp(ent->classname, "func_remote_camera"))
	{
		if (!ent->target)
		{
			gi.dprintf("Object 'func_remote_camera' without a target.\n");
			G_FreeEdict(ent);
			return true;
		}

		ent->movetype = MOVETYPE_NONE;
		ent->solid = SOLID_NOT;
		ent->svflags |= SVF_NOCLIENT;
		ent->use = SF_CameraUse;
		gi.linkentity(ent);
		return true;
	}

	return false;
}

/* the level's own: its lines, and what its scripts are to find loaded */
void
SF_LevelScript(const char *name)
{
	edict_t *ent;

	SF_AddPackage(level.mapname);
	SF_AddPackage("general");
	SF_AddPackage("singleplr");
	SF_AddPackage("items");
	SF_LoadBriefing();

	if (!name)
	{
		return;
	}

	ent = G_Spawn();
	ent->classname = "script_runner";

	if (!SF_NewScript(ent, name))
	{
		G_FreeEdict(ent);
		return;
	}

	ent->think = SF_ScriptBegin;
	ent->nextthink = level.time + FRAMETIME;
}

/* ------------------------------------------------------------- saved */

int
SF_ScriptsSize(void)
{
	return (int)sizeof(sf_play);
}

const void *
SF_ScriptsState(void)
{
	return &sf_play;
}

/* What a saved level had: held to what there can be, for it is read from
 * a file, and with its files read again. */
void
SF_RestoreScripts(const void *state)
{
	sf_script_t *script;
	int i, k;

	SF_ClearScripts();
	memcpy(&sf_play, state, sizeof(sf_play));

	for (i = 0; i < PATHS; i++)
	{
		sf_play.paths[i][sizeof(sf_play.paths[i]) - 1] = 0;

		if (sf_play.paths[i][0])
		{
			SF_LoadPath(i);
		}
	}

	for (i = 0; i < PACKAGES; i++)
	{
		sf_play.packages[i][sizeof(sf_play.packages[i]) - 1] = 0;

		if (sf_play.packages[i][0])
		{
			SF_LoadPackage(i);
		}
	}

	for (i = 0; i < SCRIPT_GLOBALS; i++)
	{
		sf_play.globals[i].name[sizeof(sf_play.globals[i].name) - 1] = 0;

		if (sf_play.globals[i].value.type == V_SHARED)
		{
			sf_play.globals[i].value.type = V_INT;
		}
	}

	sf_play.nextmap[sizeof(sf_play.nextmap) - 1] = 0;

	for (i = 0, script = sf_play.scripts; i < SCRIPTS; i++, script++)
	{
		if (!script->entity)
		{
			continue;
		}

		script->name[MAX_QPATH - 1] = 0;

		for (k = 0; k < SF_PARMS; k++)
		{
			script->parms[k][sizeof(script->parms[k]) - 1] = 0;
		}

		if ((script->entity < 0) || (script->entity >= game.maxentities) ||
			(script->numwaits < 0) || (script->numwaits > SCRIPT_WAITS) ||
			(script->numwatches < 0) || (script->numwatches > SCRIPT_WATCHES) ||
			(script->position < 4) || !SF_LoadCode(i))
		{
			memset(script, 0, sizeof(*script));
			continue;
		}

		for (k = 0; k < script->numwatches; k++)
		{
			if ((script->watches[k] < 4) || (script->watches[k] >= sf_size[i]))
			{
				script->numwatches = 0;
			}
		}
	}

	for (i = 0; i < SCRIPT_BUSY; i++)
	{
		if ((sf_play.busy[i].kind < BUSY_NONE) || (sf_play.busy[i].kind > BUSY_PATH) || (sf_play.busy[i].at < 0))
		{
			sf_play.busy[i].kind = BUSY_NONE;
		}
	}

	for (i = 0; i < RIDES; i++)
	{
		sf_ride_t *ride = &sf_play.rides[i];

		if ((ride->entity < 0) || (ride->entity >= game.maxentities) || (ride->turret < 0) ||
			(ride->turret >= game.maxentities) || (ride->numtold < 0) || (ride->numtold > RIDE_TOLD) ||
			(ride->numpoints < 0) || (ride->numpoints > RIDE_POINTS))
		{
			memset(ride, 0, sizeof(*ride));
		}
	}

	for (k = 0; sf_acts[k].id; k++)
	{
	}

	for (i = 0; i < ORDERS; i++)
	{
		if ((sf_play.orders[i].act < 0) || (sf_play.orders[i].act > k))
		{
			sf_play.orders[i].entity = 0;
		}
	}
}

/* What a frame changes (g_state.c) */
void
SF_VisitScripts(void (*visit)(void *, void *, int), void *ctx)
{
	visit(ctx, &sf_play, (int)sizeof(sf_play));
}
