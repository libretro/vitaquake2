/* Whether a frame's motion vectors lead to the frame before: shared by
 * the hosts that run an upscaler. */
#ifndef RHITEST_MOTION_CHECK_H
#define RHITEST_MOTION_CHECK_H

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include "scene.h"

static float half_to_float(unsigned short h)
{
   int e = (h >> 10) & 31, m = h & 1023;
   float v;
   if (e == 0)
      v = (float)ldexp((double)m, -24);
   else if (e == 31)
      v = 65504.0f;
   else
      v = (float)ldexp((double)(m + 1024), e - 25);
   return (h & 0x8000) ? -v : v;
}

/* @motion: RG16F as stored; @scale_x, @scale_y: what the core said takes
 * it to pixels. Every pixel with motion of its own, carried back along
 * it, should land on its colour in the frame before. Returns 0 when the
 * vectors hold. */
static int motion_check(const char *who, const unsigned char *picture, const unsigned char *before,
      const unsigned short *motion, float scale_x, float scale_y)
{
   double with = 0.0, without = 0.0, moved = 0.0;
   unsigned n = 0, x, y;
   for (y = 1; y + 1 < SCENE_HEIGHT; y++)
      for (x = 1; x + 1 < SCENE_WIDTH; x++)
      {
         const unsigned short *m = &motion[(y * SCENE_WIDTH + x) * 2];
         float mx = half_to_float(m[0]) * scale_x;
         float my = half_to_float(m[1]) * scale_y;
         float sx = (float)x + mx, sy = (float)y + my, fx, fy, e_with = 0.0f, e_without = 0.0f;
         int px = (int)floor(sx), py = (int)floor(sy), c;
         /* (not at an edge between two things moving apart) */
         if (m[0] != m[-2] && fabs(half_to_float(m[-2]) * scale_x - mx) > 0.5f)
            continue;
         if (m[1] != m[-SCENE_WIDTH * 2 + 1] && fabs(half_to_float(m[-SCENE_WIDTH * 2 + 1]) * scale_y - my) > 0.5f)
            continue;
         if ((mx == 0.0f && my == 0.0f) || px < 0 || py < 0 || px + 1 >= SCENE_WIDTH || py + 1 >= SCENE_HEIGHT)
            continue;
         fx = sx - (float)px;
         fy = sy - (float)py;
         for (c = 0; c < 3; c++)
         {
            int now = picture[(y * SCENE_WIDTH + x) * 4 + c];
            const unsigned char *q = &before[(py * SCENE_WIDTH + px) * 4 + c];
            float was = (q[0] * (1 - fx) + q[4] * fx) * (1 - fy)
               + (q[SCENE_WIDTH * 4] * (1 - fx) + q[SCENE_WIDTH * 4 + 4] * fx) * fy;
            e_with += (float)fabs((float)now - was);
            e_without += (float)abs(now - before[(y * SCENE_WIDTH + x) * 4 + c]);
         }
         /* (a texel's edge lands a pixel apart under the jitter: counted
          * are the pixels that agree) */
         with += e_with < 36.0f;
         without += e_without < 36.0f;
         moved += sqrt(mx * mx + my * my);
         n++;
      }
   printf("motion: %u pixels moved %.2f on average; %.1f%% are the frame before's carried along it, %.1f%% in place\n",
         n, n ? moved / n : 0.0, n ? with * 100.0 / n : 0.0, n ? without * 100.0 / n : 0.0);
   if (n < 2000 || with < 0.85 * n || with - without < 0.10 * n)
   {
      fprintf(stderr, "%s: the motion vectors do not lead to the frame before\n", who);
      return 1;
   }
   return 0;
}

#ifdef MOTION_POSES
/* The same of a core's picture in which nothing moves but the models
 * between their poses: the pixels that say they moved by half a pixel or
 * more are nearer to what is at the other end than to what was there
 * before. @jitter_x, @jitter_y: how much further on in its pixels the frame
 * before was drawn. */
static int motion_check_poses(const char *who, const unsigned char *picture, const unsigned char *before,
      const unsigned short *motion, float scale_x, float scale_y, float jitter_x, float jitter_y,
      unsigned width, unsigned height)
{
   double off[2] = { 0.0, 0.0 };
   unsigned n = 0, x, y;
   for (y = 0; y < height; y++)
      for (x = 0; x < width; x++)
      {
         const unsigned short *m = &motion[(y * width + x) * 2];
         float mx = half_to_float(m[0]) * scale_x, my = half_to_float(m[1]) * scale_y;
         int along, c;
         if (mx * mx + my * my < 0.25f || x < 8 || y < 8 || x + 8 >= width || y + 8 >= height || fabs(mx) > 6.0f || fabs(my) > 6.0f)
            continue;
         n++;
         for (along = 0; along < 2; along++)
         {
            float sx = (float)x + jitter_x + (along ? mx : 0.0f), sy = (float)y + jitter_y + (along ? my : 0.0f);
            int px = (int)floor(sx), py = (int)floor(sy);
            float fx = sx - (float)px, fy = sy - (float)py;
            for (c = 0; c < 3; c++)
            {
               const unsigned char *q = &before[((unsigned)py * width + (unsigned)px) * 4 + c];
               float was = (q[0] * (1 - fx) + q[4] * fx) * (1 - fy) + (q[width * 4] * (1 - fx) + q[width * 4 + 4] * fx) * fy;
               off[along] += fabs(picture[(y * width + x) * 4 + c] - was);
            }
         }
      }
   printf("motion: %u pixels of models moved between their poses; %.2f off along it, %.2f in place\n", n,
         n ? off[1] / n / 3.0 : 0.0, n ? off[0] / n / 3.0 : 0.0);
   if (n < 10000 || off[1] > 0.75 * off[0])
   {
      fprintf(stderr, "%s: the models' motion is not that of their poses\n", who);
      return 1;
   }
   return 0;
}
#endif

#endif
