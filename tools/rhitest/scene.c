#include <math.h>
#include <string.h>

#ifdef SCENE_REAL_GL
#include <GL/gl.h>
#else
#include "../../ref_gl/rhi/rhi_gl.h"
#endif
#include "../../ref_gl/qgl_table.h"
#include "scene.h"

#ifdef SCENE_REAL_GL
#ifndef GL_CLAMP_TO_EDGE
#define GL_CLAMP_TO_EDGE 0x812F
#endif
#endif

#define TEX_CHECKER 1153
#define TEX_ALPHA 1154
#define TEX_LIGHTMAP 1024
#define TEX_MIPPED 1155
#define TEX_ORDER 1156

static float verts[64 * 3];
static float coords[64 * 2];
static float colors[64 * 4];

static void draw(GLenum prim, int count)
{
   static unsigned short indices[64];
   int i;
   for (i = 0; i < 64; i++)
      indices[i] = (unsigned short)i;
   qglDrawElements(prim, count, GL_UNSIGNED_SHORT, indices);
}

static void quad(float x0, float y0, float x1, float y1, float z)
{
   verts[0] = x0; verts[1] = y0; verts[2] = z;
   verts[3] = x1; verts[4] = y0; verts[5] = z;
   verts[6] = x1; verts[7] = y1; verts[8] = z;
   verts[9] = x0; verts[10] = y1; verts[11] = z;
   coords[0] = 0; coords[1] = 0;
   coords[2] = 1; coords[3] = 0;
   coords[4] = 1; coords[5] = 1;
   coords[6] = 0; coords[7] = 1;
   qglVertexPointer(3, GL_FLOAT, 0, verts);
   qglTexCoordPointer(2, GL_FLOAT, 0, coords);
   draw(GL_TRIANGLE_FAN, 4);
}

static void texture(unsigned id, int size, const unsigned char *rgba, int mip, GLint filter)
{
   qglBindTexture(GL_TEXTURE_2D, id);
   qglTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, size, size, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
   if (mip)
   {
      qglGenerateMipmap(GL_TEXTURE_2D);
      qglTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_NEAREST);
   }
   else
      qglTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter);
   qglTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter);
}

void scene_load(void)
{
   static unsigned char checker[8 * 8 * 4], alpha[8 * 8 * 4], light[16 * 16 * 4], mipped[32 * 32 * 4];
   int x, y;
   for (y = 0; y < 8; y++)
      for (x = 0; x < 8; x++)
      {
         unsigned char *p = &checker[(y * 8 + x) * 4];
         int on = (x ^ y) & 1;
         p[0] = on ? 255 : 40; p[1] = on ? 220 : 40; p[2] = on ? 40 : 200; p[3] = 255;
         p = &alpha[(y * 8 + x) * 4];
         p[0] = 255; p[1] = 255; p[2] = 255; p[3] = (x >= 2 && x < 6 && y >= 2 && y < 6) ? 255 : 0;
      }
   for (y = 0; y < 16; y++)
      for (x = 0; x < 16; x++)
      {
         unsigned char *p = &light[(y * 16 + x) * 4];
         p[0] = (unsigned char)(x * 16); p[1] = (unsigned char)(y * 16); p[2] = 128; p[3] = 255;
      }
   for (y = 0; y < 32; y++)
      for (x = 0; x < 32; x++)
      {
         unsigned char *p = &mipped[(y * 32 + x) * 4];
         p[0] = (x & 16) ? 250 : 20; p[1] = (y & 16) ? 250 : 20; p[2] = 90; p[3] = 255;
      }
   texture(TEX_CHECKER, 8, checker, 0, GL_NEAREST);
   texture(TEX_ALPHA, 8, alpha, 0, GL_NEAREST);
   texture(TEX_LIGHTMAP, 16, light, 0, GL_LINEAR);
   texture(TEX_MIPPED, 32, mipped, 1, GL_LINEAR);
}

static void frustum(void)
{
   /* MYgluPerspective(fov 90, 4:3, 4, 4096) */
   double ymax = 4.0 * tan(73.74 * 3.14159265358979 / 360.0), xmax = ymax * 4.0 / 3.0;
   qglMatrixMode(GL_PROJECTION);
   qglLoadIdentity();
   qglFrustum(-xmax, xmax, -ymax, ymax, 4, 4096);
}

static void world(int step)
{
   float world_matrix[16];
   int i;
   qglViewport(0, 0, SCENE_WIDTH, SCENE_HEIGHT);
   frustum();
   qglCullFace(GL_FRONT);
   qglMatrixMode(GL_MODELVIEW);
   qglLoadIdentity();
   qglRotatef(-90, 1, 0, 0);
   qglRotatef(90, 0, 0, 1);
   qglRotatef(-(float)step * 1.5f, 0, 0, 1);
   qglTranslatef(0, 0, -8);
   qglGetFloatv(GL_MODELVIEW_MATRIX, world_matrix);
#ifndef SCENE_REAL_GL
   {
      extern void rhi_view(const float *modelview, int world);
      rhi_view(world_matrix, 1);
   }
#endif
   qglEnable(GL_CULL_FACE);
   qglDisable(GL_BLEND);
   qglDisable(GL_ALPHA_TEST);
   qglEnable(GL_DEPTH_TEST);
   qglDepthMask(1);
   qglEnable(GL_TEXTURE_2D);
   qglEnableClientState(GL_TEXTURE_COORD_ARRAY);
   qglTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);

   /* a floor reaching away, mipmapped; the winding Quake II's world has */
   qglBindTexture(GL_TEXTURE_2D, TEX_MIPPED);
   verts[0] = 16;   verts[1] = -96;  verts[2] = -24;
   verts[3] = 16;   verts[4] = 96;   verts[5] = -24;
   verts[6] = 1024; verts[7] = 96;   verts[8] = -24;
   verts[9] = 1024; verts[10] = -96; verts[11] = -24;
   coords[0] = 0; coords[1] = 0; coords[2] = 3; coords[3] = 0;
   coords[4] = 3; coords[5] = 16; coords[6] = 0; coords[7] = 16;
   qglVertexPointer(3, GL_FLOAT, 0, verts);
   qglTexCoordPointer(2, GL_FLOAT, 0, coords);
   draw(GL_TRIANGLE_FAN, 4);
   /* a ceiling wound the same way, so seen from behind: culled */
   verts[2] = verts[5] = verts[8] = verts[11] = 40;
   draw(GL_TRIANGLE_FAN, 4);

   /* a wall, then its lightmap over it */
   qglBindTexture(GL_TEXTURE_2D, TEX_CHECKER);
   verts[0] = 200; verts[1] = 120;  verts[2] = -24;
   verts[3] = 200; verts[4] = 120;  verts[5] = 72;
   verts[6] = 200; verts[7] = -40;  verts[8] = 72;
   verts[9] = 200; verts[10] = -40; verts[11] = -24;
   coords[0] = 0; coords[1] = 1; coords[2] = 0; coords[3] = 0;
   coords[4] = 2; coords[5] = 0; coords[6] = 2; coords[7] = 1;
   draw(GL_TRIANGLE_FAN, 4);
   qglDepthMask(0);
   qglEnable(GL_BLEND);
   qglBlendFunc(GL_ZERO, GL_SRC_COLOR);
   qglBindTexture(GL_TEXTURE_2D, TEX_LIGHTMAP);
   qglTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
   qglTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
   coords[0] = 0.1f; coords[1] = 0.9f; coords[2] = 0.1f; coords[3] = 0.1f;
   coords[4] = 0.9f; coords[5] = 0.1f; coords[6] = 0.9f; coords[7] = 0.9f;
   draw(GL_TRIANGLE_FAN, 4);
   /* a dynamic light: part of the lightmap changed in the middle of the
    * frame, and the wall's half lit again with it */
   {
      static unsigned char bright[4 * 4 * 4];
      memset(bright, 255, sizeof(bright));
      qglTexSubImage2D(GL_TEXTURE_2D, 0, 6, 6, 4, 4, GL_RGBA, GL_UNSIGNED_BYTE, bright);
   }
   qglBlendFunc(GL_ONE, GL_ONE);
   verts[0] = 199; verts[1] = 40;  verts[2] = 0;
   verts[3] = 199; verts[4] = 40;  verts[5] = 40;
   verts[6] = 199; verts[7] = 0;   verts[8] = 40;
   verts[9] = 199; verts[10] = 0;  verts[11] = 0;
   coords[0] = 0.40f; coords[1] = 0.60f; coords[2] = 0.40f; coords[3] = 0.40f;
   coords[4] = 0.60f; coords[5] = 0.40f; coords[6] = 0.60f; coords[7] = 0.60f;
   draw(GL_TRIANGLE_FAN, 4);
   qglDisable(GL_BLEND);
   qglBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
   qglDepthMask(1);

   /* an entity: moved and turned by its own matrix, a strip, shaded by
    * a colour array */
#ifndef SCENE_REAL_GL
   {
      extern void rhi_entity(int key);
      rhi_entity(7);
   }
#endif
   qglPushMatrix();
   qglTranslatef(120, -60 + (float)step * 3.0f, 0);
   qglRotatef(30, 0, 0, 1);
   qglDisable(GL_TEXTURE_2D);
   qglEnableClientState(GL_COLOR_ARRAY);
   for (i = 0; i < 6; i++)
   {
      verts[i * 3] = 0;
      verts[i * 3 + 1] = (float)(i / 2) * 16.0f - 16.0f;
      verts[i * 3 + 2] = (i & 1) ? 30.0f : -10.0f;
      colors[i * 4] = (i & 1) ? 1.0f : 0.2f;
      colors[i * 4 + 1] = (float)i / 5.0f;
      colors[i * 4 + 2] = 0.3f;
      colors[i * 4 + 3] = 1.0f;
   }
   qglVertexPointer(3, GL_FLOAT, 0, verts);
   qglColorPointer(4, GL_FLOAT, 0, colors);
   qglDisable(GL_CULL_FACE);
   draw(GL_TRIANGLE_STRIP, 6);
   qglEnable(GL_CULL_FACE);
   qglDisableClientState(GL_COLOR_ARRAY);
   qglEnable(GL_TEXTURE_2D);
   qglPopMatrix();
#ifndef SCENE_REAL_GL
   {
      extern void rhi_entity(int key);
      rhi_entity(0);
   }
#endif

   /* the view weapon's depth range: in front of everything */
   qglDepthRange(0, 0.3);
   qglBindTexture(GL_TEXTURE_2D, TEX_CHECKER);
   verts[0] = 300; verts[1] = -100; verts[2] = -60;
   verts[3] = 300; verts[4] = -100; verts[5] = -20;
   verts[6] = 300; verts[7] = -160; verts[8] = -20;
   coords[0] = 0; coords[1] = 0; coords[2] = 1; coords[3] = 0; coords[4] = 1; coords[5] = 1;
   draw(GL_TRIANGLES, 3);
   qglDepthRange(0, 1);

   /* translucent, over what is there; no depth written */
   qglDepthMask(0);
   qglEnable(GL_BLEND);
   qglDisable(GL_TEXTURE_2D);
   qglColor4f(0.1f, 0.9f, 0.2f, 0.5f);
   verts[0] = 100; verts[1] = 30;  verts[2] = -20;
   verts[3] = 100; verts[4] = 30;  verts[5] = 20;
   verts[6] = 100; verts[7] = -10; verts[8] = 20;
   verts[9] = 100; verts[10] = -10; verts[11] = -20;
   draw(GL_TRIANGLE_FAN, 4);

   /* a shadow, as gl_mesh.c draws one: blended triangles that overlap,
    * the stencil letting each pixel be darkened once */
   qglClearStencil(1);
   qglClear(GL_STENCIL_BUFFER_BIT);
   qglColor4f(0, 0, 0, 0.5f);
   qglEnable(GL_STENCIL_TEST);
   qglStencilFunc(GL_EQUAL, 1, 2);
   qglStencilOp(GL_KEEP, GL_KEEP, GL_INCR);
   for (i = 0; i < 2; i++)
   {
      float y = 90.0f - (float)i * 20.0f;
      verts[0] = 100; verts[1] = y;         verts[2] = -20 + (float)i * 10.0f;
      verts[3] = 100; verts[4] = y;         verts[5] = 20 + (float)i * 10.0f;
      verts[6] = 100; verts[7] = y - 40.0f; verts[8] = 20 + (float)i * 10.0f;
      verts[9] = 100; verts[10] = y - 40.0f; verts[11] = -20 + (float)i * 10.0f;
      draw(GL_TRIANGLE_FAN, 4);
   }
   qglDisable(GL_STENCIL_TEST);

   qglColor4f(1, 1, 1, 1);
   qglEnable(GL_TEXTURE_2D);
   qglDisable(GL_BLEND);
   qglDepthMask(1);
}

void scene_draw(int step)
{
   qglEnableClientState(GL_VERTEX_ARRAY);
   qglAlphaFunc(GL_GREATER, 0.666f);
   qglBindTexture(GL_TEXTURE_2D, TEX_CHECKER);
   qglDisable(GL_SCISSOR_TEST);
   qglClearColor(0.05f, 0.1f, 0.2f, 1);
   qglClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
   qglDepthFunc(GL_LEQUAL);
   qglDepthRange(0, 1);

   world(step);

   /* 2D, as the HUD and the menu are drawn */
#ifndef SCENE_REAL_GL
   {
      extern void rhi_view(const float *modelview, int world);
      static const float identity[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
      rhi_view(identity, 0);
   }
#endif
   qglViewport(0, 0, SCENE_WIDTH, SCENE_HEIGHT);
   qglMatrixMode(GL_PROJECTION);
   qglLoadIdentity();
   qglOrtho(0, SCENE_WIDTH, SCENE_HEIGHT, 0, -99999, 99999);
   qglMatrixMode(GL_MODELVIEW);
   qglLoadIdentity();
   qglDisable(GL_DEPTH_TEST);
   qglDisable(GL_CULL_FACE);
   qglDisable(GL_BLEND);
   qglEnable(GL_ALPHA_TEST);
   qglColor4f(1, 1, 1, 1);
   qglEnable(GL_TEXTURE_2D);
   qglEnableClientState(GL_TEXTURE_COORD_ARRAY);
   qglTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);

   /* a picture, a picture with holes, a tinted one, a flat fill */
   qglBindTexture(GL_TEXTURE_2D, TEX_CHECKER);
   quad(8, 8, 72, 56, 0);
   qglBindTexture(GL_TEXTURE_2D, TEX_ALPHA);
   quad(80, 8, 144, 56, 0);
   qglTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
   qglColor4f(1.0f, 0.5f, 0.25f, 1);
   qglBindTexture(GL_TEXTURE_2D, TEX_CHECKER);
   quad(152, 8, 216, 56, 0);
   qglTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
   qglDisable(GL_TEXTURE_2D);
   qglDisable(GL_ALPHA_TEST);
   qglEnable(GL_BLEND);
   qglColor4f(0.8f, 0.1f, 0.1f, 0.4f);
   quad(224, 8, 312, 56, 0);
   qglColor4f(1, 1, 1, 1);
   qglDisable(GL_BLEND);
   qglEnable(GL_TEXTURE_2D);

   /* part of the screen cleared, as for a view without a world */
   qglEnable(GL_SCISSOR_TEST);
   qglClearColor(0.3f, 0.3f, 0.3f, 1);
   qglScissor(240, 20, 60, 40);
   qglClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
   qglClearColor(1, 0, 0.5f, 0.5f);
   qglDisable(GL_SCISSOR_TEST);
}

const unsigned char scene_order_colors[SCENE_ORDER][4] =
{
   { 255, 0, 0, 255 }, { 0, 255, 0, 255 }, { 0, 0, 255, 255 }
};

void scene_order(void)
{
   static const unsigned char white[16] =
   {
      255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255
   };
   int i;
   qglBindTexture(GL_TEXTURE_2D, TEX_ORDER);
   qglTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 2, 2, 0, GL_RGBA, GL_UNSIGNED_BYTE, white);
   qglTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
   qglTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
   for (i = 0; i < SCENE_ORDER; i++)
   {
      qglTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, scene_order_colors[i]);
      quad(8.0f + 40.0f * (float)i, 180.0f, 40.0f + 40.0f * (float)i, 212.0f, 0);
   }
}

void scene_touch(void)
{
   static const unsigned char texel[4] = { 255, 0, 255, 255 };
   qglBindTexture(GL_TEXTURE_2D, TEX_LIGHTMAP);
   qglTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, texel);
}
