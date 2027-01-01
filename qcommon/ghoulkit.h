#ifndef GHOULKIT_H
#define GHOULKIT_H

#include "ghoul.h"

/* Soldier of Fortune's models as they are put together: a chair of a seat
 * and four legs, a man of a body, a head, clothes and what he carries.
 *
 * What is told of an entity is one name: a file ("ghoul/....ghb"), or
 * "ghoul/<file>:<kit>", a kit being one of ghoulkit.c's, and the file (it
 * may be left out) the one its first piece is taken from instead. Under
 * ghoul/enemy the kit is somebody of ghoulpeople.c's. */

#define GHOUL_PIECES	20
#define GHOUL_SKINS		12
#define GHOUL_PARTS		512		/* meshes of the first piece that are told apart */

/* what somebody may lose */
enum { LIMB_HEAD = 1, LIMB_ARM_L, LIMB_ARM_R, LIMB_FOREARM_L, LIMB_FOREARM_R, LIMB_LEG_L, LIMB_LEG_R, LIMB_CALF_L, LIMB_CALF_R };
#define LIMBS			9
/* and these are his two halves, when he is cut at the waist */
#define HALF_UPPER		14
#define HALF_LOWER		15

typedef struct
{
	ghoul_t		*g;
	int			on;				/* the piece it is on: the first, or that one */
	int			host, own;		/* its place on that and on itself,
								 * nodes of either; -1: as it is */
	float		scale;
	char		skin[GHOUL_NAME];	/* its picture, if not its own */
	int			limb;			/* (a person's) it is on, or 0 */
	qboolean	low;			/* and it is on the lower half of him */
	qboolean	torn;			/* it is what is seen when that is gone */
	unsigned	off;			/* its meshes that are not there (not the first's) */
} ghoulpiece_t;

typedef struct
{
	int			numpieces;
	ghoulpiece_t	pieces[GHOUL_PIECES];
	qboolean	turned;			/* it looks along -y, not x */
	int			turns, axis;	/* so many of its pieces, after the first, turn by
								 * its frame about that axis of where they are on it */
	float		scale;			/* how much larger it is drawn: what is held is
								 * made so near to the eye that it would be cut
								 * off, and looks the same larger and further */
	char		skins[GHOUL_SKINS][2][GHOUL_NAME];	/* a material and its picture */
	int			numskins;
	byte		off[GHOUL_PARTS/8];	/* the first piece's meshes that are not there */
	qboolean	person;
	int			ground;			/* the node that is on the ground, or -1 */
	/* (ghoulgore.c) */
	byte		part[GHOUL_PARTS];	/* what a mesh is of a person */
	byte		low[GHOUL_PARTS/8];	/* the meshes of his lower half */
	unsigned	can;			/* 1 << limb: he may lose it; 1: he may be cut in two */
	short		stump[LIMBS + 1], end[LIMBS + 1];	/* nodes where it is cut: his, its own;
									 * and the lower half's and the upper's, first */
} ghoulkit_t;

extern float	ghoul_xyz[GHOUL_MAX_CORNERS][3];
extern float	ghoul_normal[GHOUL_MAX_CORNERS][3];

qboolean GhoulKit_IsName (const char *name);
qboolean GhoulKit_IsPerson (const char *name);

/* false: there is no such kit, or no such model */
qboolean GhoulKit_Open (ghoulkit_t *k, const char *name);

/* what brings a piece's space to the model's in a frame (as
 * Ghoul_NodeMatrix has it); false: nothing does, they are one */
qboolean GhoulKit_Place (const ghoulkit_t *k, int piece, int frame, float m[4][3]);
/* (one that turns: so many GHOUL_TURNs of once round) */
#define GHOUL_TURN		128
void	GhoulKit_Turn (const ghoulkit_t *k, int piece, float turn, float m[4][3]);

/* (ghoulpeople.c) */
qboolean GhoulKit_OpenPerson (ghoulkit_t *k, const char *name);
ghoul_t	*GhoulKit_PersonBody (const char *name);
const byte *GhoulKit_PersonOff (const char *name);		/* of one opened before, or NULL */

/* a person's feet are as far below him, and his skin number has these: */
#define PERSON_FEET		-32
#define PERSON_NOWEAPON	1
#define PERSON_DEAD		2		/* the face's: PERSON_FACE */
#define PERSON_PAIN		4
/* then a bit for each limb that is gone; the limb, or half, that is all there
 * is of him; and how bad he is hurt in ten places: 0 to 3, the arms and legs but
 * whether */
#define PERSON_LOST(limb)	(1u << ((limb) + 2))
#define PERSON_LOSS			0xff8u	/* any */
#define PERSON_ROOT_SHIFT	12
#define PERSON_ROOT_BITS(skin)	(((unsigned)(skin) >> PERSON_ROOT_SHIFT) & 15)
#define PERSON_ROOT(skin)	(PERSON_FACE_MORE (skin) ? 0 : PERSON_ROOT_BITS (skin))
/* Who is whole has more faces than those of two bits: four times as many as
 * there are numbers that are no limb's. The first four are any limb's too. */
#define PERSON_FACE_ROOT	10
#define PERSON_FACE_MORE(skin)	(PERSON_ROOT_BITS (skin) >= PERSON_FACE_ROOT && PERSON_ROOT_BITS (skin) < HALF_UPPER)
#define PERSON_FACE(skin)	((((unsigned)(skin) >> 1) & 3) + (PERSON_FACE_MORE (skin) ? (PERSON_ROOT_BITS (skin) - PERSON_FACE_ROOT + 1)*4 : 0))
enum { FACE_CALM, FACE_DEAD, FACE_PAIN, FACE_BLINKS, FACE_ANGRY, FACE_AFRAID, FACE_TALKS, FACE_TALKS2,
	FACE_TALKS3, FACE_FEARS, FACE_FEARS2, FACE_FEARS3, FACES };
enum { WOUND_HEAD_F, WOUND_HEAD_B, WOUND_CHEST_F, WOUND_CHEST_B, WOUND_GUT_F, WOUND_GUT_B,
	WOUND_ARM_L, WOUND_ARM_R, WOUND_LEG_L, WOUND_LEG_R, WOUNDS };
#define PERSON_WOUND_SHIFT(w)	(16 + ((w) < WOUND_ARM_L ? (w)*2 : 6 + (w)))
#define PERSON_WOUND(skin, w)	((w) < WOUND_ARM_L ? ((unsigned)(skin) >> PERSON_WOUND_SHIFT (w)) & 3 : \
								(((unsigned)(skin) >> PERSON_WOUND_SHIFT (w)) & 1)*2)

/* the skin number with that face instead; and with the one that is seen of
 * it, at a time in milliseconds, of the person with that number: he blinks,
 * and his mouth moves when he talks */
unsigned GhoulKit_SetFace (unsigned skin, int face);
unsigned GhoulKit_FaceAt (unsigned skin, int number, int time);

void	GhoulKit_Gore (ghoulkit_t *k, qboolean woman);
qboolean GhoulKit_Shown (const ghoulkit_t *k, int piece, int mesh, unsigned skin);
int		GhoulKit_HowBad (const ghoulkit_t *k, int mesh, unsigned skin);
int		GhoulKit_LimbOf (const char *mesh);
qboolean GhoulKit_Has (unsigned skin, const char *mesh);
int		GhoulKit_PersonCut (const char *name, int limb, qboolean own);

/* the room a piece takes in the model's space, added to a box */
void	GhoulKit_AddBox (const ghoulkit_t *k, int piece, float *mins, float *maxs);

#endif
