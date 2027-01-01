/*
 * This file is part of vitaQuakeII and is distributed under the terms of
 * the GNU General Public License, version 2 or later (see LICENSE).
 */

/* Soldier of Fortune: the people. They look for, follow and lose whom they
 * are after as the base game's monsters do (g_ai.c); what they do meanwhile
 * is a sequence of their model's, which also says when a shot is and how far
 * a step brings them on. */

#include "../header/local.h"
#include "../../qcommon/ghoulkit.h"
#include "sf_models.h"
#include "sf_script.h"

/* qcommon/files.c, server/sv_init.c */
int FS_LoadFile(char *path, void **buffer);
int SV_FindIndex(char *name, int start, int max, qboolean create);

#define VOICES_MOST 8 /* of a kind that somebody has */

/* qcommon/ghoulkit.c */
int GhoulKit_Sequence(const char *name, const char *sequence, int *first,
		int *count, float *ms);
qboolean GhoulKit_SequenceAt(const char *name, int sequence, int *first,
		int *count, float *ms);
qboolean GhoulKit_Bolt(const char *name, const char *held, const char *bolt,
		int frame, float m[4][3]);
qboolean GhoulKit_Event(const char *name, int sequence, int n, float *ms,
		const char **type, const char **what);
qboolean GhoulKit_Step(const char *name, int frame, float *step);
const char *GhoulKit_Hit(const char *name, int frame, int skin, const float *start,
		const float *end, float *at);

#define SKIN_NOWEAPON PERSON_NOWEAPON

enum { ARMS_NONE, ARMS_PISTOL, ARMS_AUTO, ARMS_RIFLE, ARMS_SNIPER, ARMS_SHOTGUN, ARMS_LAUNCHER,
	ARMS_JAWS, ARMS_HORNS, ARMS_KINDS };

typedef struct
{
	const char *classname; /* what of it is left */
	int kind;
	int clip, damage;
	float spread, delay, range;
	int burst; /* so often is its sequence played, at most */
	const char *noise;
	const char *flash; /* his shot, as others see it: weapons/othermz */
	const char *held; /* ghoul/enemy/bolt */
} sf_arm_t;

enum { W_NONE, W_PISTOL1, W_PISTOL2, W_MPISTOL, W_ASSAULT, W_SNIPER, W_SLUGGER, W_SHOTGUN, W_MGUN, W_ROCKET, W_MPG, W_FLAME, W_JAWS, W_HORNS, W_PULSE };

static const sf_arm_t sf_arms[] = {
	{ NULL, ARMS_NONE, 0, 0, 0, 0, 0, 0, NULL, NULL, NULL },
	{ "item_weapon_pistol1", ARMS_PISTOL, 18, 45, 0.1f, 0.8f, 1000, 3, "weapons/gpistol/fire.wav",
		"weapons/othermz/pistol1", "ghoul/enemy/bolt/w_pistol1.ghb" },
	{ "item_weapon_pistol2", ARMS_PISTOL, 9, 120, 0.1f, 1.5f, 1000, 1, "weapons/dpistol/fire.wav",
		"weapons/othermz/pistol2", "ghoul/enemy/bolt/w_pistol2.ghb" },
	{ "item_weapon_machinepistol", ARMS_AUTO, 33, 40, 0.3f, 0.6f, 900, 1, "weapons/ipistol/fire.wav",
		"weapons/othermz/machinepistol", "ghoul/enemy/bolt/w_machinepistol.ghb" },
	{ "item_weapon_assault_rifle", ARMS_RIFLE, 40, 45, 0.25f, 0.5f, 1200, 4, "weapons/assault/fire.wav",
		"weapons/othermz/assaultrifle", "ghoul/enemy/bolt/w_assault_rifle.ghb" },
	{ "item_weapon_sniper_rifle", ARMS_SNIPER, 6, 80, 0.02f, 2.5f, 3000, 1, "weapons/sniper/fire.wav",
		"weapons/othermz/sniperenemy", "ghoul/enemy/bolt/w_sniperrifle.ghb" },
	{ "item_weapon_autoshotgun", ARMS_SHOTGUN, 10, 80, 0.1f, 1, 900, 1, "weapons/autoshot/fire.wav",
		"weapons/othermz/autoshot", "ghoul/enemy/bolt/w_autoshotgun.ghb" },
	{ "item_weapon_shotgun", ARMS_SHOTGUN, 8, 40, 0.1f, 2, 600, 1, "weapons/shotgun/fire.wav",
		"weapons/othermz/shotgun", "ghoul/enemy/bolt/w_shotgun.ghb" },
	{ "item_weapon_machinegun", ARMS_RIFLE, 30, 100, 0.2f, 1, 1200, 3, "weapons/mgun/fire.wav",
		"weapons/othermz/machinegun", "ghoul/enemy/bolt/w_machinegun.ghb" },
	{ "item_weapon_rocketlauncher", ARMS_LAUNCHER, 4, 60, 0.02f, 4, 1600, 1, "weapons/rocket/fire.wav",
		"weapons/othermz/rocket", "ghoul/enemy/bolt/w_rocket.ghb" },
	{ NULL, ARMS_SHOTGUN, 100, 100, 0.02f, 5, 900, 1, "weapons/mpg/altfire.wav",
		"weapons/othermz/mpgbeam1", "ghoul/enemy/bolt/w_mpg.ghb" },
	{ NULL, ARMS_RIFLE, 100, 15, 0.1f, 0.2f, 260, 4, "weapons/flamegun/fire.wav", NULL, NULL },
	{ NULL, ARMS_JAWS, 100, 30, 0, 0, 100, 1, NULL, NULL, NULL },
	{ NULL, ARMS_HORNS, 100, 0, 0, 0, 0, 1, NULL, NULL, NULL },
	{ NULL, ARMS_SHOTGUN, 100, 240, 0.02f, 2.5f, 1024, 1, "enemy/dekker/fire.wav",
		"weapons/othermz/gb_dekmz", "ghoul/enemy/bolt/w_mpg.ghb" }
};

/* How somebody fights with each: he backs off from who is nearer than the
 * first, and goes nearer to who is farther than the second. How readily he
 * gets out of the way of shots, and how he stands; how well he shoots with
 * it, and how long he takes till he does, next to others of the place. */
#define FIGHTS_STANDING 1	/* he does not crouch */
#define FIGHTS_AFAR 2		/* he never goes nearer */
#define FIGHTS_LATER 4		/* he does not shoot while he backs off */

static const struct { float close, away, dodges; int how; float aims, waits, settles; } arm_fights[] = {
	{ 0, 0, 0, 0, 0, 0, 0 },
	{ 384, 768, 1, 0, 1, 1, 0.5f },
	{ 384, 768, 1, 0, 0.9f, 1, 0.5f },
	{ 128, 256, 1, 0, 0.35f, 0, 2 },
	{ 192, 448, 1, FIGHTS_STANDING, 0.35f, 0, 2 },
	{ 512, 1024, 0, FIGHTS_AFAR | FIGHTS_LATER, 3, 1, 1 },
	{ 256, 512, 1, 0, 1, 1, 1 },
	{ 96, 192, 0, 0, 0.3f, 1, 1 },
	{ 256, 512, 1, 0, 0.35f, 1, 1.5f },
	{ 256, 768, 0, FIGHTS_STANDING, 1, 1, 1 },
	{ 256, 512, 1, 0, 0.4f, 1, 1 },
	{ 64, 160, 0, FIGHTS_STANDING, 5, 0, 0 },
	{ 0, 0, 0, 0, 0, 0, 0 },
	{ 0, 0, 0, 0, 0, 0, 0 },
	{ 256, 512, 1, FIGHTS_STANDING, 1, 1, 1 }
};

/* (how often who is of a place hits, and in seconds how long he takes to
 * begin to aim, and then to aim as well as he can: the last is all others) */
static const struct { const char *place; float aims, waits, settles; } place_aims[] = {
	{ "m_kos_", 0.2f, 1, 6 }, { "m_sib_", 0.25f, 1, 5 }, { "m_irq_", 0.4f, 1, 3 }, { "m_nyc_", 0.35f, 1, 4 },
	{ "m_afr_", 0.35f, 1, 4 }, { "m_tok_", 0.4f, 0.5f, 3.5f }, { "", 0.4f, 0.5f, 3 }
};

/* (how much each raises the alarm) */
static const float arm_heard[] = {
	0, 0.03f, 0.08f, 0, 0.03f, 0, 0.04f, 0.2f, 0.04f, 0.2f, 0, 0, 0, 0, 0.02f
};

/* ...and as what each is seen to fly */
static const char *arm_tracer[] = {
	NULL, "weapons/world/tracer_s", "weapons/world/tracer_l", "weapons/world/tracer_s", "weapons/world/tracer",
	"weapons/world/tracer_n", NULL, NULL, "weapons/world/tracer_l", NULL, NULL, NULL, NULL, NULL, NULL
};

/* what they do with each kind, the first there is */
static const char *moves_stand[ARMS_KINDS] = {
	"STD_ISTAND_N_A_N STD_IALERT_N_P_N STD_ISTAND_N_MRS_2",
	"STD_IALERT_N_P_N STD_ISTAND_N_A_N STD_A_FWD_P_2 STD_A_FWD_P_CB",
	"STD_IALERT_N_P_N STD_A_FWD_P_2 STD_ISTAND_N_A_N",
	"STD_ISTAND_N_MRS_2 STD_IALERT_N_MRS_2 STD_A_FWD_MS_2 STD_ISTAND_N_A_N",
	"STD_ISTAND_N_MRS_2 STD_IALERT_N_MRS_2 STD_A_FWD_R_2 STD_ISTAND_N_A_N",
	"STD_ISTAND_N_MRS_2 STD_IALERT_N_MRS_2 STD_A_FWD_MS_2 STD_ISTAND_N_A_N",
	"STD_A_FWD_L_2 STD_ISTAND_N_MRS_2 STD_ISTAND_N_A_N",
	"STD_IPANT_N",
	"STD_I_N"
};
static const char *moves_look[ARMS_KINDS] = {
	"STD_ILOOKING_N_A_A STD_ISTRETCH_N_A_A STD_ISHIFT_N_A_N",
	"STD_IALERTLK_LT_P_N STD_IALERTTRN_RT_P_N STD_ILOOKING_N_A_A",
	"STD_IALERTLK_LT_P_N STD_IALERTTRN_RT_P_N STD_ILOOKING_N_A_A",
	"STD_ILOOKING_N_MRS_2 STD_ISTRETCH_N_MRS_2 STD_IALERTLK_RT_MRS_2",
	"STD_ILOOKING_N_MRS_2 STD_ISTRETCH_N_MRS_2 STD_IALERTLK_RT_MRS_2",
	"STD_ILOOKING_N_MRS_2 STD_ISTRETCH_N_MRS_2 STD_IALERTLK_RT_MRS_2",
	"STD_A_FWD_L_2",
	"STD_IBARK_N",
	"STD_ILOOKING_N STD_IMOO_N"
};
static const char *moves_walk[ARMS_KINDS] = {
	"STD_WNORMAL_N_PK_A STD_WATTITUDE_N_PK_A STD_R_N_PK_N STD_WPATROL_N_MRS_2",
	"STD_WNORMAL_N_PK_A STD_WATTITUDE_N_PK_A STD_WAIM_FWD_P_2 STD_R_N_PK_N",
	"STD_WNORMAL_N_PK_A STD_WATTITUDE_N_PK_A STD_WAIM_FWD_P_2 STD_R_N_PK_N",
	"STD_WPATROL_N_MRS_2 STD_WAIM_FWD_MS_2 STD_R_N_MRS_2",
	"STD_WPATROL_N_MRS_2 STD_WAIM_FWD_R_2 STD_R_N_MRS_2",
	"STD_WPATROL_N_MRS_2 STD_WAIM_FWD_MS_2 STD_R_N_MRS_2",
	"STD_W_N_L_2 STD_WAIM_FWD_L_2 STD_RAIM_N_L_2",
	"STD_W_N",
	"STD_W_N"
};
static const char *moves_run[ARMS_KINDS] = {
	"STD_R_N_PK_N STD_RAFRAID_N_N_N",
	"STD_RGUNUP_N_P_2 STD_R_N_PK_N STD_RAIM_N_P_2 STD_WAIM_FWD_P_2",
	"STD_RGUNUP_N_P_2 STD_R_N_PK_N STD_RAIM_N_P_2 STD_WAIM_FWD_P_2",
	"STD_R_N_MRS_2 STD_RAIM_N_MRS_2 STD_WAIM_FWD_MS_2",
	"STD_R_N_MRS_2 STD_RAIM_N_MRS_2 STD_WAIM_FWD_R_2",
	"STD_R_N_MRS_2 STD_RAIM_N_MRS_2 STD_WAIM_FWD_MS_2",
	"STD_RAIM_N_L_2 STD_W_N_L_2 STD_WAIM_FWD_L_2",
	"STD_R_N",
	"STD_W_N"
};
static const char *moves_aim[ARMS_KINDS] = {
	"STD_ISTAND_N_A_N",
	"STD_A_FWD_P_2 STD_A_FWD_P_CB STD_F_FWD_P_2 STD_F_FWD_P_CB STD_IALERT_N_P_N",
	"STD_A_FWD_P_2 STD_A_FWD_P_CB STD_IALERT_N_P_N",
	"STD_A_FWD_MS_2 STD_IALERT_N_MRS_2 STD_ISTAND_N_MRS_2",
	"STD_A_FWD_R_2 STD_A_FWD_MS_2 STD_IALERT_N_MRS_2",
	"STD_A_FWD_MS_2 STD_IALERT_N_MRS_2 STD_ISTAND_N_MRS_2",
	"STD_A_FWD_L_2",
	"STD_IPANT_N",
	"STD_I_N"
};
static const char *moves_fire[ARMS_KINDS] = {
	NULL,
	"STD_F_FWD_P_2 STD_F_FWD_P_CB STD_A_FWD_P_2 STD_IALERT_N_P_N",
	"STD_A_FWD_P_2 STD_F_FWD_P_2 STD_IALERT_N_P_N",
	"STD_F_FWD_M_2 STD_FAUTOSWEEP_N_M_2 STD_A_FWD_MS_2 STD_IALERT_N_MRS_2",
	"STD_F_FWD_R_2 STD_A_FWD_R_2 STD_IALERT_N_MRS_2",
	"STD_F_FWD_S_2 STD_A_FWD_MS_2 STD_IALERT_N_MRS_2",
	"STD_F_FWD_L_2 STD_A_FWD_L_2",
	"STD_JATTACK_N",
	NULL
};
static const char *moves_reload[ARMS_KINDS] = {
	NULL,
	"STD_L_N_P_2 STD_L_N_P_N",
	"STD_L_N_P_2 STD_L_N_P_N",
	"STD_L_N_MS_2",
	"STD_L_N_R_2 STD_L_N_MS_2",
	"STD_L_N_MS_2",
	"STD_L_N_L_2",
	NULL,
	NULL
};

/* (a step back) */
static const char *moves_back[ARMS_KINDS] = {
	NULL,
	"STD_RBACKAIM_N_P_2 STD_WBACKAIM_N_P_2",
	"STD_RBACKAIM_N_P_2 STD_WBACKAIM_N_P_2",
	"STD_RBACKAIM_N_MRS_2 STD_WBACKAIM_N_MS_2",
	"STD_RBACKAIM_N_MRS_2 STD_WBACKAIM_N_R_2",
	"STD_RBACKAIM_N_MRS_2 STD_WBACKAIM_N_MS_2",
	"STD_RBACKAIM_N_L_2 STD_WBACKAIM_N_L_2",
	NULL,
	NULL
};
/* (and to the right, to the left) */
static const char *moves_side[ARMS_KINDS][2] = {
	{ NULL, NULL },
	{ "STD_RAIMSTRAF_RT_P_CBN STD_WAIMSTRAF_RT_P_2", "STD_RAIMSTRAF_LT_P_CBN STD_WAIMSTRAF_LT_P_2" },
	{ "STD_RAIMSTRAF_RT_P_CBN STD_WAIMSTRAF_RT_P_2", "STD_RAIMSTRAF_LT_P_CBN STD_WAIMSTRAF_LT_P_2" },
	{ "STD_RAIMSTRAF_RT_MRS_2 STD_WAIMSTRAF_RT_MS_2", "STD_RAIMSTRAF_LT_MRS_2 STD_WAIMSTRAF_LT_MS_2" },
	{ "STD_RAIMSTRAF_RT_MRS_2 STD_WAIMSTRAF_RT_R_2", "STD_RAIMSTRAF_LT_MRS_2 STD_WAIMSTRAF_LT_R_2" },
	{ "STD_RAIMSTRAF_RT_MRS_2 STD_WAIMSTRAF_RT_MS_2", "STD_RAIMSTRAF_LT_MRS_2 STD_WAIMSTRAF_LT_MS_2" },
	{ "STD_RAIMSTRAF_RT_L_2 STD_WAIMSTRAF_RT_L_2", "STD_RAIMSTRAF_LT_L_2 STD_WAIMSTRAF_LT_L_2" },
	{ NULL, NULL },
	{ NULL, NULL }
};
/* (down on a knee, there, shooting, and up again) */
static const char *moves_down[ARMS_KINDS] = {
	NULL,
	"STD_XCROUCH_DWN_PK_A STD_XCROUCH_DWN_P_A",
	"STD_XCROUCH_DWN_PK_A STD_XCROUCH_DWN_P_A",
	"STD_XCROUCH_DWN_MRS_2",
	"STD_XCROUCH_DWN_MRS_2",
	"STD_XCROUCH_DWN_MRS_2",
	"STD_XCROUCH_DWN_L_2",
	NULL,
	NULL
};
static const char *moves_low[ARMS_KINDS] = {
	NULL,
	"CCH_A_FWD_P_2 CCH_F_FWD_P_2",
	"CCH_A_FWD_P_2 CCH_F_FWD_P_2",
	"CCH_A_FWD_MS_2",
	"CCH_A_FWD_R_2 CCH_A_FWD_MS_2",
	"CCH_A_FWD_MS_2",
	"CCH_A_FWD_L_2 CCH_F_FWD_L_2",
	NULL,
	NULL
};
static const char *moves_lowfire[ARMS_KINDS] = {
	NULL,
	"CCH_F_FWD_P_2 CCH_A_FWD_P_2",
	"CCH_A_FWD_P_2 CCH_F_FWD_P_2",
	"CCH_F_FWD_M_2 CCH_A_FWD_MS_2",
	"CCH_F_FWD_R_2 CCH_A_FWD_R_2",
	"CCH_F_FWD_S_2 CCH_A_FWD_MS_2",
	"CCH_F_FWD_L_2 CCH_A_FWD_L_2",
	NULL,
	NULL
};
static const char *moves_up[ARMS_KINDS] = {
	"CCH_XCCHCOWER_UP_A_A",
	"CCH_XCROUCH_UP_PK_A",
	"CCH_XCROUCH_UP_PK_A",
	"CCH_XCROUCH_UP_MRS_2",
	"CCH_XCROUCH_UP_MRS_2",
	"CCH_XCROUCH_UP_MRS_2",
	"CCH_XCROUCH_UP_L_2",
	NULL,
	NULL
};

enum { SIDE_OURS, SIDE_THEIRS, SIDE_GANG = 3, SIDE_BEAST };

/* (armor: 1 the chest's, 2 all over, 16 light, but for the head; 4 half as
 * much health again, 8 twice) */
typedef struct
{
	const char *classname;
	char body; /* meso, ecto, female; dog, bull */
	const char *who;
	int weapon, side, armor;
	const char *voice;
} sf_person_t;

static const sf_person_t sf_people[] = {
	{ "m_nyc_eskinhead3", 'e', "skinleader", W_PISTOL1, SIDE_GANG, 0, "sk" },
	{ "m_nyc_estockbroker", 'e', "stockbroke", W_NONE, SIDE_OURS, 0, "npc" },
	{ "m_nyc_etourist", 'e', "tourist", W_NONE, SIDE_OURS, 0, "npc" },
	{ "m_nyc_ebum", 'e', "bum", W_NONE, SIDE_OURS, 0, "npc" },
	{ "m_irq_eman1", 'e', "irqcitizen", W_NONE, SIDE_THEIRS, 0, "npc" },
	{ "m_afr_ecommander", 'e', "commander", W_PISTOL2, SIDE_THEIRS, 0, "so" },
	{ "m_kos_eofficer", 'e', "serbofficer", W_PISTOL2, SIDE_THEIRS, 0, "so" },
	{ "m_kos_erefugee", 'e', "kosrefugee", W_PISTOL2, SIDE_OURS, 0, "npc" },
	{ "m_irq_eofficer", 'e', "iraqofficer", W_PISTOL2, SIDE_THEIRS, 0, "so" },
	{ "m_afr_eworker", 'e', "factory", W_PISTOL2, SIDE_THEIRS, 0, "so" },
	{ "m_sib_eofficer", 'e', "sibsuit1", W_PISTOL1, SIDE_THEIRS, 0, "so" },
	{ "m_sib_escientist1", 'e', "sibscience1", W_NONE, SIDE_THEIRS, 0, "so" },
	{ "m_nyc_epunk", 'e', "zitpunk", W_PISTOL1, SIDE_GANG, 0, "sk" },
	{ "m_x_mcharacter", 'm', "john", W_PISTOL1, SIDE_OURS, 0, NULL },
	{ "m_x_mcharacter_snow", 'm', "johnsnow", W_PISTOL1, SIDE_OURS, 0, NULL },
	{ "m_x_mcharacter_desert", 'm', "johndesert", W_PISTOL1, SIDE_OURS, 0, NULL },
	{ "m_x_mmerc", 'm', "hawk", W_MPISTOL, SIDE_OURS, 0, "hawk" },
	{ "m_x_mhurtmerc", 'm', "hawk", W_NONE, SIDE_OURS, 0, "hawk" },
	{ "m_x_msam", 'm', "sam", W_NONE, SIDE_OURS, 0, "sam" },
	{ "m_irq_moilworker", 'm', "irqworker", W_NONE, SIDE_THEIRS, 0, "npc" },
	{ "m_nyc_mpunk", 'm', "nypunk", W_SHOTGUN, SIDE_GANG, 0, "sk" },
	{ "m_x_miraqboss", 'm', "amu", W_NONE, SIDE_THEIRS, 0, NULL },
	{ "m_x_mraiderboss1", 'm', "dekker1", W_PISTOL2, SIDE_THEIRS, 2, NULL },
	{ "m_x_mraiderboss2", 'm', "dekker2", W_PULSE, SIDE_THEIRS, 10, NULL },
	{ "m_irq_msoldier1", 'm', "irqsoldier1", W_SNIPER, SIDE_THEIRS, 0, "so" },
	{ "m_irq_msoldier2a", 'm', "irqsoldier2", W_ASSAULT, SIDE_THEIRS, 0, "so" },
	{ "m_irq_msoldier2b", 'm', "irqsoldier2b", W_MGUN, SIDE_THEIRS, 0, "so" },
	{ "m_irq_mrepguard1a", 'm', "irqrepgd", W_ASSAULT, SIDE_THEIRS, 0, "so" },
	{ "m_irq_mrepguard1b", 'm', "irqrepgdb", W_MGUN, SIDE_THEIRS, 0, "so" },
	{ "m_irq_mpolice", 'm', "irqpolice", W_PISTOL2, SIDE_THEIRS, 0, "so" },
	{ "m_irq_mcommander", 'm', "irqcommand", W_PISTOL2, SIDE_THEIRS, 0, "so" },
	{ "m_irq_mbrute1a", 'm', "irqbrute", W_ASSAULT, SIDE_THEIRS, 8, "so" },
	{ "m_irq_mbrute1b", 'm', "irqbruteb", W_FLAME, SIDE_THEIRS, 4, "so" },
	{ "m_irq_mbodyguard", 'm', "irqbguard", W_SNIPER, SIDE_THEIRS, 1, "so" },
	{ "m_irq_mrocket", 'm', "irqrocket", W_ROCKET, SIDE_THEIRS, 10, "so" },
	{ "m_irq_msaddam", 'm', "saddam", W_NONE, SIDE_THEIRS, 0, NULL },
	{ "m_irq_mman2", 'm', "irqman2", W_NONE, SIDE_THEIRS, 0, "npc" },
	{ "m_afr_msniper", 'm', "ugsniper", W_SNIPER, SIDE_THEIRS, 0, "so" },
	{ "m_x_romulan", 'm', "ugsniper", W_SNIPER, SIDE_THEIRS, 0, "so" },
	{ "m_afr_msoldier1a", 'm', "ugsoldier1", W_PISTOL1, SIDE_THEIRS, 0, "so" },
	{ "m_afr_msoldier1b", 'm', "ugsoldier1b", W_SHOTGUN, SIDE_THEIRS, 0, "so" },
	{ "m_afr_msoldier2", 'm', "ugsoldier2", W_SHOTGUN, SIDE_THEIRS, 0, "so" },
	{ "m_afr_msoldier3", 'm', "ugsoldier3", W_FLAME, SIDE_THEIRS, 1, "so" },
	{ "m_afr_mbrute", 'm', "butch", W_PISTOL2, SIDE_THEIRS, 8, "so" },
	{ "m_afr_mrocket", 'm', "ugrocket", W_ROCKET, SIDE_THEIRS, 10, "so" },
	{ "m_nyc_mswat", 'm', "nyswatguy", W_PISTOL1, SIDE_OURS, 1, "sw" },
	{ "m_nyc_mswatleader", 'm', "nyswatlead", W_PISTOL1, SIDE_OURS, 1, "sw" },
	{ "m_cas_mraider1", 'm', "dcraider1", W_MGUN, SIDE_THEIRS, 0, "ra" },
	{ "m_cas_mraider2a", 'm', "dcraider2", W_MPISTOL, SIDE_THEIRS, 16, "ra" },
	{ "m_cas_mraider2b", 'm', "dcraider2b", W_SLUGGER, SIDE_THEIRS, 16, "ra" },
	{ "m_cas_mbrute", 'm', "dcraiderbrute", W_MPG, SIDE_THEIRS, 8, "ra" },
	{ "m_cas_mrocket", 'm', "dcraiderrocket", W_ROCKET, SIDE_THEIRS, 10, "ra" },
	{ "m_sib_mtrooper1a", 'm', "sibtroop1a", W_ASSAULT, SIDE_THEIRS, 0, "so" },
	{ "m_sib_mtrooper1b", 'm', "sibtroop1b", W_SNIPER, SIDE_THEIRS, 0, "so" },
	{ "m_sib_mtrooper2", 'm', "sibtroop2", W_MPISTOL, SIDE_THEIRS, 0, "so" },
	{ "m_sib_mguard1", 'm', "sibguard", W_ASSAULT, SIDE_THEIRS, 0, "so" },
	{ "m_sib_mguard3", 'm', "sibguard3", W_MPISTOL, SIDE_THEIRS, 0, "so" },
	{ "m_sib_mguard4", 'm', "sibguard4", W_ASSAULT, SIDE_THEIRS, 0, "so" },
	{ "m_sib_mcleansuit", 'm', "sibclean", W_PISTOL1, SIDE_THEIRS, 0, "cln" },
	{ "m_sib_mmechanic", 'm', "sibmech", W_NONE, SIDE_THEIRS, 0, "npc" },
	{ "m_kos_mgrunt1", 'm', "serbgrunt", W_SHOTGUN, SIDE_THEIRS, 0, "so" },
	{ "m_kos_mgrunt2", 'm', "serbgrunt2", W_ASSAULT, SIDE_THEIRS, 0, "so" },
	{ "m_kos_mgrunt3", 'm', "serbgrunt3", W_ASSAULT, SIDE_THEIRS, 0, "so" },
	{ "m_kos_msniper1a", 'm', "serbsniper", W_SNIPER, SIDE_THEIRS, 1, "so" },
	{ "m_kos_msniper1b", 'm', "serbsniper", W_SNIPER, SIDE_THEIRS, 1, "so" },
	{ "m_kos_mcomtroop", 'm', "serbcomtroop", W_PISTOL2, SIDE_THEIRS, 0, "so" },
	{ "m_kos_mbrute1a", 'm', "serbbrute", W_ASSAULT, SIDE_THEIRS, 8, "so" },
	{ "m_kos_mbrute1b", 'm', "serbbrute", W_ASSAULT, SIDE_THEIRS, 8, "so" },
	{ "m_kos_mmechanic", 'm', "serbmechanic", W_NONE, SIDE_THEIRS, 0, "npc" },
	{ "m_kos_mrebel", 'm', "kosrebel", W_ASSAULT, SIDE_OURS, 0, "npc" },
	{ "m_kos_mklaleader", 'm', "kosklaguy", W_ASSAULT, SIDE_OURS, 0, NULL },
	{ "m_nyc_mskinhead1", 'm', "skinhead1", W_SHOTGUN, SIDE_GANG, 0, "sk" },
	{ "m_nyc_mskinhead2a", 'm', "skinhead2", W_PISTOL1, SIDE_GANG, 0, "sk" },
	{ "m_nyc_mskinhead2b", 'm', "skinhead2b", W_ASSAULT, SIDE_GANG, 0, "sk" },
	{ "m_x_mskinboss", 'm', "skinboss", W_PISTOL2, SIDE_GANG, 0, "sk" },
	{ "m_nyc_mpolitician", 'm', "politician", W_NONE, SIDE_OURS, 0, "npc" },
	{ "m_tok_mman1", 'm', "japansuit", W_NONE, SIDE_OURS, 0, "npc" },
	{ "m_tok_mman2", 'm', "tokhostage", W_NONE, SIDE_OURS, 0, "npc" },
	{ "m_tok_mhench1", 'm', "tokhench1", W_PISTOL1, SIDE_THEIRS, 0, "ya" },
	{ "m_tok_mhench2", 'm', "tokhench2", W_ASSAULT, SIDE_THEIRS, 0, "ya" },
	{ "m_tok_mkiller", 'm', "tokkiller", W_MPG, SIDE_THEIRS, 1, "ya" },
	{ "m_tok_mninja", 'm', "tokninja", W_MPISTOL, SIDE_THEIRS, 0, "ni" },
	{ "m_tok_mbrute", 'm', "tokbrute", W_ASSAULT, SIDE_THEIRS, 8, "ya" },
	{ "m_nyc_fskinchick", 'f', "skinchick", W_PISTOL1, SIDE_GANG, 0, "skf" },
	{ "m_nyc_fwoman", 'f', "nywoman", W_NONE, SIDE_OURS, 0, "npcf" },
	{ "m_sib_fguard2", 'f', "sibguard", W_MPISTOL, SIDE_THEIRS, 1, NULL },
	{ "m_sib_fscientist2", 'f', "sibscience", W_NONE, SIDE_THEIRS, 0, NULL },
	{ "m_irq_fwoman1", 'f', "irqwoman1", W_NONE, SIDE_THEIRS, 0, "npcf" },
	{ "m_irq_fwoman2", 'f', "irqwoman2", W_NONE, SIDE_THEIRS, 0, "npcf" },
	{ "m_tok_fwoman1", 'f', "tokwoman1", W_NONE, SIDE_OURS, 0, "npcf" },
	{ "m_tok_fwoman2", 'f', "tokwoman2", W_NONE, SIDE_OURS, 0, "npcf" },
	{ "m_tok_fassassin", 'f', "tokassassin", W_PISTOL1, SIDE_THEIRS, 0, NULL },
	{ "m_cas_ffemale", 'f', "raider", W_FLAME, SIDE_THEIRS, 2, "raf" },
	{ "m_x_ftaylor", 'f', "taylor", W_ASSAULT, SIDE_OURS, 2, NULL },
	{ "m_x_rottweiler", 'd', "rottweiler", W_JAWS, SIDE_THEIRS, 0, NULL },
	{ "m_x_bull", 'b', "bull", W_HORNS, SIDE_BEAST, 0, NULL }
};

#define SF_PEOPLE ((int)(sizeof(sf_people) / sizeof(sf_people[0])))

/* the levels: what is after "meso_" and "ecto_", which women there are, how
 * who dies there sounds, and how many calls of who sees somebody there are */
typedef struct
{
	const char *map, *meso, *ecto, *female, *dying;
} sf_place_t;

static const sf_place_t sf_places[] = {
	{ "tut1", "tut1", "ecto_tut1", "female", NULL },
	{ "tsr1", "nyc", "ecto_tsr1", "fem_pistol", "skin" },
	{ "tsr2", "tsr2", "ecto", "female", "russ" },
	{ "trn1", "train", "ecto", "female", "arab" },
	{ "kos1", "kos1", "ecto_kos1", "female", "russ" },
	{ "kos2", "kos2", "ecto", "female", "russ" },
	{ "kos3", "kos3", "ecto", "female", "russ" },
	{ "sib1", "sib1", "ecto", "fem_pistol", "russ" },
	{ "sib2", "sib2", "ecto_sib2", "fem_pistol", "russ" },
	{ "sib3", "sib3", "ecto", "fem_pisnpc", "russ" },
	{ "irq1a", "irq1a", "ecto", "fem_npc", "arab" },
	{ "irq2a", "irq2a", "ecto", "fem_npc", "arab" },
	{ "irq3a", "irq3a", "ecto", "fem_npc", "arab" },
	{ "irq1b", "irq1b", "ecto", "fem_npc", "arab" },
	{ "irq2b", "irq2b", "ecto", "fem_npc", "arab" },
	{ "irq3b", "irq3b", "ecto", "fem_npc", "arab" },
	{ "nyc1", "nyc1", "ecto", "fem_pistol", "skin" },
	{ "nyc2", "nyc2", "ecto", "female", "skin" },
	{ "nyc3", "nyc3", "ecto", "fem_pisnpc", "skin" },
	{ "sud1", "sud1", "ecto_sud", "female", "arab" },
	{ "sud2", "sud2", "ecto_sud", "female", "arab" },
	{ "sud3", "sud3", "ecto_sud", "female", "arab" },
	{ "jpn1", "tok1", "ecto", "fem_pisnpc", "jpn" },
	{ "jpn2", "tok2", "ecto", "fem_pisnpc", "jpn" },
	{ "jpn3", "tok3", "ecto", "female", "jpn" },
	{ "ger1", "cas1", "ecto", "fem_shot", "rad" },
	{ "ger2", "cas2", "ecto", "female", "rad" },
	{ "ger3", "cas3", "ecto", "fem_shot", "rad" },
	{ "ger4", "cas4", "ecto", "fem_shot", "rad" },
	{ "arm1", "arm", "ecto_arm", "fem_arm", NULL },
	{ "arm2", "arm", "ecto_arm", "fem_arm", NULL },
	{ "arm3", "arm", "ecto_arm", "fem_arm", NULL }
};

/* what a level says of them (spawnflags) */
#define FLAG_BLIND 2
#define FLAG_DEAF 4
#define FLAG_SIZE 8			/* (a dog as large as any) */
#define FLAG_DORMANT 16
#define FLAG_INATTENTIVE 32
#define FLAG_WAKES 64		/* (at once, wherever the player is) */
#define FLAG_FIRM 128
#define FLAG_ALONE 8192		/* calls nobody (any more) */
#define FLAG_AWAKE 0x40000000	/* (none of the level's) */
#define FLAG_KNEELS 0x20000000	/* (nor is this: he is down on a knee) */
#define FLAG_TOOCLOSE 0x10000000	/* (and these: till it is better) */
#define FLAG_TOOFAR 0x08000000
#define FLAG_MISSES 0x04000000	/* (and this: his shot goes past the player) */
#define FLAGS_OURS (FLAG_AWAKE | FLAG_KNEELS | FLAG_TOOCLOSE | FLAG_TOOFAR | FLAG_MISSES)
#define FLAG_LIES 65536
#define FLAG_UNARMED 131072
#define FLAG_THROWS 524288

enum
{
	DO_STAND, DO_WALK, DO_RUN, DO_AIM, DO_FIRE, DO_RELOAD, DO_SIDE, DO_PAIN,
	DO_FLEE, DO_COWER, DO_ACT, DO_PATH, DO_DIE, DO_LIE, DO_THROW,
	DO_GUESS, DO_HURT, DO_DARK, DO_DOWN
};

/* (P_BURST of who dies: he may yet writhe, does not, begins to, does it; is
 * shaken by shot after shot; bursts) */
enum { DIES, DIES_AT_ONCE, DIES_ROLLS_OVER, DIES_WRITHES, DIES_SHAKEN, DIES_COOKED };

/* (of an entity's fields, those they have no other use for) */
#define P_WHO(ent) ((ent)->radius_dmg)		/* of sf_people, from 1 */
#define P_DOES(ent) ((ent)->style)
#define P_SEQUENCE(ent) ((ent)->sounds)		/* from 1 */
#define P_ELAPSED(ent) ((ent)->accel)		/* ms */
#define P_UNTIL(ent) ((ent)->decel)			/* it does that so long */
#define P_CLIP(ent) ((ent)->dmg)
#define P_BURST(ent) ((ent)->count)
#define P_FLAGS(ent) ((ent)->noise_index)
#define P_ARMOR(ent) ((ent)->noise_index2)
#define P_HITIN(ent) ((ent)->gib_health)	/* (PART_...) */
#define P_STUCK(ent) ((ent)->monsterinfo.nextframe)
#define P_LOOKED(ent) ((ent)->powerarmor_time)
#define P_HEARS(ent) ((ent)->mynoise)		/* who was heard, till he looks for him */
#define P_SPOTTED(ent) ((ent)->last_sound_time)	/* when he made out whoever leans around a corner */
#define P_ALERTRADIUS(ent) ((ent)->random)	/* who is as near is noticed behind his back */
#define P_KNEW(ent) ((ent)->monsterinfo.idle_time)	/* when he last knew where his enemy was: at last_sighting */
#define P_FACED(ent) ((ent)->wait)	/* since when he is after who he sees */
#define P_WAY(ent) ((ent)->monsterinfo.saved_goal)	/* where he goes to get there; or what he runs from */
#define P_WAS(ent) ((ent)->move_origin)		/* (where he was as he chose that) */
#define P_ROSE(ent) ((ent)->last_move_time)	/* when he last got up from his knee */
#define P_DODGED(ent) ((ent)->monsterinfo.attack_finished)	/* when he last rolled out of the way */
#define P_SEEN(ent) ((ent)->pos2)		/* where he last saw his enemy (11 below what he saw of him) */
#define P_HURTS(ent) ((ent)->pos1[0])		/* till then a limb of his does: P_LIMB */
#define P_LIMB(ent) ((ent)->pos1[1])
#define P_DARK(ent) ((ent)->pos1[2])		/* he sees well again then: he was dazzled */
#define P_NOISE(ent) ((ent)->move_angles[0])	/* when he last heard his enemy: he is at last_sighting */
#define P_BACK(ent) ((ent)->move_angles[1])	/* how far to the side he backs off, in degrees */
#define P_POOL(ent) ((ent)->move_angles[2])	/* he lies in his blood already */
#define P_MUTE(ent) ((ent)->movedir[0])		/* he says nothing any more */
#define P_GREETS(ent) ((ent)->movedir[1])	/* not before that again */
#define P_GREETING(ent) ((ent)->movedir[2])	/* which, from 1 */
#define P_FACED_TILL(ent) ((ent)->moveinfo.wait)	/* how long he makes that face */
#define P_BREATHES(ent) ((ent)->moveinfo.speed)	/* when his breath is seen again */
#define P_FEET(ent) ((ent)->moveinfo.distance)	/* those that are up: SF_PersonSteps */
#define P_LEG(ent) ((ent)->volume)			/* 0: on his way to a corner; else what he does there */
#define P_SITS(ent) ((ent)->count)			/* (a dog: it does) */
#define P_SPOKE(ent) ((ent)->fly_sound_debounce_time)
#define P_THREW(ent) ((ent)->touch_debounce_time)	/* not before that again */
#define P_PHASE(ent) ((ent)->monsterinfo.power_armor_power)	/* (Dekker's, DEKKER_...) */
#define P_THERE(ent) ((ent)->monsterinfo.trail_time)	/* he is where he goes by then */

/* (of P_LIMB; what a shot into it has him do, and what he does as it hurts) */
enum { LIMB_RIGHT_LEG, LIMB_LEFT_LEG, LIMB_RIGHT_ARM, LIMB_LEFT_ARM };

static const char *moves_limb[4][2] = {
	{ "STD_SLEG_RT_N_N STD_SLEGUNHURT_RT_A_N", "STD_PHOP_LT_N_N" },
	{ "STD_SLEG_LT_N_N STD_SLEGUNHURT_LT_A_N", "STD_PHOP_RT_N_N" },
	{ "STD_SARM_RT_N_N STD_SARMUNHURT_RT_A_N", "STD_PARM_RT_N_N" },
	{ "STD_SARM_LT_N_N STD_SARMUNHURT_LT_A_N", "STD_PARM_LT_N_N" }
};

/* (the level's: when somebody last called out that he sees the player, which
 * of his cries that was, and how the last one greeted; from 1) */
#define L_CALLED (g_edicts->pos1[0])
#define L_CALL (g_edicts->pos1[1])
#define L_GREETING (g_edicts->pos1[2])

/* (0 to 3: the two toughest are as quick, and bite as hard) */
static int
SF_Hard(void)
{
	return (SF_Tough() > 3) ? 3 : SF_Tough();
}

enum { PART_NONE, PART_HEAD, PART_BODY, PART_ARM, PART_LEG, PART_THROAT, PART_GROIN };

static const sf_person_t *
SF_Person(const edict_t *ent)
{
	return (ent->inuse && (ent->svflags & SVF_MONSTER) && (P_WHO(ent) > 0) &&
			(P_WHO(ent) <= SF_PEOPLE)) ? &sf_people[P_WHO(ent) - 1] : NULL;
}

static const sf_arm_t *
SF_Arm(const edict_t *ent)
{
	const sf_person_t *who = SF_Person(ent);

	return &sf_arms[(!who || (ent->s.skinnum & SKIN_NOWEAPON)) ? W_NONE : who->weapon];
}

static const sf_place_t *
SF_Place(void)
{
	int i;

	for (i = 0; i < (int)(sizeof(sf_places) / sizeof(sf_places[0])); i++)
	{
		if (!Q_stricmp(sf_places[i].map, level.mapname))
		{
			return &sf_places[i];
		}
	}

	return NULL;
}

/* Is either never the other's to hurt: the same side, or a player and who is
 * on his. */
qboolean
SF_SameSide(const edict_t *a, const edict_t *b)
{
	const sf_person_t *pa = SF_Person(a), *pb = SF_Person(b);

	if (!pa && !pb)
	{
		return false;
	}

	return (pa ? pa->side : SIDE_OURS) == (pb ? pb->side : SIDE_OURS);
}

/* what a level's men are in, after "meso_"; NULL: it is none of the game's */
const char *
SF_MesoOf(const char *map)
{
	int i;

	for (i = 0; i < (int)(sizeof(sf_places) / sizeof(sf_places[0])); i++)
	{
		if (!Q_stricmp(sf_places[i].map, map))
		{
			return sf_places[i].meso;
		}
	}

	return NULL;
}

/* the first of a list's movements a model has: its number from 1, or 0 */
int
SF_FindMove(const char *model, const char *list, int *first, int *count, float *ms)
{
	char name[64];
	int seq, n;

	while (list && *list)
	{
		for (n = 0; *list && (*list != ' '); list++)
		{
			if (n < (int)sizeof(name) - 1)
			{
				name[n++] = *list;
			}
		}

		name[n] = 0;

		while (*list == ' ')
		{
			list++;
		}

		seq = GhoulKit_Sequence(model, name, first, count, ms);

		if (seq >= 0)
		{
			return seq + 1;
		}
	}

	return 0;
}

/* from its start; false: there is none */
static qboolean
SF_Move(edict_t *self, const char *list)
{
	int first, count, seq;
	float ms;

	seq = SF_FindMove(self->model, list, &first, &count, &ms);

	if (!seq)
	{
		return false;
	}

	P_SEQUENCE(self) = seq;
	P_ELAPSED(self) = 0;
	self->s.frame = first;
	return true;
}

static void
SF_Do(edict_t *self, int what, const char *list, float seconds)
{
	/* (only this does he do on his knee) */
	if ((P_FLAGS(self) & FLAG_KNEELS) && (what != DO_AIM) && (what != DO_FIRE) && (what != DO_GUESS))
	{
		P_FLAGS(self) &= ~FLAG_KNEELS;
		P_ROSE(self) = level.time;
	}

	P_DOES(self) = what;
	P_UNTIL(self) = level.time + seconds;
	SF_Move(self, list);
}

static qboolean
SF_IsBeast(const sf_person_t *who)
{
	return who && ((who->body == 'd') || (who->body == 'b'));
}

static void
SF_Bark(edict_t *self)
{
	if (level.time >= P_SPOKE(self))
	{
		P_SPOKE(self) = level.time + 0.5f;
		gi.sound(self, CHAN_VOICE, gi.soundindex(va("enemy/dog/bark%d.wav", 1 + randk() % 3)), 0.8f, ATTN_NORM, 0);
	}
}

static void
SF_Speak(edict_t *self, const char *what, int of)
{
	const sf_place_t *place = SF_Place();
	const sf_person_t *who = SF_Person(self);

	/* (what is wrong with his throat is heard) */
	if (P_MUTE(self) && (!what || strcmp(what, "choke")))
	{
		return;
	}

	if (level.time < P_SPOKE(self))
	{
		return;
	}

	if (SF_IsBeast(who))
	{
		P_SPOKE(self) = level.time + 0.5f;
		gi.sound(self, CHAN_VOICE, gi.soundindex((who->body == 'd') ? "enemy/dog/die.wav" :
					"enemy/cow/die.wav"), 0.8f, ATTN_NORM, 0);
		return;
	}

	if (!place || !place->dying)
	{
		return;
	}

	P_SPOKE(self) = level.time + 0.5f;
	gi.sound(self, CHAN_VOICE, gi.soundindex(va("enemy/dth/%s/%s%d.wav",
				(who->body == 'f') ? "fem" : place->dying, what, 1 + randk() % of)), 1, ATTN_NORM, 0);
}

static qboolean SF_IsFoe(edict_t *self, edict_t *other);

/* He makes a face for some seconds. What hurts is not to be hidden; nor is
 * that he is dead. */
static void
SF_Face(edict_t *self, int face, float seconds)
{
	int now = PERSON_FACE(self->s.skinnum);

	if (((now == FACE_PAIN) || (now == FACE_DEAD)) && (face != FACE_DEAD) && (level.time < P_FACED_TILL(self)))
	{
		return;
	}

	self->s.skinnum = (int)GhoulKit_SetFace(self->s.skinnum, face);
	P_FACED_TILL(self) = level.time + seconds;
}

/* is it so cold there that breath is seen */
static qboolean
SF_IsCold(void)
{
	const char *map = level.mapname;

	return !strcmp(map, "tsr2") || !strcmp(map, "sib1") || !strcmp(map, "sib2") || !strcmp(map, "sib3");
}

/* what his face does by itself */
static void
SF_FaceThinks(edict_t *self)
{
	int face = PERSON_FACE(self->s.skinnum);
	vec3_t mouth, forward;
	float m[4][3];

	if (face == FACE_DEAD)
	{
		return;
	}

	if ((P_DOES(self) == DO_FLEE) || (P_DOES(self) == DO_COWER))
	{
		SF_Face(self, FACE_AFRAID, 5);
	}
	else if (self->enemy && SF_IsFoe(self, self->enemy) && (P_DOES(self) != DO_DIE))
	{
		SF_Face(self, (SF_Arm(self)->kind == ARMS_NONE) ? FACE_AFRAID : FACE_ANGRY, 5);
	}
	else if (level.time >= P_FACED_TILL(self))
	{
		self->s.skinnum = (int)GhoulKit_SetFace(self->s.skinnum, FACE_CALM);
	}

	if ((level.time < P_BREATHES(self)) || !SF_IsCold())
	{
		return;
	}

	face = PERSON_FACE(self->s.skinnum);

	/* (they do not all begin at once) */
	if (P_BREATHES(self) && GhoulKit_Bolt(self->model, NULL, "SBOLT_MOUTH", self->s.frame, m))
	{
		AngleVectors(self->s.angles, forward, NULL, NULL);
		SF_OfHim(self, m[3], mouth);
		SF_Effect(SF_EffectIndex("enemy/breathe"), mouth, forward, NULL);
	}

	P_BREATHES(self) = level.time + (((face == FACE_PAIN) || (face == FACE_AFRAID)) ? 1 + random() * 0.5f :
			(face == FACE_ANGRY) ? 1.25f + random() * 0.75f : 2.5f + random() * 2);
}

/* a cry or a greeting of his: its sound; numbers are from 1 */
static char *
SF_VoiceName(const edict_t *self, const char *what, int number)
{
	return va("enemy/%s1/%s/%s%d.%s", SF_Person(self)->voice, SF_Place()->map, what, number, (*what == 'g') ? "adp" : "wav");
}

/* how many of them he has: of those that were loaded with the level */
static int
SF_Voices(const edict_t *self, const char *what)
{
	int n = 0;

	if (!SF_Person(self)->voice || !SF_Place())
	{
		return 0;
	}

	while ((n < VOICES_MOST) && SV_FindIndex(SF_VoiceName(self, what, n + 1), CS_SOUNDS, MAX_SOUNDS, false))
	{
		n++;
	}

	return n;
}

/* (any but the last one that anybody said, if there is another) */
static int
SF_VoiceAfter(int last, int of)
{
	int n = 1 + randk() % of;

	return ((n == last) && (of > 1)) ? n % of + 1 : n;
}

/* He has seen the player, and says so: one at a time. */
static void
SF_Call(edict_t *self)
{
	int of;

	if (SF_Person(self)->body == 'd')
	{
		SF_Bark(self);
		return;
	}

	if (P_MUTE(self) || (level.time < P_SPOKE(self)) || (L_CALLED && (level.time < L_CALLED + 2)) || SF_InScene() ||
		!(of = SF_Voices(self, "wake")))
	{
		return;
	}

	L_CALLED = level.time;
	L_CALL = (float)SF_VoiceAfter((int)L_CALL, of);
	P_SPOKE(self) = level.time + 2;
	gi.sound(self, CHAN_VOICE, gi.soundindex(SF_VoiceName(self, "wake", (int)L_CALL)), 1, ATTN_NORM, 0);
}

/* does he, if the player talks to him: who is on his side, or has nothing to
 * fight with and is not afraid */
qboolean
SF_MayGreet(const edict_t *self)
{
	return SF_Person(self) && SF_Person(self)->voice && (self->health > 0) && !self->enemy && !P_MUTE(self) &&
		((SF_Person(self)->side == SIDE_OURS) || (SF_Arm(self)->kind == ARMS_NONE)) &&
		(P_DOES(self) != DO_FLEE) && (P_DOES(self) != DO_COWER) && (P_DOES(self) != DO_ACT) && !SF_InScene();
}

void
SF_Greet(edict_t *self)
{
	int of;

	if ((level.time < P_GREETS(self)) || (level.time < P_SPOKE(self)) || !SF_MayGreet(self) || !(of = SF_Voices(self, "greet")))
	{
		return;
	}

	/* (he says the same again) */
	if (!P_GREETING(self) || (P_GREETING(self) > of))
	{
		P_GREETING(self) = (float)SF_VoiceAfter((int)L_GREETING, of);
	}

	L_GREETING = P_GREETING(self);
	SF_Face(self, (PERSON_FACE(self->s.skinnum) == FACE_AFRAID) ? FACE_FEARS : FACE_TALKS, 2);
	P_GREETS(self) = level.time + 10;
	P_SPOKE(self) = level.time + 2;
	gi.sound(self, CHAN_VOICE, gi.soundindex(SF_VoiceName(self, "greet", (int)P_GREETING(self))), 0.9f, 1.6f, 0);
}

/* (and who is run into, but not where one is taught) */
void
SF_PersonTouch(edict_t *self, edict_t *other, cplane_t *plane, csurface_t *surf)
{
	if (other->client && SF_Place() && SF_Place()->dying)
	{
		SF_Greet(self);
	}
}

void SF_PersonAttack(edict_t *self);
static void SF_Decide(edict_t *self);
static void SF_PersonFire(edict_t *self);

/* (who does not want to see much of how they die) */
static qboolean
SF_LocksDeaths(void)
{
	return gi.cvar("lock_deaths", "0", 0)->value != 0;
}

void
SF_PersonStand(edict_t *self)
{
	const sf_arm_t *arm = SF_Arm(self);

	SF_Do(self, DO_STAND, moves_stand[arm->kind], 3 + random() * 6);
}

void
SF_PersonWalk(edict_t *self)
{
	SF_Do(self, DO_WALK, moves_walk[SF_Arm(self)->kind], 0);
}

/* (who has nothing to fight with is off the other way) */
void
SF_PersonRun(edict_t *self)
{
	const sf_arm_t *arm = SF_Arm(self);

	if (arm->kind == ARMS_NONE)
	{
		P_STUCK(self) = 0;
		SF_Do(self, DO_FLEE, "STD_RAFRAID_N_N_N STD_R_N_PK_N STD_R_N_MRS_2 STD_WNORMAL_N_PK_A", 2.5f + random() * 2);
		return;
	}

	if (arm->kind == ARMS_HORNS)
	{
		SF_PersonStand(self);
		return;
	}

	P_SITS(self) = (arm->kind == ARMS_JAWS) ? 0 : P_SITS(self);
	SF_Do(self, DO_RUN, moves_run[arm->kind], 0);
}

static qboolean
SF_IsFoe(edict_t *self, edict_t *other)
{
	if (!other || !other->inuse || (other->health <= 0) || (other->flags & FL_NOTARGET) ||
		(!other->client && !SF_Person(other)))
	{
		return false;
	}

	if (!other->client && ((other->svflags & SVF_NOCLIENT) || (SF_Arm(other)->kind == ARMS_NONE) ||
		 (SF_Arm(other)->kind == ARMS_HORNS)))
	{
		return false;
	}

	return !SF_SameSide(self, other);
}

/* is he hit from there, and by a shot at what: the middle of him, or his
 * head as he leans around a corner */
static qboolean
SF_ShotAt(edict_t *self, vec3_t from, vec3_t at)
{
	edict_t *who = self->enemy;
	trace_t tr;

	VectorCopy(who->s.origin, at);
	at[2] += who->viewheight * 0.5f;
	tr = gi.trace(from, NULL, NULL, at, self, MASK_SHOT);

	if ((tr.fraction == 1) || (SF_Whose(tr.ent) == who) || SF_IsFoe(self, tr.ent))
	{
		return true;
	}

	if (!SF_Leans(who, at))
	{
		return false;
	}

	tr = gi.trace(from, NULL, NULL, at, self, MASK_SHOT);
	return SF_Whose(tr.ent) == who;
}

/* does he see somebody: who was dazzled does so only from near, and a little
 * farther all the time */
static qboolean
SF_Sees(edict_t *self, edict_t *other)
{
	vec3_t v;
	float dark = P_DARK(self) - level.time;

	if (dark > 0)
	{
		VectorSubtract(other->s.origin, self->s.origin, v);

		if (VectorLength(v) * (1 + dark) > 1500)
		{
			return false;
		}
	}

	return visible(self, other);
}

/* he is about, and looks and listens */
static void
SF_Alert(edict_t *self)
{
	P_FLAGS(self) &= ~(FLAG_BLIND | FLAG_DEAF | FLAG_INATTENTIVE);
	P_FLAGS(self) |= FLAG_AWAKE;
}

/* can he shoot at whom he is after from here */
static qboolean
SF_ClearShot(edict_t *self)
{
	const sf_arm_t *arm = SF_Arm(self);
	vec3_t from, to;

	if (!SF_IsFoe(self, self->enemy))
	{
		return false;
	}

	VectorCopy(self->s.origin, from);
	from[2] += self->viewheight - 8;
	VectorCopy(self->enemy->s.origin, to);
	to[2] += self->enemy->viewheight * 0.5f;
	VectorSubtract(to, from, to);

	if (VectorLength(to) > arm->range)
	{
		return false;
	}

	return SF_ShotAt(self, from, to);
}

/* Where somebody goes who is after nobody is from corner to corner
 * (path_corner, point_combat). A corner says how he goes to it, and what he
 * does there for how long. */
#define CORNER_LAST 1 /* he stays */
#define CORNER_ONCE 2 /* he goes on when he has done it all */
#define CORNER_FACES 4 /* he stays, and turns to the player */

static edict_t *
SF_Corner(const edict_t *self)
{
	edict_t *corner = self->goalentity;

	return (corner && corner->inuse && corner->classname &&
			(!strcmp(corner->classname, "path_corner") ||
			 (!strcmp(corner->classname, "point_combat") &&
			  !(self->monsterinfo.aiflags & AI_COMBAT_POINT)))) ? corner : NULL;
}

/* (how he goes to a corner, or - from 1 - the n-th thing he does there) */
static qboolean
SF_CornerMove(edict_t *self, const char *list, int n)
{
	char name[64];

	while (list && (n-- > 1))
	{
		list = strchr(list, ' ');
		list = list ? list + 1 : NULL;
	}

	if (!list || !*list)
	{
		return false;
	}

	Q_strlcpy(name, list, sizeof(name));
	name[strcspn(name, " ")] = 0;

	if (!SF_Move(self, name))
	{
		SF_Move(self, moves_stand[SF_Arm(self)->kind]);
	}

	return true;
}

static void
SF_ToCorner(edict_t *self, edict_t *corner)
{
	self->goalentity = corner;
	self->movetarget = NULL; /* (the corner's touch is not for him) */
	P_LEG(self) = 0;
	SF_Do(self, DO_PATH, moves_walk[SF_Arm(self)->kind], 0);
	SF_CornerMove(self, corner->deathtarget, 1);
}

static void
SF_LeaveCorner(edict_t *self, edict_t *corner)
{
	edict_t *next = corner->target ? G_PickTarget(corner->target) : NULL;
	char *target = corner->target;

	if (corner->pathtarget)
	{
		corner->target = corner->pathtarget;
		G_UseTargets(corner, level.sight_client ? level.sight_client : self);
		corner->target = target;
	}

	/* (what it set off may be the end of him) */
	if (!self->inuse || (self->health <= 0) || (P_DOES(self) != DO_PATH))
	{
		return;
	}

	self->goalentity = next;

	if (SF_Corner(self))
	{
		SF_ToCorner(self, next);
		return;
	}

	self->goalentity = NULL;

	if (corner->spawnflags & CORNER_LAST)
	{
		self->monsterinfo.aiflags |= AI_STAND_GROUND;
	}

	self->monsterinfo.pausetime = level.time + 100000000;
	SF_PersonStand(self);
}

static void
SF_OnPath(edict_t *self, float ahead, qboolean over)
{
	edict_t *corner = SF_Corner(self);
	vec3_t v;
	float wait;

	if (!corner)
	{
		self->goalentity = NULL;
		self->monsterinfo.pausetime = level.time + 100000000;
		SF_PersonStand(self);
		return;
	}

	wait = corner->wait;

	if (P_LEG(self) == 0)
	{
		VectorSubtract(corner->s.origin, self->s.origin, v);
		v[2] = 0;

		if (VectorLength(v) > 50)
		{
			M_MoveToGoal(self, ahead);
			return;
		}

		if (!(corner->spawnflags & (CORNER_ONCE | CORNER_FACES)) && (wait > -0.1f) && (wait < 0.1f))
		{
			SF_LeaveCorner(self, corner);
			return;
		}

		P_LEG(self) = 1;
		P_UNTIL(self) = (wait > 0) ? level.time + wait : level.time + 100000000;

		if (!SF_CornerMove(self, corner->combattarget, 1))
		{
			SF_Move(self, moves_stand[SF_Arm(self)->kind]);
		}

		return;
	}

	self->ideal_yaw = corner->s.angles[YAW];

	if ((corner->spawnflags & CORNER_FACES) && g_edicts[1].inuse)
	{
		VectorSubtract(g_edicts[1].s.origin, self->s.origin, v);
		self->ideal_yaw = vectoyaw(v);
	}

	M_ChangeYaw(self);

	if (over && !SF_CornerMove(self, corner->combattarget, ++P_LEG(self)))
	{
		if ((corner->spawnflags & CORNER_ONCE) && corner->combattarget)
		{
			SF_LeaveCorner(self, corner);
			return;
		}

		P_LEG(self) = 1;

		if (!SF_CornerMove(self, corner->combattarget, 1))
		{
			SF_Move(self, moves_stand[SF_Arm(self)->kind]);
		}
	}

	if (level.time >= P_UNTIL(self))
	{
		SF_LeaveCorner(self, corner);
	}
}

/* who has something in his other hand, if his level lets him throw it */
static const struct { const char *classname; int kind; } sf_throwers[] = {
	{ "m_irq_msoldier1", THROWN_GRENADE },
	{ "m_irq_mrepguard1a", THROWN_GRENADE },
	{ "m_irq_mrepguard1b", THROWN_GRENADE },
	{ "m_irq_mbrute1a", THROWN_GRENADE },
	{ "m_irq_mbodyguard", THROWN_GRENADE },
	{ "m_afr_msoldier1a", THROWN_GRENADE },
	{ "m_afr_msoldier1b", THROWN_GRENADE },
	{ "m_afr_msoldier3", THROWN_GRENADE },
	{ "m_afr_msniper", THROWN_GRENADE },
	{ "m_x_romulan", THROWN_GRENADE },
	{ "m_kos_mgrunt1", THROWN_GRENADE },
	{ "m_kos_mgrunt2", THROWN_GRENADE },
	{ "m_kos_msniper1a", THROWN_GRENADE },
	{ "m_kos_msniper1b", THROWN_GRENADE },
	{ "m_kos_mcomtroop", THROWN_GRENADE },
	{ "m_kos_mbrute1a", THROWN_GRENADE },
	{ "m_kos_mbrute1b", THROWN_GRENADE },
	{ "m_cas_mraider2a", THROWN_GRENADE },
	{ "m_cas_mbrute", THROWN_GRENADE },
	{ "m_cas_ffemale", THROWN_FLASHPACK },
	{ "m_sib_mtrooper2", THROWN_FLASHPACK },
	{ "m_sib_mguard1", THROWN_FLASHPACK },
	{ "m_sib_mguard3", THROWN_FLASHPACK },
	{ "m_sib_mguard4", THROWN_FLASHPACK }
};

static int
SF_Throws(const edict_t *self)
{
	int i;

	for (i = 0; (P_FLAGS(self) & FLAG_THROWS) && (i < (int)(sizeof(sf_throwers) / sizeof(sf_throwers[0]))); i++)
	{
		if (!strcmp(sf_throwers[i].classname, self->classname))
		{
			return sf_throwers[i].kind;
		}
	}

	return -1;
}

/* Over what is between them, and a little short: it rolls. False: there is
 * no way there, or somebody is by it who should not be. */
static qboolean
SF_ThrowAt(edict_t *self, vec3_t start, vec3_t velocity)
{
	edict_t *who = NULL;
	vec3_t v, apex;
	trace_t tr;
	float d, up, t, speed;

	VectorSubtract(self->enemy->s.origin, start, v);
	up = v[2];
	v[2] = 0;
	d = VectorNormalize(v);

	if ((d < 200) || (d > 1000) || (up > 200))
	{
		return false;
	}

	while ((who = findradius(who, self->enemy->s.origin, 175)) != NULL)
	{
		if ((who != self) && SF_Person(who) && (who->health > 0) && !SF_IsFoe(self, who))
		{
			return false;
		}
	}

	/* (at 45 degrees, or as much more as he is above) */
	d *= 0.85f;
	speed = (float)sqrt(sv_gravity->value * d * d / ((d - ((up > d * 0.6f) ? d * 0.6f : up)) * 2));
	speed = (speed > 700) ? 700 : speed;
	VectorScale(v, speed, velocity);
	velocity[2] = speed;
	t = velocity[2] / sv_gravity->value;
	VectorMA(start, t, velocity, apex);
	apex[2] = start[2] + velocity[2] * t * 0.5f;
	tr = gi.trace(start, NULL, NULL, apex, self, MASK_SOLID);

	if (tr.fraction < 1)
	{
		return false;
	}

	tr = gi.trace(apex, NULL, NULL, self->enemy->s.origin, self, MASK_SOLID);
	return tr.fraction > 0.8f;
}

/* (they do not all do it at once) */
static qboolean
SF_OneFlies(void)
{
	int i;

	for (i = game.maxclients + 1; i < globals.num_edicts; i++)
	{
		const edict_t *ent = &g_edicts[i];

		if (ent->inuse && ent->classname && ((!strcmp(ent->classname, "sf_thrown") && ent->owner && !ent->owner->client) ||
					(SF_Person(ent) && (P_DOES(ent) == DO_THROW))))
		{
			return true;
		}
	}

	return false;
}

static void
SF_LetGo(edict_t *self)
{
	int kind = SF_Throws(self);
	vec3_t start, velocity, forward, right, up;
	float m[4][3];

	if ((kind < 0) || !self->enemy)
	{
		return;
	}

	AngleVectors(self->s.angles, forward, right, up);
	VectorMA(self->s.origin, 20, up, start);

	if (GhoulKit_Bolt(self->model, NULL, "WBOLT_HAND_L", self->s.frame, m))
	{
		VectorMA(self->s.origin, m[3][0], forward, start);
		VectorMA(start, -m[3][1], right, start);
		VectorMA(start, m[3][2], up, start);
	}

	if (SF_ThrowAt(self, start, velocity))
	{
		SF_Lob(self, kind, start, velocity);
		gi.sound(self, CHAN_WEAPON, gi.soundindex("weapons/gren/throw.wav"), 0.6f, ATTN_NORM, 0);
	}
}

/* (he knows where his enemy is, or where he was that long ago) */
void
SF_Knows(edict_t *self, float ago)
{
	if (SF_Person(self) && self->enemy)
	{
		P_KNEW(self) = level.time - ago;
		VectorCopy(self->enemy->s.origin, self->monsterinfo.last_sighting);
	}
}

/* is he where he last knew him to be */
static qboolean
SF_IsWhereHeWas(const edict_t *self)
{
	vec3_t v;

	VectorSubtract(self->monsterinfo.last_sighting, self->s.origin, v);
	return (v[0] * v[0] + v[1] * v[1] < 50 * 50) && (fabs(v[2]) < 80);
}

/* He waits where he is; and when it is long since he knew of anybody, he
 * looks about there. */
static void
SF_Await(edict_t *self)
{
	if (level.time > P_KNEW(self) + 45)
	{
		self->ideal_yaw = anglemod(self->s.angles[YAW] + 60 + randk() % 240);
	}

	SF_Do(self, DO_AIM, ((P_FLAGS(self) & FLAG_KNEELS) ? moves_low : moves_aim)[SF_Arm(self)->kind], 1.5f + random() * 1.5f);
}

/* Whom he was after is out of his sight: he goes to where that was, by the
 * places of the level, and not to where he is by now. */
static void
SF_Hunt(edict_t *self, float dist)
{
	vec3_t v;
	trace_t tr;

	if (SF_IsWhereHeWas(self))
	{
		P_STUCK(self) = 0;
		SF_Await(self);
		return;
	}

	VectorSubtract(P_WAY(self), self->s.origin, v);

	if ((level.time >= P_UNTIL(self)) || (v[0] * v[0] + v[1] * v[1] < 24 * 24))
	{
		if (level.time >= P_UNTIL(self))
		{
			VectorSubtract(P_WAS(self), self->s.origin, v);
			P_STUCK(self) = (DotProduct(v, v) < 16 * 16) ? P_STUCK(self) + 1 : 0;
			VectorCopy(self->s.origin, P_WAS(self));
			P_UNTIL(self) = level.time + 0.5f;

			/* (there is no way) */
			if (P_STUCK(self) > 6)
			{
				P_STUCK(self) = 0;
				SF_Await(self);
				return;
			}
		}

		VectorCopy(self->monsterinfo.last_sighting, P_WAY(self));
		tr = gi.trace(self->s.origin, self->mins, self->maxs, P_WAY(self), self, MASK_MONSTERSOLID);

		if ((tr.fraction < 1) && (tr.ent != self->enemy))
		{
			SF_NextPlace(self, self->monsterinfo.last_sighting, P_WAY(self));
		}

		VectorSubtract(P_WAY(self), self->s.origin, v);
		self->ideal_yaw = vectoyaw(v);
	}

	ai_go(self, P_WAY(self), dist);
}

enum { IS_RIGHT, IS_CLOSE, IS_FAR };

/* Is his enemy as far off as he would have him, for what he fights with? What
 * was wrong is so until it is well better. */
static int
SF_Distance(edict_t *self)
{
	const int with = SF_Person(self)->weapon;
	vec3_t v;
	float d;

	if ((self->monsterinfo.aiflags & AI_STAND_GROUND) || !arm_fights[with].away)
	{
		return IS_RIGHT;
	}

	VectorSubtract(self->enemy->s.origin, self->s.origin, v);
	d = VectorLength(v);

	if (d <= arm_fights[with].close * ((P_FLAGS(self) & FLAG_TOOCLOSE) ? 1.2f : 0.75f))
	{
		P_FLAGS(self) |= FLAG_TOOCLOSE;
		return IS_CLOSE;
	}

	P_FLAGS(self) &= ~FLAG_TOOCLOSE;

	if (!(arm_fights[with].how & FIGHTS_AFAR) &&
		(d >= arm_fights[with].away * ((P_FLAGS(self) & FLAG_TOOFAR) ? 0.75f : 1.2f)))
	{
		P_FLAGS(self) |= FLAG_TOOFAR;
		return IS_FAR;
	}

	P_FLAGS(self) &= ~FLAG_TOOFAR;
	return IS_RIGHT;
}

/* he gets up, if he is down */
static qboolean
SF_Rises(edict_t *self)
{
	if (!(P_FLAGS(self) & FLAG_KNEELS))
	{
		return false;
	}

	SF_Do(self, DO_RELOAD, "", 0);
	return SF_Move(self, moves_up[SF_Arm(self)->kind]);
}

/* He aims at who is before him: on his knee, if he could shoot from there and
 * did not just get up. */
static void
SF_Aims(edict_t *self, float seconds)
{
	const int with = SF_Person(self)->weapon, kind = SF_Arm(self)->kind;
	vec3_t from, to, v, forward;
	qboolean low;

	VectorCopy(self->s.origin, from);
	AngleVectors(self->s.angles, forward, NULL, NULL);
	VectorSubtract(self->enemy->s.origin, from, v);
	v[2] = 0;
	VectorNormalize(v);
	low = !(arm_fights[with].how & FIGHTS_STANDING) && moves_low[kind] && (!P_ROSE(self) || (level.time > P_ROSE(self) + 3)) && (DotProduct(v, forward) > 0.98f) && SF_ShotAt(self, from, to);

	if (!low)
	{
		if (!SF_Rises(self))
		{
			SF_Do(self, DO_AIM, moves_aim[kind], seconds);
		}

		return;
	}

	if (P_FLAGS(self) & FLAG_KNEELS)
	{
		SF_Do(self, DO_AIM, moves_low[kind], seconds);
	}
	else if (SF_Move(self, moves_low[kind]))
	{
		P_FLAGS(self) |= FLAG_KNEELS;
		SF_Do(self, DO_AIM, moves_down[kind], (seconds < 0.5f) ? 0.5f : seconds);
	}
	else
	{
		SF_Do(self, DO_AIM, moves_aim[kind], seconds);
	}
}

enum { GOES_BACK, ROLLS_RIGHT, ROLLS_LEFT }; /* (lefty) */

/* He goes backwards, or if there is something behind him aside as well: the
 * way that has the most room, and from which he can still shoot. */
static qboolean
SF_BacksOff(edict_t *self)
{
	static const struct { float turn, worth; } ways[] = { { 0, 1 }, { 45, 0.8f }, { -45, 0.8f }, { 90, 0.5f }, { -90, 0.5f } };
	const int kind = SF_Arm(self)->kind;
	const char *list;
	vec3_t v, dir, from, to;
	trace_t tr;
	float best = 0, turn = 0, room;
	int i;

	if (!moves_back[kind])
	{
		return false;
	}

	VectorSubtract(self->s.origin, self->enemy->s.origin, v);
	v[YAW] = vectoyaw(v);
	v[PITCH] = v[ROLL] = 0;

	for (i = 0; i < (int)(sizeof(ways) / sizeof(ways[0])); i++)
	{
		vec3_t angles;

		VectorCopy(v, angles);
		angles[YAW] += ways[i].turn;
		AngleVectors(angles, dir, NULL, NULL);
		VectorMA(self->s.origin, 128, dir, to);
		tr = gi.trace(self->s.origin, self->mins, self->maxs, to, self, MASK_MONSTERSOLID);
		VectorMA(self->s.origin, 18, dir, from);
		from[2] += self->viewheight - 8;

		if ((tr.fraction * 128 < 40) || (!(arm_fights[SF_Person(self)->weapon].how & FIGHTS_LATER) && !SF_ShotAt(self, from, to)))
		{
			continue;
		}

		/* (he does not turn about for a little more) */
		room = tr.fraction * ways[i].worth * ((P_BACK(self) == ways[i].turn) ? 1.25f : 1);

		if (room > best)
		{
			best = room;
			turn = ways[i].turn;
		}
	}

	if (best <= 0)
	{
		return false;
	}

	if (SF_Rises(self))
	{
		return true;
	}

	list = (turn >= 90) ? moves_side[kind][0] : (turn <= -90) ? moves_side[kind][1] : moves_back[kind];

	if (!SF_Move(self, list) && !SF_Move(self, moves_back[kind]))
	{
		return false;
	}

	P_DOES(self) = DO_SIDE;
	P_UNTIL(self) = level.time + 1;
	P_BACK(self) = turn;
	self->monsterinfo.lefty = GOES_BACK;
	return true;
}

/* A shot goes past him: now and then he rolls out of its way, the more often
 * the harder the game is. */
static void
SF_Dodges(edict_t *self, edict_t *who, vec3_t start, vec3_t dir)
{
	static const float often[5] = { 0.3f, 0.5f, 1, 3, 99 };
	vec3_t v, forward, right, to;
	trace_t tr;
	int left;

	if ((self->enemy != who) || (P_DOES(self) > DO_SIDE) || (self->monsterinfo.aiflags & (AI_STAND_GROUND | AI_COMBAT_POINT)) ||
		(P_DODGED(self) && (level.time < P_DODGED(self) + 3)) || (level.time > P_KNEW(self) + 0.2f) || (SF_Arm(self)->kind == ARMS_NONE) ||
		(random() > often[SF_Tough()] * arm_fights[SF_Person(self)->weapon].dodges))
	{
		return;
	}

	AngleVectors(self->s.angles, forward, right, NULL);
	VectorSubtract(self->s.origin, start, v);
	VectorNormalize(v);

	if (DotProduct(forward, v) > -0.707f)
	{
		return;
	}

	/* (away from the shot, on the side of it that he is on) */
	VectorSubtract(self->s.origin, start, v);
	VectorMA(v, -DotProduct(v, dir), dir, v);
	left = DotProduct(v, right) < 0;
	VectorMA(self->s.origin, left ? -64 : 64, right, to);
	tr = gi.trace(self->s.origin, self->mins, self->maxs, to, self, MASK_MONSTERSOLID);

	if ((tr.fraction < 1) || !SF_Move(self, left ? "STD_XROLL_LT_A_A" : "STD_XROLL_RT_A_A"))
	{
		return;
	}

	SF_Do(self, DO_SIDE, "", 4);
	P_DODGED(self) = level.time;
	self->monsterinfo.lefty = left ? ROLLS_LEFT : ROLLS_RIGHT;
}

/* Whom he does not see any more he shoots at for a while where he last saw
 * him, or heard him: where is that, and can he? */
static qboolean
SF_Guess(edict_t *self, vec3_t at)
{
	const sf_arm_t *arm = SF_Arm(self);
	vec3_t from, v;
	trace_t tr;

	if ((arm->kind == ARMS_NONE) || (arm->kind == ARMS_JAWS) || (arm->kind == ARMS_HORNS) || (SF_Person(self)->weapon == W_PULSE) ||
		(self->monsterinfo.aiflags & AI_COMBAT_POINT) || !SF_IsFoe(self, self->enemy))
	{
		return false;
	}

	if (P_NOISE(self) && (level.time < P_NOISE(self) + 8))
	{
		VectorCopy(self->monsterinfo.last_sighting, at);
	}
	else if (P_FACED(self) && (level.time < P_KNEW(self) + 4))
	{
		VectorCopy(P_SEEN(self), at);
	}
	else
	{
		return false;
	}

	VectorCopy(self->s.origin, from);
	from[2] += self->viewheight - 8;
	at[2] += 11;
	VectorSubtract(at, from, v);

	/* (nor does he shoot at his own feet) */
	if ((VectorLength(v) > arm->range) || (VectorLength(v) < ((arm->kind == ARMS_LAUNCHER) ? 200 : 64)))
	{
		return false;
	}

	tr = gi.trace(from, NULL, NULL, at, self, MASK_SHOT);
	return (tr.fraction == 1) || SF_IsFoe(self, SF_Whose(tr.ent));
}

static qboolean
SF_ShootsBlind(edict_t *self)
{
	const sf_arm_t *arm = SF_Arm(self);
	vec3_t at;

	if ((P_CLIP(self) <= 0) || !SF_Guess(self, at))
	{
		return false;
	}

	SF_Do(self, DO_GUESS, ((P_FLAGS(self) & FLAG_KNEELS) ? moves_low : moves_aim)[arm->kind], arm->delay * (0.6f + random() * 0.6f));
	P_BURST(self) = 0;
	return true;
}

/* (he aims, and then he shoots) */
static void
SF_Guesses(edict_t *self, qboolean over, qboolean sees)
{
	const sf_arm_t *arm = SF_Arm(self);
	vec3_t at, v;
	float turn;

	if (sees || !SF_Guess(self, at))
	{
		SF_Decide(self);
		return;
	}

	VectorSubtract(at, self->s.origin, v);
	self->ideal_yaw = vectoyaw(v);
	M_ChangeYaw(self);
	turn = anglemod(self->ideal_yaw - self->s.angles[YAW]);

	if (P_BURST(self) <= 0)
	{
		if ((level.time >= P_UNTIL(self)) && ((turn < 15) || (turn > 345)))
		{
			SF_Do(self, DO_GUESS, ((P_FLAGS(self) & FLAG_KNEELS) ? moves_lowfire : moves_fire)[arm->kind], 1.2f);
			P_BURST(self) = 1 + randk() % arm->burst;
			P_STUCK(self) = 0;
		}

		return;
	}

	if (!P_STUCK(self) && ((arm->kind == ARMS_AUTO) || (P_ELAPSED(self) <= FRAMETIME * 1000)))
	{
		SF_PersonFire(self);
	}

	if ((P_CLIP(self) <= 0) || (level.time > P_UNTIL(self)) || (over && (--P_BURST(self) <= 0)))
	{
		SF_Decide(self);
	}
}

/* what is next when something is done */
static void
SF_Decide(edict_t *self)
{
	vec3_t start, velocity;
	const sf_arm_t *arm = SF_Arm(self);
	qboolean sees;
	int where;

	/* (he hops about on the other leg, or holds his arm) */
	if ((level.time < P_HURTS(self)) && !(P_FLAGS(self) & FLAG_KNEELS) && SF_Move(self, moves_limb[(int)P_LIMB(self) & 3][1]))
	{
		SF_Do(self, DO_HURT, "", 0);
		SF_Speak(self, "writhe", 7);
		return;
	}

	if (!SF_IsFoe(self, self->enemy) || (arm->kind == ARMS_HORNS))
	{
		self->enemy = NULL;

		if (SF_Corner(self))
		{
			SF_ToCorner(self, self->goalentity);
			return;
		}

		self->monsterinfo.pausetime = level.time + 100000000;
		SF_PersonStand(self);
		return;
	}

	if (arm->kind == ARMS_NONE)
	{
		SF_PersonRun(self);
		return;
	}

	if (P_CLIP(self) <= 0)
	{
		if (SF_Rises(self))
		{
			return;
		}

		P_CLIP(self) = arm->clip;

		if (SF_Move(self, moves_reload[arm->kind]))
		{
			P_DOES(self) = DO_RELOAD;
			return;
		}
	}

	if (self->monsterinfo.aiflags & AI_COMBAT_POINT)
	{
		SF_PersonRun(self);
		return;
	}

	sees = SF_Sees(self, self->enemy);

	if (!sees && SF_ShootsBlind(self))
	{
		return;
	}

	if (!sees || !SF_ClearShot(self))
	{
		if ((self->monsterinfo.aiflags & AI_STAND_GROUND) || (SF_IsWhereHeWas(self) && !sees))
		{
			SF_Await(self);
		}
		else
		{
			self->monsterinfo.attack_state = AS_STRAIGHT;
			SF_PersonRun(self);
		}

		return;
	}

	if (arm->kind == ARMS_JAWS)
	{
		SF_PersonAttack(self);
		return;
	}

	where = SF_Distance(self);

	if (where == IS_FAR)
	{
		if (!SF_Rises(self))
		{
			self->monsterinfo.attack_state = AS_STRAIGHT;
			SF_PersonRun(self);
		}

		return;
	}

	if ((SF_Throws(self) >= 0) && (level.time > P_THREW(self)) && !(randk() % 5) && !SF_OneFlies())
	{
		VectorCopy(self->s.origin, start);
		start[2] += 30;

		if (SF_ThrowAt(self, start, velocity))
		{
			P_THREW(self) = level.time + 8 + random() * 8;
			SF_Do(self, DO_THROW, "STD_TGRENADE_N_A_N CCH_TLOBGRENADE_N_A_N", 0);
			return;
		}
	}

	if ((where == IS_CLOSE) && SF_BacksOff(self))
	{
		return;
	}

	SF_Aims(self, arm->delay * (0.6f + random() * 0.6f));
}

void
SF_PersonAttack(edict_t *self)
{
	vec3_t v;

	/* (a dog leaps; at who is close, it is in the middle of that) */
	if (SF_Arm(self)->kind == ARMS_JAWS)
	{
		VectorSubtract(self->enemy->s.origin, self->s.origin, v);
		v[2] = 0;
		P_BURST(self) = 0;
		SF_Do(self, DO_FIRE, moves_fire[ARMS_JAWS], 1.5f);
		P_ELAPSED(self) = (VectorLength(v) < 68) ? 400 : 0;
		SF_Bark(self);
		return;
	}

	/* (he is seen a moment before he shoots) */
	SF_Aims(self, 0.3f + (3 - SF_Hard()) * 0.15f);
}

qboolean
SF_PersonCheck(edict_t *self)
{
	if (!SF_ClearShot(self) || ((SF_Arm(self)->kind != ARMS_JAWS) && (SF_Distance(self) == IS_FAR)))
	{
		return false;
	}

	self->monsterinfo.attack_state = AS_MISSILE;
	return true;
}

/* What the player has of somebody else's shot: a twentieth of what his own
 * does, to a half. (The base game has it halved where the skill is none.) */
int
SF_ToPlayer(int damage)
{
	static const float worse[5] = { 0.05f, 0.1f, 0.15f, 0.25f, 0.5f };
	int take = (int)(damage * worse[SF_Tough()] * ((skill->value == SKILL_EASY) ? 2 : 1));

	return take < 1 ? 1 : take;
}

static void SF_ShotPast(edict_t *who, vec3_t start, vec3_t dir);
static void SF_Dodges(edict_t *self, edict_t *who, vec3_t start, vec3_t dir);

/*
 * A shot that finds what of somebody it goes into: past his ear is past him.
 */
void
SF_Bullet(edict_t *self, vec3_t start, vec3_t aim, int damage, int kick,
		float spread, float range, int mod)
{
	vec3_t dir, right, up, from, end, a, b, v, forward, angles;
	edict_t *skip = self;
	const char *part;
	trace_t tr;
	float at, r, u, size;
	int i, take;

	vectoangles(aim, angles);
	AngleVectors(angles, forward, right, up);
	r = crandom() * spread;
	u = crandom() * spread;

	for (i = 0; i < 3; i++)
	{
		dir[i] = forward[i] + right[i] * r + up[i] * u;
	}

	VectorNormalize(dir);
	VectorCopy(start, from);
	VectorMA(start, range, dir, end);

	if (!(gi.pointcontents(start) & MASK_WATER))
	{
		tr = gi.trace(start, NULL, NULL, end, self, MASK_SHOT | MASK_WATER);

		if ((tr.fraction < 1.0) && (tr.contents & MASK_WATER))
		{
			SF_Impact(&tr, dir, damage);
		}
	}

	for (i = 0; i < 8; i++)
	{
		tr = gi.trace(from, NULL, NULL, end, skip, MASK_SHOT);

		if ((tr.fraction == 1.0) || (tr.surface && (tr.surface->flags & SURF_SKY)))
		{
			return;
		}

		if (tr.ent->client && SF_Person(self) && (P_FLAGS(self) & FLAG_MISSES))
		{
			skip = tr.ent;
			VectorCopy(tr.endpos, from);
			continue;
		}

		if (!SF_Person(tr.ent) || ((tr.ent->health <= 0) && SF_IsBeast(SF_Person(tr.ent))))
		{
			break;
		}

		/* (as he sees it) */
		AngleVectors(tr.ent->s.angles, forward, right, up);
		VectorSubtract(tr.endpos, tr.ent->s.origin, v);
		size = tr.ent->s.modelindex2 ? 32.0f / tr.ent->s.modelindex2 : 1;
		VectorMA(v, -16, dir, v);
		a[0] = DotProduct(v, forward);
		a[1] = -DotProduct(v, right);
		a[2] = DotProduct(v, up);
		VectorMA(v, 160, dir, v);
		b[0] = DotProduct(v, forward);
		b[1] = -DotProduct(v, right);
		b[2] = DotProduct(v, up);
		VectorScale(a, size, a);
		VectorScale(b, size, b);
		part = GhoulKit_Hit(tr.ent->model, tr.ent->s.frame, tr.ent->s.skinnum, a, b, &at);

		if (!part)
		{
			skip = tr.ent;
			VectorCopy(tr.endpos, from);
			continue;
		}

		VectorMA(tr.endpos, at * 160 - 16, dir, tr.endpos);
		SF_ShotPerson(self, tr.ent, part, damage, kick, dir, tr.endpos, mod);
		return;
	}

	tr.ent = SF_Whose(tr.ent);

	if (tr.ent->takedamage)
	{
		take = SF_VehicleTakes(tr.ent, damage);

		if (tr.ent->client && !self->client)
		{
			take = SF_ToPlayer(damage);
		}

		if (!tr.ent->client && !(tr.ent->svflags & SVF_MONSTER))
		{
			SF_Impact(&tr, dir, damage);
		}

		VectorCopy(tr.plane.normal, v);
		T_Damage(tr.ent, self, self, dir, tr.endpos, v, take, kick, DAMAGE_BULLET, mod);
		return;
	}

	SF_Impact(&tr, dir, damage);

	if (!self->client)
	{
		SF_WentBy(self, start, &tr, SF_Person(self) ? arm_tracer[SF_Person(self)->weapon] : NULL);
	}
	else
	{
		SF_ShotPast(self, start, dir);
		SF_Heard(self, tr.endpos, 60, NULL);
	}
}

/* is one of the words in a name */
static qboolean
SF_NameHas(const char *name, const char *words)
{
	const char *at;
	int n;

	while (*words)
	{
		for (n = 0; words[n] && (words[n] != ' '); n++)
		{
		}

		for (at = name; *at; at++)
		{
			if (!Q_strncasecmp((char *)at, (char *)words, n))
			{
				return true;
			}
		}

		words += words[n] ? n + 1 : n;
	}

	return false;
}

/* which of his limbs that is, by its name: _LFOREARM_B_T, _COATHIPS_RFTHIGH */
static int
SF_WhichLimb(const char *part, qboolean arm)
{
	part += (part[0] && !Q_strncasecmp((char *)part, "GZ", 2)) ? 2 : 0;
	part += (*part == '_') ? 1 : 0;
	part += !Q_strncasecmp((char *)part, "COATHIPS_", 9) ? 9 : 0;
	part += !Q_strncasecmp((char *)part, "DRESSHIPS_", 10) ? 10 : 0;

	return (arm ? LIMB_RIGHT_ARM : LIMB_RIGHT_LEG) + (((*part == 'L') || (*part == 'l')) ? 1 : 0);
}

/* a shot throws him off his feet */
static void
SF_ThrowBack(edict_t *self)
{
	vec3_t forward;

	if (self->velocity[2] < 10)
	{
		AngleVectors(self->s.angles, forward, NULL, NULL);
		VectorScale(forward, -200, self->velocity);
		self->velocity[2] = 120;
		self->groundentity = NULL;
	}
}

/* it is where it hurts most (a node of his says where that is) */
static qboolean
SF_InTheGroin(edict_t *who, vec3_t point)
{
	vec3_t v, forward, right, up;
	float m[4][3], size = who->s.modelindex2 ? who->s.modelindex2 / 32.0f : 1;
	int i;

	if (!GhoulKit_Bolt(who->model, NULL, "GBOLT_GROIN", who->s.frame, m))
	{
		return false;
	}

	AngleVectors(who->s.angles, forward, right, up);

	for (i = 0; i < 3; i++)
	{
		v[i] = who->s.origin[i] + size * (m[3][0] * forward[i] - m[3][1] * right[i] + m[3][2] * up[i]) - point[i];
	}

	return VectorLength(v) < 5 * size;
}

void
SF_ShotPerson(edict_t *self, edict_t *who, const char *part, int damage,
		int kick, vec3_t dir, vec3_t point, int mod)
{
	const sf_person_t *is = SF_Person(who);
	/* (buckshot, a slug and the like) */
	qboolean heavy = (damage >= 100) || (kick >= 5);
	qboolean dead = who->health <= 0;
	vec3_t normal;

	VectorNegate(dir, normal);
	P_HITIN(who) = PART_BODY;

	if (SF_IsBeast(is))
	{
		if ((is->body == 'd') && SF_NameHas(part, "EAR JAW TOOTH HEAD"))
		{
			P_HITIN(who) = PART_HEAD;
		}
	}
	else if (SF_NameHas(part, "NECK"))
	{
		P_HITIN(who) = PART_THROAT;
	}
	/* (before the head: there is an ear in a forearm) */
	else if (SF_NameHas(part, "BICEP FOREARM OPEN CLOSED HAND"))
	{
		P_HITIN(who) = PART_ARM;
	}
	else if (SF_NameHas(part, "HEAD FACE EAR HAIR BANG PONYTAIL MOHAWK"))
	{
		P_HITIN(who) = PART_HEAD;
	}
	else if (SF_NameHas(part, "THIGH CALF FOOT HEELS"))
	{
		P_HITIN(who) = PART_LEG;
	}
	else if (SF_NameHas(part, "HIPS") && SF_InTheGroin(who, point))
	{
		P_HITIN(who) = PART_GROIN;
	}

	/* (what he wears takes it for a while) */
	if ((P_ARMOR(who) > 0) && ((is->armor & 2) || (P_HITIN(who) == PART_BODY) || (P_HITIN(who) == PART_GROIN) ||
			((is->armor & 16) && ((P_HITIN(who) == PART_ARM) || (P_HITIN(who) == PART_LEG)))))
	{
		if (damage <= P_ARMOR(who))
		{
			P_ARMOR(who) -= damage;
			SF_Effect(SF_EffectIndex("armorhit"), point, normal, NULL);
			gi.sound(who, CHAN_BODY, gi.soundindex("impact/armor/hit.wav"), 0.6f, ATTN_NORM, 0);
			M_ReactToDamage(who, self);
			return;
		}

		damage -= P_ARMOR(who);
		P_ARMOR(who) = 0;
	}

	if ((P_HITIN(who) == PART_HEAD) || (P_HITIN(who) == PART_THROAT))
	{
		damage *= 10;
	}
	else if ((P_HITIN(who) != PART_BODY) && (P_HITIN(who) != PART_GROIN))
	{
		damage = (damage + 1) / 2;
	}

	if (damage > who->health + 150)
	{
		damage = who->health + 150;
	}

	if (!SF_IsBeast(is))
	{
		/* (who has not noticed is hurt twice as much: T_Damage) */
		SF_Wound(who, part, (self->client && !who->enemy && (who->health > 0)) ? damage * 2 : damage, dir, point, heavy);
	}

	if ((P_HITIN(who) == PART_ARM) || (P_HITIN(who) == PART_LEG))
	{
		P_LIMB(who) = (float)SF_WhichLimb(part, P_HITIN(who) == PART_ARM);
		P_HURTS(who) = level.time + (5 + random() * 2) * (4 - SF_Tough()) * 0.25f;
	}

	if ((P_HITIN(who) == PART_HEAD) || (P_HITIN(who) == PART_THROAT))
	{
		P_MUTE(who) = 1;
	}

	T_Damage(who, self, self, dir, point, normal, damage, kick, DAMAGE_BULLET, mod);

	/* (it comes out of him again) */
	if (!SF_IsBeast(is) && (dead ? SF_ComesOut(who, point) : heavy))
	{
		SF_Effect(SF_EffectIndex("environ/gb_exitw"), point, dir, NULL);
	}

	if (who->inuse)
	{
		P_HITIN(who) = PART_NONE;
	}
}

/* his shot is seen where the end of his weapon is, and heard with that */
static void
SF_Flash(edict_t *self, vec3_t start, vec3_t dir)
{
	const sf_arm_t *arm = SF_Arm(self);
	int effect = arm->flash ? SF_EffectIndex(arm->flash) : 0;
	vec3_t forward, right, up, at;
	float m[4][3];

	if (!effect)
	{
		gi.sound(self, CHAN_WEAPON, gi.soundindex((char *)arm->noise), 1, ATTN_NORM, 0);
		return;
	}

	VectorCopy(start, at);

	if (GhoulKit_Bolt(self->model, arm->held, "FLASH", self->s.frame, m))
	{
		AngleVectors(self->s.angles, forward, right, up);
		VectorMA(self->s.origin, m[3][0], forward, at);
		VectorMA(at, -m[3][1], right, at);
		VectorMA(at, m[3][2], up, at);
	}

	SF_Effect(effect, at, dir, NULL);
}

/* one shot of his, towards somewhere */
static void
SF_ShootAt(edict_t *self, vec3_t start, vec3_t dir, qboolean aimed)
{
	const sf_person_t *who = SF_Person(self);
	const sf_arm_t *arm = SF_Arm(self);
	int i;

	if (arm->kind == ARMS_NONE)
	{
		return;
	}

	SF_Flash(self, start, dir);
	SF_Noise(start);
	SF_Alarm(arm_heard[who->weapon]);
	SF_Danger((self->enemy && self->enemy->client) ? self->enemy : NULL);

	if (arm->kind == ARMS_LAUNCHER)
	{
		SF_FireRocket(self, start, dir, arm->damage);
	}
	else if (who->weapon == W_PULSE)
	{
		gi.sound(self, CHAN_WEAPON, gi.soundindex((char *)arm->noise), 1, ATTN_NONE, 0);
		SF_FireBeam(self, start, dir, true);
	}
	else if (who->weapon == W_SHOTGUN)
	{
		for (i = 0; i < 6; i++)
		{
			SF_Bullet(self, start, dir, arm->damage / 2, 1, arm->spread, 1200, MOD_SHOTGUN);
		}
	}
	else
	{
		SF_Bullet(self, start, dir, arm->damage, 2, aimed ? 0 : arm->spread, arm->range * 1.5f, MOD_MACHINEGUN);
	}

	gi.WriteByte(svc_muzzleflash);
	gi.WriteShort(self - g_edicts);
	gi.WriteByte(MZ_SILENCED | MZ_BLASTER2);
	gi.multicast(start, MULTICAST_PVS);
}

/* (what it has before it, near enough) */
static void
SF_Bite(edict_t *self)
{
	vec3_t forward, to, normal;
	float dist;

	AngleVectors(self->s.angles, forward, NULL, NULL);
	VectorSubtract(self->enemy->s.origin, self->s.origin, to);
	dist = VectorNormalize(to);

	if ((dist > SF_Arm(self)->range) || (DotProduct(to, forward) < 0.5f) || !visible(self, self->enemy))
	{
		return;
	}

	gi.sound(self, CHAN_WEAPON, gi.soundindex((randk() & 1) ? "enemy/dog/bite1.wav" : "enemy/dog/bite2.wav"), 0.8f, ATTN_NORM, 0);
	VectorNegate(to, normal);
	T_Damage(self->enemy, self, self, to, self->enemy->s.origin, normal,
			self->enemy->client ? 5 + 5 * SF_Hard() : SF_Arm(self)->damage, 10, 0, MOD_HIT);
}

/* Does somebody hit the player, at whom he aims? The better the nearer, and
 * the longer he sees him; worse who runs across, or jumps. Who does not hits
 * what is next to him, and he hears it. */
static void
SF_AimsAt(edict_t *self, vec3_t start, vec3_t at)
{
	static const float well[5] = { 0.25f, 0.4f, 1, 1.5f, 2 }, slow[5] = { 4, 2, 1, 0.5f, 0.3f };
	const edict_t *who = self->enemy;
	const int with = SF_Person(self)->weapon, tough = SF_Tough();
	vec3_t v, to, forward, right, up;
	float d, p, t, across, speed;
	int i;

	for (i = 0; strncmp(SF_Person(self)->classname, place_aims[i].place, strlen(place_aims[i].place)); i++)
	{
	}

	VectorSubtract(at, start, to);
	VectorNormalize(to);
	VectorSubtract(who->s.origin, self->s.origin, v);
	d = VectorLength(v);
	AngleVectors(self->s.angles, forward, NULL, NULL);
	vectoangles(to, v);
	AngleVectors(v, NULL, right, up);
	VectorCopy(who->velocity, v);
	speed = VectorNormalize(v);
	across = (1 - (float)fabs(DotProduct(forward, v))) * speed / 225;
	p = 1;

	if (d >= 64)
	{
		p = DotProduct(forward, to) * place_aims[i].aims * arm_fights[with].aims * well[tough] * (1 - 0.6f * across);

		if (d > arm_fights[with].away)
		{
			p *= (arm_fights[with].away / d) * (arm_fights[with].away / d);
		}

		if (!who->groundentity)
		{
			p *= 0.6f;
		}

		t = level.time - P_FACED(self) - slow[tough] * place_aims[i].waits * arm_fights[with].waits;
		d = (d - 64) / 64;

		if (t < slow[tough] * place_aims[i].settles * arm_fights[with].settles)
		{
			p *= (t > 0) ? t / (slow[tough] * place_aims[i].settles * arm_fights[with].settles) : 0;
		}

		if (d < 1)
		{
			p = 1 - d + d * p;
		}
	}

	if (random() <= p)
	{
		P_FLAGS(self) &= ~FLAG_MISSES;
		VectorMA(at, crandom() * 14, right, at);
		at[2] += crandom() * 16;
		return;
	}

	P_FLAGS(self) |= FLAG_MISSES;

	if (!who->groundentity)
	{
		VectorMA(at, crandom() * 8, right, at);
		VectorMA(at, -16 - random() * 16, up, at);
		return;
	}

	/* (behind who runs; else to either side) */
	d = 16 + random() * 16;
	t = DotProduct(who->velocity, right);
	VectorMA(at, ((across > 0.1f) ? (t > 0) : (randk() & 1)) ? -d : d, right, at);
	VectorMA(at, crandom() * 8, up, at);
}

static void
SF_PersonFire(edict_t *self)
{
	const sf_arm_t *arm = SF_Arm(self);
	const qboolean guesses = P_DOES(self) == DO_GUESS;
	vec3_t forward, right, start, to, dir;

	if ((arm->kind == ARMS_NONE) || (P_CLIP(self) <= 0) || !SF_IsFoe(self, self->enemy))
	{
		return;
	}

	if (arm->kind == ARMS_JAWS)
	{
		SF_Bite(self);
		return;
	}

	AngleVectors(self->s.angles, forward, right, NULL);
	VectorMA(self->s.origin, 20, forward, start);
	start[2] += 16;

	if (!guesses && !SF_ShotAt(self, start, to))
	{
		VectorCopy(self->enemy->s.origin, to);
		to[2] += self->enemy->viewheight * 0.5f;
	}

	if (guesses)
	{
		if (!SF_Guess(self, to))
		{
			return;
		}
	}
	else if (self->enemy->client)
	{
		SF_AimsAt(self, start, to);
	}

	VectorSubtract(to, start, dir);
	VectorNormalize(dir);

	/* (not at who is not before him) */
	if (dir[0] * forward[0] + dir[1] * forward[1] < 0.6)
	{
		return;
	}

	P_CLIP(self)--;
	SF_ShootAt(self, start, dir, !guesses && self->enemy->client);
	P_FLAGS(self) &= ~FLAG_MISSES;
}

/* Nobody notices anything before the player has come near, or one of them
 * lies dead by him. */
static qboolean
SF_Awake(edict_t *self)
{
	const edict_t *player = level.sight_client;
	vec3_t v;
	int i;

	if (P_FLAGS(self) & (FLAG_AWAKE | FLAG_WAKES))
	{
		return true;
	}

	if (player)
	{
		VectorSubtract(player->s.origin, self->s.origin, v);

		if (DotProduct(v, v) < 800 * 800)
		{
			P_FLAGS(self) |= FLAG_AWAKE;
			return true;
		}
	}

	/* (once a second, not all of them at the same time) */
	for (i = (int)maxclients->value + 1; !((level.framenum + self->s.number) % 10) && (i < globals.num_edicts); i++)
	{
		if (g_edicts[i].inuse && SF_Person(&g_edicts[i]) && (g_edicts[i].deadflag == DEAD_DEAD))
		{
			VectorSubtract(g_edicts[i].s.origin, self->s.origin, v);

			if (DotProduct(v, v) < 200 * 200)
			{
				P_FLAGS(self) |= FLAG_AWAKE;
				return true;
			}
		}
	}

	return false;
}

/* does he face it: who moves is noticed further to the side */
static qboolean
SF_Faces(edict_t *self, const edict_t *other)
{
	float speed = DotProduct(other->velocity, other->velocity), least = -0.2f;
	vec3_t v, forward;

	if (P_FLAGS(self) & FLAG_INATTENTIVE)
	{
		speed *= 0.01f;
		least += 0.225f;
	}

	least -= (speed > 40000) ? 0.5f : (speed > 10000) ? 0.25f : 0;
	AngleVectors(self->s.angles, forward, NULL, NULL);
	VectorSubtract(other->s.origin, self->s.origin, v);
	VectorNormalize(v);
	return DotProduct(v, forward) > least;
}

/* Does he make out the head of somebody who leans around a corner: not at
 * once, later the darker it is there, and then for a while. */
qboolean
SF_Spots(edict_t *self, const edict_t *other)
{
	float much = 0.5f * (other->light_level / 128.0f * 0.75f + 0.25f);

	if (!SF_Person(self) || (P_SPOTTED(self) && (level.time < P_SPOTTED(self) + 4)))
	{
		return true;
	}

	if (random() >= (self->enemy ? much : much * 0.1f))
	{
		return false;
	}

	P_SPOTTED(self) = level.time;
	return self->enemy || (other->light_level >= 64);
}

/* is it anything to him that somebody is heard */
static qboolean
SF_Heeds(edict_t *self, edict_t *who)
{
	return (SF_Arm(self)->kind == ARMS_NONE) || SF_IsFoe(self, who);
}

/* (whom a script has begin calls nobody) */
void
SF_Alone(edict_t *who)
{
	if (SF_Person(who))
	{
		P_FLAGS(who) |= FLAG_ALONE;
	}
}

/* Something is heard: by whom, how far, and (or NULL) who died of it without
 * a sound, which only those know who see him. */
void
SF_Heard(edict_t *who, vec3_t where, float radius, edict_t *quiet)
{
	const edict_t *player = level.sight_client;
	edict_t *ent;
	vec3_t v;
	int i;

	if (deathmatch->value || (radius <= 0) || (who->flags & FL_NOTARGET))
	{
		return;
	}

	for (i = (int)maxclients->value + 1; i < globals.num_edicts; i++)
	{
		ent = &g_edicts[i];

		if (!ent->inuse || (ent == who) || (ent == quiet) || !SF_Person(ent) || (ent->health <= 0) ||
			(P_FLAGS(ent) & (FLAG_DORMANT | FLAG_DEAF)))
		{
			continue;
		}

		VectorSubtract(where, ent->s.origin, v);

		if (DotProduct(v, v) > radius * radius)
		{
			continue;
		}

		if (!(P_FLAGS(ent) & (FLAG_AWAKE | FLAG_WAKES)))
		{
			if (!player)
			{
				continue;
			}

			VectorSubtract(player->s.origin, ent->s.origin, v);

			if (v[0] * v[0] + v[1] * v[1] + 16 * v[2] * v[2] >= 1024 * 1024)
			{
				continue;
			}
		}

		if (SF_Heeds(ent, who) && (!quiet || (!(P_FLAGS(ent) & FLAG_BLIND) && SF_Faces(ent, quiet) && visible(ent, quiet))))
		{
			P_HEARS(ent) = who;
		}
	}

	if (!quiet)
	{
		SF_Noise(where);
	}
}

/* who stands about where the player shot at nothing knows of it */
static void
SF_ShotPast(edict_t *who, vec3_t start, vec3_t dir)
{
	edict_t *ent;
	vec3_t v;
	float dist, dot;
	int i;

	if (deathmatch->value || (who->flags & FL_NOTARGET))
	{
		return;
	}

	for (i = (int)maxclients->value + 1; i < globals.num_edicts; i++)
	{
		ent = &g_edicts[i];

		if (!ent->inuse || !SF_Person(ent) || (ent->health <= 0) || (P_FLAGS(ent) & (FLAG_DORMANT | FLAG_DEAF)))
		{
			continue;
		}

		VectorSubtract(ent->s.origin, start, v);
		dist = VectorNormalize(v);
		dot = DotProduct(v, dir);

		if ((dist < 800) && (dot > 0.9397f) && SF_Heeds(ent, who))
		{
			P_HEARS(ent) = who;
			SF_Dodges(ent, who, start, dir);
		}
	}
}

/* he knows of somebody: those near him do, too, but once */
static void
SF_CallHelp(edict_t *self, edict_t *foe)
{
	vec3_t v;

	VectorSubtract(foe->s.origin, self->s.origin, v);

	if (!(P_FLAGS(self) & FLAG_ALONE) && (DotProduct(v, v) < 1000 * 1000))
	{
		P_FLAGS(self) |= FLAG_ALONE;
		SF_Heard(foe, self->s.origin, 500, NULL);
		P_HEARS(self) = NULL;
	}
}

/* is there anybody to go after */
static qboolean
SF_Look(edict_t *self)
{
	edict_t *other = level.sight_client, *seen = NULL, *heard = P_HEARS(self);
	const sf_person_t *who = SF_Person(self);
	vec3_t v;
	float dist, near_by;
	int flags = P_FLAGS(self), i, first, count;
	qboolean idles;
	float ms;

	if ((SF_Arm(self)->kind == ARMS_HORNS) || !SF_Awake(self))
	{
		return false;
	}

	P_HEARS(self) = NULL;

	if (heard && (!heard->inuse || (heard->flags & FL_NOTARGET)))
	{
		heard = NULL;
	}

	if (SF_Arm(self)->kind == ARMS_NONE)
	{
		/* (it is shots they fear) */
		if (heard)
		{
			VectorCopy(heard->s.origin, self->monsterinfo.last_sighting);
			self->enemy = NULL;
			SF_PersonRun(self);
			return true;
		}

		return false;
	}

	if (SF_IsFoe(self, other))
	{
		VectorSubtract(other->s.origin, self->s.origin, v);
		dist = VectorLength(v);
		near_by = (P_ALERTRADIUS(self) < 0.1f) ? 75 : P_ALERTRADIUS(self);

		/* (in a safe place he is not seen but from very near) */
		if ((dist <= near_by) || (!(flags & FLAG_BLIND) && (dist < 1500) &&
			 ((dist < 80) || ((other->timestamp < level.time) && SF_Faces(self, other))) && SF_Sees(self, other)))
		{
			seen = other;
		}
	}

	if (!seen && heard && SF_IsFoe(self, heard))
	{
		seen = heard;
	}

	/* (now and then, whether any of the others' are about) */
	if (!seen && !(flags & FLAG_BLIND) && (level.time >= P_LOOKED(self)))
	{
		P_LOOKED(self) = level.time + 0.5f + random() * 0.5f;

		for (i = 1; !seen && (i < globals.num_edicts); i++)
		{
			other = &g_edicts[i];

			if (!SF_Person(other) || (other == self) || !SF_IsFoe(self, other))
			{
				continue;
			}

			VectorSubtract(other->s.origin, self->s.origin, v);

			if ((VectorLength(v) < 1000) && SF_Sees(self, other))
			{
				seen = other;
			}
		}
	}

	if (!seen)
	{
		return false;
	}

	/* (does he look about, or stretch) */
	idles = (P_DOES(self) == DO_STAND) && !SF_IsBeast(who) &&
		(P_SEQUENCE(self) != SF_FindMove(self->model, moves_stand[SF_Arm(self)->kind], &first, &count, &ms));
	self->enemy = seen;
	SF_Alert(self);

	if (seen->client && (who->side != SIDE_OURS))
	{
		SF_Call(self);
	}

	SF_CallHelp(self, seen);
	FoundTarget(self);

	/* (it gives him a start; and he may think he has yet to load) */
	if (idles && SF_Move(self, "STD_XSTARTLED_N_A_A"))
	{
		P_DOES(self) = DO_RELOAD;
		P_CLIP(self) = (randk() & 1) ? 0 : P_CLIP(self);
	}

	return true;
}

/* is he to be as he is at the end of a movement (not to begin it again) */
static qboolean
SF_Stays(const edict_t *self)
{
	const sf_order_t *order = (P_DOES(self) == DO_ACT) ? SF_Orders(self) : NULL;

	return ((P_DOES(self) == DO_DIE) && (P_BURST(self) != DIES_WRITHES)) || (P_DOES(self) == DO_LIE) || ((P_DOES(self) == DO_ACT) &&
			(order ? (sf_acts[order->act].kind == ACT_DROP) : P_STUCK(self)));
}

/* (in a scene: at whom he was told, or before him) */
static void
SF_ActFire(edict_t *self)
{
	const sf_order_t *order = SF_Orders(self);
	edict_t *target = (order && order->target) ? &g_edicts[order->target] : NULL;
	vec3_t forward, start, dir;

	AngleVectors(self->s.angles, forward, NULL, NULL);
	VectorMA(self->s.origin, 20, forward, start);
	start[2] += 16;
	VectorCopy(forward, dir);

	if (order && (order->target || order->goes))
	{
		VectorSubtract(order->to, start, dir);
		dir[2] += order->target ? 14 : 0;
		VectorNormalize(dir);
	}

	/* (one shot is enough for whom he is to kill, on his knees or not) */
	if (target && (order->absolute & ORDER_KILLS) && target->inuse && !target->client && (target->health > 0) && visible(self, target))
	{
		target->health = 1;
		SF_ShootAt(self, start, dir, false);

		if (target->inuse && (target->health > 0))
		{
			T_Damage(target, self, self, dir, target->s.origin, dir, 10, 2, DAMAGE_BULLET | DAMAGE_NO_PROTECTION, MOD_MACHINEGUN);
		}

		return;
	}

	SF_ShootAt(self, start, dir, false);
}

/* A sequence goes on by a frame of the game's: what happened in it does, and
 * true is that it ended (it begins again). */
static qboolean
SF_Advance(edict_t *self, float *step)
{
	const char *type, *what;
	float ms, at, before = P_ELAPSED(self), length, one[2];
	int first, count, n, was = self->s.frame, frame;
	int seq = P_SEQUENCE(self) - 1;
	qboolean over = false;

	step[0] = step[1] = 0;

	if (!GhoulKit_SequenceAt(self->model, seq, &first, &count, &ms))
	{
		return true;
	}

	length = count * ms;
	P_ELAPSED(self) += FRAMETIME * 1000;

	if (P_ELAPSED(self) >= length)
	{
		over = true;
		P_ELAPSED(self) = SF_Stays(self) ? length - 1 : (float)fmod(P_ELAPSED(self), length);
	}

	frame = first + (int)(P_ELAPSED(self) / ms);
	frame = (frame >= first + count) ? first + count - 1 : frame;

	/* (longer frames than the game's have a part of their step in each) */
	if (ms > FRAMETIME * 1000)
	{
		GhoulKit_Step(self->model, frame, step);
		step[0] *= FRAMETIME * 1000 / ms;
		step[1] *= FRAMETIME * 1000 / ms;
	}
	else if (!over || !SF_Stays(self) || (was != frame))
	{
		for (n = was; n != frame; )
		{
			n = (n + 1 >= first + count) ? first : n + 1;
			GhoulKit_Step(self->model, n, one);
			step[0] += one[0];
			step[1] += one[1];
		}
	}

	self->s.frame = frame;

	for (n = 0; GhoulKit_Event(self->model, seq, n, &at, &type, &what); n++)
	{
		if ((at < before) || (at >= before + FRAMETIME * 1000) || (at >= length))
		{
			continue;
		}

		if (!Q_stricmp(type, "sound"))
		{
			SF_EventSound(self, what);
		}
		else if (!Q_stricmp(type, "thud") || !Q_stricmp(type, "knee"))
		{
			SF_Thud(self);
		}
		else if (!Q_stricmp(type, "fire") && ((P_DOES(self) == DO_FIRE) || (P_DOES(self) == DO_GUESS)))
		{
			P_STUCK(self) = 1; /* (the sequence knows when) */
			SF_PersonFire(self);
		}
		else if (!Q_stricmp(type, "throw") && (P_DOES(self) == DO_THROW))
		{
			SF_LetGo(self);
		}
		else if (!Q_stricmp(type, "fire") && (P_DOES(self) == DO_ACT))
		{
			SF_ActFire(self);
		}
	}

	if ((self->health > 0) && !SF_IsBeast(SF_Person(self)))
	{
		P_FEET(self) = (float)SF_PersonSteps(self, (int)P_FEET(self), (SF_Person(self)->armor & 16) != 0);
	}

	return over;
}

static void
SF_Flee(edict_t *self, float dist)
{
	qboolean armed = SF_Arm(self)->kind != ARMS_NONE;
	vec3_t v;

	/* (who can fight runs from what is about to go off, and is back) */
	if (armed && ((level.time > P_UNTIL(self)) || (P_STUCK(self) > 8)))
	{
		P_STUCK(self) = 0;
		SF_Decide(self);
		return;
	}

	if (armed)
	{
		VectorSubtract(self->s.origin, P_WAY(self), v);
	}
	else
	{
		VectorSubtract(self->s.origin, self->monsterinfo.last_sighting, v);
	}

	if (!P_STUCK(self))
	{
		self->ideal_yaw = vectoyaw(v);
	}

	M_ChangeYaw(self);

	if (!M_walkmove(self, self->s.angles[YAW], dist))
	{
		P_STUCK(self)++;
		self->ideal_yaw = anglemod(self->ideal_yaw + ((randk() & 1) ? 90 : -90) + crandom() * 40);
	}

	if (!armed && ((level.time > P_UNTIL(self)) || (P_STUCK(self) > 8)))
	{
		SF_Do(self, DO_COWER, "CCH_XCCHCOWER_MID_A_A CCH_XCCHCOWER2_MID_A_A STD_XAFRAIDSHAKE_N_N_N STD_ISTAND_N_A_N", 8 + random() * 6);
	}
}

/* something is about to go off: who fights and is near runs from it */
void
SF_Fear(vec3_t point)
{
	edict_t *who = NULL;

	while ((who = findradius(who, point, 160)) != NULL)
	{
		if (!SF_Person(who) || (who->health <= 0) || !who->enemy || SF_IsBeast(SF_Person(who)) ||
			(SF_Person(who)->weapon == W_PULSE) || (SF_Arm(who)->kind == ARMS_NONE) ||
			(who->monsterinfo.aiflags & (AI_STAND_GROUND | AI_COMBAT_POINT)) ||
			!((P_DOES(who) <= DO_SIDE) || (P_DOES(who) == DO_FLEE) || (P_DOES(who) == DO_GUESS)))
		{
			continue;
		}

		VectorCopy(point, P_WAY(who));

		if (P_DOES(who) != DO_FLEE)
		{
			P_STUCK(who) = 0;
			SF_Do(who, DO_FLEE, moves_run[SF_Arm(who)->kind], 2);
		}

		P_UNTIL(who) = level.time + 2;
	}
}

/* he sees next to nothing for so many seconds, and is out of the fight till
 * the worst of it is over */
void
SF_Daze(edict_t *who, float dark)
{
	if (!SF_Person(who) || SF_IsBeast(SF_Person(who)) || (who->health <= 0) || (P_DOES(who) == DO_ACT) ||
		(P_DOES(who) == DO_DOWN) || (who->svflags & SVF_NOCLIENT))
	{
		return;
	}

	if (level.time + dark > P_DARK(who))
	{
		P_DARK(who) = level.time + dark;
	}

	if ((dark < 20) || ((P_DOES(who) == DO_DARK) && !P_BURST(who)))
	{
		return;
	}

	P_BURST(who) = 0;

	if (SF_Move(who, "STD_PBLINDED_TO_A_N"))
	{
		SF_Do(who, DO_DARK, "", 0);
	}
	else if (P_DOES(who) != DO_COWER)
	{
		SF_Do(who, DO_COWER, "STD_XAFRAIDSHAKE_N_N_N CCH_XCCHCOWER_MID_A_A STD_ISTAND_N_A_N", 2 + random() * 2);
	}
}

/* who sees something go off, or is by it, is no use for a while */
void
SF_StunNear(vec3_t point, float radius)
{
	edict_t *who = NULL;
	vec3_t v, forward, eye;
	trace_t tr;
	float d, dark;

	while ((who = findradius(who, point, (radius > 1500) ? 1500 : radius)) != NULL)
	{
		if (!SF_Person(who))
		{
			continue;
		}

		VectorCopy(who->s.origin, eye);
		eye[2] += who->viewheight;
		VectorSubtract(point, eye, v);
		AngleVectors(who->s.angles, forward, NULL, NULL);
		tr = gi.trace(point, NULL, NULL, eye, who, MASK_OPAQUE);

		if (tr.fraction < 1.0)
		{
			continue;
		}

		/* (it goes by in as many seconds) */
		d = VectorNormalize(v);
		dark = (DotProduct(v, forward) + 1.25f) * radius * 0.5f / (d + 1);
		SF_Daze(who, (dark > 25) ? 25 : dark);
	}
}

/* ------------------------------------------------ what he is told to do */

static void SF_WakePerson(edict_t *self);
static void SF_LoseWeapon(edict_t *self);

/* (dead, as he lies) */
static void
SF_LieDead(edict_t *self)
{
	SF_LoseWeapon(self);
	self->s.skinnum = (int)GhoulKit_SetFace(SKIN_NOWEAPON, FACE_DEAD);
	self->health = 0;
	self->deadflag = DEAD_DEAD;
	self->takedamage = DAMAGE_YES;
	self->movetype = MOVETYPE_TOSS;
	self->svflags |= SVF_DEADMONSTER;
	self->maxs[2] = -12;
	self->use = NULL;
	P_DOES(self) = DO_LIE;
	gi.linkentity(self);
}

qboolean
SF_CanBeTold(const edict_t *ent)
{
	return SF_Person(ent) && (ent->health > 0);
}

void
SF_Told(edict_t *ent)
{
	SF_WakePerson(ent);
}

/* (he is himself again) */
void
SF_Released(edict_t *ent)
{
	if (SF_Person(ent) && (P_DOES(ent) == DO_ACT))
	{
		P_STUCK(ent) = 0;
		SF_Decide(ent);
	}
}

static void
SF_BeginAct(edict_t *self, sf_order_t *order)
{
	const sf_act_t *act = &sf_acts[order->act];
	const char *list = act->move;
	edict_t *target = order->target ? &g_edicts[order->target] : NULL;
	vec3_t v;

	order->begun = 1;

	if (order->goes && !(order->absolute & ORDER_THERE))
	{
		VectorAdd(self->s.origin, order->to, order->to);
		order->absolute |= ORDER_THERE;
	}

	if (target && (!target->inuse || ((target->health <= 0) && strcmp(target->classname, "info_notnull"))))
	{
		order->target = 0;
		target = NULL;
	}

	if (target)
	{
		VectorCopy(target->s.origin, order->to);
		order->goes = 1;
	}

	VectorCopy(self->s.origin, order->from);

	if (!list || !SF_Move(self, list))
	{
		if (act->kind == ACT_GO)
		{
			SF_Move(self, (act->speed > 100) ? moves_run[SF_Arm(self)->kind] : moves_walk[SF_Arm(self)->kind]);
		}
		else if (act->kind == ACT_ATTACK)
		{
			SF_Move(self, moves_fire[SF_Arm(self)->kind]);
		}
		else if ((act->kind == ACT_STAND) || (P_DOES(self) != DO_ACT))
		{
			SF_Move(self, moves_stand[SF_Arm(self)->kind]);
		}
	}

	P_DOES(self) = DO_ACT;
	P_STUCK(self) = 0;
	order->until = level.time + ((order->seconds >= 0) ? order->seconds : 50);

	if (order->goes)
	{
		VectorSubtract(order->to, self->s.origin, v);
		v[2] = 0;

		/* (three times as long as the way takes is long enough) */
		if ((act->kind == ACT_GO) && (order->seconds < 0))
		{
			order->until = level.time + 3 + 3 * VectorLength(v) / ((act->speed > 100) ? 150 : 50);
		}

		if (act->kind == ACT_JUMP)
		{
			VectorScale(v, 1.0f / 0.8f, self->velocity);
			self->velocity[2] = 250;
			self->groundentity = NULL;
		}
	}
}

/* (true: that was it) */
static qboolean
SF_DoOrder(edict_t *self, sf_order_t *order, const float *step, qboolean over)
{
	const sf_act_t *act = &sf_acts[order->act];
	edict_t *target = order->target ? &g_edicts[order->target] : NULL;
	float yaw, go = (float)sqrt(step[0] * step[0] + step[1] * step[1]), left;
	vec3_t v, w;

	if (target && target->inuse)
	{
		VectorCopy(target->s.origin, order->to);
	}

	if (order->goes)
	{
		VectorSubtract(order->to, self->s.origin, v);

		if ((v[0] * v[0] + v[1] * v[1]) > 1)
		{
			self->ideal_yaw = vectoyaw(v);
			yaw = self->yaw_speed;
			self->yaw_speed = 45;
			M_ChangeYaw(self);
			self->yaw_speed = yaw;
		}
	}

	/* (for so long and to nowhere: as his movement takes him) */
	if ((act->kind == ACT_GO) && (order->goes || (order->seconds < 0)))
	{
		if (!order->goes)
		{
			return true;
		}

		v[2] = 0;
		left = VectorLength(v);
		VectorSubtract(order->to, order->from, w);

		if ((left < 11) || (DotProduct(v, w) < 0) || (level.time >= order->until))
		{
			return true;
		}

		go = (go < 1) ? act->speed * FRAMETIME : go;
		go = (go > left) ? left : go;

		/* (backwards he goes that way as he looks the other) */
		if (step[0] < -1)
		{
			self->s.angles[YAW] = self->ideal_yaw + 180;
		}

		if (!M_walkmove(self, vectoyaw(v), go))
		{
			/* (nobody in a scene is stopped by a chair) */
			if (SF_InScene() && self->groundentity)
			{
				VectorNormalize(v);
				VectorMA(self->s.origin, go, v, self->s.origin);
				gi.linkentity(self);
			}
			else
			{
				M_walkmove(self, vectoyaw(v) + ((randk() & 1) ? 60 : -60), go);
			}
		}

		return false;
	}

	if (go > 0)
	{
		M_walkmove(self, self->s.angles[YAW] + (float)(atan2(step[1], step[0]) * 180 / M_PI), go);
	}

	if ((act->kind == ACT_JUMP) || (act->kind == ACT_FALL))
	{
		return over || self->groundentity || (level.time >= order->until);
	}

	return (level.time >= order->until) || (over && (order->seconds < 0));
}

/* What he does by himself is not done while there is something he is to do,
 * or a scene is played: he is in it, or stands still. */
static qboolean
SF_Acts(edict_t *self)
{
	sf_order_t *order = SF_Orders(self);
	float step[2];
	qboolean over;

	if ((self->health <= 0) || (P_DOES(self) == DO_DIE) || (P_DOES(self) == DO_LIE))
	{
		return false;
	}

	if (!order && (P_DOES(self) != DO_ACT))
	{
		return SF_InScene();
	}

	if (order && !order->begun)
	{
		SF_BeginAct(self, order);
	}

	over = SF_Advance(self, step);

	if (order)
	{
		if (SF_DoOrder(self, order, step, over))
		{
			P_UNTIL(self) = level.time + 3;
			P_STUCK(self) = sf_acts[order->act].kind == ACT_DROP;

			if (--order->times > 0)
			{
				order->begun = 0;
			}
			else
			{
				SF_OrderDone(order);
			}
		}

		return true;
	}

	/* (nothing more: he waits a while for what comes next. Who fell stays
	 * where he is, and gets up only if he is told to) */
	if (over && !P_STUCK(self))
	{
		SF_Move(self, moves_stand[SF_Arm(self)->kind]);
	}

	if (!SF_InScene() && (level.time > P_UNTIL(self)))
	{
		if (P_STUCK(self))
		{
			SF_LieDead(self);
		}
		else
		{
			SF_Released(self);
		}
	}

	return true;
}

/* what an animal does of itself */
static void
SF_BeastIdle(edict_t *self, qboolean over)
{
	if (SF_Person(self)->body == 'b')
	{
		self->enemy = NULL;

		if (P_SITS(self) && !over)
		{
			return;
		}

		if (!P_SITS(self) && !(randk() % 60))
		{
			P_SITS(self) = SF_Move(self, "STD_IMOO_N");

			if (level.time >= P_SPOKE(self))
			{
				P_SPOKE(self) = level.time + 30;
				gi.sound(self, CHAN_VOICE, gi.soundindex((randk() & 1) ? "enemy/cow/moo1.wav" :
							"enemy/cow/moo2.wav"), 0.8f, ATTN_NORM, 0);
			}
		}
		else if (!P_SITS(self) && !(randk() % 60))
		{
			P_SITS(self) = SF_Move(self, "STD_ILOOKING_N");
		}
		else if (over)
		{
			P_SITS(self) = 0;
			SF_Move(self, "STD_I_N");
		}

		return;
	}

	if (!over)
	{
		return;
	}

	if (!(randk() % 5))
	{
		P_SITS(self) = !P_SITS(self);
		SF_Move(self, P_SITS(self) ? "STD_ITOSIT_N" : "SIT_ITOSTAND_N");
	}
	else
	{
		SF_Move(self, P_SITS(self) ? "SIT_I_N" : "STD_IPANT_N");
	}
}

/* ---------------------------------------------------------------- Dekker */

enum { DEKKER_FIGHTS, DEKKER_TO_CONSOLE, DEKKER_TO_LAST, DEKKER_LAST };

static void
SF_DekkerGoes(edict_t *self, const char *where, int phase)
{
	edict_t *place = G_Find(NULL, FOFS(classname), (char *)where);

	P_PHASE(self) = phase;
	P_THERE(self) = level.time;

	if (place)
	{
		P_THERE(self) += 20;
		self->goalentity = place;
		self->monsterinfo.aiflags |= AI_COMBAT_POINT;
		SF_PersonRun(self);
	}
}

/* (or it took him too long) */
static qboolean
SF_DekkerIsThere(const edict_t *self, float near_enough)
{
	const edict_t *place = self->goalentity;
	float x, y;

	if ((level.time >= P_THERE(self)) || !place || !place->inuse)
	{
		return true;
	}

	x = place->s.origin[0] - self->s.origin[0];
	y = place->s.origin[1] - self->s.origin[1];
	return x * x + y * y < near_enough * near_enough;
}

/* The last of them: what he wears shocks who comes near; hurt enough he goes
 * and sets the hall's guns on the player, and then makes his stand. */
static void
SF_Dekker(edict_t *self)
{
	static const char *guns[] = { "dekkergun1", "dekkergun2", "dekkergun3" };
	edict_t *player = &g_edicts[1], *gun;
	vec3_t v, up = { 0, 0, 1 };
	int i;

	if ((P_DOES(self) == DO_DIE) || (P_DOES(self) == DO_LIE) || (SF_Arm(self)->kind == ARMS_NONE) || !SF_IsFoe(self, player) || SF_Held(player))
	{
		return;
	}

	/* (he always knows where the player is) */
	if (self->enemy != player)
	{
		self->enemy = player;
		FoundTarget(self);
	}

	SF_Knows(self, 0);
	VectorSubtract(player->s.origin, self->s.origin, v);

	if ((VectorLength(v) < 70) && !(level.framenum % 5))
	{
		SF_Effect(SF_EffectIndex("environ/dekarmor1"), self->s.origin, up, NULL);
		T_Damage(player, self, self, v, player->s.origin, vec3_origin, SF_ToPlayer(5), 0, DAMAGE_NO_KNOCKBACK, MOD_HIT);
	}

	switch (P_PHASE(self))
	{
		case DEKKER_FIGHTS:

			if (self->health * 4 < self->max_health * 3)
			{
				SF_DekkerGoes(self, "func_Dekker_console", DEKKER_TO_CONSOLE);
			}

			break;

		case DEKKER_TO_CONSOLE:

			if (SF_DekkerIsThere(self, 90))
			{
				for (i = 0; i < 3; i++)
				{
					gun = G_Find(NULL, FOFS(targetname), (char *)guns[i]);

					if (gun && gun->use)
					{
						gun->use(gun, self, self);
					}
				}

				SF_DekkerGoes(self, "func_Dekker_diehere", DEKKER_TO_LAST);
			}

			break;

		case DEKKER_TO_LAST:

			if (SF_DekkerIsThere(self, 70))
			{
				P_PHASE(self) = DEKKER_LAST;
				self->goalentity = NULL;
				self->monsterinfo.aiflags &= ~AI_COMBAT_POINT;
				self->monsterinfo.aiflags |= AI_STAND_GROUND;
				SF_Decide(self);
			}

			break;

		default:
			break;
	}
}

/* func_Dekker_split */
void
SF_SplitUse(edict_t *self, edict_t *other, edict_t *activator)
{
	edict_t *who = NULL;
	vec3_t from, up = { 0, 0, 1 };

	while ((who = G_Find(who, FOFS(classname), "m_x_mraiderboss2")) != NULL)
	{
		if (!(who->svflags & SVF_NOCLIENT))
		{
			VectorCopy(who->s.origin, from);
			from[2] += 40;

			/* (his death may be what asks for this: he is not killed again) */
			if ((who->deadflag != DEAD_DEAD) && (who->health > 0))
			{
				who->health = 1;
				who->takedamage = DAMAGE_YES;
				T_Damage(who, self, self, up, who->s.origin, vec3_origin, 1000, 0, DAMAGE_NO_KNOCKBACK, MOD_UNKNOWN);
			}

			/* (what cannot be cut in two is torn to pieces) */
			if (who->inuse && !SF_CutInTwo(who, up))
			{
				SF_TearApart(who, from);
			}

			return;
		}
	}
}

/* He goes nearer to somebody whom he sees: does he not get any further? Then
 * he shoots from where he is. */
static qboolean
SF_NoNearer(edict_t *self)
{
	vec3_t v;

	if (level.time < P_UNTIL(self))
	{
		return false;
	}

	VectorSubtract(P_WAS(self), self->s.origin, v);
	P_STUCK(self) = (DotProduct(v, v) < 16 * 16) ? P_STUCK(self) + 1 : 0;
	VectorCopy(self->s.origin, P_WAS(self));
	P_UNTIL(self) = level.time + 0.5f;

	if ((P_STUCK(self) < 3) || (SF_Arm(self)->kind == ARMS_JAWS) || !SF_ClearShot(self))
	{
		return false;
	}

	P_STUCK(self) = 0;
	return true;
}

/* he goes backwards, or rolls */
static void
SF_Sidles(edict_t *self, float dist, qboolean over, qboolean sees)
{
	const int which = self->monsterinfo.lefty, with = SF_Person(self)->weapon;
	const sf_arm_t *arm = SF_Arm(self);
	int every = (int)(arm->delay * 10) + 2;

	if (which != GOES_BACK)
	{
		M_walkmove(self, self->s.angles[YAW] + ((which == ROLLS_LEFT) ? 90 : -90), dist);

		if (over || (level.time > P_UNTIL(self)))
		{
			SF_Decide(self);
		}

		return;
	}

	if (!SF_IsFoe(self, self->enemy) || !sees || (P_CLIP(self) <= 0) || (level.time > P_UNTIL(self)))
	{
		SF_Decide(self);
		return;
	}

	ai_charge(self, 0);

	if (!M_walkmove(self, self->s.angles[YAW] + 180 + P_BACK(self), dist))
	{
		SF_Aims(self, 0.2f);
		return;
	}

	/* (a gun that goes on does so for a third of the time) */
	if (!(arm_fights[with].how & FIGHTS_LATER) && SF_ClearShot(self) &&
		(((arm->kind == ARMS_RIFLE) || (arm->kind == ARMS_AUTO)) ? ((level.framenum + self->s.number) % 15 < 5) :
		 !((level.framenum + self->s.number) % every)))
	{
		SF_PersonFire(self);
	}
}

/* What he knows of his enemy: does he see him now. Noise says where he was,
 * to who has not seen him for a while; and after a time he is forgotten. */
static qboolean
SF_Remembers(edict_t *self)
{
	qboolean sees;

	if (!SF_IsFoe(self, self->enemy) || (SF_Arm(self)->kind == ARMS_NONE) || (P_DOES(self) == DO_DIE) || (P_DOES(self) == DO_LIE))
	{
		return false;
	}

	sees = SF_Sees(self, self->enemy);

	if (sees)
	{
		if (!P_FACED(self) || (level.time > P_KNEW(self) + 10))
		{
			P_FACED(self) = level.time;
		}

		if (SF_Leans(self->enemy, P_SEEN(self)))
		{
			P_SEEN(self)[2] -= 11;
		}
		else
		{
			VectorCopy(self->enemy->s.origin, P_SEEN(self));
		}
		SF_Knows(self, 0);
	}
	else if (level.time - P_KNEW(self) <= 0.25f)
	{
		SF_Knows(self, level.time - P_KNEW(self));
	}
	else if (P_HEARS(self) == self->enemy)
	{
		P_NOISE(self) = level.time;
		SF_Knows(self, (P_KNEW(self) < level.time - 5) ? 5 : level.time - P_KNEW(self));
	}
	else if (level.time > P_KNEW(self) + ((SF_Arm(self)->kind == ARMS_JAWS) ? 45 : 90))
	{
		self->enemy = NULL;
		P_FACED(self) = 0;
	}

	P_HEARS(self) = NULL;
	return sees;
}

/* where a movement takes him, whichever way that is */
static void
SF_StepsAside(edict_t *self, const float *step)
{
	if (step[0] || step[1])
	{
		M_walkmove(self, self->s.angles[YAW] + (float)(atan2(step[1], step[0]) * 180 / M_PI),
				(float)sqrt(step[0] * step[0] + step[1] * step[1]));
	}
}

/* some have to do that after each shot */
static qboolean
SF_Cocks(edict_t *self)
{
	const int with = SF_Person(self)->weapon;
	const qboolean low = (P_FLAGS(self) & FLAG_KNEELS) != 0;

	if ((P_CLIP(self) <= 0) || ((with != W_SHOTGUN) && ((with != W_SNIPER) || low)) ||
		!SF_Move(self, low ? "CCH_XCOCK_N_S_2" : (with == W_SNIPER) ? "STD_XCOCK_N_R_2" : "STD_XCOCK_N_S_2"))
	{
		return false;
	}

	P_DOES(self) = DO_RELOAD;
	return true;
}

/* Somebody runs away, and there is nobody near who could see it: he is gone.
 * (Not whom something waits for, or is to happen to.) */
static qboolean
SF_GetsAway(edict_t *self)
{
	edict_t *player = level.sight_client;
	vec3_t v;

	if (!player || (SF_Arm(self)->kind != ARMS_NONE) || self->targetname || self->target || self->killtarget)
	{
		return false;
	}

	VectorSubtract(player->s.origin, self->s.origin, v);

	if ((VectorLength(v) < 1000) || gi.inPVS(player->s.origin, self->s.origin))
	{
		return false;
	}

	G_FreeEdict(self);
	return true;
}

/* what is left of his armor is beside him */
static void
SF_LeaveArmor(edict_t *self)
{
	edict_t *drop;
	int left = P_ARMOR(self);

	P_ARMOR(self) = 0;

	if ((left <= 0) || SF_IsBeast(SF_Person(self)) || strstr(self->classname, "mraiderboss"))
	{
		return;
	}

	left = (SF_Person(self)->armor & 16) ? 0 : left * 100 / 300;
	drop = G_Spawn();
	drop->classname = "item_equip_armor";
	VectorCopy(self->s.origin, drop->s.origin);
	drop->s.origin[2] -= 8;
	drop->s.angles[YAW] = random() * 360;
	drop->spawnflags = DROPPED_ITEM;
	drop->count = (left < 50) ? 50 : left;
	SF_SpawnItem(drop);
}

/* What somebody does after he fell: he may roll over, writhe for some seconds
 * and be dead then. false: he is */
static const char *moves_writhe[3][3] = {
	{ "LB_PHOLDLEGTO_RT_N_N", "LB_PHOLDLEG_RT_N_N", "LB_PHOLDLEGDIE_RT_N_N" },
	{ "LB_PHOLDLEGTO_LT_N_N", "LB_PHOLDLEG_LT_N_N", "LB_PHOLDLEGDIE_LT_N_N" },
	{ "LB_PGENERICTO_N_N_N", "LB_PGENERIC_N_N_N", "LB_PGENERICDIE_N_N_N" }
};

/* is that one of these what he does now */
static qboolean
SF_Does(const edict_t *self, const char *list)
{
	int first, count;
	float ms;

	while (*list)
	{
		char name[64];
		int n = (int)strcspn(list, " ");

		Q_strlcpy(name, list, (n + 1 < (int)sizeof(name)) ? n + 1 : (int)sizeof(name));
		list += n;
		list += (*list == ' ') ? 1 : 0;

		if (SF_FindMove(self->model, name, &first, &count, &ms) == P_SEQUENCE(self))
		{
			return true;
		}
	}

	return false;
}

static qboolean
SF_DiesOn(edict_t *self)
{
	vec3_t up = { 0, 0, 1 }, under;

	switch (P_BURST(self))
	{
		case DIES:

			if ((randk() % 3) || (self->s.skinnum & (int)PERSON_LOST(LIMB_HEAD)) || SF_LocksDeaths())
			{
				return false;
			}

			P_LIMB(self) = SF_Does(self, "STD_SLEGRT_2BK_N_N") ? 0 : SF_Does(self, "STD_SLEGLT_2BK_N_N") ? 1 : 2;

			if (!SF_Move(self, moves_writhe[(int)P_LIMB(self)][0]))
			{
				return false;
			}

			P_BURST(self) = DIES_ROLLS_OVER;
			self->s.skinnum = (int)GhoulKit_SetFace(self->s.skinnum, FACE_PAIN);
			P_FACED_TILL(self) = level.time + 99999;
			P_SPOKE(self) = 0;
			SF_Speak(self, "writhe", 7);
			return true;
		case DIES_ROLLS_OVER:

			if (!SF_Move(self, moves_writhe[(int)P_LIMB(self)][1]))
			{
				return false;
			}

			P_BURST(self) = DIES_WRITHES;
			P_UNTIL(self) = level.time + 3 + random() * 3;
			return true;
		case DIES_WRITHES:

			if (level.time < P_UNTIL(self))
			{
				return true;
			}

			P_BURST(self) = DIES_AT_ONCE;
			return SF_Move(self, moves_writhe[(int)P_LIMB(self)][2]);
		case DIES_SHAKEN:
			P_BURST(self) = DIES_AT_ONCE;
			return SF_Move(self, "STD_SHEAD_2FRNT_N_N");
		case DIES_COOKED:
			P_BURST(self) = DIES_AT_ONCE;
			SF_Effect(SF_EffectIndex("gore/mpgsplatter"), self->s.origin, up, NULL);
			gi.sound(self, CHAN_AUTO, gi.soundindex("weapons/mpg/burst.wav"), 1, ATTN_NORM, 0);
			VectorMA(self->s.origin, -24, up, under);
			SF_TearApart(self, under);
			return !(self->takedamage);
		default:
			return false;
	}
}

void
SF_PersonThink(edict_t *self)
{
	const sf_arm_t *arm = SF_Arm(self);
	float step[2], ahead;
	qboolean over, sees;

	if (!SF_Person(self))
	{
		return;
	}

	self->nextthink = level.time + FRAMETIME;

	if (SF_Acts(self))
	{
		M_CheckGround(self);
		M_CatagorizePosition(self);
		return;
	}

	if (SF_Person(self)->weapon == W_PULSE)
	{
		SF_Dekker(self);
	}

	sees = SF_Remembers(self);
	over = SF_Advance(self, step);
	ahead = (step[0] < 0) ? 0 : step[0];

	SF_FaceThinks(self);

	switch (P_DOES(self))
	{
		case DO_STAND:

			if (self->enemy && (self->monsterinfo.aiflags & AI_STAND_GROUND))
			{
				SF_Decide(self);
				break;
			}

			if (SF_Look(self))
			{
				break;
			}

			/* (what he ran from is over, and he was on his way) */
			if (!self->enemy && SF_Corner(self) && (level.time > self->pain_debounce_time + 5))
			{
				SF_ToCorner(self, self->goalentity);
				break;
			}

			if (level.time > self->monsterinfo.pausetime)
			{
				SF_PersonWalk(self);
				break;
			}

			if (SF_IsBeast(SF_Person(self)))
			{
				SF_BeastIdle(self, over);
				break;
			}

			/* (he looks about between whiles) */
			if (over && (level.time > P_UNTIL(self)))
			{
				const char *list = moves_look[arm->kind];
				int skip = randk() % 3;

				while (skip-- && strchr(list, ' '))
				{
					list = strchr(list, ' ') + 1;
				}

				P_UNTIL(self) = level.time + 5 + random() * 8;

				if (!SF_Move(self, list))
				{
					SF_Move(self, moves_stand[arm->kind]);
				}
			}
			else if (over)
			{
				SF_Move(self, moves_stand[arm->kind]);
			}

			break;

		case DO_WALK:

			if (SF_Look(self))
			{
				break;
			}

			if (SF_Corner(self))
			{
				SF_ToCorner(self, self->goalentity);
				break;
			}

			if (!self->goalentity)
			{
				self->monsterinfo.pausetime = level.time + 100000000;
				SF_PersonStand(self);
				break;
			}

			M_MoveToGoal(self, ahead);
			break;

		case DO_PATH:

			if (!SF_Look(self))
			{
				SF_OnPath(self, ahead, over);
			}

			break;

		case DO_RUN:

			if (!self->enemy && !(self->monsterinfo.aiflags & AI_COMBAT_POINT))
			{
				SF_Decide(self);
				break;
			}

			if ((arm->kind == ARMS_JAWS) && over && !(randk() & 3))
			{
				SF_Bark(self);
			}

			if (sees && !(self->monsterinfo.aiflags & AI_COMBAT_POINT) && SF_NoNearer(self))
			{
				SF_PersonAttack(self);
			}
			else if (sees || (self->monsterinfo.aiflags & AI_COMBAT_POINT))
			{
				ai_run(self, ahead);
			}
			else if (!SF_ShootsBlind(self))
			{
				SF_Hunt(self, ahead);
			}

			break;

		case DO_AIM:

			if (!SF_IsFoe(self, self->enemy))
			{
				SF_Decide(self);
				break;
			}

			if (!sees)
			{
				M_ChangeYaw(self);

				if (level.time >= P_UNTIL(self))
				{
					SF_Decide(self);
				}

				break;
			}

			ai_charge(self, 0);

			/* (he is down) */
			if (over && (P_FLAGS(self) & FLAG_KNEELS))
			{
				SF_Move(self, moves_low[arm->kind]);
			}

			if (level.time >= P_UNTIL(self))
			{
				if (!SF_ClearShot(self))
				{
					SF_Decide(self);
					break;
				}

				P_BURST(self) = 1 + randk() % arm->burst;
				P_STUCK(self) = 0;
				SF_Do(self, DO_FIRE, ((P_FLAGS(self) & FLAG_KNEELS) ? moves_lowfire : moves_fire)[arm->kind], 1.2f);
			}

			break;

		case DO_FIRE:

			if (self->enemy)
			{
				ai_charge(self, (arm->kind == ARMS_JAWS) ? ahead : 0);
			}

			/* (one that does not say when: at once, or while it lasts) */
			if (!P_STUCK(self) && (arm->kind != ARMS_JAWS) && ((arm->kind == ARMS_AUTO) || (P_ELAPSED(self) <= FRAMETIME * 1000)))
			{
				SF_PersonFire(self);
			}

			if ((P_CLIP(self) <= 0) || (level.time > P_UNTIL(self)) || (over && (--P_BURST(self) <= 0)))
			{
				if (!SF_Cocks(self))
				{
					SF_Decide(self);
				}
			}

			break;

		case DO_GUESS:
			SF_Guesses(self, over, sees);
			break;

		case DO_HURT:

			SF_StepsAside(self, step);

			if (over && (level.time >= P_HURTS(self)))
			{
				SF_Decide(self);
			}

			break;

		case DO_DARK:

			SF_StepsAside(self, step);

			/* (P_BURST: he has had enough of it) */
			if (over)
			{
				if (!P_BURST(self) && (level.time < P_DARK(self) - 20))
				{
					SF_Move(self, "STD_PBLINDED_LOOP_A_N");
				}
				else if (P_BURST(self) || !SF_Move(self, "STD_PBLINDED_FRM_A_N"))
				{
					SF_Decide(self);
				}
				else
				{
					P_BURST(self) = 1;
				}
			}

			break;

		case DO_SIDE:
			SF_Sidles(self, (float)sqrt(step[0] * step[0] + step[1] * step[1]), over, sees);
			break;

		case DO_RELOAD:
		case DO_THROW:
		case DO_PAIN:

			if (self->enemy && (P_DOES(self) != DO_PAIN))
			{
				ai_charge(self, 0);
			}

			if (over)
			{
				SF_Decide(self);
			}

			break;

		case DO_FLEE:

			if (SF_GetsAway(self))
			{
				return;
			}

			SF_Flee(self, ahead);
			break;

		case DO_COWER:

			if (SF_GetsAway(self))
			{
				return;
			}

			if (level.time > P_UNTIL(self))
			{
				self->enemy = NULL;
				self->monsterinfo.pausetime = level.time + 100000000;
				SF_PersonStand(self);
			}

			break;

		case DO_DOWN:

			SF_StepsAside(self, step);

			/* (P_BURST: he gets up) */
			if (over && !P_BURST(self) && SF_Move(self, "LB_XGETUP_N_A_N"))
			{
				P_BURST(self) = 1;
				SF_Speak(self, "getup", 1);
			}
			else if (over)
			{
				SF_Decide(self);
			}

			break;

		case DO_DIE:

			SF_StepsAside(self, step);

			if (over && !SF_DiesOn(self))
			{
				vec3_t down = { 0, 0, -1 };

				P_DOES(self) = DO_LIE;
				SF_Face(self, FACE_DEAD, 99999);

				if (!P_POOL(self))
				{
					P_POOL(self) = 1;
					SF_Effect(SF_EffectIndex("gore/bloodpool"), self->s.origin, down, NULL);
				}

				SF_LeaveArmor(self);
			}

			break;

		default:

			/* (he is still when he is on the ground) */
			if (self->groundentity)
			{
				self->nextthink = 0;
			}

			break;
	}

	if (!self->inuse)
	{
		return;
	}

	if (self->linkcount != self->monsterinfo.linkcount)
	{
		self->monsterinfo.linkcount = self->linkcount;
		M_CheckGround(self);
	}

	M_CatagorizePosition(self);

	if (self->health > 0)
	{
		M_WorldEffects(self);
	}
}

/* does he stand with his back to it */
static qboolean
SF_Behind(edict_t *self, edict_t *other)
{
	vec3_t forward, v;

	AngleVectors(self->s.angles, forward, NULL, NULL);
	VectorSubtract(other->s.origin, self->s.origin, v);
	return DotProduct(forward, v) < 0;
}

void
SF_PersonPain(edict_t *self, edict_t *other, float kick, int damage)
{
	const char *list;

	SF_Alert(self);
	P_FLAGS(self) |= FLAG_ALONE;

	if (other && (other == self->enemy))
	{
		P_HEARS(self) = other;
	}

	SF_Face(self, FACE_PAIN, 10);

	/* (who is somewhere on his way goes on when it was but a door) */
	if ((P_DOES(self) == DO_ACT) || (P_DOES(self) == DO_DOWN) || ((P_DOES(self) == DO_PATH) && other && !other->client && !SF_Person(other)))
	{
		return;
	}

	if (level.time < self->pain_debounce_time)
	{
		return;
	}

	if (SF_IsBeast(SF_Person(self)))
	{
		self->pain_debounce_time = level.time + 0.5f;
		SF_Speak(self, NULL, 0);
		return;
	}

	self->pain_debounce_time = level.time + 1.5f;

	/* (it is shot out of his hand: he has nothing there to stop it, or is weak) */
	if ((P_HITIN(self) == PART_ARM) && (SF_Arm(self)->kind != ARMS_NONE) && (SF_Person(self)->weapon != W_PULSE) &&
		!(P_FLAGS(self) & FLAG_KNEELS) && ((P_ARMOR(self) <= 0) || (self->health <= self->max_health / 2)) &&
		SF_Move(self, "STD_SGUNFROMHAND_N_N_N"))
	{
		SF_Do(self, DO_PAIN, "", 0);
		SF_LoseWeapon(self);
		SF_Speak(self, "disarm", 1);

		if (other)
		{
			VectorCopy(other->s.origin, self->monsterinfo.last_sighting);
			self->enemy = other;
		}

		return;
	}

	/* (it throws him on his back, now and then, and he gets up again) */
	if ((damage > 75) && !(randk() % 6) && other && !SF_Behind(self, other) && !(P_FLAGS(self) & FLAG_KNEELS) &&
		!(SF_Person(self)->armor & 2) && SF_Move(self, "LB_XGETUP_N_A_N") && SF_Move(self, "STD_SBLOWN_2BK_N_N"))
	{
		SF_Do(self, DO_DOWN, "", 0);
		SF_ThrowBack(self);
		P_BURST(self) = 0;
		SF_Speak(self, "scream", 8);
		self->enemy = self->enemy ? self->enemy : other;
		return;
	}

	if ((P_HITIN(self) == PART_ARM) || (P_HITIN(self) == PART_LEG))
	{
		list = moves_limb[(int)P_LIMB(self) & 3][0];
	}
	else if (other && SF_Behind(self, other))
	{
		list = "STD_SUNHURT_FWD_MRS_2 STD_SUNHURT_FWD_PK_N STD_SUNHURT_BK_PK_N";
	}
	else
	{
		list = "STD_SUNHURT_BK_MRS_2 STD_SUNHURT_BK_PK_N";
	}

	if (!self->enemy && other)
	{
		VectorCopy(other->s.origin, self->monsterinfo.last_sighting);
	}

	SF_Speak(self, (damage > 30) ? "scream" : "hit", (damage > 30) ? 8 : 3);

	if (SF_Move(self, list) || SF_Move(self, "STD_SUNHURT_BK_MRS_2 STD_SUNHURT_BK_PK_N"))
	{
		SF_Do(self, DO_PAIN, "", 0);
	}

	/* (who only stood there has somebody to run from now) */
	if (SF_Arm(self)->kind == ARMS_NONE)
	{
		SF_PersonRun(self);
	}
}

/* what he held is on the floor */
static void
SF_LoseWeapon(edict_t *self)
{
	const sf_arm_t *arm = SF_Arm(self);
	edict_t *drop;

	self->s.skinnum |= SKIN_NOWEAPON;

	if (!arm->classname)
	{
		return;
	}

	drop = G_Spawn();
	drop->classname = (char *)arm->classname;
	VectorCopy(self->s.origin, drop->s.origin);
	drop->s.origin[2] -= 8;
	drop->s.angles[YAW] = random() * 360;
	drop->spawnflags = DROPPED_ITEM;
	SF_SpawnItem(drop);
}

/* was that something that goes off */
static qboolean
SF_ByBlast(void)
{
	switch (meansOfDeath & ~MOD_FRIENDLY_FIRE)
	{
		case MOD_GRENADE:
		case MOD_G_SPLASH:
		case MOD_ROCKET:
		case MOD_R_SPLASH:
		case MOD_HANDGRENADE:
		case MOD_HG_SPLASH:
		case MOD_EXPLOSIVE:
		case MOD_BARREL:
		case MOD_BOMB:
			return true;
		default:
			return false;
	}
}

/* (and more than enough) */
static qboolean
SF_TearsApart(const edict_t *self)
{
	return (self->health < -50) && SF_ByBlast() && !SF_IsBeast(SF_Person(self));
}

#define SF_HOSTAGE 16384

/* (who has nothing to do with it, and then who is with him) */
#define SF_BUDDIES 10
static const char *sf_spared[] = { "m_nyc_ebum", "m_irq_eman1", "m_sib_escientist1", "m_irq_moilworker",
	"m_irq_mman2", "m_kos_mmechanic", "m_tok_mman2", "m_sib_mmechanic", "m_irq_fwoman1", "m_irq_fwoman2",
	"m_x_mmerc", "m_x_msam", "m_x_ftaylor", "m_nyc_mswatleader", "m_kos_mklaleader", NULL };

/* (its place in a list and one, or 0) */
static int
SF_IsOneOf(const edict_t *ent, const char **list)
{
	int i;

	for (i = 0; list[i]; i++)
	{
		if (!strcmp(ent->classname, list[i]))
		{
			return i + 1;
		}
	}

	return 0;
}

/* The player is told whom he hits (strip/singleplr.sp). */
void
SF_FriendHit(const edict_t *targ, edict_t *attacker)
{
	int which;

	if (!attacker->client || (targ->health <= 0) || !SF_Person(targ))
	{
		return;
	}

	which = SF_IsOneOf(targ, sf_spared);

	if (P_FLAGS(targ) & SF_HOSTAGE)
	{
		SF_Tell(attacker, 0x600);
	}
	else if (which)
	{
		SF_Tell(attacker, (which > SF_BUDDIES) ? 0x601 : 0x60E);
	}
}

/* What there is for him, by where he is of and what he has; half of it in the
 * first of the game's missions. */
static int
SF_Bounty(edict_t *self)
{
	static const struct { const char *of; int money; } from[] = {
		{ "m_x_mraiderboss1", 275 }, { "m_x_mraiderboss2", 2750 }, { "m_nyc_mpunk", 96 }, { "m_x_rottweiler", 200 },
		{ "m_x_mskinboss", 80 }, { "m_x_romulan", 120 }, { "m_kos_", 20 }, { "m_sib_", 40 }, { "m_irq_", 120 },
		{ "m_nyc_", 80 }, { "m_afr_", 120 }, { "m_tok_", 140 }, { "m_cas_", 200 }
	};
	const sf_person_t *who = SF_Person(self);
	const char *map = level.mapname;
	float money = 0;
	int i;

	for (i = 0; i < (int)(sizeof(from) / sizeof(from[0])); i++)
	{
		if (!strncmp(who->classname, from[i].of, strlen(from[i].of)))
		{
			money = (float)from[i].money;
			break;
		}
	}

	if (i > 3)
	{
		switch (who->weapon)
		{
			case W_NONE:
				money = 25;
				break;
			case W_PISTOL2:
				money *= 1.5f;
				break;
			case W_MPISTOL:
			case W_SNIPER:
			case W_SHOTGUN:
				money *= 2;
				break;
			case W_ASSAULT:
				money *= 2.5f;
				break;
			case W_FLAME:
				money *= 3;
				break;
			case W_SLUGGER:
			case W_MGUN:
				money *= 4;
				break;
			case W_ROCKET:
			case W_MPG:
				money *= 7;
				break;
		}
	}

	if (!strncmp(map, "tsr", 3) || !strncmp(map, "trn", 3) || (!strncmp(map, "irq", 3) && (strlen(map) > 4) && (map[4] == 'a')))
	{
		money *= 0.5f;
	}

	return SF_IsBeast(who) && (who->body != 'd') ? 0 : (int)money;
}

/* (what a part of the body that has no limb is, for how he dies) */
enum { HIT_ANYWHERE, HIT_SHOULDER_R, HIT_SHOULDER_L, HIT_GUT };

static int
SF_HitWhere(edict_t *who, vec3_t point)
{
	vec3_t v, forward, right;
	float aside;

	if (P_HITIN(who) != PART_BODY)
	{
		return HIT_ANYWHERE;
	}

	AngleVectors(who->s.angles, forward, right, NULL);
	VectorSubtract(point, who->s.origin, v);
	aside = DotProduct(v, right);

	if ((v[2] > 12) && (fabs(aside) > 6))
	{
		return (aside > 0) ? HIT_SHOULDER_R : HIT_SHOULDER_L;
	}

	return ((v[2] < 6) && (v[2] > -8) && (DotProduct(v, forward) > 0)) ? HIT_GUT : HIT_ANYWHERE;
}

/* Somebody dies: how, by what it was and where he was hit. */
static const char *
SF_Dying(edict_t *self, edict_t *inflictor, edict_t *attacker, int damage, qboolean behind, vec3_t point)
{
	const gitem_t *held = (attacker && attacker->client) ? attacker->client->pers.weapon : NULL;
	const int does = P_DOES(self);

	P_BURST(self) = DIES_AT_ONCE;
	P_POOL(self) = 0;

	if (SF_LocksDeaths())
	{
		SF_Speak(self, "scream", 8);
		return "STD_SHEAD_2FRNT_N_N";
	}

	if (P_FLAGS(self) & FLAG_KNEELS)
	{
		SF_Speak(self, "scream", 8);
		P_BURST(self) = DIES;
		return "CCH_SDEAD_2BK_N_N";
	}

	if (does == DO_DOWN)
	{
		return "LB_SAUTOFIRE_END_N_N";
	}

	if (SF_ByBlast())
	{
		SF_Speak(self, "scream", 8);
		return behind ? "STD_SHEAD_2FRNT_N_N" : "STD_SVIOLENT_N_N_N STD_STOKNEES_2BK_N_N";
	}

	if (((meansOfDeath & ~MOD_FRIENDLY_FIRE) == MOD_RAILGUN) && (damage >= 200))
	{
		SF_Speak(self, "choke", 2);

		if (SF_Move(self, "STD_SMICRO_N_N_N"))
		{
			P_BURST(self) = DIES_COOKED;
			SF_EffectOn(SF_EffectIndex("environ/pulsecook"), self);
			gi.sound(self, CHAN_BODY, gi.soundindex("weapons/mpg/expand.wav"), 0.6f, ATTN_NORM, 0);
			return "STD_SMICRO_N_N_N";
		}
	}

	if (inflictor && inflictor->classname && !strcmp(inflictor->classname, "sf_burning"))
	{
		SF_Speak(self, "burn", 1);
		return "STD_SONFIRE_2BK_N_N";
	}

	if (held && (inflictor == attacker) && !strcmp(held->classname, "item_weapon_assault_rifle") && SF_Move(self, "STD_SDANCE_N_N_N"))
	{
		P_BURST(self) = DIES_SHAKEN;
		return "STD_SDANCE_N_N_N";
	}

	P_BURST(self) = DIES;

	switch (P_HITIN(self))
	{
		case PART_HEAD:
			return "STD_SHEAD_2FRNT_N_N";
		case PART_THROAT:
			SF_Speak(self, "choke", 2);
			return "STD_STHROAT_2SIDE_N_N";
		case PART_GROIN:
			SF_Speak(self, "crotch", 2);
			return "STD_SGROIN_2SIDE_N_N";
		default:
			break;
	}

	SF_Speak(self, "scream", 8);

	if (P_HITIN(self) == PART_LEG)
	{
		return ((int)P_LIMB(self) == LIMB_LEFT_LEG) ? "STD_SLEGLT_2BK_N_N STD_SLEGRT_2BK_N_N" : "STD_SLEGRT_2BK_N_N STD_SLEGLT_2BK_N_N";
	}

	switch (SF_HitWhere(self, point))
	{
		case HIT_SHOULDER_R:
			return "STD_SSHOULDER_RT_N_N";
		case HIT_SHOULDER_L:
			return "STD_SSHOULDER_LT_N_N";
		case HIT_GUT:
			return "STD_SGUT_2SIDE_N_N";
		default:
			break;
	}

	if (randk() & 3)
	{
		if (!behind && !(randk() % 3))
		{
			return "STD_SCHEST_2FRNT_N_N";
		}

		P_BURST(self) = DIES_AT_ONCE;
		return behind ? "STD_SINBACK_2FRNT_N_N" : "STD_SBLOWN_2BK_N_N STD_SVIOLENT_N_N_N";
	}

	if ((randk() & 3) && ((does == DO_RUN) || (does == DO_FLEE) || (does == DO_WALK) || (does == DO_PATH) || (does == DO_SIDE)))
	{
		return (randk() & 1) ? "STD_SSTUMBLE_2FRNT_N_N STD_SSTUMBLE_2BK_P_N STD_SSTUMBLE_2BK_N_N" :
			"STD_SSTUMBLE_2BK_P_N STD_SSTUMBLE_2BK_N_N STD_SSTUMBLE_2FRNT_N_N";
	}

	P_BURST(self) = DIES_AT_ONCE;
	return "STD_STOKNEES_2BK_N_N";
}

/* Somebody is shot who lies there, or is about to: it shakes him. */
static void
SF_ShotAgain(edict_t *self)
{
	const char *list = NULL;

	if (SF_IsBeast(SF_Person(self)) || SF_LocksDeaths())
	{
		return;
	}

	if ((P_DOES(self) == DO_DIE) && (P_BURST(self) == DIES_SHAKEN))
	{
		list = (P_ELAPSED(self) > 300) ? "STD_SHEAD_2FRNT_N_N" : NULL;
	}
	else if ((P_DOES(self) == DO_LIE) || (P_BURST(self) == DIES_WRITHES) || (P_BURST(self) == DIES_ROLLS_OVER))
	{
		list = SF_Does(self, "STD_SHEAD_2FRNT_N_N STD_SCHEST_2FRNT_N_N STD_SINBACK_2FRNT_N_N STD_SSTUMBLE_2FRNT_N_N LF_SAUTOFIRE_END_N_N") ?
			"LF_SAUTOFIRE_END_N_N" :
			SF_Does(self, "STD_SBLOWN_2BK_N_N STD_SLEGLT_2BK_N_N STD_SLEGRT_2BK_N_N STD_SSTUMBLE_2BK_P_N STD_SSTUMBLE_2BK_N_N STD_STOKNEES_2BK_N_N "
				"STD_SONFIRE_2BK_N_N CCH_SDEAD_2BK_N_N LB_SAUTOFIRE_END_N_N LB_PGENERICTO_N_N_N LB_PGENERIC_N_N_N LB_PGENERICDIE_N_N_N "
				"LB_PHOLDLEGTO_RT_N_N LB_PHOLDLEG_RT_N_N LB_PHOLDLEGDIE_RT_N_N LB_PHOLDLEGTO_LT_N_N LB_PHOLDLEG_LT_N_N LB_PHOLDLEGDIE_LT_N_N") ?
			"LB_SAUTOFIRE_END_N_N" : NULL;
	}

	if (!list || !SF_Move(self, list))
	{
		return;
	}

	P_DOES(self) = DO_DIE;
	P_BURST(self) = DIES_AT_ONCE;
	self->think = SF_PersonThink;
	self->nextthink = level.time + FRAMETIME;
}

/* What his death sets off may be how he falls, and is for when he looks that
 * way then. */
qboolean
SF_FallsThere(edict_t *self)
{
	edict_t *there = (SF_Person(self) && self->pathtarget) ? G_Find(NULL, FOFS(targetname), self->pathtarget) : NULL;
	vec3_t forward, to;

	if (!there)
	{
		return true;
	}

	AngleVectors(self->s.angles, forward, NULL, NULL);
	VectorSubtract(there->s.origin, self->s.origin, to);
	to[2] = forward[2] = 0;
	VectorNormalize(to);
	VectorNormalize(forward);
	return DotProduct(to, forward) > 0.96f;
}

void
SF_PersonDie(edict_t *self, edict_t *inflictor, edict_t *attacker, int damage,
		vec3_t point)
{
	const char *list;
	qboolean behind;

	/* (a body can still be blown to pieces) */
	if (self->deadflag == DEAD_DEAD)
	{
		if (SF_TearsApart(self))
		{
			SF_TearApart(self, inflictor ? inflictor->s.origin : point);
		}
		else
		{
			SF_ShotAgain(self);
		}

		return;
	}

	SF_OrdersEnd(self);

	/* (it is heard, but for what makes no noise: that must be seen) */
	if (attacker && (attacker != self) && (attacker->client || SF_Person(attacker)) && !SF_InScene())
	{
		SF_Heard(attacker, self->s.origin, 600, SF_Silent(attacker) ? self : NULL);
	}

	behind = attacker && (attacker != self) && SF_Behind(self, attacker);
	self->deadflag = DEAD_DEAD;
	self->takedamage = DAMAGE_YES;
	self->movetype = MOVETYPE_TOSS;
	self->svflags |= SVF_DEADMONSTER;
	self->mins[0] = self->mins[1] = -16;
	self->maxs[0] = self->maxs[1] = 16;
	self->maxs[2] = -12;
	self->monsterinfo.aiflags &= AI_GOOD_GUY;
	self->use = NULL;

	if (attacker && attacker->client && strstr(self->classname, "mswat") && !(P_FLAGS(self) & 65536))
	{
		SF_AllLost();
	}
	else if ((P_FLAGS(self) & SF_HOSTAGE) || (attacker && attacker->client && SF_IsOneOf(self, sf_spared)))
	{
		SF_FriendLost();
	}

	/* (whoever did it: those who fight with him earn for him) */
	if (!SF_InScene())
	{
		if (SF_Person(self)->side == SIDE_OURS)
		{
			(*SF_Count(SF_FRIENDS))++;
		}
		else
		{
			(*SF_Count(SF_KILLED))++;
			SF_Earn(SF_Bounty(self));
		}

		if (!SF_IsBeast(SF_Person(self)))
		{
			switch (P_HITIN(self))
			{
				case PART_HEAD:
					(*SF_Count(SF_HEADSHOTS))++;
					break;
				case PART_THROAT:
					(*SF_Count(SF_THROATSHOTS))++;
					break;
				case PART_GROIN:
					(*SF_Count(SF_NETHERSHOTS))++;
					break;
			}
		}
	}

	SF_LoseWeapon(self);
	self->s.skinnum |= SKIN_NOWEAPON;
	SF_Face(self, FACE_DEAD, 99999);

	if (SF_TearsApart(self))
	{
		SF_TearApart(self, inflictor ? inflictor->s.origin : point);
		return;
	}

	if (SF_IsBeast(SF_Person(self)))
	{
		SF_Speak(self, NULL, 0);
		list = (SF_Person(self)->body == 'b') ? "STD_S_RT" : (damage > 90) ? "STD_SBLOWN_2BK" :
			(P_DOES(self) == DO_RUN) ? "STD_STUMBLE_RT" : "STD_STOSIDE_RT";
	}
	else
	{
		list = SF_Dying(self, inflictor, attacker, damage, behind, point);
	}

	SF_Do(self, DO_DIE, "", 0);

	if (!SF_Move(self, list))
	{
		SF_Move(self, "STD_SHEAD_2FRNT_N_N STD_SVIOLENT_N_N_N STD_SCHEST_2FRNT_N_N STD_STOKNEES_2BK_N_N CCH_SDEAD_2BK_N_N");
	}

	if (!SF_IsBeast(SF_Person(self)) && SF_Does(self, "STD_SBLOWN_2BK_N_N"))
	{
		SF_ThrowBack(self);
	}

	self->think = SF_PersonThink;
	self->nextthink = level.time + FRAMETIME;
	gi.linkentity(self);
}

void
SF_PersonStart(edict_t *self)
{
	if (level.time < 2)
	{
		/* (some stand in the ground a little) */
		if (SF_IsBeast(SF_Person(self)) && gi.trace(self->s.origin, self->mins, self->maxs, self->s.origin, self, MASK_MONSTERSOLID).startsolid)
		{
			self->s.origin[2] += 8;
		}

		M_droptofloor(self);
	}

	monster_start_go(self);
	self->think = SF_PersonThink;
}

/* (who is not there yet is) */
static void
SF_WakePerson(edict_t *self)
{
	vec3_t v;
	int i;

	if (!(P_FLAGS(self) & FLAG_DORMANT))
	{
		return;
	}

	P_FLAGS(self) &= ~FLAG_DORMANT;
	self->svflags &= ~SVF_NOCLIENT;
	self->solid = SOLID_BBOX;
	self->movetype = MOVETYPE_STEP;
	self->takedamage = DAMAGE_AIM;

	/* (somebody who fell just where he comes in is not there) */
	for (i = 1; i < globals.num_edicts; i++)
	{
		if (SF_Person(&g_edicts[i]) && (g_edicts[i].deadflag == DEAD_DEAD))
		{
			VectorSubtract(g_edicts[i].s.origin, self->s.origin, v);

			if (VectorLength(v) < 40)
			{
				G_FreeEdict(&g_edicts[i]);
			}
		}
	}

	gi.linkentity(self);
	SF_PersonStart(self);
	self->nextthink = level.time + FRAMETIME;
}

/* what triggers do to them */
void
SF_PersonUse(edict_t *self, edict_t *other, edict_t *activator)
{
	if (self->health <= 0)
	{
		return;
	}

	SF_Alert(self);
	SF_WakePerson(self);

	if (!self->enemy && (P_DOES(self) != DO_ACT) && (SF_Arm(self)->kind != ARMS_NONE) &&
		SF_IsFoe(self, activator))
	{
		self->enemy = activator;
		SF_Call(self);
		SF_CallHelp(self, activator);
		FoundTarget(self);
		return;
	}

	/* (who has no quarrel with the player goes where he was to go) */
	if (!self->enemy && self->combattarget && !SF_IsFoe(self, activator))
	{
		self->goalentity = G_PickTarget(self->combattarget);
		self->combattarget = NULL;

		if (P_DOES(self) != DO_ACT)
		{
			SF_Decide(self);
		}
	}
}

/* (what is heard in the first there is of a list's) */
static void
SF_PrecacheMove(const char *model, const char *list)
{
	const char *type, *what;
	char name[64];
	int first, count, seq, n;
	float ms;

	while (list && *list)
	{
		for (n = 0; *list && (*list != ' '); list++)
		{
			if (n < (int)sizeof(name) - 1)
			{
				name[n++] = *list;
			}
		}

		name[n] = 0;
		list += (*list == ' ');
		seq = GhoulKit_Sequence(model, name, &first, &count, &ms);

		if (seq < 0)
		{
			continue;
		}

		for (n = 0; GhoulKit_Event(model, seq, n, &ms, &type, &what); n++)
		{
			if (!Q_stricmp(type, "sound"))
			{
				SF_EventSound(NULL, what);
			}
		}

		return;
	}
}

/* (as many as there are) */
static void
SF_PrecacheVoices(const char *name, const char *kind)
{
	char voice[MAX_QPATH];
	int i;

	Q_strlcpy(voice, name, sizeof(voice));

	/* (somebody else's are the same) */
	if (SV_FindIndex(va("%s1.%s", voice, kind), CS_SOUNDS, MAX_SOUNDS, false))
	{
		return;
	}

	for (i = 1; (i <= VOICES_MOST) && (FS_LoadFile(va("sound/%s%d.%s", voice, i, kind), NULL) > 0); i++)
	{
		gi.soundindex(va("%s%d.%s", voice, i, kind));
	}
}

/* everything he is heard and seen with, before the level begins */
static void
SF_PrecachePerson(const sf_person_t *who, const char *model, qboolean unarmed)
{
	const sf_place_t *place = SF_Place();
	const sf_arm_t *arm = &sf_arms[who->weapon];
	gitem_t *item;
	int i;

	if (arm->noise)
	{
		gi.soundindex((char *)arm->noise);
	}

	if (arm->flash)
	{
		float m[4][3];

		SF_EffectIndex(arm->flash);
		GhoulKit_Bolt(model, arm->held, "FLASH", 0, m);
	}

	if (SF_IsBeast(who))
	{
		static const char *of_dogs[] = { "bark1", "bark2", "bark3", "bite1", "bite2", "die", NULL };
		static const char *of_bulls[] = { "moo1", "moo2", "die", NULL };
		const char **noise = (who->body == 'd') ? of_dogs : of_bulls;

		for (; *noise; noise++)
		{
			gi.soundindex(va("enemy/%s/%s.wav", (who->body == 'd') ? "dog" : "cow", *noise));
		}

		return;
	}

	SF_PrecacheMove(model, moves_fire[arm->kind]);
	SF_PrecacheMove(model, moves_reload[arm->kind]);

	if (arm->classname)
	{
		item = FindItemByClassname((char *)arm->classname);

		if (item)
		{
			SV_GhoulIndex(item->world_model);
			gi.soundindex(item->pickup_sound);
			SF_PrecacheWeapon(item);
		}
	}

	if (arm->kind == ARMS_LAUNCHER)
	{
		SV_GhoulIndex("ghoul/weapon/projectiles/rocket/rocket.ghb");
	}

	if (who->weapon == W_PULSE)
	{
		SF_EffectIndex("weapons/world/gb_dek2");
		SF_EffectIndex("environ/dekarmor1");
	}

	if (SF_IsCold())
	{
		float m[4][3];

		SF_EffectIndex("enemy/breathe");
		GhoulKit_Bolt(model, NULL, "SBOLT_MOUTH", 0, m);
	}

	if (who->armor & (1 | 2 | 16))
	{
		gi.soundindex("impact/armor/hit.wav");
		item = FindItemByClassname("item_equip_armor");
		SV_GhoulIndex(item->world_model);
		gi.soundindex(item->pickup_sound);
	}

	if (!place)
	{
		return;
	}

	if (who->voice)
	{
		SF_PrecacheVoices(va("enemy/%s1/%s/wake", who->voice, place->map), "wav");
	}

	/* (who may have nothing to fight with) */
	if (who->voice && ((who->side == SIDE_OURS) || (who->weapon == W_NONE) || unarmed))
	{
		SF_PrecacheVoices(va("enemy/%s1/%s/greet", who->voice, place->map), "adp");
	}

	for (i = 1; place->dying && (i <= 8); i++)
	{
		gi.soundindex(va("enemy/dth/%s/scream%d.wav", (who->body == 'f') ? "fem" : place->dying, i));

		if (i <= 7)
		{
			gi.soundindex(va("enemy/dth/%s/writhe%d.wav", (who->body == 'f') ? "fem" : place->dying, i));
		}

		if (i == 1)
		{
			gi.soundindex(va("enemy/dth/%s/disarm%d.wav", (who->body == 'f') ? "fem" : place->dying, i));
			gi.soundindex(va("enemy/dth/%s/getup%d.wav", (who->body == 'f') ? "fem" : place->dying, i));
			gi.soundindex(va("enemy/dth/%s/burn%d.wav", (who->body == 'f') ? "fem" : place->dying, i));
		}

		if (i <= 2)
		{
			gi.soundindex(va("enemy/dth/%s/choke%d.wav", (who->body == 'f') ? "fem" : place->dying, i));
			gi.soundindex(va("enemy/dth/%s/crotch%d.wav", (who->body == 'f') ? "fem" : place->dying, i));
		}

		if (i <= 3)
		{
			gi.soundindex(va("enemy/dth/%s/hit%d.wav", (who->body == 'f') ? "fem" : place->dying, i));
		}
	}
}

/* (which of the looks there are; less than 0: any) */
int sf_person_look = -1;

qboolean
SF_SpawnPerson(edict_t *ent)
{
	const sf_person_t *who;
	const sf_place_t *place = SF_Place();
	const char *body, *dir;
	char name[MAX_QPATH];
	vec3_t mins, maxs;
	float ms;
	int frames, i;

	for (i = 0; (i < SF_PEOPLE) && strcmp(sf_people[i].classname, ent->classname); i++)
	{
	}

	if (i == SF_PEOPLE)
	{
		return false;
	}

	if (deathmatch->value)
	{
		G_FreeEdict(ent);
		return true;
	}

	who = &sf_people[i];
	dir = (who->body == 'm') ? "meso" : (who->body == 'e') ? "ecto" : "female";
	body = !place ? dir : (who->body == 'm') ? va("meso_%s", place->meso) :
		(who->body == 'e') ? place->ecto : place->female;
	Com_sprintf(name, sizeof(name), "ghoul/enemy/%s/%s:%s.%d", dir, body, who->who, (sf_person_look >= 0) ? sf_person_look : ((randk() & 1) ? 0x50 : 0xa0) + randk() % 3);

	if (SF_IsBeast(who))
	{
		Com_sprintf(name, sizeof(name), "ghoul/enemy/%s/%s.ghb", who->who, who->who);
	}

	if (!SF_ModelSize(name, mins, maxs, &frames, &ms))
	{
		gi.dprintf("%s: no %s\n", ent->classname, name);
		G_FreeEdict(ent);
		return true;
	}

	ent->model = G_CopyString(name);
	SF_SetModel(ent, name);
	SF_PrecachePerson(who, ent->model, (ent->spawnflags & FLAG_UNARMED) != 0);
	P_WHO(ent) = i + 1;
	P_FACED(ent) = 0;
	P_FLAGS(ent) = ent->spawnflags & ~FLAGS_OURS;

	/* (who has a place to fight from calls nobody to it) */
	if (ent->combattarget)
	{
		P_FLAGS(ent) |= FLAG_ALONE;
	}

	ent->spawnflags = 0;
	VectorSet(ent->mins, -16, -16, -32);
	VectorSet(ent->maxs, 16, 16, 41);
	ent->mass = 200;
	ent->viewheight = 28;

	if (who->body == 'd')
	{
		VectorSet(ent->mins, -20, -20, -20);
		VectorSet(ent->maxs, 20, 20, 20);
		ent->viewheight = 14;
		SF_Resize(ent, (P_FLAGS(ent) & FLAG_SIZE) ? 1 : 1 + random() * 0.15f);
	}
	else if (who->body == 'b')
	{
		VectorSet(ent->mins, -30, -14, -33);
		VectorSet(ent->maxs, 56, 14, 26);
		SF_TurnBox(ent);
		SF_Resize(ent, 1.5f);
	}

	ent->yaw_speed = 30;
	ent->health = ent->health ? ent->health : 100;
	ent->health = (who->armor & 8) ? ent->health * 2 : (who->armor & 4) ? ent->health * 3 / 2 : ent->health;
	ent->max_health = ent->health;
	P_ARMOR(ent) = (who->armor & 16) ? 90 : (who->armor & 3) ? 300 : 0;
	P_MUTE(ent) = 0;
	P_GREETS(ent) = 0;
	P_GREETING(ent) = 0;
	P_CLIP(ent) = sf_arms[who->weapon].clip;
	P_STUCK(ent) = 0;
	P_HITIN(ent) = PART_NONE;

	if (SF_Throws(ent) >= 0)
	{
		SF_PrecacheThrown(SF_Throws(ent));
	}

	/* (that which others have deleted when they die is set off by theirs) */
	if (ent->killtarget)
	{
		ent->deathtarget = ent->killtarget;
		ent->killtarget = NULL;
		ent->pathtarget = st.killfacing;
	}

	ent->monsterinfo.stand = SF_PersonStand;
	ent->monsterinfo.walk = SF_PersonWalk;
	ent->monsterinfo.run = SF_PersonRun;
	ent->monsterinfo.attack = SF_PersonAttack;
	ent->monsterinfo.checkattack = SF_PersonCheck;
	ent->monsterinfo.scale = 1;
	ent->pain = SF_PersonPain;
	ent->die = SF_PersonDie;

	if ((who->side == SIDE_OURS) || (who->weapon == W_NONE))
	{
		ent->monsterinfo.aiflags |= AI_GOOD_GUY;
	}

	ent->solid = SOLID_BBOX;
	ent->movetype = MOVETYPE_STEP;
	monster_start(ent);
	ent->use = SF_PersonUse;
	ent->touch = SF_IsBeast(who) ? NULL : SF_PersonTouch;
	ent->think = SF_PersonStart;
	ent->nextthink = level.time + FRAMETIME;
	SF_PersonStand(ent);
	P_ELAPSED(ent) = random() * 400;

	if (P_FLAGS(ent) & FLAG_FIRM)
	{
		ent->flags |= FL_NO_KNOCKBACK;
		ent->monsterinfo.aiflags |= AI_STAND_GROUND;
	}

	if (P_FLAGS(ent) & FLAG_UNARMED)
	{
		ent->s.skinnum |= SKIN_NOWEAPON;
	}

	if (P_FLAGS(ent) & FLAG_LIES)
	{
		/* (dead before one came) */
		ent->health = -1;
		ent->deadflag = DEAD_DEAD;
		ent->svflags |= SVF_DEADMONSTER;
		ent->maxs[2] = -12;
		ent->movetype = MOVETYPE_TOSS;
		ent->use = NULL;
		ent->s.skinnum = (int)GhoulKit_SetFace(SKIN_NOWEAPON, FACE_DEAD);
		SF_Do(ent, DO_DIE, "LF_SAUTOFIRE_END_N_N LB_SAUTOFIRE_END_N_N STD_SHEAD_2FRNT_N_N", 0);
		P_ELAPSED(ent) = 100000;
		ent->think = SF_PersonThink;
	}
	else if (P_FLAGS(ent) & FLAG_DORMANT)
	{
		ent->svflags |= SVF_NOCLIENT;
		ent->solid = SOLID_NOT;
		ent->movetype = MOVETYPE_NONE;
		ent->takedamage = DAMAGE_NO;
		ent->nextthink = 0;
	}

	gi.linkentity(ent);
	return true;
}
