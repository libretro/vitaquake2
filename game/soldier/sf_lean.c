/*
 * This file is part of vitaQuakeII and is distributed under the terms of
 * the GNU General Public License, version 2 or later (see LICENSE).
 */

/* Soldier of Fortune: the player leans around a corner. */

#include "../header/local.h"

/* what sticks out of him: it is seen and shot in his place, and is there
 * for as long as he leans (its count: to which side) */
static edict_t *
SF_Head(const edict_t *who)
{
	edict_t *head = who->client ? who->goalentity : NULL;

	return (head && head->inuse && (head->owner == who) && (head->think == SF_LeanThink)) ? head : NULL;
}

void
SF_LeanThink(edict_t *self)
{
	if (self->owner && (self->owner->goalentity == self))
	{
		self->owner->goalentity = NULL;
	}

	G_FreeEdict(self);
}

/* to which side somebody leans: 1 left, -1 right; and where his head is */
int
SF_Leans(const edict_t *who, vec3_t where)
{
	const edict_t *head = SF_Head(who);

	if (!head)
	{
		return 0;
	}

	if (where)
	{
		VectorCopy(head->s.origin, where);
	}

	return head->count;
}

/* where somebody sees from */
void
SF_Eye(const edict_t *who, vec3_t eye)
{
	if (!SF_Leans(who, eye))
	{
		VectorCopy(who->s.origin, eye);
		eye[2] += who->viewheight;
	}
}

/* whose it is that was hit */
edict_t *
SF_Whose(edict_t *hit)
{
	return (hit->think == SF_LeanThink) ? hit->owner : hit;
}

/* Each frame, when what he sees from has been found: he leans around a
 * corner when he stands still. */
void
SF_Lean(edict_t *ent, vec3_t offset, vec3_t angles)
{
	static vec3_t mins = { -8, -8, -8 }, maxs = { 8, 8, 8 };
	int way = (ent->client->buttons & BUTTON_LEANLEFT) ? 1 : (ent->client->buttons & BUTTON_LEANRIGHT) ? -1 : 0;
	edict_t *head = SF_Head(ent);
	vec3_t eye, right, end;
	trace_t tr;

	if (!way || !ent->groundentity || (ent->health <= 0) || ent->deadflag || SF_Held(ent) ||
		(ent->client->resp.spectator) || (DotProduct(ent->velocity, ent->velocity) >= 30))
	{
		if (head)
		{
			SF_LeanThink(head);
		}

		return;
	}

	AngleVectors(ent->client->v_angle, NULL, right, NULL);
	VectorAdd(ent->s.origin, offset, eye);
	VectorMA(eye, -30 * way, right, end);
	end[2] -= 5;
	tr = gi.trace(eye, mins, maxs, end, ent, MASK_PLAYERSOLID);
	VectorSubtract(tr.endpos, ent->s.origin, offset);
	angles[ROLL] -= way * tr.fraction * 8;

	if (!head)
	{
		head = G_Spawn();
		head->classname = "player_head";
		head->owner = ent;
		head->think = SF_LeanThink;
		head->solid = SOLID_BBOX;
		head->movetype = MOVETYPE_NONE;
		head->takedamage = DAMAGE_YES;
		head->svflags = SVF_NOCLIENT;
		VectorSet(head->mins, -12, -12, -24);
		VectorSet(head->maxs, 12, 12, 26);
		ent->goalentity = head;
	}

	/* (should nobody say so any longer) */
	head->nextthink = level.time + 3 * FRAMETIME;
	head->health = ent->health;
	head->count = way;
	VectorCopy(tr.endpos, head->s.origin);
	gi.linkentity(head);
}
