#ifndef R_IMAGE_COMMON_H
#define R_IMAGE_COMMON_H

#include "../client/ref.h"

void LoadPCX (char *filename, byte **pic, byte **palette, int *width, int *height);
void LoadTGA (char *name, byte **pic, int *width, int *height);
/* whether the .tga pictures from here on are solid, whatever is in their fourth
 * part */
void R_LoadSolid (qboolean solid);
void LoadJPG (char *filename, byte **pic, int *width, int *height);

/* Heretic II's: an .m8 as LoadPCX gives a picture or in 32 bits, an .m32,
 * and an .fm as the Quake II model its chunks make (malloc'd, or NULL) */
void LoadM8 (char *name, byte **pic, byte **palette, int *width, int *height);
void LoadM8RGBA (char *name, byte **pic, int *width, int *height);
void LoadM32 (char *name, byte **pic, int *width, int *height);
qboolean R_IsFlexModel (const void *buf, int len);

/* Whose light and colours are drawn. Quake II's textures are made twice as
 * bright, for a wall in full light is twice what its texture is; those of
 * Raven's two games are not, and go through a curve of the game's own as they
 * are read (R_InitLook has it), as Soldier of Fortune's lightmaps do too. */
enum { LOOK_QUAKE2, LOOK_HERETIC2, LOOK_SOF };
extern int	r_look;
extern byte	r_look_curve[256];
void R_InitLook (void);

/* half the size, in place */
void R_HalveRGBA (byte *pic, int *width, int *height);

/* is there such a list */
qboolean R_SkyListed (const char *sky);

/* a sky's six sides as Soldier of Fortune lists them (pics/sky/NAME.txt): the
 * side's picture; false: it has none */
qboolean R_SkySideName (const char *sky, int side, char *path, int size);

/* where else a picture of that name may be, the n'th place; false: no more */
qboolean R_OtherPicName (const char *name, char *path, int size);

/* a palette (768 bytes) and the software renderer's colour map for a
 * game that has no pics/colormap.pcx */
void R_SynthPalette (byte *pal);
byte *R_SynthColormap (const byte *pal);
void *R_FlexToAlias (const void *in, int len, int *outlen, const char *name);
unsigned R_FlexNodes (const char *name);
qboolean R_FlexFileName (const char *name, char *out);
void R_SpriteImageName (char *name);

/* An image that is there as another kind of file than it was asked for as (a
 * .wal that is an .m32, a .pcx that is a .tga) is known by both names: what
 * it is to keep of the first, and whether a name (of so many letters) is one
 * of its two. */
char R_ImageStands (const char *asked, const char *name);
qboolean R_ImageAskedAs (const char *asked, int len, const char *name, char stands);

/* Names an image was looked for under and not found, so that asking again
 * (the HUD asks every frame) does not go back to the file system.
 * Forgotten when a map is registered, and when the list is full. */
qboolean R_ImageKnownMissing (const char *name);
void R_ImageNoteMissing (const char *name);
void R_ImageForgetMissing (void);

#endif
