#ifndef R_IMAGE_COMMON_H
#define R_IMAGE_COMMON_H

#include "../client/ref.h"

void LoadPCX (char *filename, byte **pic, byte **palette, int *width, int *height);
void LoadTGA (char *name, byte **pic, int *width, int *height);
void LoadJPG (char *filename, byte **pic, int *width, int *height);

/* Names an image was looked for under and not found, so that asking again
 * (the HUD asks every frame) does not go back to the file system.
 * Forgotten when a map is registered, and when the list is full. */
qboolean R_ImageKnownMissing (const char *name);
void R_ImageNoteMissing (const char *name);
void R_ImageForgetMissing (void);

#endif
