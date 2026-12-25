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
 * 1 and where to, else a 0. A thing with a model of its own has the effect's
 * number for its modelindex3.
 *
 * A shot into something is what that is made of (a surface's flags have it
 * from bit 24 on; IMPACT_BLOOD: it is what is behind somebody), how hard, where,
 * which way that faces and which way the shot went. What the weapon in the
 * hand is seen to do is which weapon, which of its sequences and which event
 * of that: the client has the model. An effect may also begin on an entity,
 * and go along with it: its number and the entity's. What breaks flies as
 * chunks: from where, which way (or none), how many, how large (1 to 3; 4: tiny), what
 * of (client/cl_chunks.c), what surface that sounds like, and how far off to
 * each side. */

#ifndef SF_EFFECTS_H
#define SF_EFFECTS_H

#define SF_EFFECTS			200
#define SF_EFFECT_ENTITY	254
#define CS_EFFECTS			(CS_GENERAL + 260)
#define TE_SF_EFFECT		200
#define TE_SF_IMPACT		201
#define TE_SF_HELD			202
#define TE_SF_ON			203
#define TE_SF_CHUNKS		204

#define IMPACT_MATERIALS	43
#define IMPACT_WATER		10
#define IMPACT_BLOOD		255
#define IMPACT_NOMARK		0x80	/* (with how hard: what it hit moves) */

#endif
