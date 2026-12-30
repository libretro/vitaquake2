/*
 * The client's part of a save state (qcommon/savestate.c).
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 */
#include "client.h"
#include "cdaudio.h"
#include "../qcommon/savestate.h"

/* The menus are not in a state, nor is what is typed into the console: a frame
 * that is run ahead has neither up (CL_InPlay). Whether one was when a state
 * was saved is, so that it can be told from what there is now. */
static int	was_dest;
static int	was_track;

int CL_InPlay (void)
{
	return cls.state == ca_active && cls.key_dest == key_game
		&& Com_ServerState () == (cls.netchan.remote_address.type == NA_LOOPBACK ? 2 /* ss_game */ : 0)
		&& cl.refresh_prepped && cl.cinematictime <= 0 && !cls.disable_screen;
}

int CL_Starting (void)
{
	return (Com_ServerState () || cls.state > ca_disconnected) && (cls.state != ca_active || (!cl.refresh_prepped && cl.cinematictime <= 0));
}

void CL_StateLoading (void)
{
	was_dest = cls.key_dest;
	was_track = atoi (cl.configstrings[CS_CDTRACK]);
}

void CL_StateLoaded (ss_use_t use)
{
	int		dest = cls.key_dest, track;

	if (use == SS_AHEAD)
		return;
	if (dest != key_game && was_dest == key_game)
		/* (saved in a menu, and there is none now: the game goes on) */
		M_ForceMenuOff ();
	else if (dest == key_game && was_dest != key_game)
	{
		cls.key_dest = was_dest;
		M_ForceMenuOff ();
	}
	else
		cls.key_dest = was_dest;

	track = atoi (cl.configstrings[CS_CDTRACK]);
	if (track != was_track && cl.refresh_prepped)
		CDAudio_Play (track, true);
}

/* What was loaded for the level, by where it is */
unsigned CL_StateWorld (unsigned hash)
{
	hash = SS_Hash (hash, cl.model_draw, sizeof(cl.model_draw));
	hash = SS_Hash (hash, cl.sound_precache, sizeof(cl.sound_precache));
	hash = SS_Hash (hash, cl.image_precache, sizeof(cl.image_precache));
	return SS_Hash (hash, &cl.servercount, sizeof(cl.servercount));
}

void CL_VisitState (ss_visit_t visit, void *ctx)
{
	/* (a film goes on, as does what it is read from) */
	SS_SPAN (cl, client_state_t, timeoutcount, cinematic_file);
	SS_TAIL (cl, client_state_t, attractloop);
	SS_SPAN (cls, client_static_t, state, download);
	SS_VAR (cl_entities);
	SS_VAR (cl_parse_entities);
}
