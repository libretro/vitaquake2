/* A scene drawn through the qgl table the way ref_gl draws: the same calls
 * whichever renderer is behind the table, so the pictures can be compared. */
#ifndef RHITEST_SCENE_H
#define RHITEST_SCENE_H

#define SCENE_WIDTH 320
#define SCENE_HEIGHT 240

/* Defines the textures (once per context) */
void scene_load(void);
/* One frame; @step moves the camera and one object, for motion vectors */
void scene_draw(int step);

/* A frame's worth of nothing but a texture upload, as a level loading
 * behind its plaque makes: the picture handed over before has to stand */
void scene_touch(void);

/* After scene_draw, in the same frame: a texture changed between things
 * drawn with it, as a light moving over walls changes their lightmap.
 * SCENE_ORDER squares of 32 pixels in a row from (8, 180), 40 apart: the
 * top left quarter of each is the colour the texture's first texel was
 * given just before it (scene_order_colors), the rest white. A renderer
 * that puts a frame's uploads before its draws has them all the last. */
#define SCENE_ORDER 3
extern const unsigned char scene_order_colors[SCENE_ORDER][4];
void scene_order(void);

/* How the camera moves a step, in pixels, for what stands still far away */
#define SCENE_STEP_YAW 2.0f

#endif
