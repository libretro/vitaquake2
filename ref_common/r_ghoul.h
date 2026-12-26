#ifndef R_GHOUL_H
#define R_GHOUL_H

#include "../qcommon/ghoulkit.h"

/* Soldier of Fortune's models, as both renderers hold them: what a model_t's
 * extradata is when its type is mod_ghoul. */

#define RGHOUL_MATERIALS	96		/* in all of its pieces */
#define RGHOUL_IMAGES	96
#define RGHOUL_LIST		16		/* of one material: its skins */

typedef struct
{
	ghoulkit_t		kit;
	float			mins[3], maxs[3];
	qboolean		police;	/* (a car that has a skin's parts) */
	int				firstmat[GHOUL_PIECES], numimages;
	short			first[RGHOUL_MATERIALS], count[RGHOUL_MATERIALS];	/* a material's */
	struct image_s	*images[RGHOUL_IMAGES];
	qboolean		solid[RGHOUL_IMAGES];	/* (R_LoadSolid) */
	char			names[RGHOUL_IMAGES][MAX_QPATH];
} rghoul_t;

/* the model and what its pictures are called; false: there is no such one */
qboolean R_GhoulOpen (rghoul_t *r, const char *name);

/* it is still used */
void R_GhoulKeep (const rghoul_t *r);

/* the picture a piece's material wears in a frame, with a skin number;
 * NULL: none, it has a colour */
struct image_s *R_GhoulImage (const rghoul_t *r, int piece, int mesh, int material, int frame, int skin);

/* a piece's corners between two frames, in the model's space, seen from
 * viewer (there too): the frame it is in itself is returned, and they are
 * there until the next one is asked for */
int R_GhoulPose (const rghoul_t *r, int piece, int frame, int oldframe, float backlerp, const float *viewer, int skin);
#define r_ghoulxyz		ghoul_xyz
#define r_ghoulnormal	ghoul_normal

/* What is held is made for a view of 95 degrees across and three quarters of
 * that high: how much smaller it is drawn in one that is less high (1 or
 * less), a wide screen's. */
float R_GhoulGunScale (float fov_y);
void R_GhoulScale (const rghoul_t *r, int piece, float scale);

/* is a mesh of it to be drawn; is there any of a piece. (A skin number that
 * is no person's may be of one mesh, times 256 and from 1.) */
qboolean R_GhoulAny (const rghoul_t *r, int piece, int skin);
qboolean R_GhoulSeen (const rghoul_t *r, int piece, int mesh, int frame, int skin);

/* How a figure is lit, a corner at a time: by the light where it is (@light),
 * and by the lamps of the level that are nearest it, at most three.
 * R_GhoulLight, for a piece that is posed, has it at @origin with those axes
 * (forward, right, up), its corners moved by @move; R_GhoulShade is a corner's
 * light, 1 a texture as it is. No lamps: it is in no level. */
void R_GhoulLight (const rghoul_t *r, int piece, const void *lamps, int numlamps, const float *origin,
	vec3_t axis[3], const float *move, const float *light);
const float *R_GhoulShade (int corner);
/* a level is loaded: they are others */
void R_GhoulForgetLamps (void);

#endif
