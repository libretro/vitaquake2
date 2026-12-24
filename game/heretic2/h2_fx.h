/*
 * Heretic II's effects, for the game that has them (h2_effects.c) and the
 * client that draws them (client/cl_h2fx.c).
 *
 * Which one an entity has is a number in the top of its renderfx: a level
 * has no more than 255 models, and the largest use nearly all of them. An
 * entity that is nothing but an effect has the level's own model, which
 * is no other entity's. How large, how fast and which way the effect is
 * goes in the entity's frame, skin and angles.
 */

#ifndef H2_FX_H
#define H2_FX_H

#define RF_H2FX_SHIFT 24
#define RF_H2FX 0x1f000000
#define H2FX_MODEL 1

typedef enum
{
	H2FX_NONE,
	H2FX_FIRE,			/* frame: how large, in 16ths; skin 1: with a light */
	H2FX_TORCH,			/* (from here on what a thing has about it) */
	H2FX_FLOORTORCH,
	H2FX_GLOW,
	H2FX_GLOWUNDER,
	H2FX_GLOWLOW,
	H2FX_GLOWBLUE,
	H2FX_GLOWGEM,
	H2FX_LIGHT,			/* (...and a player, while a shrine's lasts) */
	H2FX_DRIP,			/* frame: how far; skin: drops a minute, 256 yellow */
	H2FX_FOUNTAIN,		/* frame: how far; skin: how fast, 10 bits an axis */
	H2FX_WATERFALL,		/* frame: a quarter of its width and depth, 7 bits each */
	H2FX_MIST,			/* frame: how large, in 16ths */
	H2FX_BUBBLES,		/* frame: bubbles a minute; skin: how far up */
	H2FX_SMOKE,			/* frame: how far, and (8 bits up) how large in 8ths;
						 * skin: how fast, and (12 bits up) 10ths of a second between puffs */
	H2FX_JET,			/* frame: fed no more; skin: how fast */
	H2FX_STEAM,
	H2FX_DUST,			/* frame: how much; skin: 8ths of its size, 8 bits an axis */
	H2FX_SPARKS,
	H2FX_PORTAL,		/* skin: blue, red, green */
	H2FX_SUN,
	H2FX_ROPE,			/* frame: how long; skin: how far aside it is held, by two axes
						 * (halves, from 512) and how far down (halves), 10 bits each */
	H2FX_VINE,
	H2FX_CHAIN,
	H2FX_TENDRIL,
	H2FX_SOUND,			/* frame: how loud, to 255; skin: 64ths of its attenuation */
	H2FX_COUNT
} h2fx_t;

#endif
