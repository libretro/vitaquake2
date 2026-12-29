/*
 * This file is part of vitaQuakeII and is distributed under the terms of
 * the GNU General Public License, version 2 or later (see LICENSE).
 */

/* A game played from its CD's image, or out of an archive: what lies on it
 * is found as "disc:/baseq2/pak0.pak", by everything that opens a file of
 * the core's.  Nothing is unpacked to the disk. */

#ifndef DISC_H
#define DISC_H

#include <libretro.h>

#define DISC_ROOT "disc:"

/* Is that what is loaded here (by its name) */
bool Disc_IsImage(const char *path);

/* Finds the games in it.  "x.iso#xatrix" asks for one of them.  False:
 * there is none, and why has been logged. frontend: its files, or NULL */
bool Disc_Mount(const char *path, const struct retro_vfs_interface_info *frontend, retro_log_printf_t log);
/* After the last of its files was closed */
void Disc_Unmount(void);

/* The file functions while an image is mounted, NULL when none is */
const struct retro_vfs_interface_info *Disc_Interface(void);

/* The pack the game that was found is known by: "disc:/base/pak0.pak" */
const char *Disc_Pack(void);

/* The directory the image is in. A directory of the game's name in it goes
 * before what is on the disc */
const char *Disc_Beside(void);
/* What the game writes goes there, in place of its own directory */
void Disc_SetHome(const char *path);

#endif
