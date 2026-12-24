/*
 * Heretic II in the base game's module: its monsters.
 *
 * They are the base game's AI - seeing, hearing, chasing, choosing when
 * to strike - with a table for what makes each its own: its model and the
 * frames of it that stand, walk, run, strike, shoot, hurt and die, its
 * size, health and blows, and its voices. What the game's own monsters do
 * beyond that (follow buoys, flee, dodge, leap, hide, lose limbs) is not
 * here. Its leaders have more ways to strike than one (h2_leaders), and a
 * way each to be got the better of.
 */

#include "../header/local.h"

extern int enemy_range;
extern qboolean M_CheckAttack(edict_t *self);
void H2_BeastUse(edict_t *self, edict_t *other, edict_t *activator);
void H2_MonsterPain(edict_t *self, edict_t *other, float kick, int damage);

enum { ACT_STAND, ACT_WALK, ACT_RUN, ACT_MELEE, ACT_MISSILE, ACT_PAIN, ACT_DEATH, ACT_TRICK, ACT_LAST, ACTS };
#define ACT_OWN ACT_TRICK	/* (how many the table has: the rest are a leader's) */
enum { SOUND_SIGHT, SOUND_MISS, SOUND_HIT, SOUND_PAIN, SOUND_DEATH, SOUND_SHOOT, SOUNDS };

#define MON_FLIES 1
#define MON_SWIMS 2
#define MON_MAYSHOOT 4		/* only one the level says does (spawnflag 16) */
#define MON_ELF 8			/* with one of three tools in hand */
#define MON_FAINT 16		/* hard to see */
#define MON_LEADER 32		/* one of a kind: not stunned, thrown or made a chicken */
#define MON_LEAVES 64		/* dead, it is gone */
#define MON_STAYS 128		/* never from its place */
#define MON_RISES 256		/* laid low, it gets up again */
#define MON_RAMS 512		/* runs down what it runs into */
#define MON_BLINKS 1024		/* hurt, it is suddenly somewhere else */
#define MON_ONESKIN 2048	/* hurt, it looks no different */

typedef struct
{
	const char *classname;
	const char *model;
	short skin, health, mass;
	short radius, bottom, top;
	short frames[ACT_OWN][2];	/* the first and last of each act */
	short walk, run;		/* how far, each frame */
	short hit, shoot;		/* the frame a blow lands on, or a shot leaves */
	short least, most;		/* a blow's harm */
	short reach;			/* and how far beyond its size it lands */
	short shot;
	short flags;
	const char *sounds[SOUNDS];
	const char *debris;		/* (what is left of one blown apart) */
} h2_monster_t;

static const h2_monster_t h2_monsters[] = {
	{ "monster_rat", "models/monsters/rat/tris.fm",
		0, 10, 10, 10, 0, 14,
		{ { 143, 152 }, { 179, 184 }, { 174, 178 }, { 0, 11 }, { 0, -1 }, { 12, 17 }, { 18, 31 } },
		3, 14, 6, -1, 1, 1, 24, -1, 0,
		{ "monsters/rat/hiss.wav", "monsters/rat/meleemiss1.wav", "monsters/rat/meleehit1.wav", "monsters/rat/pain1.wav", "monsters/rat/death1.wav", NULL },
		"models/debris/meat/chunk%i/tris.fm" },
	{ "monster_rat_giant", "models/monsters/rat/superduperat/tris.fm",
		0, 50, 60, 16, 0, 26,
		{ { 143, 152 }, { 179, 184 }, { 174, 178 }, { 0, 11 }, { 0, -1 }, { 12, 17 }, { 18, 31 } },
		4, 16, 6, -1, 3, 6, 32, -1, 0,
		{ "monsters/rat/hiss.wav", "monsters/rat/meleemiss2.wav", "monsters/rat/meleehit1.wav", "monsters/rat/pain2.wav", "monsters/rat/death1.wav", NULL },
		"models/debris/meat/chunk%i/tris.fm" },
	{ "monster_plagueElf", "models/monsters/plaguelf/h2_hammer.md2",
		0, 50, 150, 14, -31, 33,
		{ { 300, 324 }, { 325, 336 }, { 253, 260 }, { 2, 8 }, { 159, 165 }, { 208, 214 }, { 145, 158 } },
		4, 14, 5, 163, 3, 6, 40, SHOT_SPELL, MON_MAYSHOOT | MON_ELF,
		{ "monsters/plagueelf/voices/gethimm.wav", "monsters/plagueelf/miss.wav", "monsters/plagueelf/hookhit.wav", "monsters/plagueelf/pain1.wav", "monsters/plagueelf/death1.wav", "monsters/plagueelf/spell.wav" },
		"models/debris/flesh/chunk%i/tris.fm" },
	{ "monster_palace_plague_guard", "models/monsters/plaguelf/h2_gaff.md2",
		4, 100, 150, 14, -31, 33,
		{ { 300, 324 }, { 325, 336 }, { 253, 260 }, { 2, 8 }, { 159, 165 }, { 208, 214 }, { 145, 158 } },
		4, 14, 5, 163, 4, 8, 40, SHOT_PSPELL, 0,
		{ "monsters/plagueelf/voices/killhimm.wav", "monsters/plagueelf/miss.wav", "monsters/plagueelf/hookhit.wav", "monsters/plagueelf/pain2.wav", "monsters/plagueelf/death2.wav", "monsters/plagueelf/spell2.wav" },
		"models/debris/flesh/chunk%i/tris.fm" },
	{ "monster_palace_plague_guard_invisible", "models/monsters/plaguelf/h2_gaff.md2",
		4, 100, 150, 14, -31, 33,
		{ { 300, 324 }, { 325, 336 }, { 253, 260 }, { 2, 8 }, { 159, 165 }, { 208, 214 }, { 145, 158 } },
		4, 14, 5, 163, 4, 8, 40, SHOT_PSPELL, MON_FAINT,
		{ "monsters/plagueelf/voices/killhimk.wav", "monsters/plagueelf/miss.wav", "monsters/plagueelf/hookhit.wav", "monsters/plagueelf/pain3.wav", "monsters/plagueelf/death3.wav", "monsters/plagueelf/spell2.wav" },
		"models/debris/flesh/chunk%i/tris.fm" },
	{ "monster_ssithra", "models/monsters/ssithra/tris.fm",
		0, 125, 200, 16, -26, 26,
		{ { 208, 247 }, { 371, 384 }, { 289, 296 }, { 255, 261 }, { 297, 317 }, { 287, 288 }, { 32, 67 } },
		5, 16, 258, 309, 6, 8, 44, SHOT_ARROW, 0,
		{ "monsters/pssithra/growl1.wav", "monsters/pssithra/swipe.wav", "monsters/pssithra/swipehit.wav", "monsters/pssithra/pain1.wav", "monsters/pssithra/die.wav", "monsters/pssithra/arrow1.wav" },
		"models/debris/flesh/chunk%i/tris.fm" },
	{ "monster_harpy", "models/monsters/harpy/tris.fm",
		0, 60, 100, 16, -16, 16,
		{ { 91, 98 }, { 51, 62 }, { 51, 62 }, { 75, 90 }, { 0, -1 }, { 99, 106 }, { 0, 14 } },
		6, 16, 82, -1, 10, 20, 40, -1, MON_FLIES,
		{ "monsters/harpy/scream.wav", "monsters/harpy/attack.wav", "monsters/harpy/attack.wav", "monsters/harpy/pain1.wav", "monsters/harpy/death.wav", NULL },
		"models/debris/flesh/chunk%i/tris.fm" },
	{ "monster_fish", "models/monsters/fish/tris.fm",
		0, 50, 120, 16, -12, 12,
		{ { 90, 97 }, { 90, 97 }, { 90, 97 }, { 0, 6 }, { 0, -1 }, { 82, 88 }, { 25, 57 } },
		4, 9, 4, -1, 5, 10, 40, -1, MON_SWIMS,
		{ "monsters/fish/growl1.wav", "monsters/fish/meleemiss1.wav", "monsters/fish/meleehit1.wav", "monsters/fish/pain1.wav", "monsters/fish/death1.wav", NULL },
		"models/debris/flesh/chunk%i/tris.fm" },
	{ "monster_ogle", "models/monsters/ogle/tris.fm",
		0, 100, 100, 16, -25, 17,
		{ { 228, 233 }, { 234, 241 }, { 102, 109 }, { 242, 249 }, { 0, -1 }, { 146, 149 }, { 258, 271 } },
		4, 13, 245, -1, 5, 8, 40, -1, 0,
		{ "monsters/ogle/enrage1.wav", "monsters/ogle/swinglow.wav", "monsters/ogle/pickflesh.wav", "monsters/ogle/oglemoan1.wav", "monsters/ogle/death.wav", NULL },
		"models/debris/flesh/chunk%i/tris.fm" },
	{ "monster_gkrokon", "models/monsters/gkrokon/tris.fm",
		0, 75, 60, 16, 0, 32,
		{ { 85, 92 }, { 93, 100 }, { 39, 44 }, { 101, 108 }, { 80, 84 }, { 68, 75 }, { 117, 142 } },
		5, 18, 104, 82, 5, 10, 40, SHOT_SPOO, 0,
		{ "monsters/beetle/sight.wav", "monsters/beetle/meleemiss1.wav", "monsters/beetle/meleehit1.wav", "monsters/beetle/pain1.wav", "monsters/beetle/death.wav", "monsters/beetle/spoo.wav" },
		"models/debris/insect/chunk%i/tris.fm" },
	{ "monster_gorgon", "models/monsters/gorgon/tris.fm",
		0, 100, 80, 18, -17, 18,
		{ { 368, 375 }, { 376, 387 }, { 253, 260 }, { 292, 298 }, { 0, -1 }, { 211, 215 }, { 20, 38 } },
		6, 18, 295, -1, 5, 10, 44, -1, 0,
		{ "monsters/gorgon/growl1.wav", "monsters/gorgon/meleemiss1.wav", "monsters/gorgon/meleehit1.wav", "monsters/gorgon/pain1.wav", "monsters/gorgon/death1.wav", NULL },
		"models/debris/flesh/chunk%i/tris.fm" },
	{ "monster_spreader", "models/monsters/spreader/tris.fm",
		0, 75, 150, 16, -40, 26,
		{ { 87, 97 }, { 131, 143 }, { 123, 130 }, { 0, -1 }, { 0, 15 }, { 98, 104 }, { 56, 72 } },
		4, 10, -1, 10, 0, 0, 0, SHOT_GAS, 0,
		{ "monsters/spreader/voice1.wav", NULL, NULL, "monsters/spreader/pain1.wav", "monsters/spreader/death.wav", "monsters/spreader/throw.wav" },
		"models/debris/flesh/chunk%i/tris.fm" },
	{ "monster_tcheckrik_male", "models/monsters/tcheckrik/male/h2_spear.md2",
		0, 125, 150, 16, -32, 40,
		{ { 34, 83 }, { 160, 179 }, { 113, 122 }, { 123, 133 }, { 134, 150 }, { 100, 106 }, { 1, 23 } },
		4, 13, 128, 143, 8, 14, 56, SHOT_INSECT, 0,
		{ "monsters/insect/growlm1.wav", "monsters/insect/swipe.wav", "monsters/insect/swipe.wav", "monsters/insect/painm.wav", "monsters/insect/deathm.wav", "monsters/insect/spellm.wav" },
		"models/debris/insect/chunk%i/tris.fm" },
	{ "monster_tcheckrik_female", "models/monsters/tcheckrik/female/h2_staff.md2",
		0, 175, 200, 16, -32, 40,
		{ { 34, 83 }, { 160, 179 }, { 113, 122 }, { 151, 159 }, { 134, 150 }, { 100, 106 }, { 1, 23 } },
		4, 12, 155, 143, 10, 18, 56, SHOT_INSECT, 0,
		{ "monsters/insect/growlf1.wav", "monsters/insect/swipe.wav", "monsters/insect/swipe.wav", "monsters/insect/painf.wav", "monsters/insect/deathf.wav", "monsters/insect/spellf.wav" },
		"models/debris/insect/chunk%i/tris.fm" },
	{ "monster_assassin", "models/monsters/assassin/tris.fm",
		0, 250, 180, 16, -33, 40,
		{ { 269, 280 }, { 293, 306 }, { 330, 339 }, { 2, 15 }, { 157, 171 }, { 307, 311 }, { 62, 75 } },
		5, 20, 8, 164, 7, 13, 44, SHOT_DAGGER, 0,
		{ "monsters/assassin/growl1.wav", "monsters/assassin/slash1.wav", "monsters/assassin/slash2.wav", "monsters/assassin/pain1.wav", "monsters/assassin/death1.wav", "monsters/assassin/throw1.wav" },
		"models/debris/flesh/chunk%i/tris.fm" },
	{ "monster_seraph_guard", "models/monsters/guard/tris.fm",
		0, 250, 350, 18, -37, 42,
		{ { 96, 125 }, { 147, 162 }, { 139, 146 }, { 28, 40 }, { 1, 11 }, { 126, 130 }, { 57, 80 } },
		4, 14, 35, 7, 8, 16, 56, SHOT_SERAPH, 0,
		{ "monsters/seraph/guard/sight1.wav", "monsters/seraph/guard/attack_miss.wav", "monsters/seraph/guard/attack.wav", "monsters/seraph/pain1.wav", "monsters/seraph/death1.wav", "monsters/seraph/guard/spell.wav" },
		"models/debris/flesh/chunk%i/tris.fm" },
	{ "monster_seraph_overlord", "models/monsters/overlord/tris.fm",
		0, 250, 350, 18, -36, 42,
		{ { 115, 134 }, { 182, 197 }, { 215, 222 }, { 198, 214 }, { 0, -1 }, { 231, 235 }, { 285, 318 } },
		4, 14, 206, -1, 5, 8, 72, -1, 0,
		{ "monsters/seraph/overlord/sight1.wav", "monsters/seraph/overlord/attack.wav", "monsters/seraph/overlord/slap.wav", "monsters/seraph/pain2.wav", "monsters/seraph/death2.wav", NULL },
		"models/debris/flesh/chunk%i/tris.fm" },
	/* (what the morph ovum makes of one) */
	{ "monster_chicken", "models/monsters/chicken2/tris.fm",
		0, 10, 30, 8, -7, 12,
		{ { 169, 174 }, { 175, 182 }, { 163, 168 }, { 1, 6 }, { 0, -1 }, { 7, 12 }, { 56, 110 } },
		3, 11, 3, -1, 1, 1, 24, -1, MON_ONESKIN,
		{ "monsters/chicken/cluck1.wav", "monsters/chicken/peck1.wav", "monsters/chicken/bite1.wav", "monsters/chicken/pain1.wav", "monsters/chicken/die.wav", NULL },
		"models/debris/meat/chunk%i/tris.fm" },
	/* (the leaders) */
	{ "monster_mssithra", "models/monsters/mutantsithra/tris.fm",
		0, 2250, 2000, 36, 0, 96,
		{ { 55, 75 }, { 159, 174 }, { 159, 174 }, { 0, 9 }, { 175, 183 }, { 90, 113 }, { 10, 54 } },
		7, 13, 4, -1, 40, 40, 45, SHOT_MUTANT, MON_LEADER,
		{ "monsters/mssithra/roar.wav", "monsters/mssithra/swipe.wav", "monsters/mssithra/swipehit.wav", "monsters/mssithra/pain1.wav", "monsters/mssithra/death1.wav", "weapons/redrainpowerfire.wav" },
		"models/debris/flesh/chunk%i/tris.fm" },
	{ "monster_elflord", "models/monsters/elflord/tris.fm",
		0, 2250, 2500, 24, -64, 16,
		{ { 101, 124 }, { 90, 100 }, { 90, 100 }, { 0, -1 }, { 156, 171 }, { 125, 131 }, { 49, 64 } },
		8, 14, -1, -1, 0, 0, 0, SHOT_STAR, MON_LEADER | MON_FLIES | MON_LEAVES,
		{ "monsters/elflord/idle.wav", NULL, NULL, "monsters/elflord/pain1.wav", "monsters/elflord/death1.wav", "monsters/elflord/shoot.wav" },
		"models/debris/flesh/chunk%i/tris.fm" },
	{ "monster_high_priestess", "models/monsters/highpriestess/tris.fm",
		0, 2500, 2000, 24, -36, 36,
		{ { 157, 174 }, { 212, 227 }, { 212, 227 }, { 16, 34 }, { 0, 15 }, { 151, 156 }, { 49, 118 } },
		6, 15, 23, -1, 10, 20, 64, SHOT_HPBALL, MON_LEADER | MON_BLINKS,
		{ "monsters/insect/growlf1.wav", "monsters/seraph/guard/attack_miss.wav", "weapons/staffhit.wav", "monsters/highpriestess/pain1.wav", "monsters/highpriestess/fall.wav", "monsters/highpriestess/3ballatk.wav" },
		"models/debris/insect/chunk%i/tris.fm" },
	{ "monster_morcalavin", "models/monsters/morcalavin/tris.fm",
		0, 100, 2500, 24, -48, 40,
		{ { 89, 104 }, { 206, 217 }, { 105, 119 }, { 0, -1 }, { 13, 29 }, { 184, 184 }, { 185, 205 } },
		6, 16, -1, -1, 0, 0, 0, SHOT_MBEAM, MON_LEADER | MON_RISES | MON_ONESKIN,
		{ "monsters/mork/laugh1.wav", NULL, NULL, "monsters/mork/morkmad.wav", "monsters/mork/fall.wav", "monsters/seraph/guard/spell.wav" },
		"models/debris/flesh/chunk%i/tris.fm" },
	{ "monster_trial_beast", "models/monsters/beast/tris.fm",
		0, 2333, 10000, 50, -36, 120,
		{ { 233, 246 }, { 247, 264 }, { 28, 37 }, { 9, 19 }, { 0, -1 }, { 214, 220 }, { 38, 68 } },
		12, 34, 14, -1, 30, 50, 110, -1, MON_LEADER | MON_RAMS | MON_ONESKIN,
		{ "monsters/tbeast/roar.wav", "monsters/tbeast/snatch.wav", "monsters/tbeast/chomp.wav", "monsters/tbeast/pain1.wav", "monsters/tbeast/die.wav", "monsters/tbeast/slam.wav" },
		"models/debris/flesh/chunk%i/tris.fm" },
	{ "monster_tcheckrik_mothers", "models/monsters/mother/tris.fm",
		0, 50, 2000, 40, -75, 75,
		{ { 0, 60 }, { 0, 60 }, { 0, 60 }, { 0, -1 }, { 0, -1 }, { 61, 81 }, { 61, 81 } },
		0, 0, -1, -1, 0, 0, 0, -1, MON_STAYS | MON_ONESKIN,
		{ "monsters/insect/growlf1.wav", NULL, NULL, "monsters/insect/painf.wav", "monsters/insect/gib.wav", NULL },
		"models/debris/insect/chunk%i/tris.fm" },
};

#define H2_MONSTERS ((int)(sizeof(h2_monsters) / sizeof(h2_monsters[0])))

/*
 * How a leader strikes from afar: each with its frames, on which of them
 * something leaves him, what and how many side by side, and below how
 * many hundredths of his life he does it. The first is ACT_MISSILE, the
 * others ACT_TRICK and ACT_LAST.
 */
#define SHOT_LANCE -2		/* (not shot, but drawn from him to his enemy) */

typedef struct
{
	short first, last;
	short from, to, every;
	short shot, count;
	float spread;
	short below;
} h2_trick_t;

static const struct
{
	const char *classname;
	h2_trick_t tricks[3];
} h2_leaders[] = {
	{ "monster_mssithra",
		{ { 175, 183, 178, 178, 1, SHOT_MUTANT, 3, 0.2f, 100 },
		  { 114, 136, 122, 131, 9, SHOT_MUTANT, 3, 0.1f, 100 },
		  { 137, 158, 144, 153, 9, SHOT_MUTANT, 5, 0.2f, 50 } } },
	{ "monster_elflord",
		{ { 156, 171, 167, 167, 1, SHOT_STAR, 3, 0.35f, 100 },
		  { 15, 34, 27, 27, 1, SHOT_LORDSPHERE, 1, 0, 67 },
		  { 133, 155, 137, 151, 1, SHOT_LANCE, 1, 0, 33 } } },
	{ "monster_high_priestess",
		{ { 0, 15, 9, 9, 1, SHOT_HPBALL, 3, 0.07f, 100 },
		  { 268, 283, 272, 280, 2, SHOT_HPHOMING, 1, 0, 100 },
		  { 268, 283, 272, 281, 1, SHOT_HPBUG, 2, 0.5f, 60 } } },
	{ "monster_morcalavin",
		{ { 13, 29, 20, 20, 1, SHOT_MBEAM, 1, 0, 100 },
		  { 30, 50, 34, 46, 4, SHOT_MHOMING, 1, 0, 100 },
		  { 51, 71, 59, 59, 1, SHOT_MISSILE, 3, 0.2f, 100 } } },
	/* (no shot: TRICK is to stand stunned, for a while) */
	{ "monster_trial_beast",
		{ { 0, -1, -1, -1, 1, 0, 0, 0, 0 },
		  { 214, 232, -1, -1, 1, 0, 0, 0, 0 },
		  { 164, 213, -1, -1, 1, 0, 0, 0, 0 } } }
};

/* Each act of each as the AI wants it: made of the table before a game
 * begins or is loaded. (A saved game has them by name: gamemmove_list.h.) */
mmove_t h2_moves[H2_MONSTER_KINDS][ACTS];
static mframe_t h2_frames[2600];

static const h2_monster_t *
H2_Kind(edict_t *self)
{
	int kind = ((self->style >= 0) && (self->style < H2_MONSTERS)) ? self->style : 0;

	return &h2_monsters[kind];
}

static void
H2_Voice(edict_t *self, int sound, int channel)
{
	const char *name = H2_Kind(self)->sounds[sound];

	if (name)
	{
		gi.sound(self, channel, gi.soundindex((char *)name), 1, ATTN_NORM, 0);
	}
}

static void
H2_Act(edict_t *self, int act)
{
	self->monsterinfo.currentmove = &h2_moves[H2_Kind(self) - h2_monsters][act];
}

/* (a leader's ways, or NULL) */
static const h2_trick_t *
H2_Tricks(const h2_monster_t *kind)
{
	int i;

	for (i = 0; i < (int)(sizeof(h2_leaders) / sizeof(h2_leaders[0])); i++)
	{
		if (!strcmp(h2_leaders[i].classname, kind->classname))
		{
			return h2_leaders[i].tricks;
		}
	}

	return NULL;
}

/* ---------------------------------------------------------------- acts */

void
H2_MonsterStand(edict_t *self)
{
	if (self)
	{
		H2_Act(self, ACT_STAND);
	}
}

void
H2_MonsterWalk(edict_t *self)
{
	if (self)
	{
		H2_Act(self, ACT_WALK);
	}
}

void
H2_MonsterRun(edict_t *self)
{
	if (self)
	{
		H2_Act(self, (self->monsterinfo.aiflags & AI_STAND_GROUND) ? ACT_STAND : ACT_RUN);
	}
}

void
H2_MonsterMelee(edict_t *self)
{
	if (self)
	{
		H2_Act(self, ACT_MELEE);
	}
}

void
H2_MonsterMissile(edict_t *self)
{
	const h2_trick_t *tricks;
	int i, n = 0, can[3];

	if (!self)
	{
		return;
	}

	tricks = H2_Tricks(H2_Kind(self));

	/* (a leader does one of what he does by now, the last he came to as
	 * often as the others together) */
	for (i = 0; tricks && (i < 3); i++)
	{
		if (tricks[i].count && (self->health * 100 <= self->max_health * tricks[i].below))
		{
			can[n++] = i;
		}
	}

	i = 0;

	if (n)
	{
		i = can[(randk() & 0x7fff) % n];

		if ((tricks[can[n - 1]].below < 100) && (random() < 0.4))
		{
			i = can[n - 1];
		}
	}

	H2_Act(self, i ? ACT_TRICK + i - 1 : ACT_MISSILE);

	/* (a lance begins where he is now) */
	if (self->enemy)
	{
		VectorCopy(self->enemy->s.origin, self->pos1);
	}
}

void
H2_MonsterSight(edict_t *self, edict_t *other /* unused */)
{
	if (self)
	{
		H2_Voice(self, SOUND_SIGHT, CHAN_VOICE);
	}
}

/* (how far off its enemy is, from side to side) */
static float
H2_Gap(edict_t *self, edict_t *enemy, vec3_t to)
{
	VectorSubtract(enemy->s.origin, self->s.origin, to);
	return VectorNormalize(to) - self->maxs[0] - enemy->maxs[0];
}

/*
 * The base game's AI strikes at what is within 80 units. A monster whose
 * blow lands nearer than that comes on until it does, or shoots.
 */
qboolean
H2_MonsterCheckAttack(edict_t *self)
{
	const h2_monster_t *kind;
	vec3_t to;

	if (!self || !self->enemy || !self->enemy->inuse)
	{
		return false;
	}

	kind = H2_Kind(self);

	/* (who is as large as a leader is near at more than 80 units) */
	if ((kind->flags & MON_LEADER) && self->monsterinfo.melee &&
		(H2_Gap(self, self->enemy, to) <= kind->reach - 10) && CanDamage(self->enemy, self))
	{
		self->monsterinfo.attack_state = AS_MELEE;
		return true;
	}

	if (self->monsterinfo.melee && (enemy_range == RANGE_MELEE) &&
		(H2_Gap(self, self->enemy, to) > kind->reach - 6))
	{
		if (self->monsterinfo.attack && (level.time >= self->monsterinfo.attack_finished) &&
			(random() < 0.1) && CanDamage(self->enemy, self))
		{
			self->monsterinfo.attack_state = AS_MISSILE;
			self->monsterinfo.attack_finished = level.time + 2 * random();
			return true;
		}

		return false;
	}

	return M_CheckAttack(self);
}

/* The frame a blow lands on: on what is near enough, and before it. */
void
H2_MonsterHit(edict_t *self)
{
	const h2_monster_t *kind;
	vec3_t forward, to;
	edict_t *enemy;
	float gap;
	int damage;

	if (!self)
	{
		return;
	}

	kind = H2_Kind(self);
	enemy = self->enemy;

	if (!enemy || !enemy->inuse || !enemy->takedamage)
	{
		return;
	}

	gap = H2_Gap(self, enemy, to);
	AngleVectors(self->s.angles, forward, NULL, NULL);

	if ((gap > kind->reach) || (_DotProduct(forward, to) < 0.3f) || !CanDamage(enemy, self))
	{
		H2_Voice(self, SOUND_MISS, CHAN_WEAPON);
		return;
	}

	damage = kind->least + (randk() & 0x7fff) % (kind->most - kind->least + 1);
	H2_Voice(self, SOUND_HIT, CHAN_WEAPON);
	T_Damage(enemy, self, self, to, enemy->s.origin, vec3_origin, damage, damage * 4, 0, MOD_HIT);
}

/* The frame a shot leaves on. */
void
H2_MonsterShoot(edict_t *self)
{
	const h2_monster_t *kind;
	vec3_t start, forward, to;

	if (!self || !self->enemy || !self->enemy->inuse)
	{
		return;
	}

	kind = H2_Kind(self);

	if (kind->shot < 0)
	{
		return;
	}

	AngleVectors(self->s.angles, forward, NULL, NULL);
	VectorMA(self->s.origin, self->maxs[0], forward, start);
	start[2] += self->viewheight - 8;
	VectorCopy(self->enemy->s.origin, to);
	to[2] += self->enemy->viewheight - 10;
	VectorSubtract(to, start, to);
	VectorNormalize(to);
	H2_Voice(self, SOUND_SHOOT, CHAN_WEAPON);
	H2_Shoot(self, kind->shot, start, to);
}

/* What is drawn from a leader to his enemy: it lags behind him, so that
 * he who keeps moving is not in it. */
static void
H2_LeaderLance(edict_t *self, vec3_t from)
{
	vec3_t to, way;
	trace_t tr;
	int i;

	VectorCopy(self->enemy->s.origin, to);

	for (i = 0; i < 3; i++)
	{
		self->pos1[i] += (to[i] - self->pos1[i]) * 0.3f;
	}

	VectorSubtract(self->pos1, from, way);
	VectorNormalize(way);
	VectorMA(from, 1024, way, to);
	tr = gi.trace(from, NULL, NULL, to, self, MASK_SHOT);
	H2_Bolt(from, tr.endpos, 0x44b244b2, 6, 2 * FRAMETIME);

	if (tr.ent && tr.ent->takedamage)
	{
		T_Damage(tr.ent, self, self, way, tr.endpos, tr.plane.normal,
				4 + (randk() & 0x7fff) % 5, 0, DAMAGE_ENERGY, MOD_UNKNOWN);
	}

	if ((self->s.frame & 7) == 1)
	{
		gi.sound(self, CHAN_WEAPON, gi.soundindex("monsters/elflord/beam.wav"), 1, ATTN_NORM, 0);
	}
}

/* The frames something leaves a leader on: whichever of his ways it is. */
void
H2_LeaderShoot(edict_t *self)
{
	const h2_monster_t *kind;
	const h2_trick_t *trick;
	vec3_t forward, right, start, to, way;
	int act, i;

	if (!self || !self->enemy || !self->enemy->inuse)
	{
		return;
	}

	kind = H2_Kind(self);
	trick = H2_Tricks(kind);
	act = (int)(self->monsterinfo.currentmove - h2_moves[kind - h2_monsters]);

	if (!trick || (act < 0) || (act >= ACTS))
	{
		return;
	}

	trick += (act >= ACT_TRICK) ? act - ACT_TRICK + 1 : 0;
	AngleVectors(self->s.angles, forward, right, NULL);
	VectorMA(self->s.origin, self->maxs[0] + 8, forward, start);
	start[2] += self->viewheight - 12;

	if (trick->shot == SHOT_LANCE)
	{
		H2_LeaderLance(self, start);
		return;
	}

	/* (to where his enemy will be, on the harder skills) */
	VectorCopy(self->enemy->s.origin, to);
	to[2] += self->enemy->viewheight - 10;
	VectorMA(to, skill->value * 0.1f, self->enemy->velocity, to);
	VectorSubtract(to, start, to);
	VectorNormalize(to);
	H2_Voice(self, SOUND_SHOOT, CHAN_WEAPON);

	for (i = 0; i < trick->count; i++)
	{
		VectorMA(to, (trick->count > 1) ? trick->spread * (2.0f * i / (trick->count - 1) - 1) : 0, right, way);
		VectorNormalize(way);
		H2_Shoot(self, trick->shot, start, way);
	}
}

/* ------------------------------------------------------- each leader's */

/*
 * The trial beast runs at who is before it and through him; what it is to
 * be killed by is the arena's two pillars, which it runs into. Some of
 * the level's scripts use it: first to let it loose, and at the end to
 * have it die.
 */
void
H2_BeastRuns(edict_t *self)
{
	vec3_t forward, start, end, mins, maxs;
	trace_t tr;
	edict_t *hit = NULL;
	int i;

	if (!self || (self->health <= 0))
	{
		return;
	}

	/* (it was to be dead by now) */
	if (self->timestamp && (level.time > self->timestamp))
	{
		H2_BeastUse(self, self, self->enemy ? self->enemy : self);
		return;
	}

	AngleVectors(self->s.angles, forward, NULL, NULL);

	/* (a pillar is what it is running at when it is as good as at it:
	 * there is a hearth about its foot) */
	while ((hit = G_Find(hit, FOFS(targetname), "pillar")) != NULL)
	{
		for (i = 0; i < 2; i++)
		{
			start[i] = (hit->absmin[i] > self->absmax[i]) ? hit->absmin[i] - self->absmax[i] :
				(hit->absmax[i] < self->absmin[i]) ? hit->absmax[i] - self->absmin[i] : 0;
		}

		start[2] = 0;

		if ((VectorLength(start) < 72) && (_DotProduct(start, forward) >= 0))
		{
			break;
		}
	}

	if (hit)
	{
		gi.sound(self, CHAN_ITEM, gi.soundindex("monsters/tbeast/slam.wav"), 1, ATTN_NONE, 0);
		hit->targetname = NULL;
		G_UseTargets(hit, self->enemy ? self->enemy : self);
		/* (and not once more when it breaks) */
		hit->target = NULL;

		/* (the last of them may have been the end of it) */
		if (self->health <= 0)
		{
			return;
		}

		if (++self->count >= 3)
		{
			self->timestamp = level.time + 8;
		}

		H2_Act(self, ACT_TRICK);
		return;
	}

	VectorCopy(self->s.origin, start);
	start[2] += 40;
	VectorMA(start, self->maxs[0] + 70, forward, end);
	VectorSet(mins, -40, -40, -40);
	VectorSet(maxs, 40, 40, 40);
	tr = gi.trace(start, mins, maxs, end, self, MASK_SHOT);

	hit = tr.ent;

	if ((tr.fraction == 1) || !hit)
	{
		return;
	}

	if (hit->client && (level.time > self->touch_debounce_time))
	{
		self->touch_debounce_time = level.time + 1;
		T_Damage(hit, self, self, forward, tr.endpos, tr.plane.normal,
				10 + (randk() & 0x7fff) % 31, 300, 0, MOD_HIT);
		hit->velocity[2] += 200;
		hit->groundentity = NULL;
		gi.sound(self, CHAN_ITEM, gi.soundindex("monsters/tbeast/slam.wav"), 1, ATTN_NORM, 0);
	}
}

/* ("count": 0 waiting, 1 let loose, and one more for each pillar) */
void
H2_BeastUse(edict_t *self, edict_t *other /* unused */, edict_t *activator)
{
	if (!self || (self->health <= 0))
	{
		return;
	}

	if (!self->count)
	{
		self->count = 1;

		if (activator && activator->client && !(activator->flags & FL_NOTARGET) && !self->enemy)
		{
			self->enemy = activator;
			FoundTarget(self);
		}

		return;
	}

	T_Damage(self, self, (activator && activator->inuse) ? activator : self, vec3_origin,
			self->s.origin, vec3_origin, self->health, 0, DAMAGE_NO_PROTECTION, MOD_UNKNOWN);
}

/* The high priestess goes, when she is hurt, to one of the places the
 * level has for her: the nearest to her enemy but this one. */
static void
H2_PriestessBlinks(edict_t *self)
{
	edict_t *spot = NULL, *best = NULL;
	vec3_t way, at;
	float gap, least = 99999;
	trace_t tr;

	if (!self->enemy)
	{
		return;
	}

	while ((spot = G_Find(spot, FOFS(targetname), "priestess")) != NULL)
	{
		VectorSubtract(spot->s.origin, self->s.origin, way);

		if (VectorLength(way) < 96)
		{
			continue;
		}

		VectorSubtract(spot->s.origin, self->enemy->s.origin, way);
		gap = VectorLength(way);
		VectorCopy(spot->s.origin, at);
		at[2] += 8;
		tr = gi.trace(at, self->mins, self->maxs, at, self, MASK_MONSTERSOLID);

		if ((gap >= 96) && (gap < least) && !tr.startsolid)
		{
			least = gap;
			best = spot;
		}
	}

	if (!best)
	{
		return;
	}

	gi.positioned_sound(self->s.origin, self, CHAN_AUTO,
			gi.soundindex("monsters/highpriestess/tpotout.wav"), 1, ATTN_NORM, 0);
	H2_Burst(self->s.origin, "sprites/fx/hp_halo.sp2", 4, NULL);
	VectorCopy(best->s.origin, self->s.origin);
	self->s.origin[2] += 8;
	VectorCopy(self->s.origin, self->s.old_origin);
	VectorClear(self->velocity);
	self->s.event = EV_PLAYER_TELEPORT;
	gi.linkentity(self);
	gi.sound(self, CHAN_AUTO, gi.soundindex("monsters/highpriestess/tportin.wav"), 1, ATTN_NORM, 0);
}

/*
 * Morcalavin is not killed: he is laid low, and lies there for a while,
 * each time twice as long as the last. While he does, his barrier is
 * down, and what is behind it can be got at.
 */
void
H2_MorkLies(edict_t *self)
{
	if (!self || (level.time < self->timestamp))
	{
		return;
	}

	gi.sound(self, CHAN_VOICE, gi.soundindex("monsters/mork/revive.wav"), 1, ATTN_NONE, 0);
	self->deadflag = DEAD_NO;
	self->takedamage = DAMAGE_AIM;
	self->s.event = EV_PLAYER_TELEPORT;
	H2_Act(self, ACT_RUN);

	/* (nobody there: it looks about again) */
	if (!self->enemy || !self->enemy->inuse || (self->enemy->health <= 0))
	{
		self->enemy = NULL;
		H2_Act(self, ACT_STAND);
	}
}

static void
H2_MorkFalls(edict_t *self)
{
	/* ("dmg": how long he lay last) */
	self->dmg = self->dmg ? self->dmg * 2 : 6;
	self->dmg = (self->dmg > 48) ? 48 : self->dmg;
	self->timestamp = level.time + self->dmg;
	self->health = self->max_health = 1250 + 625 * (int)skill->value;
	self->deadflag = DEAD_DYING;
	self->takedamage = DAMAGE_NO;

	/* (he is counted when he falls first) */
	if (self->dmg > 6)
	{
		level.killed_monsters--;
	}
}

/* His barrier: there once it is used, but not while he lies. Who runs
 * into it is thrown back. */
static qboolean
H2_BarrierDown(edict_t *self)
{
	return self->enemy && self->enemy->inuse && (self->enemy->deadflag == DEAD_DYING);
}

void
H2_BarrierThink(edict_t *self)
{
	if (!self)
	{
		return;
	}

	if (!self->enemy)
	{
		self->enemy = G_Find(NULL, FOFS(classname), "monster_morcalavin");
	}

	if (H2_BarrierDown(self))
	{
		self->svflags |= SVF_NOCLIENT;
	}
	else
	{
		self->svflags &= ~SVF_NOCLIENT;
	}

	self->nextthink = level.time + FRAMETIME;
}

void
H2_BarrierTouch(edict_t *self, edict_t *other, cplane_t *plane /* unused */, csurface_t *surf /* unused */)
{
	vec3_t middle, way;

	if (!self || !other || !other->client || (self->svflags & SVF_NOCLIENT))
	{
		return;
	}

	VectorAdd(self->absmin, self->absmax, middle);
	VectorScale(middle, 0.5f, middle);
	VectorSubtract(other->s.origin, middle, way);
	way[2] = 0;
	VectorNormalize(way);
	VectorScale(way, 400, other->velocity);
	other->velocity[2] = 128;
	other->groundentity = NULL;

	if (level.time < self->touch_debounce_time)
	{
		return;
	}

	self->touch_debounce_time = level.time + 0.5f;
	gi.sound(other, CHAN_AUTO, gi.soundindex("monsters/mork/forcewall.wav"), 1, ATTN_NORM, 0);
	T_Damage(other, self, self, way, other->s.origin, vec3_origin,
			5 + (randk() & 0x7fff) % 6, 0, DAMAGE_ENERGY, MOD_UNKNOWN);
}

void
H2_BarrierUse(edict_t *self, edict_t *other /* unused */, edict_t *activator /* unused */)
{
	if (self)
	{
		self->use = NULL;
		self->solid = SOLID_TRIGGER;
		self->think = H2_BarrierThink;
		self->nextthink = level.time + FRAMETIME;
		gi.linkentity(self);
	}
}

void
H2_obj_morcalavin_barrier(edict_t *ent)
{
	gi.setmodel(ent, ent->model);
	ent->movetype = MOVETYPE_NONE;
	ent->solid = SOLID_NOT;
	ent->svflags |= SVF_NOCLIENT;
	ent->touch = H2_BarrierTouch;
	ent->use = H2_BarrierUse;
	gi.soundindex("monsters/mork/forcewall.wav");
	gi.linkentity(ent);
}

/* How much life the leader the players are up against has left, in
 * hundredths: 0 for none. */
int
H2_LeaderLife(void)
{
	const h2_monster_t *kind;
	edict_t *ent;
	int i, life;

	for (i = game.maxclients + 1, ent = &g_edicts[i]; i < globals.num_edicts; i++, ent++)
	{
		if (!ent->inuse || !(ent->svflags & SVF_MONSTER) || (ent->pain != H2_MonsterPain) ||
			!ent->enemy || !ent->enemy->client || (ent->health <= 0) || (ent->max_health <= 0))
		{
			continue;
		}

		kind = H2_Kind(ent);

		if (!(kind->flags & MON_LEADER) || (ent->deadflag == DEAD_DYING))
		{
			continue;
		}

		life = (int)(100.0f * ent->health / ent->max_health);
		return (life < 1) ? 1 : (life > 100) ? 100 : life;
	}

	return 0;
}

void
H2_MonsterPain(edict_t *self, edict_t *other, float kick /* unused */, int damage)
{
	if (!self)
	{
		return;
	}

	/* (what the level has it set off when it is first hurt) */
	if (self->pathtarget)
	{
		char *target = self->target;

		self->target = self->pathtarget;
		self->pathtarget = NULL;
		G_UseTargets(self, (other && other->client) ? other : self->enemy ? self->enemy : self);

		if (!self->inuse)
		{
			return;
		}

		self->target = target;
	}

	/* (each skin has a hurt one after it) */
	if ((self->health < self->max_health / 2) && !(H2_Kind(self)->flags & MON_ONESKIN))
	{
		self->s.skinnum |= 1;
	}

	if (level.time < self->pain_debounce_time)
	{
		return;
	}

	self->pain_debounce_time = level.time + 2;
	H2_Voice(self, SOUND_PAIN, CHAN_VOICE);

	if ((H2_Kind(self)->flags & MON_BLINKS) && (random() < 0.3))
	{
		H2_PriestessBlinks(self);
	}

	if (H2_Kind(self)->flags & MON_LEADER)
	{
		return;
	}

	if (H2_Kind(self)->flags & MON_STAYS)
	{
		H2_Act(self, ACT_PAIN);
		return;
	}

	/* (a scratch does not stop it, nor anything on the hardest) */
	if ((skill->value < SKILL_HARDPLUS) && (damage * 8 >= self->max_health))
	{
		H2_Act(self, ACT_PAIN);
	}
}

void
H2_MonsterDead(edict_t *self)
{
	if (!self)
	{
		return;
	}

	if (H2_Kind(self)->flags & MON_RISES)
	{
		H2_Act(self, ACT_PAIN);
		return;
	}

	if (H2_Kind(self)->flags & MON_LEAVES)
	{
		H2_Burst(self->s.origin, "sprites/fx/haloblue.sp2", 5, NULL);
		self->svflags |= SVF_NOCLIENT;
		self->solid = SOLID_NOT;
	}

	VectorSet(self->maxs, self->maxs[0], self->maxs[1], self->mins[2] + 12);
	self->movetype = MOVETYPE_TOSS;
	self->svflags |= SVF_DEADMONSTER;
	self->nextthink = 0;
	gi.linkentity(self);
}

void
H2_MonsterDie(edict_t *self, edict_t *inflictor /* unused */, edict_t *attacker /* unused */,
		int damage /* unused */, vec3_t point /* unused */)
{
	const h2_monster_t *kind;
	char name[MAX_QPATH];
	vec3_t at;
	int i, k;

	if (!self)
	{
		return;
	}

	kind = H2_Kind(self);

	if (kind->flags & MON_RISES)
	{
		H2_Voice(self, SOUND_DEATH, CHAN_VOICE);
		H2_MorkFalls(self);
		H2_Act(self, ACT_DEATH);
		return;
	}

	/* (nothing but pieces is left of one that had no legs to fall from) */
	if (kind->flags & MON_STAYS)
	{
		self->health = -self->max_health - 100;
		H2_Voice(self, SOUND_DEATH, CHAN_BODY);
	}

	/* (far past dead: in pieces, and gone a frame later - what struck it
	 * has not done with it yet) */
	if ((self->health <= -(self->max_health / 2 + 20)) && !(kind->flags & MON_LEADER))
	{
		gi.sound(self, CHAN_VOICE, gi.soundindex("misc/fleshbreak.wav"), 1, ATTN_NORM, 0);

		for (i = 0; i < 6; i++)
		{
			for (k = 0; k < 3; k++)
			{
				at[k] = self->absmin[k] + self->size[k] * (0.5f + 0.4f * crandom());
			}

			Com_sprintf(name, sizeof(name), (char *)kind->debris, (i & 3) + 1);
			ThrowDebris(self, name, 1, at);
		}

		self->deadflag = DEAD_DEAD;
		self->takedamage = DAMAGE_NO;
		self->solid = SOLID_NOT;
		self->svflags |= SVF_NOCLIENT | SVF_DEADMONSTER;
		self->think = G_FreeEdict;
		self->nextthink = level.time + FRAMETIME;
		gi.linkentity(self);
		return;
	}

	if (self->deadflag == DEAD_DEAD)
	{
		return;
	}

	self->deadflag = DEAD_DEAD;
	self->takedamage = DAMAGE_YES;
	self->s.skinnum |= (kind->flags & MON_ONESKIN) ? 0 : 1;
	H2_Voice(self, SOUND_DEATH, CHAN_VOICE);

	/* (one in the air falls as it dies) */
	if (kind->flags & MON_FLIES)
	{
		self->movetype = MOVETYPE_TOSS;
	}

	H2_Act(self, ACT_DEATH);
}

/* --------------------------------------------------------------- setup */

/*
 * Makes the acts: called as the game is, new or loaded.
 */
void
H2_InitMonsters(void)
{
	static void (*const step[ACTS])(edict_t *self, float dist) = {
		ai_stand, ai_walk, ai_run, ai_charge, ai_charge, ai_move, ai_move, ai_charge, ai_charge
	};
	const h2_trick_t *trick, *tricks;
	const h2_monster_t *kind;
	mmove_t *move;
	mframe_t *frame = h2_frames;
	int k, act, i, count;

	memset(h2_frames, 0, sizeof(h2_frames));

	for (k = 0; k < H2_MONSTERS; k++)
	{
		kind = &h2_monsters[k];
		tricks = H2_Tricks(kind);

		for (act = 0; act < ACTS; act++)
		{
			move = &h2_moves[k][act];
			trick = !tricks ? NULL : (act == ACT_MISSILE) ? tricks :
				(act >= ACT_TRICK) ? &tricks[act - ACT_TRICK + 1] : NULL;
			move->firstframe = trick ? trick->first : (act < ACT_OWN) ? kind->frames[act][0] : 0;
			move->lastframe = trick ? trick->last : (act < ACT_OWN) ? kind->frames[act][1] : -1;
			count = move->lastframe - move->firstframe + 1;

			/* (none of it: it stands, if it is ever asked to) */
			if ((count < 1) || (count > (int)(h2_frames + sizeof(h2_frames) / sizeof(h2_frames[0]) - frame)))
			{
				*move = h2_moves[k][ACT_STAND];
				continue;
			}

			move->frame = frame;
			move->endfunc = (act == ACT_DEATH) ? H2_MonsterDead :
				(act >= ACT_MELEE) ? H2_MonsterRun : NULL;

			for (i = 0; i < count; i++, frame++)
			{
				frame->aifunc = step[act];
				frame->dist = (act == ACT_WALK) ? kind->walk : (act == ACT_RUN) ? kind->run : 0;
			}

			if ((act == ACT_MELEE) && (kind->hit >= move->firstframe) && (kind->hit <= move->lastframe))
			{
				move->frame[kind->hit - move->firstframe].thinkfunc = H2_MonsterHit;
			}

			for (i = trick ? trick->from : -1; (i >= 0) && (i <= trick->to); i += trick->every)
			{
				move->frame[i - move->firstframe].thinkfunc = H2_LeaderShoot;
			}

			for (i = 0; (act == ACT_RUN) && (kind->flags & MON_RAMS) && (i < count); i++)
			{
				move->frame[i].thinkfunc = H2_BeastRuns;
			}

			/* (his "pain" is to lie where he fell) */
			if ((act == ACT_PAIN) && (kind->flags & MON_RISES))
			{
				move->endfunc = NULL;

				for (i = 0; i < count; i++)
				{
					move->frame[i].thinkfunc = H2_MorkLies;
				}
			}

			if (!trick && (act == ACT_MISSILE) && (kind->shoot >= move->firstframe) && (kind->shoot <= move->lastframe))
			{
				move->frame[kind->shoot - move->firstframe].thinkfunc = H2_MonsterShoot;
			}
		}
	}
}

static const char *h2_elf_models[3] = {
	"models/monsters/plaguelf/h2_hammer.md2",
	"models/monsters/plaguelf/h2_hoe.md2",
	"models/monsters/plaguelf/h2_gaff.md2"
};

/* (asks for all that one of this kind will need) */
static void
H2_PrecacheMonster(const h2_monster_t *kind)
{
	const h2_trick_t *tricks = H2_Tricks(kind);
	char name[MAX_QPATH];
	int i;

	gi.modelindex((char *)kind->model);

	for (i = 0; (kind->flags & MON_ELF) && (i < 3); i++)
	{
		gi.modelindex((char *)h2_elf_models[i]);
	}

	for (i = 0; i < SOUNDS; i++)
	{
		if (kind->sounds[i])
		{
			gi.soundindex((char *)kind->sounds[i]);
		}
	}

	for (i = 1; i <= 4; i++)
	{
		Com_sprintf(name, sizeof(name), (char *)kind->debris, i);
		gi.modelindex(name);
	}

	gi.soundindex("misc/fleshbreak.wav");

	if (kind->shot >= 0)
	{
		H2_PrecacheShot(kind->shot);
	}

	for (i = 0; tricks && (i < 3); i++)
	{
		if (tricks[i].count && (tricks[i].shot >= 0))
		{
			H2_PrecacheShot(tricks[i].shot);
		}
	}

	if (kind->flags & MON_BLINKS)
	{
		gi.soundindex("monsters/highpriestess/tpotout.wav");
		gi.soundindex("monsters/highpriestess/tportin.wav");
	}

	if (kind->flags & MON_RISES)
	{
		gi.soundindex("monsters/mork/revive.wav");
	}

	if (kind->flags & MON_LEAVES)
	{
		gi.soundindex("monsters/elflord/beam.wav");
	}
}

static const h2_monster_t *
H2_FindKind(const char *classname)
{
	int i;

	for (i = 0; i < H2_MONSTERS; i++)
	{
		if (!strcmp(h2_monsters[i].classname, classname))
		{
			return &h2_monsters[i];
		}
	}

	return NULL;
}

void
H2_PrecacheKind(const char *classname)
{
	const h2_monster_t *kind = H2_FindKind(classname);

	if (kind)
	{
		H2_PrecacheMonster(kind);
	}
}

/*
 * Spawns ent if it is one of Heretic II's monsters: false if it is not.
 */
qboolean
H2_SpawnMonster(edict_t *ent)
{
	const h2_monster_t *kind = H2_FindKind(ent->classname);
	int flags = ent->spawnflags;
	int skin, lift;
	vec3_t at;
	trace_t tr;

	if (!kind)
	{
		return false;
	}

	if (deathmatch->value)
	{
		G_FreeEdict(ent);
		return true;
	}

	H2_PrecacheMonster(kind);

	/* (AMBUSH and ASLEEP are the base game's own; the rest are not) */
	ent->spawnflags &= 3;
	ent->style = (int)(kind - h2_monsters);
	ent->movetype = MOVETYPE_STEP;
	ent->solid = SOLID_BBOX;
	VectorSet(ent->mins, -kind->radius, -kind->radius, kind->bottom);
	VectorSet(ent->maxs, kind->radius, kind->radius, kind->top);
	ent->viewheight = kind->top - 6;
	ent->s.modelindex = gi.modelindex((char *)((kind->flags & MON_ELF) ?
				h2_elf_models[(randk() & 0x7fff) % 3] : kind->model));

	if (ent->health <= 0)
	{
		ent->health = kind->health;
	}

	if (!ent->mass)
	{
		ent->mass = kind->mass;
	}

	/* (a few are put a little into the floor they stand on) */
	for (lift = 0; lift <= 40; lift += 8)
	{
		VectorCopy(ent->s.origin, at);
		at[2] += lift;
		tr = gi.trace(at, ent->mins, ent->maxs, at, ent, MASK_SOLID);

		if (!tr.startsolid)
		{
			VectorCopy(at, ent->s.origin);
			break;
		}
	}

	ent->pain = H2_MonsterPain;
	ent->die = H2_MonsterDie;
	ent->monsterinfo.stand = H2_MonsterStand;
	ent->monsterinfo.walk = H2_MonsterWalk;
	ent->monsterinfo.run = H2_MonsterRun;
	ent->monsterinfo.sight = H2_MonsterSight;
	ent->monsterinfo.melee = (kind->hit >= 0) ? H2_MonsterMelee : NULL;
	ent->pathtarget = st.pain_target;
	ent->monsterinfo.attack = ((kind->shot >= 0) &&
			(!(kind->flags & MON_MAYSHOOT) || (flags & 16))) ? H2_MonsterMissile : NULL;
	ent->monsterinfo.checkattack = H2_MonsterCheckAttack;
	ent->monsterinfo.scale = 1;
	ent->yaw_speed = (kind->flags & MON_STAYS) ? 0.01f : (kind->flags & MON_RAMS) ? 10 : 25;

	if (kind->flags & (MON_LEADER | MON_STAYS))
	{
		ent->flags |= FL_NO_KNOCKBACK;
	}

	/* (the harder the skill, the more it stands; and its use is its own) */
	if (kind->flags & MON_RAMS)
	{
		ent->health = kind->health * ((int)skill->value + 1);
		ent->count = 0;
	}
	H2_Act(ent, ACT_STAND);
	gi.linkentity(ent);

	skin = kind->skin;

	/* (what stays is where it was put, and that may be a wall) */
	if (kind->flags & (MON_FLIES | MON_STAYS))
	{
		flymonster_start(ent);
	}
	else if (kind->flags & MON_SWIMS)
	{
		swimmonster_start(ent);
	}
	else
	{
		walkmonster_start(ent);
	}

	ent->s.skinnum = skin;

	if (kind->flags & MON_RAMS)
	{
		ent->use = H2_BeastUse;
	}

	if (kind->flags & MON_STAYS)
	{
		ent->movetype = MOVETYPE_NONE;
	}

	if (kind->flags & MON_FAINT)
	{
		ent->s.renderfx = RF_TRANSLUCENT;
	}

	return true;
}

/* ------------------------------------------------------------ spawners */

/* (what a spawner's style asks for: the editor's list) */
static const char *
H2_SpawnerKind(int style)
{
	static const char *kinds[] = {
		NULL, "monster_rat", "monster_plagueElf", "monster_spreader", "monster_gorgon",
		"monster_gkrokon", "monster_tcheckrik_male", "monster_tcheckrik_female", NULL, NULL,
		"monster_ogle", "monster_seraph_overlord", "monster_seraph_guard", "monster_assassin",
		NULL, NULL, NULL, NULL, NULL, NULL, NULL,
		"monster_harpy", "monster_fish", NULL, "monster_ssithra", "monster_gkrokon",
		"monster_rat_giant", "monster_palace_plague_guard", "monster_palace_plague_guard_invisible"
	};

	return ((style >= 0) && (style < (int)(sizeof(kinds) / sizeof(kinds[0])))) ? kinds[style] : NULL;
}

#define SPAWN_ONDEATH 1
#define SPAWN_PEACEFUL 4

/*
 * func_monsterspawner: one monster, and "count" of them "wait" apart, or
 * each when the one before is dead. A place that is taken is waited for.
 */
void
H2_SpawnerThink(edict_t *self)
{
	const h2_monster_t *kind;
	const char *name;
	edict_t *monster;
	vec3_t at, mins, maxs;
	trace_t tr;
	int i;

	if (!self)
	{
		return;
	}

	name = H2_SpawnerKind(self->style);
	kind = name ? H2_FindKind(name) : NULL;

	if (!kind || (self->count <= 0))
	{
		return;
	}

	self->nextthink = level.time + 1;

	if ((self->spawnflags & SPAWN_ONDEATH) && self->target_ent && self->target_ent->inuse &&
		(self->target_ent->health > 0) && !strcmp(self->target_ent->classname, name))
	{
		return;
	}

	VectorSet(mins, -kind->radius, -kind->radius, kind->bottom);
	VectorSet(maxs, kind->radius, kind->radius, kind->top);

	for (i = 0; i < 4; i++)
	{
		VectorCopy(self->s.origin, at);

		/* (the first try where it is, the others about it) */
		if (i)
		{
			at[0] += crandom() * (self->dmg_radius + 16);
			at[1] += crandom() * (self->dmg_radius + 16);
			at[2] += 8;
		}

		tr = gi.trace(self->s.origin, NULL, NULL, at, self, MASK_SOLID);

		if (tr.fraction < 1.0)
		{
			continue;
		}

		tr = gi.trace(at, mins, maxs, at, self, MASK_MONSTERSOLID);

		if (!tr.startsolid && !tr.allsolid)
		{
			break;
		}
	}

	if (i == 4)
	{
		return;
	}

	monster = G_Spawn();
	monster->classname = (char *)kind->classname;
	VectorCopy(at, monster->s.origin);
	monster->s.angles[YAW] = self->s.angles[YAW];
	/* (nothing of the level's last entity is the monster's) */
	memset(&st, 0, sizeof(st));
	H2_SpawnMonster(monster);

	if (!(self->spawnflags & SPAWN_PEACEFUL) && self->activator && self->activator->client &&
		self->activator->inuse && (self->activator->health > 0) &&
		!(self->activator->flags & FL_NOTARGET))
	{
		monster->enemy = self->activator;
		monster->think = H2_SpawnedAngry;
		monster->nextthink = level.time + FRAMETIME;
	}

	self->target_ent = monster;

	if (--self->count <= 0)
	{
		self->nextthink = 0;
		return;
	}

	self->nextthink = level.time + ((self->wait > FRAMETIME) ? self->wait : FRAMETIME);
}

/* (it is started as any other is, and then has whom it was sent for) */
void
H2_SpawnedAngry(edict_t *self)
{
	edict_t *enemy;

	if (!self)
	{
		return;
	}

	enemy = self->enemy;
	self->enemy = NULL;

	if (self->flags & (FL_FLY | FL_SWIM))
	{
		monster_start_go(self);
	}
	else
	{
		walkmonster_start_go(self);
	}

	if (enemy && enemy->inuse && (enemy->health > 0) && (self->health > 0))
	{
		self->enemy = enemy;
		FoundTarget(self);
	}
}

void
H2_SpawnerUse(edict_t *self, edict_t *other /* unused */, edict_t *activator)
{
	if (!self)
	{
		return;
	}

	/* (used again, it begins again) */
	if (self->nextthink && (self->count > 0) && self->activator)
	{
		return;
	}

	self->activator = activator;
	self->count = self->max_health;
	self->think = H2_SpawnerThink;
	self->nextthink = level.time + ((self->delay > FRAMETIME) ? self->delay : FRAMETIME);
}

void
H2_func_monsterspawner(edict_t *ent)
{
	const char *name = H2_SpawnerKind(ent->style);
	const h2_monster_t *kind = name ? H2_FindKind(name) : NULL;

	if (deathmatch->value || !kind)
	{
		G_FreeEdict(ent);
		return;
	}

	H2_PrecacheMonster(kind);

	if (ent->count < 1)
	{
		ent->count = 1;
	}

	/* (how many, for when it is used again; and how far about it) */
	ent->max_health = ent->count;
	ent->dmg_radius = ((st.distance > 0) && (st.distance < 1024)) ? st.distance : 0;
	ent->use = H2_SpawnerUse;

	if (!ent->targetname)
	{
		ent->think = H2_SpawnerThink;
		ent->nextthink = level.time + 1 + ent->delay;
	}
}

/* What a monster does for an act a script asks of it (h2_script.c): the
 * frames of its own that come nearest, and how far it goes in one. */
qboolean
H2_MonsterAct(edict_t *self, int act, int *first, int *last, float *step)
{
	const mmove_t *move;
	int own, i;

	if (((act >= 20) && (act <= 22)) || (act == 62) || (act == 63))
	{
		own = ACT_MELEE;
	}
	else if ((act >= 24) && (act <= 27))
	{
		own = ACT_DEATH;
	}
	else if ((act >= 29) && (act <= 34))
	{
		own = ACT_STAND;
	}
	else if ((act >= 36) && (act <= 38))
	{
		own = ACT_PAIN;
	}
	else if (act == 45)
	{
		own = ACT_RUN;
	}
	else if ((act >= 55) && (act <= 61))
	{
		own = ACT_WALK;
	}
	else
	{
		return false;
	}

	move = &h2_moves[H2_Kind(self) - h2_monsters][own];
	*first = move->firstframe;
	*last = move->lastframe;
	*step = 0;

	if (((own == ACT_WALK) || (own == ACT_RUN)) && move->frame)
	{
		for (i = 0; i <= move->lastframe - move->firstframe; i++)
		{
			*step += move->frame[i].dist;
		}

		*step /= move->lastframe - move->firstframe + 1;
	}

	return move->frame != NULL;
}
