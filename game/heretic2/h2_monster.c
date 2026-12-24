/*
 * Heretic II in the base game's module: its monsters.
 *
 * They are the base game's AI - seeing, hearing, chasing, choosing when
 * to strike - with a table for what makes each its own: its model and the
 * frames of it that stand, walk, run, strike, shoot, hurt and die, its
 * size, health and blows, and its voices. What the game's own monsters do
 * beyond that (follow buoys, flee, dodge, leap, hide, lose limbs) is not
 * here, and neither are its leaders.
 */

#include "../header/local.h"

extern int enemy_range;
extern qboolean M_CheckAttack(edict_t *self);

enum { ACT_STAND, ACT_WALK, ACT_RUN, ACT_MELEE, ACT_MISSILE, ACT_PAIN, ACT_DEATH, ACTS };
enum { SOUND_SIGHT, SOUND_MISS, SOUND_HIT, SOUND_PAIN, SOUND_DEATH, SOUND_SHOOT, SOUNDS };

#define MON_FLIES 1
#define MON_SWIMS 2
#define MON_MAYSHOOT 4		/* only one the level says does (spawnflag 16) */
#define MON_ELF 8			/* with one of three tools in hand */
#define MON_FAINT 16		/* hard to see */

typedef struct
{
	const char *classname;
	const char *model;
	short skin, health, mass;
	short radius, bottom, top;
	short frames[ACTS][2];	/* the first and last of each act */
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
};

#define H2_MONSTERS ((int)(sizeof(h2_monsters) / sizeof(h2_monsters[0])))

/* Each act of each as the AI wants it: made of the table before a game
 * begins or is loaded. (A saved game has them by name: gamemmove_list.h.) */
mmove_t h2_moves[H2_MONSTER_KINDS][ACTS];
static mframe_t h2_frames[1500];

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
	if (self)
	{
		H2_Act(self, ACT_MISSILE);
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

void
H2_MonsterPain(edict_t *self, edict_t *other /* unused */, float kick /* unused */, int damage)
{
	if (!self)
	{
		return;
	}

	/* (each skin has a hurt one after it) */
	if (self->health < self->max_health / 2)
	{
		self->s.skinnum |= 1;
	}

	if (level.time < self->pain_debounce_time)
	{
		return;
	}

	self->pain_debounce_time = level.time + 2;
	H2_Voice(self, SOUND_PAIN, CHAN_VOICE);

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

	/* (far past dead: in pieces, and gone a frame later - what struck it
	 * has not done with it yet) */
	if (self->health <= -(self->max_health / 2 + 20))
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
	self->s.skinnum |= 1;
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
		ai_stand, ai_walk, ai_run, ai_charge, ai_charge, ai_move, ai_move
	};
	const h2_monster_t *kind;
	mmove_t *move;
	mframe_t *frame = h2_frames;
	int k, act, i, count;

	memset(h2_frames, 0, sizeof(h2_frames));

	for (k = 0; k < H2_MONSTERS; k++)
	{
		kind = &h2_monsters[k];

		for (act = 0; act < ACTS; act++)
		{
			move = &h2_moves[k][act];
			move->firstframe = kind->frames[act][0];
			move->lastframe = kind->frames[act][1];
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

			if ((act == ACT_MISSILE) && (kind->shoot >= move->firstframe) && (kind->shoot <= move->lastframe))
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
	ent->monsterinfo.attack = ((kind->shot >= 0) &&
			(!(kind->flags & MON_MAYSHOOT) || (flags & 16))) ? H2_MonsterMissile : NULL;
	ent->monsterinfo.checkattack = H2_MonsterCheckAttack;
	ent->monsterinfo.scale = 1;
	ent->yaw_speed = 25;
	H2_Act(ent, ACT_STAND);
	gi.linkentity(ent);

	skin = kind->skin;

	if (kind->flags & MON_FLIES)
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
