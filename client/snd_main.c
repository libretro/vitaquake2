/*
 * The sound system: what is registered, what has been asked to play,
 * what is playing and from where it is heard. snd_mix.c turns the
 * voices into a frame of sound; snd_sample.c loads what they play.
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 */
#include "client.h"
#include "../qcommon/savestate.h"
#include "snd_loc.h"
#include "snd_kernel.h"
#include "../qcommon/soundsets.h"

/* only begin attenuating sound volumes when outside the FULLVOLUME range */
#define		SOUND_FULLVOLUME	80
#define		SOUND_LOOPATTENUATE	0.003

static int			s_registration_sequence;
static qboolean		s_registering;
static qboolean		sound_started;

s_voice_t	s_voices[S_MAX_VOICES];
unsigned	s_time;
int			s_rate;

static vec3_t		listener_origin;
static vec3_t		listener_right;

/* during registration it is possible to have more sounds
 * than could actually be referenced during gameplay,
 * because we don't want to free anything until we are
 * sure we won't need it. */
#define		MAX_SFX		(MAX_SOUNDS*2)
static sfx_t		known_sfx[MAX_SFX];
static int			num_sfx;

#define		MAX_PLAYSOUNDS	128
static playsound_t	s_playsounds[MAX_PLAYSOUNDS];
static playsound_t	s_freeplays;
playsound_t			s_pendingplays;

static int			s_beginofs;

cvar_t		*s_volume;
cvar_t		*s_show;
cvar_t		*s_music_volume;
static cvar_t	*s_khz;

static void S_Play (void);
static void S_SoundList (void);
static void S_SoundInfo_f (void);

/* ==================================================================== */

static void S_SoundInfo_f (void)
{
	int		i, playing = 0;

	if (!sound_started)
	{
		Com_Printf ("sound system not started\n");
		return;
	}
	for (i = 0; i < S_MAX_VOICES; i++)
		if (s_voices[i].sfx)
			playing++;
	Com_Printf ("%5d Hz, stereo\n", s_rate);
	Com_Printf ("%5d of %d voices playing\n", playing, S_MAX_VOICES);
	Com_Printf ("%5u frames mixed\n", s_time);
}

void S_Init (void)
{
	cvar_t	*cv;

	Com_Printf ("------- sound initialization -------\n");

	cv = Cvar_Get ("s_initsound", "1", 0);
	if (!cv->value)
		Com_Printf ("not initializing.\n");
	else
	{
		s_volume = Cvar_Get ("s_volume", "0.7", CVAR_ARCHIVE);
		s_khz = Cvar_Get ("s_khz", "48000", CVAR_ARCHIVE);
		s_show = Cvar_Get ("s_show", "0", 0);
		s_music_volume = Cvar_Get ("cd_volume", "0.5", CVAR_ARCHIVE);

		Cmd_AddCommand ("play", S_Play);
		Cmd_AddCommand ("stopsound", S_StopAllSounds);
		Cmd_AddCommand ("soundlist", S_SoundList);
		Cmd_AddCommand ("soundinfo", S_SoundInfo_f);

		s_rate = audio_sample_rate;
		Cvar_SetValue ("s_khz", (float)s_rate);

		sound_started = true;
		num_sfx = 0;
		s_time = 0;
		s_beginofs = 0;

		Com_Printf ("sound sampling rate: %i\n", s_rate);

		S_StopAllSounds ();
	}

	Com_Printf ("------------------------------------\n");
}

static void S_FreeSfx (sfx_t *sfx)
{
	int		i;
	playsound_t	*ps, *next;

	/* nothing is left playing, or waiting to, from what goes */
	for (i = 0; i < S_MAX_VOICES; i++)
		if (s_voices[i].sfx == sfx)
			S_VoiceEnd (&s_voices[i]);
	for (ps = s_pendingplays.next; ps != &s_pendingplays; ps = next)
	{
		next = ps->next;
		if (ps->sfx == sfx)
		{
			ps->prev->next = ps->next;
			ps->next->prev = ps->prev;
			ps->next = s_freeplays.next;
			s_freeplays.next->prev = ps;
			ps->prev = &s_freeplays;
			s_freeplays.next = ps;
		}
	}
	for (i = 0; i < num_sfx; i++)
		if (known_sfx[i].alias == sfx)
			known_sfx[i].alias = NULL;
	if (sfx->block)
		Z_Free (sfx->block);
	memset (sfx, 0, sizeof(*sfx));
}

void S_Shutdown (void)
{
	int		i;

	if (!sound_started)
		return;

	S_StopAllSounds ();
	S_FreeSets ();
	sound_started = false;

	Cmd_RemoveCommand ("play");
	Cmd_RemoveCommand ("stopsound");
	Cmd_RemoveCommand ("soundlist");
	Cmd_RemoveCommand ("soundinfo");

	for (i = 0; i < num_sfx; i++)
		if (known_sfx[i].name[0])
			S_FreeSfx (&known_sfx[i]);
	num_sfx = 0;
	S_MixForget ();
}

/* ====================================================================
 * Registration
 * ==================================================================== */

sfx_t *S_FindName (char *name, qboolean create)
{
	int		i;
	sfx_t	*sfx;

	if (!name)
		Com_Error (ERR_FATAL, "S_FindName: NULL\n");
	if (!name[0])
		Com_Error (ERR_FATAL, "S_FindName: empty name\n");
	if (strlen(name) >= MAX_QPATH)
		Com_Error (ERR_FATAL, "Sound name too long: %s", name);

	for (i = 0; i < num_sfx; i++)
		if (!strcmp (known_sfx[i].name, name))
			return &known_sfx[i];

	if (!create)
		return NULL;

	for (i = 0; i < num_sfx; i++)
		if (!known_sfx[i].name[0])
			break;
	if (i == num_sfx)
	{
		if (num_sfx == MAX_SFX)
			Com_Error (ERR_FATAL, "S_FindName: out of sfx_t");
		num_sfx++;
	}

	sfx = &known_sfx[i];
	memset (sfx, 0, sizeof(*sfx));
	strcpy (sfx->name, name);
	sfx->registration_sequence = s_registration_sequence;
	return sfx;
}

void S_BeginRegistration (void)
{
	s_registration_sequence++;
	s_registering = true;
}

sfx_t *S_RegisterSound (char *name)
{
	sfx_t	*sfx;

	if (!sound_started)
		return NULL;
	sfx = S_FindName (name, true);
	sfx->registration_sequence = s_registration_sequence;
	if (!s_registering)
		S_LoadSound (sfx);
	return sfx;
}

/* What a sound a player model makes ("*pain100_1.wav") plays for the
 * model of @ent, or of no one in particular (@ent NULL): the model's
 * own if it has one, the male's if not. Found once and remembered. */
static sfx_t *S_RegisterSexedSound (entity_state_t *ent, char *base)
{
	int		n;
	char	*p;
	sfx_t	*sfx, *male;
	RFILE	*f;
	char	model[MAX_QPATH];
	char	sexed[MAX_QPATH];
	char	fallback[MAX_QPATH];

	/* determine what model the client is using */
	model[0] = 0;
	if (ent)
	{
		n = CS_PLAYERSKINS + ent->number - 1;
		if (n >= CS_PLAYERSKINS && n < CS_PLAYERSKINS + MAX_CLIENTS && cl.configstrings[n][0])
		{
			p = strchr (cl.configstrings[n], '\\');
			if (p)
			{
				strncpy (model, p + 1, sizeof(model) - 1);
				model[sizeof(model) - 1] = 0;
				p = strchr (model, '/');
				if (p)
					*p = 0;
			}
		}
	}
	/* if we can't figure it out, they're male */
	if (!model[0])
		strcpy (model, "male");

	Com_sprintf (sexed, sizeof(sexed), "#players/%s/%s", model, base + 1);
	sfx = S_FindName (sexed, false);
	if (sfx)
	{
		sfx->registration_sequence = s_registration_sequence;
		if (sfx->alias)
			sfx->alias->registration_sequence = s_registration_sequence;
		return sfx;
	}
	FS_FOpenFile (&sexed[1], &f);
	if (f)
	{
		FS_FCloseFile (f);
		return S_RegisterSound (sexed);
	}
	/* no: the male sound in the pak0.pak stands in for it */
	Com_sprintf (fallback, sizeof(fallback), "player/male/%s", base + 1);
	male = S_RegisterSound (fallback);
	sfx = S_FindName (sexed, true);
	sfx->alias = male;
	return sfx;
}

void S_EndRegistration (void)
{
	int		i, j;
	sfx_t	*sfx;

	/* a player model's sounds are named by what they are, not whose:
	 * what they will play is found now, not at the first cry of pain */
	for (i = 0; i < num_sfx; i++)
	{
		sfx = &known_sfx[i];
		if (sfx->name[0] != '*' || sfx->registration_sequence != s_registration_sequence)
			continue;
		S_RegisterSexedSound (NULL, sfx->name);
		/* (every player there is: entity n + 1 is client n's) */
		for (j = 0; j < MAX_CLIENTS; j++)
			if (cl.configstrings[CS_PLAYERSKINS + j][0])
			{
				entity_state_t	who;
				memset (&who, 0, sizeof(who));
				who.number = j + 1;
				S_RegisterSexedSound (&who, sfx->name);
			}
	}

	/* free any sounds not from this registration sequence */
	for (i = 0, sfx = known_sfx; i < num_sfx; i++, sfx++)
	{
		if (!sfx->name[0])
			continue;
		if (sfx->registration_sequence != s_registration_sequence)
			S_FreeSfx (sfx);
	}

	/* load everything in */
	for (i = 0, sfx = known_sfx; i < num_sfx; i++, sfx++)
	{
		if (!sfx->name[0])
			continue;
		S_LoadSound (sfx);
	}

	s_registering = false;
}

/* ====================================================================
 * Voices
 * ==================================================================== */

void S_VoiceEnd (s_voice_t *v)
{
	sfx_t	*sfx = v->sfx;

	if (sfx && sfx->samples && v->pos >= 0 && v->pos < sfx->length && !v->start)
	{
		int		d = sfx->samples[v->pos];
		S_DeclickAdd (d * SK_GAIN (v->gain[0]), d * SK_GAIN (v->gain[1]));
	}
	memset (v, 0, sizeof(*v));
}

/* A voice for a sound of @entnum on its @entchannel: the one that sound
 * of it is on now, or the one with the least left to play */
static s_voice_t *S_PickVoice (int entnum, int entchannel)
{
	int			i, first_to_die = -1, life_left = 0x7fffffff;
	s_voice_t	*v;

	if (entchannel < 0)
		Com_Error (ERR_DROP, "S_PickVoice: entchannel<0");

	for (i = 0; i < S_MAX_VOICES; i++)
	{
		int		life;

		v = &s_voices[i];
		/* channel 0 never overrides; anything else always does a sound
		 * from the same entity on the same channel */
		if (entchannel != 0 && v->sfx && !v->autosound && v->entnum == entnum && v->entchannel == entchannel)
		{
			first_to_die = i;
			break;
		}
		/* don't let monster sounds override player sounds */
		if (v->sfx && v->entnum == cl.playernum + 1 && entnum != cl.playernum + 1)
			continue;
		if (!v->sfx)
			life = -1;
		else if (v->autosound || v->sfx->loopstart >= 0)
			life = 0x7ffffffe;
		else
			life = v->sfx->length - v->pos;
		if (life < life_left)
		{
			life_left = life;
			first_to_die = i;
		}
	}
	if (first_to_die == -1)
		return NULL;
	v = &s_voices[first_to_die];
	S_VoiceEnd (v);
	return v;
}

/* How loud, from 0 to @master_vol << 8, something at @origin is on each
 * side: in 256ths of a volume step, so what is far off fades out and
 * does not drop from one level to the next */
void S_SpatializeOrigin (vec3_t origin, float master_vol, float dist_mult, int *left_vol, int *right_vol)
{
	vec_t		dot, dist, lscale, rscale, scale;
	vec3_t		source_vec;

	if (cls.state != ca_active)
	{
		*left_vol = *right_vol = 255 * 256;
		return;
	}

	VectorSubtract (origin, listener_origin, source_vec);
	dist = VectorNormalize (source_vec);
	dist -= SOUND_FULLVOLUME;
	if (dist < 0)
		dist = 0;			/* close enough to be at full volume */
	dist *= dist_mult;		/* different attenuation levels */

	dot = DotProduct (listener_right, source_vec);
	if (!dist_mult)
	{	/* no attenuation = no spatialization */
		rscale = 1.0;
		lscale = 1.0;
	}
	else
	{
		rscale = 0.5 * (1.0 + dot);
		lscale = 0.5 * (1.0 - dot);
	}

	scale = (1.0 - dist) * rscale;
	*right_vol = (int)(master_vol * scale * 256.0);
	if (*right_vol < 0)
		*right_vol = 0;

	scale = (1.0 - dist) * lscale;
	*left_vol = (int)(master_vol * scale * 256.0);
	if (*left_vol < 0)
		*left_vol = 0;
}

static int S_MasterVolume (void)
{
	int		vol = (int)(s_volume->value * 256);
	if (vol < 0)
		vol = 0;
	if (vol > 256)
		vol = 256;
	return vol;
}

static void S_Spatialize (s_voice_t *v)
{
	vec3_t		origin;
	int			i, master = S_MasterVolume ();

	if (v->entnum == cl.playernum + 1)
	{	/* anything coming from the view entity will always be full volume */
		v->vol[0] = v->vol[1] = v->master_vol * 256;
	}
	else
	{
		if (v->fixed_origin)
		{
			VectorCopy (v->origin, origin);
		}
		else
			CL_GetEntitySoundOrigin (v->entnum, origin);
		S_SpatializeOrigin (origin, (float)v->master_vol, v->dist_mult, &v->vol[0], &v->vol[1]);
	}
	for (i = 0; i < 2; i++)
	{
		if (v->vol[i] > 255 * 256)
			v->vol[i] = 255 * 256;
		v->target[i] = (v->vol[i] * master) >> 8;
	}
}

/* ====================================================================
 * Sounds asked for
 * ==================================================================== */

static playsound_t *S_AllocPlaysound (void)
{
	playsound_t	*ps = s_freeplays.next;

	if (ps == &s_freeplays)
		return NULL;		/* no free playsounds */
	ps->prev->next = ps->next;
	ps->next->prev = ps->prev;
	return ps;
}

static void S_FreePlaysound (playsound_t *ps)
{
	ps->prev->next = ps->next;
	ps->next->prev = ps->prev;

	ps->next = s_freeplays.next;
	s_freeplays.next->prev = ps;
	ps->prev = &s_freeplays;
	s_freeplays.next = ps;
}

/* The mixer's clock has reached @ps: it gets a voice. A sound starts at
 * the gain it is heard at, not from nothing: its attack is its own. */
void S_IssuePlaysound (playsound_t *ps)
{
	s_voice_t	*v;
	sfx_t		*sfx = S_LoadSound (ps->sfx);
	int			start = (int)(ps->begin - s_time);

	if (s_show->value)
		Com_Printf ("Issue %u\n", ps->begin);
	v = sfx ? S_PickVoice (ps->entnum, ps->entchannel) : NULL;
	if (v)
	{
		if (ps->attenuation == ATTN_STATIC)
			v->dist_mult = ps->attenuation * 0.001;
		else
			v->dist_mult = ps->attenuation * 0.0005;
		v->master_vol = ps->volume;
		v->entnum = ps->entnum;
		v->entchannel = ps->entchannel;
		v->sfx = sfx;
		VectorCopy (ps->origin, v->origin);
		v->fixed_origin = ps->fixed_origin;
		v->pos = 0;
		v->start = start > 0 ? start : 0;
		S_Spatialize (v);
		v->gain[0] = v->target[0];
		v->gain[1] = v->target[1];
	}
	S_FreePlaysound (ps);
}

/*
====================
S_StartSound

Validates the parms and ques the sound up
if pos is NULL, the sound will be dynamically sourced from the entity
Entchannel 0 will never override a playing sound
====================
*/
void S_StartSound (vec3_t origin, int entnum, int entchannel, sfx_t *sfx, float fvol, float attenuation, float timeofs)
{
	playsound_t	*ps, *sort;
	unsigned	start;
	int			server;

	if (!sound_started || !sfx)
		return;
	if (sfx->name[0] == '*')
	{
		if (entnum < 0 || entnum >= MAX_EDICTS)
			return;
		sfx = S_RegisterSexedSound (&cl_entities[entnum].current, sfx->name);
	}
	/* make sure the sound is loaded */
	if (!S_LoadSound (sfx))
		return;

	ps = S_AllocPlaysound ();
	if (!ps)
		return;

	if (origin)
	{
		VectorCopy (origin, ps->origin);
		ps->fixed_origin = true;
	}
	else
		ps->fixed_origin = false;

	ps->entnum = entnum;
	ps->entchannel = entchannel;
	ps->attenuation = attenuation;
	ps->volume = (int)(fvol * 255);
	ps->sfx = sfx;

	/* the server's clock in frames of sound, kept in step with the
	 * mixer's: a sound sent with an offset starts that long after the
	 * server frame it came in */
	server = (int)(cl.frame.servertime * 0.001 * s_rate);
	start = (unsigned)server + (unsigned)s_beginofs;
	if ((int)(start - s_time) < 0)
	{
		start = s_time;
		s_beginofs = (int)(start - (unsigned)server);
	}
	else if ((int)(start - s_time) > (int)(0.3 * s_rate))
	{
		start = s_time + (unsigned)(0.1 * s_rate);
		s_beginofs = (int)(start - (unsigned)server);
	}
	else
		s_beginofs -= 10;

	if (!timeofs)
		ps->begin = s_time;
	else
		ps->begin = start + (unsigned)(int)(timeofs * s_rate);

	/* sort into the pending sound list */
	for (sort = s_pendingplays.next;
		sort != &s_pendingplays && (int)(sort->begin - ps->begin) < 0;
		sort = sort->next)
			;

	ps->next = sort;
	ps->prev = sort->prev;
	ps->next->prev = ps;
	ps->prev->next = ps;
}

void S_StartLocalSound (char *sound)
{
	sfx_t	*sfx;

	if (!sound_started)
		return;

	sfx = S_RegisterSound (sound);
	if (!sfx)
	{
		Com_Printf ("S_StartLocalSound: can't cache %s\n", sound);
		return;
	}
	S_StartSound (NULL, cl.playernum + 1, 0, sfx, 1, 1, 0);
}

void S_StopAllSounds (void)
{
	int		i;

	if (!sound_started)
		return;

	/* clear all the playsounds */
	memset (s_playsounds, 0, sizeof(s_playsounds));
	s_freeplays.next = s_freeplays.prev = &s_freeplays;
	s_pendingplays.next = s_pendingplays.prev = &s_pendingplays;

	for (i = 0; i < MAX_PLAYSOUNDS; i++)
	{
		s_playsounds[i].prev = &s_freeplays;
		s_playsounds[i].next = s_freeplays.next;
		s_playsounds[i].prev->next = &s_playsounds[i];
		s_playsounds[i].next->prev = &s_playsounds[i];
	}

	for (i = 0; i < S_MAX_VOICES; i++)
		S_VoiceEnd (&s_voices[i]);
	S_MixReset ();
}

/*
==================
S_AddLoopSounds

Entities with a ->sound field will generated looped sounds
that are automatically started, stopped, and merged together
as the entities are sent to the client. A voice is kept for each sound
for as long as some entity makes it: its gain moves with the entities,
and it starts and ends by that gain rising from and falling to nothing.
==================
*/
/* (what is in the level to be heard says how loud it is) */
static void S_SpatializeLoop (entity_state_t *ent, int *left, int *right)
{
	float	volume = 255, fade = SOUND_LOOPATTENUATE;

	CL_H2EffectSound (ent, &volume, &fade);
	S_SpatializeOrigin (ent->origin, volume, fade, left, right);
}

void S_LoopVoice (sfx_t *sfx, int left, int right)
{
	int			k, master = S_MasterVolume ();
	s_voice_t	*v = NULL;

	/* the voice it has, or a new one */
	for (k = 0; k < S_MAX_VOICES; k++)
		if (s_voices[k].autosound && s_voices[k].sfx == sfx)
		{
			v = &s_voices[k];
			break;
		}
	if (!v)
	{
		v = S_PickVoice (0, 0);
		if (!v)
			return;
		v->autosound = true;
		v->sfx = sfx;
		/* (the same place in it whenever it starts, as the clock
		 * has it) */
		v->pos = (int)(s_time % (unsigned)sfx->length);
	}
	if (v->seen)
	{
		left += v->vol[0];
		right += v->vol[1];
	}
	v->seen = true;
	v->vol[0] = left > 255 * 256 ? 255 * 256 : left;
	v->vol[1] = right > 255 * 256 ? 255 * 256 : right;
	v->target[0] = (v->vol[0] * master) >> 8;
	v->target[1] = (v->vol[1] * master) >> 8;
}

static void S_AddLoopSounds (void)
{
	int			i, j;
	int			sounds[MAX_EDICTS];
	int			left, right, left_total, right_total;
	sfx_t		*sfx;
	int			num;
	entity_state_t	*ent;

	if (cl_paused->value || cls.state != ca_active || !cl.sound_prepped)
		return;

	for (i = 0; i < cl.frame.num_entities && i < MAX_EDICTS; i++)
	{
		num = (cl.frame.parse_entities + i) & (MAX_PARSE_ENTITIES - 1);
		ent = &cl_parse_entities[num];
		/* (what stands for a set of sounds is snd_sets.c's) */
		sounds[i] = cl.sof && ent->modelindex4 == SOUNDSETS_ENTITY ? 0 : ent->sound;
	}

	for (i = 0; i < cl.frame.num_entities && i < MAX_EDICTS; i++)
	{
		if (!sounds[i])
			continue;

		sfx = S_LoadSound (cl.sound_precache[sounds[i]]);
		if (!sfx)
			continue;		/* bad sound effect */

		num = (cl.frame.parse_entities + i) & (MAX_PARSE_ENTITIES - 1);
		ent = &cl_parse_entities[num];

		/* find the total contribution of all sounds of this type */
		S_SpatializeLoop (ent, &left_total, &right_total);
		for (j = i + 1; j < cl.frame.num_entities && j < MAX_EDICTS; j++)
		{
			if (sounds[j] != sounds[i])
				continue;
			sounds[j] = 0;	/* don't check this again later */

			num = (cl.frame.parse_entities + j) & (MAX_PARSE_ENTITIES - 1);
			ent = &cl_parse_entities[num];

			S_SpatializeLoop (ent, &left, &right);
			left_total += left;
			right_total += right;
		}

		if (left_total == 0 && right_total == 0)
			continue;		/* not audible */

		S_LoopVoice (sfx, left_total, right_total);
	}
}

/* Cinematic streaming and voice over network */
void S_RawSamples (int samples, int rate, int width, int channels, byte *data)
{
	if (!sound_started)
		return;
	S_MixRaw (samples, rate, width, channels, data);
}

qboolean S_Muted (void)
{
	/* if the loading plaque is up, nothing is heard: the frames it is
	 * up for are long */
	return !sound_started || cls.disable_screen;
}

/*
============
S_Update

Called once each time through the main loop: where everything playing
is heard from now. The frame of sound itself is mixed by S_Render.
============
*/
void S_Update (vec3_t origin, vec3_t forward, vec3_t right, vec3_t up)
{
	int			i, total;
	s_voice_t	*v;

	(void)forward;
	(void)up;
	if (!sound_started)
		return;

	VectorCopy (origin, listener_origin);
	VectorCopy (right, listener_right);

	for (i = 0, v = s_voices; i < S_MAX_VOICES; i++, v++)
	{
		if (!v->sfx)
			continue;
		if (v->autosound)
		{
			v->seen = false;
			continue;
		}
		S_Spatialize (v);
		/* (out of earshot: it does not come back) */
		if (!v->vol[0] && !v->vol[1])
			S_VoiceEnd (v);
	}

	S_AddLoopSounds ();
	S_UpdateSets (listener_origin);

	/* a looping sound no entity makes any more falls silent, and its
	 * voice goes when it has */
	for (i = 0, v = s_voices; i < S_MAX_VOICES; i++, v++)
	{
		if (!v->sfx || !v->autosound || v->seen)
			continue;
		v->target[0] = v->target[1] = 0;
		if (!v->gain[0] && !v->gain[1])
			memset (v, 0, sizeof(*v));
	}

	if (s_show->value)
	{
		total = 0;
		for (i = 0, v = s_voices; i < S_MAX_VOICES; i++, v++)
			if (v->sfx && (v->vol[0] || v->vol[1]))
			{
				Com_Printf ("%3i %3i %s\n", v->vol[0] >> 8, v->vol[1] >> 8, v->sfx->name);
				total++;
			}
		Com_Printf ("----(%i)---- mixed: %u\n", total, s_time);
	}
}

/* ====================================================================
 * console functions
 * ==================================================================== */

static void S_Play (void)
{
	int		i;
	char	name[256];
	sfx_t	*sfx;

	for (i = 1; i < Cmd_Argc (); i++)
	{
		if (strlen (Cmd_Argv (i)) > sizeof(name) - 8)
			continue;
		strcpy (name, Cmd_Argv (i));
		if (!strrchr (Cmd_Argv (i), '.'))
			strcat (name, ".wav");
		if (strlen (name) >= MAX_QPATH)
			continue;
		sfx = S_RegisterSound (name);
		S_StartSound (NULL, cl.playernum + 1, 0, sfx, 1.0, 1.0, 0);
	}
}

static void S_SoundList (void)
{
	int		i;
	sfx_t	*sfx;
	int		size, total = 0;

	for (sfx = known_sfx, i = 0; i < num_sfx; i++, sfx++)
	{
		if (!sfx->registration_sequence)
			continue;
		if (sfx->samples)
		{
			size = sfx->length * (int)sizeof(short);
			total += size;
			Com_Printf ("%c %6i : %s\n", sfx->loopstart >= 0 ? 'L' : ' ', size, sfx->name);
		}
		else if (sfx->name[0] == '*')
			Com_Printf ("  placeholder : %s\n", sfx->name);
		else if (sfx->alias)
			Com_Printf ("  plays %s : %s\n", sfx->alias->name, sfx->name);
		else
			Com_Printf ("  not loaded  : %s\n", sfx->name);
	}
	Com_Printf ("Total resident: %i\n", total);
}

/* Which sounds there are is a level's, not a frame's */
void S_VisitState (ss_visit_t visit, void *ctx)
{
	SS_VAR (s_voices);
	SS_VAR (s_time);
	SS_VAR (listener_origin);
	SS_VAR (listener_right);
	SS_VAR (s_playsounds);
	SS_VAR (s_freeplays);
	SS_VAR (s_pendingplays);
	SS_VAR (s_beginofs);
}
