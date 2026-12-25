/*
 * This file is part of vitaQuakeII and is distributed under the terms of
 * the GNU General Public License, version 2 or later (see LICENSE).
 */

/* Soldier of Fortune's effects, as the server tells of them. (Shared by the
 * game, the server and the client.) Their names, effects/NAME.eft, are
 * configstrings from CS_EFFECTS + 1 on. An entity with one about it has this
 * for its modelindex4 and no model, the effect's number for its frame and 16
 * times its scale for its skin. One that is seen once is a temporary entity:
 * its number, where, which way, and - if it goes from there to somewhere - a
 * 1 and where to, else a 0. */

#ifndef SF_EFFECTS_H
#define SF_EFFECTS_H

#define SF_EFFECTS			200
#define SF_EFFECT_ENTITY	254
#define CS_EFFECTS			(CS_GENERAL + 260)
#define TE_SF_EFFECT		200

#endif
