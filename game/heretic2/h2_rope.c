/*
 * Heretic II in the base game's module: ropes, vines, chains and tendrils
 * to climb and swing on.
 *
 * obj_rope is a brush as large as the reach of the rope, which hangs from
 * the middle of its top. Whoever pushes "use" within it has hold of the
 * rope and is moved here, not by the engine's own movement: ahead and back
 * are up and down the rope, to the sides he swings, a jump leaps off it and
 * crouching, or "use" again, lets go. The rope is a pendulum that keeps
 * the speed he came with. The client draws it from what is in its state
 * (h2_fx.h).
 */

#include "../header/local.h"
#include "h2_fx.h"

extern void InitTrigger(edict_t *self);

/* A rope's own (H2_ROPE is the one a player has hold of): pos1 is how far aside
 * of its top what hangs on it is, "speed" how far down, "velocity" how
 * fast it swings, "accel" how long it is. */
#define ROPE_CHICKEN 8

#define ROPE_TOP 20			/* no nearer to the top than this */
#define ROPE_UP 90			/* climbing, a second */
#define ROPE_DOWN 140
#define ROPE_PUSH 260		/* swinging: pushed to the side */
#define ROPE_WEIGHT 500		/* ...and drawn back to the middle */

static void
H2_RopeState(edict_t *self)
{
	int x = (int)(self->pos1[0] / 2) + 512, y = (int)(self->pos1[1] / 2) + 512;

	self->s.skinnum = (x & 1023) | ((y & 1023) << 10) | (((int)(self->speed / 2) & 1023) << 20);
}

/* A rope swings for "time": where it is then, and how fast it goes. */
static void
H2_RopeSwing(edict_t *self, float time, float push_x, float push_y)
{
	float keep = 1 - 0.35f * time;
	float most = self->speed * 0.8f, off;

	self->velocity[0] += (push_x - self->pos1[0] * ROPE_WEIGHT / self->speed) * time;
	self->velocity[1] += (push_y - self->pos1[1] * ROPE_WEIGHT / self->speed) * time;
	self->velocity[0] *= keep;
	self->velocity[1] *= keep;
	self->pos1[0] += self->velocity[0] * time;
	self->pos1[1] += self->velocity[1] * time;

	off = (float)sqrt(self->pos1[0] * self->pos1[0] + self->pos1[1] * self->pos1[1]);

	if (off > most)
	{
		self->pos1[0] *= most / off;
		self->pos1[1] *= most / off;
		self->velocity[0] *= 0.5f;
		self->velocity[1] *= 0.5f;
	}
}

/* Where on the rope that is, in the level. */
static void
H2_RopePlace(const edict_t *self, vec3_t at)
{
	float down = self->speed * self->speed - self->pos1[0] * self->pos1[0] - self->pos1[1] * self->pos1[1];

	at[0] = self->s.origin[0] + self->pos1[0];
	at[1] = self->s.origin[1] + self->pos1[1];
	at[2] = self->s.origin[2] - (float)sqrt((down > 0) ? down : 0);
}

/* (left alone it comes to rest) */
void
H2_RopeThink(edict_t *self)
{
	if (!self)
	{
		return;
	}

	self->nextthink = level.time + FRAMETIME;

	if (self->enemy && (!self->enemy->inuse || (H2_ROPE(self->enemy) != self)))
	{
		self->enemy = NULL;
	}

	if (!self->enemy)
	{
		H2_RopeSwing(self, FRAMETIME, 0, 0);
	}

	H2_RopeState(self);
}

void
H2_RopeTouch(edict_t *self, edict_t *other, cplane_t *plane /* unused */,
		csurface_t *surf /* unused */)
{
	edict_t *rope;
	vec3_t at;
	float aside, down;

	if (!self || !other || !other->client || (other->health <= 0) ||
		!(other->client->buttons & BUTTON_USE) || H2_ROPE(other))
	{
		return;
	}

	rope = self->owner;

	if (!rope || !rope->inuse || rope->enemy || (rope->touch_debounce_time > level.time))
	{
		return;
	}

	down = rope->s.origin[2] - other->s.origin[2];

	if ((down < ROPE_TOP) || (down > rope->accel))
	{
		return;
	}

	/* (in reach of his arms) */
	H2_RopePlace(rope, at);
	at[0] = other->s.origin[0] - (rope->s.origin[0] + rope->pos1[0] * down / rope->speed);
	at[1] = other->s.origin[1] - (rope->s.origin[1] + rope->pos1[1] * down / rope->speed);
	aside = (float)sqrt(at[0] * at[0] + at[1] * at[1]);

	if (aside > 48)
	{
		return;
	}

	/* (it is where he is, and goes on as he went) */
	rope->pos1[0] = other->s.origin[0] - rope->s.origin[0];
	rope->pos1[1] = other->s.origin[1] - rope->s.origin[1];
	rope->speed = (float)sqrt(down * down + rope->pos1[0] * rope->pos1[0] + rope->pos1[1] * rope->pos1[1]);
	rope->velocity[0] = other->velocity[0];
	rope->velocity[1] = other->velocity[1];
	rope->enemy = other;
	H2_ROPE(other) = rope;
	other->groundentity = NULL;
	gi.sound(other, CHAN_VOICE, gi.soundindex("player/ropegrab.wav"), 0.75f, ATTN_NORM, 0);
}

/* Off the rope, and not on it again at once. */
void
H2_LeaveRope(edict_t *ent)
{
	edict_t *rope = H2_ROPE(ent);

	if (!rope)
	{
		return;
	}

	H2_ROPE(ent) = NULL;
	ent->client->ps.pmove.pm_flags &= ~PMF_NO_PREDICTION;

	if (rope->inuse && (rope->enemy == ent))
	{
		rope->enemy = NULL;
		rope->touch_debounce_time = level.time + 0.7f;
	}
}

/*
 * A player's move while he has hold of a rope: false if he has none, and
 * is moved as ever.
 */
qboolean
H2_RopeMove(edict_t *ent, usercmd_t *ucmd)
{
	edict_t *rope = H2_ROPE(ent);
	gclient_t *client = ent->client;
	vec3_t forward, right, at, was_at, was_velocity;
	float time = ucmd->msec * 0.001f, down, was_down;
	trace_t tr;
	int i;

	if (!rope)
	{
		return false;
	}

	if (!rope->inuse || (rope->enemy != ent) || (ent->health <= 0) || (ent->movetype != MOVETYPE_WALK) ||
		(ent->s.modelindex != 255))
	{
		H2_LeaveRope(ent);
		return false;
	}

	/* (his view is his own) */
	for (i = 0; i < 3; i++)
	{
		client->resp.cmd_angles[i] = SHORT2ANGLE(ucmd->angles[i]);
		client->v_angle[i] = SHORT2ANGLE((short)(ucmd->angles[i] + client->ps.pmove.delta_angles[i]));
	}

	client->v_angle[PITCH] = (client->v_angle[PITCH] > 89) ? 89 :
		((client->v_angle[PITCH] < -89) ? -89 : client->v_angle[PITCH]);
	VectorCopy(client->v_angle, client->ps.viewangles);
	VectorSet(at, 0, client->v_angle[YAW], 0);
	AngleVectors(at, forward, right, NULL);

	client->ps.pmove.pm_type = PM_NORMAL;
	client->ps.pmove.pm_flags |= PMF_NO_PREDICTION;
	client->ps.pmove.pm_flags &= ~(PMF_DUCKED | PMF_ON_GROUND);
	ent->viewheight = 22;

	/* a leap, or he lets go: "use" has to have been let go of since */
	if (!(ucmd->buttons & BUTTON_USE))
	{
		ent->count = 1;
	}

	if ((ucmd->upmove >= 10) || (ucmd->upmove <= -10) || ((ucmd->buttons & BUTTON_USE) && ent->count))
	{
		VectorSet(ent->velocity, rope->velocity[0], rope->velocity[1], 0);

		if (ucmd->upmove >= 10)
		{
			VectorMA(ent->velocity, 200, forward, ent->velocity);
			ent->velocity[2] = 250;
			client->ps.pmove.pm_flags |= PMF_JUMP_HELD;
			gi.sound(ent, CHAN_VOICE, gi.soundindex("*jump1.wav"), 1, ATTN_NORM, 0);
		}

		ent->count = 0;
		H2_LeaveRope(ent);
		return false;
	}

	VectorCopy(rope->pos1, was_at);
	VectorCopy(rope->velocity, was_velocity);
	was_down = down = rope->speed;

	if (ucmd->forwardmove > 10)
	{
		down -= ROPE_UP * time;
	}
	else if (ucmd->forwardmove < -10)
	{
		down += ROPE_DOWN * time;
	}

	down = (down < ROPE_TOP) ? ROPE_TOP : ((down > rope->accel) ? rope->accel : down);
	rope->pos1[0] *= down / was_down;
	rope->pos1[1] *= down / was_down;
	rope->speed = down;

	if ((ucmd->sidemove > 10) || (ucmd->sidemove < -10))
	{
		VectorScale(right, (ucmd->sidemove > 0) ? ROPE_PUSH : -ROPE_PUSH, right);
	}
	else
	{
		VectorClear(right);
	}

	H2_RopeSwing(rope, time, right[0], right[1]);
	H2_RopePlace(rope, at);

	/* what is in the way throws him back */
	tr = gi.trace(ent->s.origin, ent->mins, ent->maxs, at, ent, MASK_PLAYERSOLID);

	if ((tr.fraction < 1) || tr.startsolid)
	{
		VectorScale(was_velocity, -0.5f, rope->velocity);
		VectorCopy(was_at, rope->pos1);
		rope->speed = was_down;

		/* (he only climbs, then, if he can) */
		H2_RopePlace(rope, at);
		tr = gi.trace(ent->s.origin, ent->mins, ent->maxs, at, ent, MASK_PLAYERSOLID);
	}

	if (!tr.startsolid)
	{
		VectorCopy(tr.endpos, ent->s.origin);
	}

	/* (each hand over the other) */
	if (((int)(was_down / 24) != (int)(rope->speed / 24)))
	{
		gi.sound(ent, CHAN_BODY, gi.soundindex((((int)(rope->speed / 24)) & 1) ?
				"player/ropeclimb1.wav" : "player/ropeclimb2.wav"), 0.75f, ATTN_NORM, 0);
	}

	VectorSet(ent->velocity, rope->velocity[0], rope->velocity[1], 0);
	ent->groundentity = NULL;
	H2_RopeState(rope);

	for (i = 0; i < 3; i++)
	{
		client->ps.pmove.origin[i] = (short)(ent->s.origin[i] * 8);
		client->ps.pmove.velocity[i] = 0;
	}

	client->old_pmove = client->ps.pmove;
	gi.linkentity(ent);
	G_TouchTriggers(ent);

	client->oldbuttons = client->buttons;
	client->buttons = ucmd->buttons & ~BUTTON_ATTACK;
	client->latched_buttons = 0;
	ent->light_level = ucmd->lightlevel;
	return true;
}

/* The pose he hangs or climbs in: false if he is on no rope. Lclimb and
 * Rclimb are four frames each. */
qboolean
H2_RopeFrame(edict_t *ent)
{
	static const short climb[8] = { 647, 648, 649, 650, 926, 927, 928, 929 };
	edict_t *rope = H2_ROPE(ent);

	if (!rope)
	{
		return false;
	}

	ent->s.frame = climb[((int)(rope->speed / 6)) & 7];
	return true;
}

/* VINE (1), CHAIN (2), TENDRIL (4), and one that a chicken hangs from (8) */
void
H2_obj_rope(edict_t *ent)
{
	edict_t *reach, *bird;
	vec3_t mins, maxs;
	float length;

	if (!ent->model)
	{
		G_FreeEdict(ent);
		return;
	}

	/* its reach is another entity, the rope itself being what is seen */
	gi.setmodel(ent, ent->model);
	VectorCopy(ent->mins, mins);
	VectorCopy(ent->maxs, maxs);
	length = maxs[2] - mins[2];

	if (length < 2 * ROPE_TOP)
	{
		G_FreeEdict(ent);
		return;
	}

	ent->s.origin[0] += (mins[0] + maxs[0]) / 2;
	ent->s.origin[1] += (mins[1] + maxs[1]) / 2;
	ent->s.origin[2] += maxs[2];
	ent->movetype = MOVETYPE_NONE;
	ent->solid = SOLID_NOT;
	VectorSet(ent->mins, -32, -32, -length);
	VectorSet(ent->maxs, 32, 32, 0);
	ent->s.modelindex = H2FX_MODEL;
	ent->s.renderfx = (((ent->spawnflags & 1) ? H2FX_VINE : (ent->spawnflags & 2) ? H2FX_CHAIN :
			(ent->spawnflags & 4) ? H2FX_TENDRIL : H2FX_ROPE) << RF_H2FX_SHIFT);
	ent->s.frame = (length > 2047) ? 2047 : (int)length;
	ent->accel = length;
	ent->speed = length;
	/* (it hangs a little aside, and so is never quite still) */
	ent->pos1[0] = 3;
	H2_RopeState(ent);
	ent->think = H2_RopeThink;
	ent->nextthink = level.time + FRAMETIME;
	gi.linkentity(ent);

	if (ent->spawnflags & ROPE_CHICKEN)
	{
		bird = G_Spawn();
		bird->classname = "hanging_chicken";
		VectorCopy(ent->s.origin, bird->s.origin);
		bird->s.origin[2] -= length;
		bird->s.angles[PITCH] = 180;
		bird->s.modelindex = gi.modelindex("models/monsters/chicken2/tris.fm");
		gi.linkentity(bird);
		return;
	}

	gi.soundindex("player/ropegrab.wav");
	gi.soundindex("player/ropeclimb1.wav");
	gi.soundindex("player/ropeclimb2.wav");

	reach = G_Spawn();
	reach->classname = "rope_reach";
	reach->owner = ent;
	VectorCopy(ent->s.origin, reach->s.origin);
	reach->movetype = MOVETYPE_NONE;
	reach->solid = SOLID_TRIGGER;
	reach->svflags |= SVF_NOCLIENT;
	VectorSet(reach->mins, -56, -56, -length - 24);
	VectorSet(reach->maxs, 56, 56, 0);
	reach->touch = H2_RopeTouch;
	gi.linkentity(reach);
}
