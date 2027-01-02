#ifndef R_FOG_H
#define R_FOG_H

/* (after qcommon.h) */

/* The fog of Soldier of Fortune's levels, and what there is in one of
 * Heretic II's (not in software: nor was it ever): how much of it there is
 * between the eye and a place. The faces in one are cut to pieces, and it
 * lies over them, thicker from corner to corner. */

typedef struct rfogs_s rfogs_t;

/* a level's; NULL: it has none, or what it says of it is wrong */
rfogs_t	*R_FogLoad (const byte *base, const dheader_t *header, const bspmore_t *more, void *(*alloc)(int size));

/* Heretic II's is over all of a level, as thick as the view says; NULL: the
 * level has nothing that would ask for it */
rfogs_t	*R_FogLoadAll (const byte *base, const dheader_t *header, void *(*alloc)(int size));
/* there is none in this view */
qboolean	R_FogNone (const rfogs_t *f);

/* a view of the level, from a leaf. (The time is the level's, in seconds;
 * the density is for a fog that is over all.) */
void	R_FogView (rfogs_t *f, const float *eye, int leaf, float time, float density);

/* A face that is in the view: a fog may be over it */
void	R_FogFace (rfogs_t *f, int face);
/* The ones there were since the last time, with their fogs */
int		R_FogFaces (rfogs_t *f, const int **faces);
int		R_FogOf (const rfogs_t *f, int face);
int		R_FogOfLeaf (const rfogs_t *f, int leaf);
/* its pieces: corners from @first on, @counts of them each */
int		R_FogPieces (const rfogs_t *f, int face, const float **first, const byte **counts);

const float	*R_FogColor (const rfogs_t *f, int fog);
/* how much of a place in a fog is hidden by it, to 1: a face's corner, and
 * where something stands (that is not less for being higher up) */
float	R_FogCorner (rfogs_t *f, int fog, const float *at);
float	R_FogPlace (rfogs_t *f, int fog, const float *at);
/* what of that is left at a height */
float	R_FogSinks (const rfogs_t *f, int fog, float z);
/* the fog that hides all from 2000 units on in this view, or -1 */
int		R_FogWall (const rfogs_t *f);
/* how much of the sky one that is over all hides */
float	R_FogSky (const rfogs_t *f);
/* a face of the level that is seen through: its fog goes over it once it is
 * drawn */
qboolean	R_FogOverGlass (const rfogs_t *f, int face);

#endif
