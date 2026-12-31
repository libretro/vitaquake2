/*
 * This file is part of vitaQuakeII and is distributed under the terms of
 * the GNU General Public License, version 2 or later (see LICENSE).
 */

/* What Soldier of Fortune's people are made of, and what is left of them.
 * A body's model has, beside its arms and legs, a stump for every end of
 * them, and over all of it wounds: which of these goes with what somebody
 * wears is told by their names, once, as he is put together. Which are seen
 * is in his skin number (ghoulkit.h). */

#include <ctype.h>
#include "qcommon.h"
#include "ghoulkit.h"

/* what part[] has of a mesh */
#define PART_OFF		0x30			/* never */
#define PART_STUMP		0x10			/* of him, where that limb was */
#define PART_END		0x20			/* of that limb, where it was on him */
#define PART_WOUND		0x40			/* a place of them; and 0x10: it is on the */
#define PART_WAIST		0x0f			/* with PART_STUMP: of either half */
#define PART_FAR		0x10			/* lower half of the arm or the leg */

/* (each is on another, or 0: the body) */
static const byte	limb_on[LIMBS + 1] = { 0, 0, 0, 0, LIMB_ARM_L, LIMB_ARM_R, 0, 0, LIMB_LEG_L, LIMB_LEG_R };
static const char	*limb_names[LIMBS + 1] = { "", "HEAD", "LBICEP", "RBICEP", "LFOREARM", "RFOREARM",
	"LTHIGH", "RTHIGH", "LCALF", "RCALF" };

static qboolean limb_gone (unsigned skin, int limb)
{
	for ( ; limb ; limb=limb_on[limb])
		if (skin & PERSON_LOST (limb))
			return true;
	return false;
}

static qboolean limb_low (int limb)
{
	return limb >= LIMB_LEG_L;
}

/* is it that one, or on it; or on that half, 0 being the body's own that is
 * @low or not */
static qboolean limb_within (int limb, int root, qboolean low)
{
	if (root >= HALF_UPPER)
		return (limb ? limb_low (limb) : low) == (root == HALF_LOWER);
	for ( ; limb ; limb=limb_on[limb])
		if (limb == root)
			return true;
	return false;
}

/* The limb a mesh is of by its name, after what is before it. (A woman's neck
 * goes with her head.) */
static int limb_named (const char *name, qboolean woman)
{
	char	word[GHOUL_NAME];
	int		i, right;

	while (*name == '_')
		name++;
	for (i=0 ; name[i] && i<GHOUL_NAME - 1 ; i++)
		word[i] = (char)toupper ((byte)name[i]);
	word[i] = 0;
	right = word[0] == 'R';
	if (strstr (word, "FOREARM") || strstr (word, "OPEN") || strstr (word, "CLOSED") || !strcmp (word + 1, "HAND"))
		return LIMB_FOREARM_L + right;
	if (strstr (word, "BICEP"))
		return LIMB_ARM_L + right;
	if (strstr (word, "THIGH"))
		return LIMB_LEG_L + right;
	if (strstr (word, "CALF") || strstr (word, "FOOT") || strstr (word, "HEEL"))
		return LIMB_CALF_L + right;
	if (strstr (word, "HEAD") || strstr (word, "FACE") || strstr (word, "BANG") || strstr (word, "HAIR")
		|| strstr (word, "MOHAWK") || strstr (word, "PONYTAIL") || (i > 3 && !strcmp (word + i - 3, "EAR"))
		|| (woman && strstr (word, "NECK")))
		return LIMB_HEAD;
	return 0;
}

int GhoulKit_LimbOf (const char *mesh)
{
	return limb_named (mesh, false);
}

/* has he that part still */
qboolean GhoulKit_Has (unsigned skin, const char *mesh)
{
	return !limb_gone (skin, limb_named (mesh, false));
}

static qboolean mesh_on (const ghoulkit_t *k, int i)
{
	return i < GHOUL_PARTS && !(k->off[i >> 3] & (1 << (i & 7)));
}

/* how thick something is that is worn: 1 it is tight, 2 not, 3 a boss's; at
 * its end nearer the body, or the other */
static int mesh_cut (const char *name, qboolean upper)
{
	int		n = (int)strlen (name);

	if (strstr (name, "BOSS"))
		return 3;
	if (strstr (name, "TIGHT"))
		return 1;
	if (strstr (name, "BULKY") || strstr (name, "MASK") || strstr (name, "ARMOR"))
		return 2;
	if (n > 4 && name[n-2] == '_' && name[n-4] == '_')
		return name[upper ? n-3 : n-1] == 'B' ? 2 : 1;
	return 0;
}

/* what somebody wears there that an end is of; its cut */
static int worn_there (const ghoulkit_t *k, const char *what, qboolean upper, qboolean sided)
{
	const ghoul_t	*g = k->pieces[0].g;
	const char		*core = what;
	qboolean		coat;
	int				i;

	if (sided)
		core++;
	coat = !strncmp (core, "COAT", 4);
	if (coat)
		core += 4;
	for (i=0 ; i<g->nummeshes ; i++)
	{
		const char	*name = g->meshes[i].name;
		char		base[GHOUL_NAME];

		if (name[0] != '_' || !mesh_on (k, i) || !strncmp (name, "_CAP_", 5))
			continue;
		if (sided && name[1] != what[0])
			continue;
		strcpy (base, core);
		if (strlen (base) > 4 && !strcmp (base + strlen (base) - 4, "CUFF"))
		{
			base[strlen (base) - 4] = 0;
			if (!strstr (name, "CUFF"))
				continue;
		}
		if (!strstr (name, base) || (strstr (name, "COAT") != NULL) != coat)
			continue;
		return mesh_cut (name, upper);
	}
	return -1;
}

/* Not everything that is worn has a stump for all that is on it: a chest in
 * armor keeps the arms, one under a gas mask the head, and what is under the
 * skirt of a coat or a dress stays there as well. */
static qboolean has_stump (const ghoulkit_t *k, int limb)
{
	static const struct { const char *worn; unsigned keeps; }	whole[] = {
		{ "_ARMORCHEST", 1 << LIMB_ARM_L | 1 << LIMB_ARM_R },
		{ "_MASKCHEST", 1 << LIMB_HEAD },
		{ "_DRESSHIPS", 1 << LIMB_LEG_L | 1 << LIMB_LEG_R },
		{ "_COATHIPS", 1 << LIMB_LEG_L | 1 << LIMB_LEG_R } };
	const ghoul_t	*g = k->pieces[0].g;
	int				i, j;

	for (i=0 ; i<g->nummeshes ; i++)
		for (j=0 ; j<4 ; j++)
			if ((whole[j].keeps & (1u << limb)) && mesh_on (k, i) && !strcmp (g->meshes[i].name, whole[j].worn))
				return false;
	return true;
}

/* "_CAP_<what>_<towards>[_<cut>]" */
static byte read_cap (const ghoulkit_t *k, const char *name, qboolean woman, unsigned *can)
{
	char	what[GHOUL_NAME], to[GHOUL_NAME], *next;
	int		a, b, cut = 0, is;
	qboolean	sided;

	strcpy (what, name + 5);
	next = strchr (what, '_');
	if (!next)
		return PART_OFF;
	*next++ = 0;
	strcpy (to, next);
	next = strchr (to, '_');
	if (next)
	{
		*next++ = 0;
		cut = !strcmp (next, "BOSS") ? 3 : next[0] == 'B' ? 2 : 1;
	}
	/* (some of hers are named for the other side) */
	if (woman && (strstr (what, "BICEP") || !strcmp (what, "CHEST")))
	{
		if (strstr (what, "BICEP"))
			what[0] = what[0] == 'L' ? 'R' : 'L';
		if (strstr (to, "BICEP") || strstr (to, "FOREARM"))
			to[0] = to[0] == 'L' ? 'R' : 'L';
	}
	a = limb_named (what, woman);
	b = limb_named (to, woman);
	if (!a && !b && ((strstr (what, "CHEST") && strstr (to, "HIPS")) || (strstr (what, "HIPS") && strstr (to, "CHEST"))))
	{
		/* (he is cut in two there) */
		is = worn_there (k, what, strstr (what, "HIPS") != NULL, false);
		return is >= 0 && (is == cut || (is == 0 && cut == 1)) ? (byte)(PART_STUMP | PART_WAIST) : PART_OFF;
	}
	if (a == b)
		return PART_OFF;
	sided = a > LIMB_HEAD;
	/* (a jacket's sleeves are at the end of it that a chest's cut is told
	 * by first) */
	is = worn_there (k, what, a ? limb_on[a] == b : b == LIMB_ARM_L || b == LIMB_ARM_R, sided);
	if (is < 0 || (!a && !has_stump (k, b)))
		return PART_OFF;
	if (a == LIMB_HEAD || b == LIMB_HEAD)
		is = is == 3 ? 3 : 0;
	if (is != cut && !(is == 0 && cut == 1))
		return PART_OFF;
	if (b && limb_on[b] == a)
	{
		*can |= 1 << b;
		return (byte)(PART_STUMP | b);
	}
	return a && limb_on[a] == b ? (byte)(PART_END | a) : PART_OFF;
}

/* "GZ_<what somebody wears><where>" */
static byte read_wound (const ghoulkit_t *k, const char *name)
{
	const ghoul_t	*g = k->pieces[0].g;
	char			own[GHOUL_NAME];
	const char		*where;
	int				i, n, limb, best = 0, place;
	qboolean		front;

	strcpy (own, name + 3);
	/* (one of an ecto's: before the leg, and not after it) */
	if ((own[1] == 'F' || own[1] == 'B') && (!strcmp (own + 2, "THIGH") || !strcmp (own + 2, "CALF")))
		memmove (own + 1, own + 2, strlen (own + 2) + 1);
	for (i=0 ; i<g->nummeshes ; i++)
	{
		n = (int)strlen (g->meshes[i].name) - 1;
		if (n > best && g->meshes[i].name[0] == '_' && mesh_on (k, i) && !strncmp (g->meshes[i].name + 1, own, n)
			&& (!own[n] || own[n] == '_'))
			best = n;
	}
	if (!best)
		return PART_OFF;
	own[best] = 0;
	where = name + 3 + best;
	limb = limb_named (own, false);
	if (where[0] == '_')
		where++;
	if (where[0] == 'L' || where[0] == 'R')
		where++;
	front = where[0] != 'B';
	if (limb > LIMB_HEAD)
	{
		place = limb == LIMB_ARM_L || limb == LIMB_FOREARM_L ? WOUND_ARM_L : limb == LIMB_ARM_R || limb == LIMB_FOREARM_R ? WOUND_ARM_R :
			limb == LIMB_LEG_L || limb == LIMB_CALF_L ? WOUND_LEG_L : WOUND_LEG_R;
		return (byte)(PART_WOUND | place | (limb_on[limb] ? PART_FAR : 0));
	}
	place = limb == LIMB_HEAD ? WOUND_HEAD_F : strstr (own, "HIPS") ? WOUND_GUT_F : WOUND_CHEST_F;
	return (byte)(PART_WOUND | (place + (front ? 0 : 1)));
}

/* a node between two parts, by what it may be called; -1: there is none */
static int find_cut (const ghoul_t *g, const char *from, const char *to)
{
	static const char	*ends[] = { "", "_TIGHT", "_T" };
	int					i, n = -1;

	for (i=0 ; i<3 && n<0 ; i++)
		n = Ghoul_FindNode (g, va ("GBOLT_CAP_%s_%s%s", from, to, ends[i]));
	return n;
}

/*
=================
GhoulKit_Gore

After all that somebody wears is known: which of his model's stumps, ends
and wounds are for that, which limbs he can lose, and where they are cut.
=================
*/
void GhoulKit_Gore (ghoulkit_t *k, qboolean woman)
{
	static const char	*bodies[] = { "NECK", "CHEST", "HIPS" };
	const ghoul_t		*g = k->pieces[0].g;
	int					i, j, ends = 0;

	k->can = 0;
	memset (k->low, 0, sizeof(k->low));
	for (i=0 ; i<g->nummeshes && i<GHOUL_PARTS ; i++)
	{
		const char	*name = g->meshes[i].name;

		k->part[i] = !strncmp (name, "_CAP_", 5) ? read_cap (k, name, woman, &k->can) :
			!strncmp (name, "GZ_", 3) ? read_wound (k, name) : (byte)limb_named (name, woman);
		if (!strncmp (name, "_CAP_HIPS", 9) || !strncmp (name, "_CAP_COATHIPS", 13) || (name[0] == '_' && strncmp (name, "_CAP_", 5) && strstr (name, "HIPS")))
			k->low[i >> 3] |= 1 << (i & 7);
		if (k->part[i] == (PART_STUMP | PART_WAIST))
			ends |= k->low[i >> 3] & (1 << (i & 7)) ? 2 : 1;
	}
	for (i=1 ; i<=LIMBS ; i++)
	{
		k->stump[i] = k->end[i] = -1;
		if (limb_on[i])
		{
			k->stump[i] = find_cut (g, limb_names[limb_on[i]], limb_names[i]);
			k->end[i] = find_cut (g, limb_names[i], limb_names[limb_on[i]]);
		}
		for (j=0 ; j<3 && !limb_on[i] && k->stump[i]<0 ; j++)
		{
			/* (hers: see read_cap) */
			const char	*limb = !woman ? limb_names[i] : i == LIMB_HEAD ? "NECK" : i == LIMB_ARM_L ? "RBICEP" :
				i == LIMB_ARM_R ? "LBICEP" : limb_names[i];

			k->stump[i] = find_cut (g, bodies[j], limb);
			k->end[i] = find_cut (g, limb, bodies[j]);
		}
		if (k->stump[i] < 0 || (k->end[i] < 0 && i != LIMB_HEAD))
			k->can &= ~(1u << i);
	}
	k->stump[0] = find_cut (g, "HIPS", "CHEST");
	k->end[0] = find_cut (g, "CHEST", "HIPS");
	if (ends == 3 && k->stump[0] >= 0 && k->end[0] >= 0)
		k->can |= 1;
}

/*
=================
GhoulKit_SetFace
=================
*/
unsigned GhoulKit_SetFace (unsigned skin, int face)
{
	if (PERSON_FACE_MORE (skin))
		skin &= ~(15u << PERSON_ROOT_SHIFT);
	skin = (skin & ~6u) | ((unsigned)(face & 3) << 1);
	/* (a limb by itself has no others) */
	if (face >= 4)
		skin = PERSON_ROOT (skin) ? skin & ~6u : skin | ((unsigned)(PERSON_FACE_ROOT - 1 + face/4) << PERSON_ROOT_SHIFT);
	return skin;
}

unsigned GhoulKit_FaceAt (unsigned skin, int number, int time)
{
	int			face = PERSON_FACE (skin);
	unsigned	any;

	if (face == FACE_CALM)
	{
		if ((unsigned)(time + number*1237) % (3000 + (unsigned)(number*701) % 2000) < 100)
			face = FACE_BLINKS;
	}
	else if (face == FACE_TALKS || face == FACE_FEARS)
	{
		/* (ten times a second one of four: shut, or open more or less) */
		any = ((unsigned)(time / 100)*2654435761u + (unsigned)number*40503u) >> 13 & 3;
		face = any ? face + (int)any - 1 : face == FACE_TALKS ? FACE_CALM : FACE_AFRAID;
	}
	else
		return skin;
	return GhoulKit_SetFace (skin, face);
}

/*
=================
GhoulKit_Shown

Is a mesh of a person's to be seen, with that skin number.
=================
*/
qboolean GhoulKit_Shown (const ghoulkit_t *k, int piece, int mesh, unsigned skin)
{
	const ghoulpiece_t	*p = &k->pieces[piece];
	int					root = PERSON_ROOT (skin), limb, part;
	qboolean			low;

	if (piece)
	{
		/* (bone and torn flesh is where something was) */
		if (p->torn && !p->limb)
			return root == HALF_UPPER || root == HALF_LOWER;
		if (p->torn)
			return (!root || (root >= HALF_UPPER && limb_within (p->limb, root, false)))
				&& (skin & PERSON_LOST (p->limb)) && !limb_gone (skin, limb_on[p->limb]);
		return !limb_gone (skin, p->limb) && (!root || limb_within (p->limb, root, p->low));
	}
	part = mesh < GHOUL_PARTS ? k->part[mesh] : 0;
	low = mesh < GHOUL_PARTS && (k->low[mesh >> 3] & (1 << (mesh & 7)));
	limb = part & 15;
	if (part & PART_WOUND)
	{
		static const byte	on[WOUNDS] = { LIMB_HEAD, LIMB_HEAD, 0, 0, 0, 0, LIMB_ARM_L, LIMB_ARM_R, LIMB_LEG_L, LIMB_LEG_R };

		if (limb >= WOUNDS || !PERSON_WOUND (skin, limb))
			return false;
		low = limb == WOUND_GUT_F || limb == WOUND_GUT_B;
		limb = on[limb];
		if (part & PART_FAR)
			limb += 2;
		return !limb_gone (skin, limb) && (!root || limb_within (limb, root, low));
	}
	switch (part & 0x30)
	{
	case PART_OFF:
		return false;
	case PART_STUMP:
		if (limb == PART_WAIST)
			return root >= HALF_UPPER && limb_within (0, root, low);
		if (root >= HALF_UPPER)
			return (skin & PERSON_LOST (limb)) && !limb_gone (skin, limb_on[limb]) && limb_within (limb, root, false);
		return (skin & PERSON_LOST (limb)) && !limb_gone (skin, limb_on[limb])
			&& (!root || (limb_on[limb] && limb_within (limb_on[limb], root, false)));
	case PART_END:
		return limb == root;
	default:
		return mesh_on (k, mesh) && !limb_gone (skin, limb) && (!root || limb_within (limb, root, low));
	}
}

/* how bad the wound a mesh is is: 1 to 3 */
int GhoulKit_HowBad (const ghoulkit_t *k, int mesh, unsigned skin)
{
	int		part = mesh < GHOUL_PARTS ? k->part[mesh] : 0;

	return (part & PART_WOUND) && (part & 15) < WOUNDS ? PERSON_WOUND (skin, part & 15) : 0;
}
