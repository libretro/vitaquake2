/*
 * This file is part of vitaQuakeII and is distributed under the terms of
 * the GNU General Public License, version 2 or later (see LICENSE).
 */

/* Soldier of Fortune: the models. A level has up to 251 brush models and
 * scores of others, more than the byte of an entity's modelindex counts: the
 * others have numbers of their own, 1 to 255, in the top of its renderfx,
 * and their names are configstrings from CS_GENERAL on. (Shared by the game,
 * the server and the client.) */

#ifndef SF_MODELS_H
#define SF_MODELS_H

#define SF_MODEL_SHIFT	24
#define SF_MODEL_MASK	0xff000000u
#define SF_MODELS		256
#define SF_HASMODEL		1		/* the modelindex of an entity that has one */

#endif
