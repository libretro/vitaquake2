/*
 * This file is part of vitaQuakeII and is distributed under the terms of
 * the GNU General Public License, version 2 or later (see LICENSE).
 */

/* Soldier of Fortune: the player's own body, which he throws a shadow with
 * and others see. It is somebody of the level's people (sf_people.c), and
 * which way he moves is all that says what it does: nothing of it is saved. */

#include "../header/local.h"
#include "../../qcommon/ghoulkit.h"
#include "sf_models.h"

/* server/sv_init.c */
int SV_GhoulIndex(char *name);

static const char *body_stands = "STD_IALERT_N_P_N STD_ISTAND_N_A_N";
static const char *body_runs = "STD_RAIM_N_P_2 STD_RGUNUP_N_P_2 STD_R_N_PK_N STD_WNORMAL_N_PK_A STD_ISTAND_N_A_N";
static const char *body_backs = "STD_RBACKAIM_N_P_2 STD_WBACKAIM_N_P_2 STD_R_N_PK_N STD_WNORMAL_N_PK_A STD_ISTAND_N_A_N";
static const char *body_right = "STD_RAIMSTRAF_RT_P_CBN STD_WAIMSTRAF_RT_P_2 STD_R_N_PK_N STD_WNORMAL_N_PK_A STD_ISTAND_N_A_N";
static const char *body_left = "STD_RAIMSTRAF_LT_P_CBN STD_WAIMSTRAF_LT_P_2 STD_R_N_PK_N STD_WNORMAL_N_PK_A STD_ISTAND_N_A_N";
static const char *body_leans[2][2] = {
	{ "STD_HLEANRTSHT_MID_L_2 STD_HLEANRTSHT_MID_A_N STD_ISTAND_N_A_N", "STD_HLEANLTSHT_MID_L_2 STD_HLEANLTSHT_MID_A_N STD_ISTAND_N_A_N" },
	{ "CCH_HLEANRTSHT_MID_L_2 CCH_HLEANRTSHT_MID_A_N STD_ISTAND_N_A_N", "CCH_HLEANLTSHT_MID_L_2 CCH_HLEANLTSHT_MID_A_N STD_ISTAND_N_A_N" }
};
static const char *body_ducks = "CCH_A_FWD_P_2 STD_ISTAND_N_A_N";
static const char *body_lies = "LF_SAUTOFIRE_END_N_N LB_SAUTOFIRE_END_N_N STD_SHEAD_2FRNT_N_N";

/* (as he is dressed in the level's scenes) */
static const char *
SF_BodyName(void)
{
	const char *who = !Q_strncasecmp(level.mapname, "sib", 3) ? "johnsnow" :
		!Q_strncasecmp(level.mapname, "irq", 3) ? "johndesert" : "john";
	const char *of = deathmatch->value ? NULL : SF_MesoOf(level.mapname);

	return va("ghoul/enemy/meso/meso_%s:%s.80", of ? of : "player", who);
}

/* with the level: false: there is no such model */
qboolean
SF_PrecacheBody(void)
{
	vec3_t mins, maxs;
	char name[MAX_QPATH];
	float ms;
	int frames;

	Q_strlcpy(name, SF_BodyName(), sizeof(name));
	return SF_ModelSize(name, mins, maxs, &frames, &ms) && SV_GhoulIndex(name);
}

/* each frame, after all else that is said of him */
void
SF_Body(edict_t *ent)
{
	const char *list = body_stands;
	char name[MAX_QPATH];
	vec3_t forward, right;
	float ms, ahead, aside;
	int first, count, at;

	if (ent->s.modelindex != 255)
	{
		return;
	}

	Q_strlcpy(name, SF_BodyName(), sizeof(name));
	ent->s.angles[PITCH] = ent->s.angles[ROLL] = 0;
	AngleVectors(ent->s.angles, forward, right, NULL);
	ahead = DotProduct(ent->velocity, forward);
	aside = DotProduct(ent->velocity, right);

	if (ent->deadflag)
	{
		list = body_lies;
	}
	else if (SF_Leans(ent, NULL))
	{
		list = body_leans[(ent->client->ps.pmove.pm_flags & PMF_DUCKED) ? 1 : 0][SF_Leans(ent, NULL) > 0];
	}
	else if (ent->client->ps.pmove.pm_flags & PMF_DUCKED)
	{
		list = body_ducks;
	}
	else if (ahead * ahead + aside * aside > 40 * 40)
	{
		list = (fabs(aside) > fabs(ahead) * 1.5f) ? ((aside > 0) ? body_right : body_left) :
			(ahead < 0) ? body_backs : body_runs;
	}

	if (!SF_FindMove(name, list, &first, &count, &ms))
	{
		return;
	}

	at = ent->deadflag ? count - 1 : (int)(level.framenum * (FRAMETIME * 1000) / ms) % count;
	ent->s.frame = first + at;
	ent->s.skinnum = ent->client->pers.weapon ? 0 : PERSON_NOWEAPON;
	ent->s.renderfx = (ent->s.renderfx & ~SF_MODEL_MASK) | ((unsigned)SV_GhoulIndex(name) << SF_MODEL_SHIFT);
	ent->s.modelindex2 = 0;
}
