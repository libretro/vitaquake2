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

/* How the camera moves a step, in pixels, for what stands still far away */
#define SCENE_STEP_YAW 2.0f

#endif
