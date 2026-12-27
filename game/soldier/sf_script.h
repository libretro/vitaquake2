/*
 * This file is part of vitaQuakeII and is distributed under the terms of
 * the GNU General Public License, version 2 or later (see LICENSE).
 */

/* What Soldier of Fortune's scripts have the people do. */

#ifndef SF_SCRIPT_H
#define SF_SCRIPT_H

/* (kinds of what is asked of somebody) */
enum { ACT_PLAY, ACT_GO, ACT_ATTACK, ACT_JUMP, ACT_FALL, ACT_REACT, ACT_DROP, ACT_STAND = 8 };

typedef struct
{
	int id, kind, speed;
	const char *move;
} sf_act_t;

/* (of an order: "to" is a place and not a way; its target is to die of it) */
#define ORDER_THERE 1
#define ORDER_KILLS 2

/* One thing somebody is to do, after those with a lower number. */
typedef struct
{
	int entity;			/* 0: none */
	int number, act;	/* the act is an index of sf_acts */
	int times;
	float seconds;		/* less than 0: as long as it takes */
	float until;
	int begun;
	int goes, absolute;	/* (ORDER_THERE, ORDER_KILLS) */
	vec3_t to, from;
	int target;
	int script, var;	/* who hears of its end */
} sf_order_t;

extern const sf_act_t sf_acts[];

/* the first of what somebody is to do, or NULL */
sf_order_t *SF_Orders(const edict_t *ent);
void SF_OrderDone(sf_order_t *order);
void SF_OrdersEnd(const edict_t *ent);
/* he does none of it any more */
void SF_Forget(const edict_t *ent);

/* What a helicopter, a tank or a snowcat is told, and what it is at. */
enum { RIDE_NONE, RIDE_HELICOPTER, RIDE_TANK, RIDE_SNOWCAT };

#define RIDES 8
#define RIDE_TOLD 16
#define RIDE_POINTS 20

typedef struct
{
	int id, target;
	float number;
	vec3_t to;
	int script, var;	/* who hears of its end */
} sf_told_t;

typedef struct
{
	int entity;			/* 0: none */
	int kind, turret, flags;
	sf_told_t told[RIDE_TOLD];
	int numtold, begun, phase, mode;
	vec3_t from, to, then, home, at, was;
	float speed, spin, yaw;
	float until, attack, fight, burst, next_rocket;
	int rockets, exact;
	vec3_t points[RIDE_POINTS];
	int numpoints;
} sf_ride_t;

/* where helicopters may fly, if a script said so */
typedef struct
{
	vec3_t least, most;
	int least_set, most_set;
} sf_flight_t;

sf_flight_t *SF_Flight(void);
/* how far about a point of its there is as good as there (nothing: it is) */
float *SF_RideZone(const sf_ride_t *ride, int point);

sf_ride_t *SF_Ride(const edict_t *ent);
sf_ride_t *SF_RideAt(int i);		/* NULL: there are no more */
sf_ride_t *SF_NewRide(edict_t *ent);
void SF_RideForget(sf_ride_t *ride);
void SF_ToldDone(const sf_told_t *told);
qboolean SF_TellVehicle(edict_t *ent, const sf_told_t *told);
void SF_FollowVehicles(void);

/* a scene is played: those who are not in it wait */
qboolean SF_InScene(void);

#endif
