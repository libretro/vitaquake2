/*
 * This file is part of vitaQuakeII and is distributed under the terms of
 * the GNU General Public License, version 2 or later (see LICENSE).
 */

/* Soldier of Fortune: noise raises an alarm, and the alarm has more of them
 * come. How far it is up is a meter beside the player's health. They come
 * from where he does not look: a level's maps/<name>.nvb has the places in
 * it and which leads to which. How often is the skill's, and what a level's
 * scripts say of ai_spawnfrequency. */

#include "../header/local.h"
#include "sf_models.h"

/* qcommon/files.c */
int FS_LoadFile(char *path, void **buffer);
void FS_FreeFile(void *buffer);

#define PLACES 1024
#define PLACE_LINKS 8

typedef struct
{
	vec3_t at;
	short link[PLACE_LINKS];
	byte links, not_here;
} sf_place_at_t;

/* (of the level that is played, read as it begins; the first of them is
 * none) */
static sf_place_at_t sf_at[PLACES];
static int sf_ats;
/* (which the player has seen) */
static byte sf_seen[PLACES];
/* (while a way is looked for) */
static byte sf_asked[PLACES];
static short sf_stack[PLACES], sf_from[PLACES];
/* (there are some who may come) */
static qboolean sf_some_come;
static char sf_come[3][32];
static qboolean sf_rate_known;

/* A row for each of sk_spawning: how fast the alarm is raised, how long it
 * takes to go down after it was all up, and how long it is that; how often
 * one comes then, how many may be near, and how often one comes before */
static const struct { float gain, fades, lasts, often_up; int near_him; float often; } sf_spawning[] = {
	{ 0, 0, 0, 0, 0, 0 }, { 0.15f, 10, 4, 2, 2, 15 }, { 0.4f, 10, 4, 1, 3, 8 }, { 0.5f, 12, 6, 1, 3, 6 }, { 1.5f, 4, 12, 0.5f, 4, 2 }
};

/* ------------------------------------------------------------- the places */

static int
SF_FileInt(const byte *p)
{
	return (int)(p[0] | ((unsigned)p[1] << 8) | ((unsigned)p[2] << 16) | ((unsigned)p[3] << 24));
}

static float
SF_FileFloat(const byte *p)
{
	union { int i; float f; } v;

	v.i = SF_FileInt(p);
	return v.f;
}

/* what is in the file is only believed as far as it is in it */
static void
SF_ReadPlaces(const char *map)
{
	char name[MAX_QPATH];
	byte *file, *p, *end;
	int size, all, i, n, k, to;

	sf_ats = 0;
	memset(sf_seen, 0, sizeof(sf_seen));
	Com_sprintf(name, sizeof(name), "maps/%s.nvb", map);
	size = FS_LoadFile(name, (void **)&file);

	if (!file)
	{
		return;
	}

	p = file + 8;
	end = file + size;
	all = (size >= 8) ? SF_FileInt(file + 4) : 0;

	if ((size < 8) || (file[0] != 40) || (all < 2) || (all > PLACES))
	{
		gi.dprintf("%s: not a level's places\n", name);
		FS_FreeFile(file);
		return;
	}

	for (i = 0; i < all; i++)
	{
		sf_place_at_t *a = &sf_at[i];

		memset(a, 0, sizeof(*a));

		if (end - p < 24)
		{
			break;
		}

		for (n = 0; n < 3; n++)
		{
			a->at[n] = SF_FileFloat(p + 8 + 4 * n);

			/* (whatever is no number is nowhere) */
			if (!((a->at[n] > -16000) && (a->at[n] < 16000)))
			{
				a->at[n] = 9999;
				a->not_here = 1;
			}
		}

		a->at[2] += 14;
		k = SF_FileInt(p + 20);
		p += 24;

		if ((k < 0) || (k > 64) || (end - p < 12 * k + 3 * all + 28))
		{
			break;
		}

		for (n = 0; n < k; n++, p += 12)
		{
			to = SF_FileInt(p);

			if ((to > 0) && (to < all) && (a->links < PLACE_LINKS))
			{
				a->link[a->links++] = (short)to;
			}
		}

		p += 3 * all;
		a->not_here |= SF_FileInt(p + 16) != 0;
		p += 28;
	}

	if (i == all)
	{
		sf_ats = all;
	}
	else
	{
		gi.dprintf("%s is cut short\n", name);
	}

	FS_FreeFile(file);
}

/* where the player is among them: the nearest that nothing is before */
static int
SF_PlaceAt(const vec3_t at, edict_t *who)
{
	int best[3] = { 0, 0, 0 }, i, k, n;
	float dist[3] = { 1e9f, 1e9f, 1e9f }, d;
	vec3_t v;

	for (i = 1; i < sf_ats; i++)
	{
		VectorSubtract(sf_at[i].at, at, v);
		/* (up and down is further) */
		d = v[0] * v[0] + v[1] * v[1] + 4 * v[2] * v[2];

		for (k = 0; k < 3; k++)
		{
			if (d < dist[k])
			{
				for (n = 2; n > k; n--)
				{
					dist[n] = dist[n - 1];
					best[n] = best[n - 1];
				}

				dist[k] = d;
				best[k] = i;
				break;
			}
		}
	}

	for (k = 0; k < 3; k++)
	{
		if (best[k] && (gi.trace((float *)at, NULL, NULL, sf_at[best[k]].at, who, MASK_SOLID).fraction == 1.0f))
		{
			return best[k];
		}
	}

	return best[0];
}

static void
SF_AskAgain(void)
{
	int i;

	for (i = 0; i < sf_ats; i++)
	{
		sf_asked[i] = 0;
	}
}

/* Where somebody goes next who wants to be there: the first place on the
 * shortest way that he is not at. */
qboolean
SF_NextPlace(edict_t *who, vec3_t to, vec3_t next)
{
	int from, goal, first = 0, last = 0, n, is;
	float best = 1e9f, d;
	vec3_t v;

	if (!sf_ats)
	{
		return false;
	}

	from = SF_PlaceAt(who->s.origin, who);
	goal = SF_PlaceAt(to, who);

	if (!from || !goal)
	{
		return false;
	}

	SF_AskAgain();
	sf_stack[last++] = (short)from;
	sf_from[from] = 0;
	sf_asked[from] = 1;

	while ((first < last) && !sf_asked[goal])
	{
		const sf_place_at_t *a = &sf_at[is = sf_stack[first++]];

		for (n = 0; n < a->links; n++)
		{
			if (!sf_asked[a->link[n]])
			{
				sf_asked[a->link[n]] = 1;
				sf_from[a->link[n]] = (short)is;
				sf_stack[last++] = a->link[n];
			}
		}
	}

	/* (the places of some rooms lead nowhere: as near as he gets) */
	if (!sf_asked[goal])
	{
		for (n = 0, goal = from; n < last; n++)
		{
			VectorSubtract(sf_at[sf_stack[n]].at, to, v);
			d = VectorLength(v);

			if (d < best)
			{
				best = d;
				goal = sf_stack[n];
			}
		}

		VectorSubtract(who->s.origin, to, v);

		if (VectorLength(v) < best + 32)
		{
			return false;
		}
	}

	for (n = is = goal; is; is = sf_from[is])
	{
		VectorSubtract(sf_at[is].at, who->s.origin, v);

		if (v[0] * v[0] + v[1] * v[1] < 32 * 32)
		{
			break;
		}

		n = is;
	}

	VectorCopy(sf_at[n].at, next);
	return true;
}

/* those he has seen, one after another from where he is */
static void
SF_SeePlaces(edict_t *who, int from)
{
	int top_of = 0, n;

	SF_AskAgain();
	sf_stack[top_of++] = (short)from;
	sf_asked[from] = 1;

	while (top_of)
	{
		int is = sf_stack[--top_of];
		const sf_place_at_t *a = &sf_at[is];

		if (!sf_seen[is] && gi.inPVS((float *)a->at, who->s.origin))
		{
			sf_seen[is] = 1;
		}

		for (n = 0; sf_seen[is] && (n < a->links); n++)
		{
			if (!sf_asked[a->link[n]])
			{
				sf_asked[a->link[n]] = 1;
				sf_stack[top_of++] = a->link[n];
			}
		}
	}
}

static qboolean
SF_SomebodyAt(const vec3_t at)
{
	edict_t *ent;
	vec3_t v;
	int i;

	for (i = 1; i < globals.num_edicts; i++)
	{
		ent = &g_edicts[i];

		if (ent->inuse && (ent->client || (ent->svflags & SVF_MONSTER)))
		{
			VectorSubtract(ent->s.origin, at, v);

			if (VectorLength(v) < 100)
			{
				return true;
			}
		}
	}

	return false;
}

/* one that is near him and that he does not see: 0, there is none */
static int
SF_HiddenPlace(edict_t *who, int from, qboolean anywhere)
{
	vec3_t forward, v;
	int top_of = 0, n, first;
	float d;

	AngleVectors(who->client->v_angle, forward, NULL, NULL);
	SF_AskAgain();
	sf_stack[top_of++] = (short)from;
	sf_asked[from] = 1;

	while (top_of)
	{
		int is = sf_stack[--top_of];
		sf_place_at_t *a = &sf_at[is];

		if (!a->not_here && (!sf_seen[is] || anywhere))
		{
			VectorSubtract(a->at, who->s.origin, v);
			d = VectorNormalize(v);

			if ((d < 600) && (!gi.inPVS(a->at, who->s.origin) || ((d > 400) && (DotProduct(v, forward) < 0.5f))) &&
				!SF_SomebodyAt(a->at))
			{
				return is;
			}
		}

		first = a->links ? randk() % a->links : 0;

		for (n = 0; n < a->links; n++)
		{
			int to = a->link[(first + n) % a->links];

			if (!sf_asked[to])
			{
				sf_asked[to] = 1;
				sf_stack[top_of++] = (short)to;
			}
		}
	}

	return 0;
}

/* -------------------------------------------------------------- the alarm */

static int
SF_Row(void)
{
	return SF_Spawning();
}

static float
SF_Rate(void)
{
	float rate = gi.cvar("ai_spawnfrequency", "1", 0)->value;

	return (rate > 0) ? ((rate > 10) ? 10 : rate) : 0;
}

/* a level begins: worldspawn has said who comes */
void
SF_AlarmLevel(char **come)
{
	int i;

	sf_ats = 0;
	sf_some_come = false;
	sf_rate_known = false;
	gi.cvar("ai_spawnfrequency", "1", 0);
	gi.cvar_forceset("ai_spawnfrequency", "1");

	for (i = 0; i < 3; i++)
	{
		Q_strlcpy(sf_come[i], come[i] ? come[i] : "", sizeof(sf_come[i]));
	}
}

/* (all that is in it is there: what may come is loaded with it) */
void
SF_AlarmReady(void)
{
	char *names[3];
	int i, n = 0;

	if (deathmatch->value)
	{
		return;
	}

	SF_ReadPlaces(level.mapname);

	if (sf_spawning[SF_Row()].gain <= 0.01f)
	{
		return;
	}

	for (i = 0; i < 3; i++)
	{
		if (sf_come[i][0])
		{
			names[n++] = sf_come[i];
		}
	}

	if (!n)
	{
		return;
	}

	if (sf_ats)
	{
		sf_some_come = true;
		SF_LoadPeople(names, n);
		gi.soundindex("misc/padd/max.wav");
		gi.soundindex("misc/padd/warning.wav");
	}
}

/* something is heard: how much it is of all there can be */
void
SF_Alarm(float much)
{
	sf_alarm_t *is = SF_AlarmState();
	float gain = sf_spawning[SF_Row()].gain, rate = SF_Rate(), most;

	if (deathmatch->value || (much <= 0) || (level.time < is->up_until + sf_spawning[SF_Row()].fades))
	{
		return;
	}

	most = ((rate < 0.1f) || (gain < 0.1f)) ? 0.4f : 1;
	gain *= rate;
	is->up += ((gain < 0.1f) ? 0.1f : gain) * much * 0.7f;
	is->up = (is->up > most) ? most : is->up;
}

/* (of a hundred; and one more, so that nothing is something too) */
int
SF_AlarmStat(void)
{
	float up = SF_AlarmState()->up;

	return 1 + ((up <= 0) ? 0 : (up >= 1) ? 100 : (int)(up * 100));
}

/* one more of them comes, if there is somewhere for him to come from */
static void
SF_OneComes(edict_t *player)
{
	const int row = SF_Row();
	char *names[3];
	edict_t *ent;
	vec3_t v, at, mins, maxs;
	int i, n = 0, close = 0, used = 0, from, place;

	/* (when there was no room it is not asked in every frame) */
	SF_AlarmState()->came = level.time;

	for (i = 1; i < globals.num_edicts; i++)
	{
		ent = &g_edicts[i];
		used += ent->inuse ? 1 : 0;

		if (ent->inuse && (ent->svflags & SVF_MONSTER) && (ent->health > 0))
		{
			VectorSubtract(ent->s.origin, player->s.origin, v);
			close += (VectorLength(v) < 600) ? 1 : 0;
		}
	}

	for (i = 0; i < 3; i++)
	{
		if (sf_come[i][0])
		{
			names[n++] = sf_come[i];
		}
	}

	/* (a level has to have room for what else happens in it) */
	if (!n || (close > sf_spawning[row].near_him + 1) || (used > game.maxentities - 100))
	{
		return;
	}

	from = SF_PlaceAt(player->s.origin, player);
	place = from ? SF_HiddenPlace(player, from, row > 3) : 0;

	if (!place)
	{
		return;
	}

	VectorCopy(sf_at[place].at, at);
	at[2] += 8;
	VectorSet(mins, -16, -16, -32);
	VectorSet(maxs, 16, 16, 41);

	if (gi.trace(at, mins, maxs, at, NULL, MASK_MONSTERSOLID).startsolid)
	{
		return;
	}

	ent = G_Spawn();
	memset(&st, 0, sizeof(st));
	ent->classname = names[randk() % n];
	VectorCopy(at, ent->s.origin);
	VectorSubtract(player->s.origin, at, v);
	ent->s.angles[YAW] = vectoyaw(v);
	sf_person_look = 0x50 + (randk() & 1);

	if (!SF_SpawnPerson(ent) && ent->inuse)
	{
		G_FreeEdict(ent);
	}

	sf_person_look = -1;

	if (!ent->inuse)
	{
		return;
	}

	ent->activator = g_edicts;

	/* (he is sent for him) */
	if (ent->use)
	{
		ent->use(ent, g_edicts, player);
	}
}

/* once a frame */
void
SF_AlarmFrame(void)
{
	sf_alarm_t *is = SF_AlarmState();
	edict_t *player = &g_edicts[1];
	const int row = SF_Row();
	float wait;
	int from;

	/* (what a script has said of it is saved with the level) */
	if (!sf_rate_known && is->rate_told)
	{
		gi.cvar_forceset("ai_spawnfrequency", va("%f", is->rate));
	}

	sf_rate_known = true;
	is->rate = SF_Rate();
	is->rate_told = true;

	if (deathmatch->value || !player->inuse || !player->client)
	{
		return;
	}

	if (!(level.framenum & 3) && sf_some_come)
	{
		from = SF_PlaceAt(player->s.origin, player);

		if (from)
		{
			SF_SeePlaces(player, from);
		}
	}

	if (SF_InScene() || (player->health <= 0) || (is->rate <= 0.01f) || (sf_spawning[row].gain <= 0.01f))
	{
		is->up -= (is->up * 0.015f + 0.003f) * 0.7f;
		is->up = (is->up < 0) ? 0 : is->up;
		return;
	}

	if (level.time < is->up_until)
	{
		is->up = 1;

		if (level.time >= is->warned + 0.75f)
		{
			is->warned = level.time;
			gi.sound(player, CHAN_AUTO, gi.soundindex("misc/padd/max.wav"), 1, ATTN_NONE, 0);
			/* (whoever is near knows where he is) */
			SF_Heard(player, player->s.origin, 1000, NULL);
		}

		if (level.time >= is->came + sf_spawning[row].often_up)
		{
			SF_OneComes(player);
		}

		return;
	}

	if (is->up_until && (level.time < is->up_until + sf_spawning[row].fades))
	{
		is->up = 1 - (level.time - is->up_until) / sf_spawning[row].fades;
		return;
	}

	if (is->up >= 1)
	{
		is->up_until = level.time + sf_spawning[row].lasts;
		return;
	}

	is->up -= (is->up * 0.015f + 0.003f) * 0.7f;
	is->up = (is->up < 0) ? 0 : is->up;

	if (is->up > 0.5f)
	{
		wait = (is->up > 0.75f) ? 1 - (is->up - 0.75f) * 3.2f : 3 - 8 * (is->up - 0.5f);

		if (level.time >= is->warned + wait)
		{
			is->warned = level.time;
			gi.sound(player, CHAN_AUTO, gi.soundindex("misc/padd/warning.wav"), 0.4f, ATTN_NONE, 0);
		}

		if (level.time >= is->came + sf_spawning[row].often)
		{
			SF_OneComes(player);
		}
	}
}

/* What a frame changes (g_state.c) */
void
SF_VisitAlarm(void (*visit)(void *, void *, int), void *ctx)
{
	visit(ctx, &sf_rate_known, (int)sizeof(sf_rate_known));
	visit(ctx, sf_seen, (int)sizeof(sf_seen));
}
