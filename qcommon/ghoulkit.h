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

#define GHOUL_PIECES	10
#define GHOUL_SKINS		12

typedef struct
{
	ghoul_t		*g;
	int			host, own;		/* its place on the first piece and on itself,
								 * nodes of either; -1: as it is */
	float		scale;
	char		skin[GHOUL_NAME];	/* its picture, if not its own */
} ghoulpiece_t;

typedef struct
{
	int			numpieces;
	ghoulpiece_t	pieces[GHOUL_PIECES];
	qboolean	turned;			/* it looks along -y, not x */
	float		scale;			/* how much larger it is drawn: what is held is
								 * made so near to the eye that it would be cut
								 * off, and looks the same larger and further */
	char		skins[GHOUL_SKINS][2][GHOUL_NAME];	/* a material and its picture */
	int			numskins;
	byte		off[64];		/* the first piece's meshes that are not there */
	qboolean	person;
	int			ground;			/* the node that is on the ground, or -1 */
} ghoulkit_t;

extern float	ghoul_xyz[GHOUL_MAX_CORNERS][3];
extern float	ghoul_normal[GHOUL_MAX_CORNERS][3];

qboolean GhoulKit_IsName (const char *name);

/* false: there is no such kit, or no such model */
qboolean GhoulKit_Open (ghoulkit_t *k, const char *name);

/* what brings a piece's space to the model's in a frame (as
 * Ghoul_NodeMatrix has it); false: nothing does, they are one */
qboolean GhoulKit_Place (const ghoulkit_t *k, int piece, int frame, float m[4][3]);

/* (ghoulpeople.c) */
qboolean GhoulKit_OpenPerson (ghoulkit_t *k, const char *name);
ghoul_t	*GhoulKit_PersonBody (const char *name);
const byte *GhoulKit_PersonOff (const char *name);		/* of one opened before, or NULL */

/* a person's feet are as far below him, and his skin number has these: */
#define PERSON_FEET		-32
#define PERSON_NOWEAPON	1
#define PERSON_DEAD		2		/* the face's */
#define PERSON_PAIN		4

/* the room a piece takes in the model's space, added to a box */
void	GhoulKit_AddBox (const ghoulkit_t *k, int piece, float *mins, float *maxs);

#endif
