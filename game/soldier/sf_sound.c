/*
 * This file is part of vitaQuakeII and is distributed under the terms of
 * the GNU General Public License, version 2 or later (see LICENSE).
 */

/* Soldier of Fortune: what is heard of a level (qcommon/soundsets.h) - of
 * its parts, of things in it and of its doors - and which music. */

#include "../header/local.h"
#include "../../qcommon/soundsets.h"

#define DIGITS (SOUNDSETS_MAX / 4)

/* what the player's stat holds: his area, and the music's mode over it */
#define AREA(client) ((client)->ps.stats[STAT_SOUNDS] & 255)
#define MODE(client) (((client)->ps.stats[STAT_SOUNDS] >> 8) & 255)

static char sf_here[2][DIGITS + 1]; /* the sets there are in the level */
static int sf_asked; /* the mode a script asked for, till the next frame */
static int sf_musicsince; /* (in the level's frames) */

static void
SF_SetSounds(gclient_t *client, int area, int mode)
{
	client->ps.stats[STAT_SOUNDS] = (short)((area & 255) | ((mode & 127) << 8));
}

/* the number of a set the level has now */
static int
SF_SoundSet(int group, const char *name)
{
	int number = SoundSets_Load() ? SoundSets_Find(group, name) : -1, bit, c;

	if (number >= 0)
	{
		bit = number;
		c = sf_here[group][bit / 4];
		c = (c >= 'a') ? c - 'a' + 10 : c - '0';

		if (!(c & (1 << (bit & 3))))
		{
			c |= 1 << (bit & 3);
			sf_here[group][bit / 4] = "0123456789abcdef"[c];
			gi.configstring(CS_SOUNDSETS + group, sf_here[group]);
		}
	}

	return number;
}

void
SF_LevelSounds(const char *music, int start)
{
	char name[MAX_QPATH];
	int i;

	for (i = 0; i < 2; i++)
	{
		memset(sf_here[i], '0', DIGITS);
		sf_here[i][DIGITS] = 0;
		gi.configstring(CS_SOUNDSETS + i, sf_here[i]);
	}

	sf_musicsince = 0;
	sf_asked = start ? MUSIC_ACTION + start : 0;
	Q_strlcpy(name, music ? music : "", sizeof(name));
	gi.configstring(CS_MUSICSET, name);
}

/* a door, a lift or a button: its set's first sound as it begins to move,
 * the second as it does and the third as it stops */
void
SF_MoverSounds(edict_t *ent)
{
	const soundset_t *set;
	const char *wave;
	int *sounds[3], i;

	if ((ent->movetype != MOVETYPE_PUSH) && (ent->movetype != MOVETYPE_STOP))
	{
		return;
	}

	sounds[0] = &ent->moveinfo.sound_start;
	sounds[1] = &ent->moveinfo.sound_middle;
	sounds[2] = &ent->moveinfo.sound_end;
	set = (st.soundname && SoundSets_Load()) ?
		SoundSets_Get(SOUNDSETS_MOVER, SoundSets_Find(SOUNDSETS_MOVER, st.soundname)) : NULL;

	for (i = 0; i < 3; i++)
	{
		wave = SoundSets_Wave(SoundSets_Pick(set, i));
		*sounds[i] = wave ? gi.soundindex((char *)wave) : 0;
	}
}

/* func_ambientset: whoever uses it is in another part of the level */
void
SF_AreaUse(edict_t *self, edict_t *other, edict_t *activator)
{
	if (activator && activator->inuse && activator->client)
	{
		SF_SetSounds(activator->client, self->count, MODE(activator->client));
	}
}

void
SF_SoundGenUse(edict_t *self, edict_t *other, edict_t *activator)
{
	self->s.sound = self->s.sound ? 0 : self->count + 1;
	gi.linkentity(self);
}

/* trigger_sound: a shot, or what is as loud, near enough sets it off */
void
SF_Noise(const vec3_t where)
{
	edict_t *ent = NULL;
	vec3_t v;

	if (deathmatch->value)
	{
		return;
	}

	while ((ent = G_Find(ent, FOFS(classname), "trigger_sound")) != NULL)
	{
		VectorSubtract(where, ent->s.origin, v);

		if (VectorLength(v) <= (ent->health ? ent->health : 128))
		{
			ent->classname = "freed trigger_sound"; /* (once) */
			G_UseTargets(ent, ent);

			if (ent->inuse)
			{
				G_FreeEdict(ent);
			}
		}
	}
}

/* less than 0: as it is with the player; else a piece of the level's */
void
SF_Music(int piece)
{
	/* (it may be before the player has come into the level) */
	sf_asked = (piece < 0) ? MUSIC_CALM : MUSIC_ACTION + piece;
}

/* he is shot at */
void
SF_Danger(edict_t *player)
{
	int mode;

	if (!sof_active || !player || !player->client)
	{
		return;
	}

	mode = MODE(player->client);

	if ((mode == MUSIC_NONE) || (mode == MUSIC_CALM) || (mode == MUSIC_ACTION))
	{
		SF_SetSounds(player->client, AREA(player->client), MUSIC_ACTION);
		sf_musicsince = level.framenum;
	}
}

/* once a frame for each player: is there a fight */
void
SF_SoundsFrame(edict_t *ent)
{
	int mode = MODE(ent->client), score = 0, i;
	edict_t *who;
	vec3_t v;

	if (sf_asked)
	{
		SF_SetSounds(ent->client, AREA(ent->client), sf_asked);
		sf_asked = 0;
		sf_musicsince = level.framenum;
		return;
	}

	if ((mode != MUSIC_NONE) && (mode != MUSIC_CALM) &&
		((mode != MUSIC_ACTION) || (level.framenum < sf_musicsince + 40)))
	{
		return;
	}

	for (i = 1; i < globals.num_edicts; i++)
	{
		who = &g_edicts[i];

		if (!who->inuse || !(who->svflags & SVF_MONSTER) || (who->health <= 0) || (who->enemy != ent))
		{
			continue;
		}

		VectorSubtract(who->s.origin, ent->s.origin, v);
		score += (VectorLength(v) < 600) ? 4 : 0;
	}

	if (score)
	{
		score += (ent->health < 50) ? 2 : 0;
		score += (ent->health < 25) ? 2 : 0;
	}

	i = (score >= 9) ? MUSIC_ACTION : MUSIC_CALM;

	if (i != mode)
	{
		SF_SetSounds(ent->client, AREA(ent->client), i);
		sf_musicsince = level.framenum;
	}
}

qboolean
SF_SpawnSound(edict_t *ent)
{
	qboolean area = !strcmp(ent->classname, "func_ambientset"),
		point = !strcmp(ent->classname, "environ_soundgen");

	if (area || point)
	{
		ent->count = SF_SoundSet(area ? SOUNDSETS_AREA : SOUNDSETS_POINT, st.soundname);

		if (ent->count < 0)
		{
			G_FreeEdict(ent);
			return true;
		}
	}
	else if (strcmp(ent->classname, "trigger_sound"))
	{
		return false;
	}

	ent->movetype = MOVETYPE_NONE;
	ent->solid = SOLID_NOT;
	VectorSet(ent->mins, -5, -5, -7);
	VectorSet(ent->maxs, 5, 5, 12);
	ent->use = area ? SF_AreaUse : point ? SF_SoundGenUse : NULL;

	if (point)
	{
		ent->s.modelindex4 = SOUNDSETS_ENTITY;
		ent->s.sound = ent->spawnflags ? 0 : ent->count + 1;
	}
	else
	{
		ent->svflags |= SVF_NOCLIENT;
	}

	gi.linkentity(ent);
	return true;
}

/* What a frame changes (g_state.c) */
void
SF_VisitSound(void (*visit)(void *, void *, int), void *ctx)
{
	visit(ctx, &sf_asked, (int)sizeof(sf_asked));
	visit(ctx, &sf_musicsince, (int)sizeof(sf_musicsince));
	visit(ctx, &sf_here, (int)sizeof(sf_here));
}
