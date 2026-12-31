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
	signed char		faces[12];		/* a person's pictures of them, FACE_CALM and on */
	short			first[RGHOUL_MATERIALS], count[RGHOUL_MATERIALS];	/* a material's */
	short			shine[RGHOUL_MATERIALS];	/* its picture of what shines, or -1 */
	qboolean		glass[RGHOUL_MATERIALS];	/* what is behind it is seen, whenever that is drawn */
	qboolean		casts;		/* a shadow */
	struct image_s	*images[RGHOUL_IMAGES];
	qboolean		solid[RGHOUL_IMAGES];	/* (R_LoadSolid) */
	qboolean		colors[RGHOUL_IMAGES];	/* mixed with what is there: its own are wanted */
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

/* Where the light on a figure is taken: at its origin, but in the middle of
 * it if that is not in it at all and may be in a wall. */
void R_GhoulMiddle (const rghoul_t *r, const float *origin, vec3_t angles, float scale, vec3_t out);

/* How a figure is lit, a corner at a time: by the light where it is (@light),
 * and by the lamps of the level that are nearest it, at most three.
 * R_GhoulLight, for a piece that is posed, has it at @origin with those axes
 * (forward, right, up), its corners moved by @move; R_GhoulShade is a corner's
 * light, 1 a texture as it is. No lamps: it is in no level. */
void R_GhoulLight (const rghoul_t *r, int piece, const void *lamps, int numlamps, const float *origin,
	vec3_t axis[3], const float *move, const float *light);
const float *R_GhoulShade (int corner);
/* What of it shines, seen from viewer (in the model's space): a corner's is
 * added to what is there, through the picture there is of it. */
struct image_s *R_GhoulShineImage (const rghoul_t *r, int piece, int material);
qboolean R_GhoulShine (const ghoulmat_t *m, int corner, const float *viewer, float *out);
/* a level is loaded: they are others */
void R_GhoulForgetLamps (void);

/* The shadows a scene's figures throw on the floors under them: each is
 * painted into a square as it is drawn, away from the lamps near it, and all
 * are laid down at once (RSHADOWS of them, no more). R_ShadowBegin comes
 * after the first piece's R_GhoulLight; false: it has none. With @up, which
 * is the view's, it is the player's own, whom he does not see: it is straight
 * under him, and further behind the more he looks down. */
#define RF_NOSHADOW		8192		/* (game/header/shared.h) an entity has none */
#define RSHADOWS		16
#define RSHADOW_SIZE	64
#define RSHADOW_STEP	40			/* floors that much higher and lower have a part of it */
#define RSHADOW_FACES	64
#define RSHADOW_POINTS	512
#define RSHADOW_CORNERS	32			/* of one face, no more */

typedef struct
{
	byte	mask[RSHADOW_SIZE*RSHADOW_SIZE];
	float	mins[3], maxs[3];	/* the square, and how far up and down it goes */
	float	alpha;
} rshadow_t;

/* what is under one: faces, from points[first[i]] to points[first[i+1]],
 * each point a place and where that is in the mask */
typedef struct
{
	int		numfaces, first[RSHADOW_FACES + 1];
	float	points[RSHADOW_POINTS][5];
} rshadowfloor_t;

extern rshadow_t		r_shadows[RSHADOWS];
extern int				r_numshadows;
extern rshadowfloor_t	r_shadowfloor;

void R_ShadowsClear (void);
/* (what is under the player's feet is out of the view as long as he looks
 * ahead: he need not be posed then) */
#define RSHADOW_DOWN	40
#define R_ShadowUnderView(refdef)	((refdef).viewangles[PITCH] + (refdef).fov_y*0.5f > RSHADOW_DOWN)
qboolean R_ShadowBegin (const rghoul_t *r, const float *origin, vec3_t axis[3], float alpha, const float *up);
void R_ShadowPiece (const rghoul_t *r, int piece, int frame, int skin, const float *move);
void R_ShadowEnd (void);

/* What is under a shadow, into r_shadowfloor: first nothing, then each face
 * there is (r_floors.h), then, when there was none, the square itself. */
void R_ShadowFloorBegin (void);
void R_ShadowFloorFace (const rshadow_t *s, float xyz[RSHADOW_CORNERS][3], int count, const float *normal);
void R_ShadowFloorEnd (const rshadow_t *s);

#endif
