/* The software renderer's polygons (ref_soft/r_poly.c) by themselves: a
 * sprite about the viewer's very eye, at the coordinates a level has, a
 * great many times over. What is clipped to the view and then projected
 * must be in the view: its rows and columns are indices. */
#include "../../ref_soft/r_poly.c"
#include <stdio.h>
#include <stdlib.h>

#define WIDTH 320
#define HEIGHT 240
#define GUARD 16

/* (what the rest of the renderer has for it) */
viddef_t vid;
oldrefdef_t r_refdef;
refdef_t r_refsoft_newrefdef;
refimport_t ri;
model_t *refsoft_currentmodel, *r_refsoft_worldmodel;
clipplane_t view_clipplanes[4];
vec3_t r_refsoft_origin, modelorg;
float xcenter, ycenter, xscale, yscale, xscaleinv, yscaleinv;
float d_sdivzstepu, d_tdivzstepu, d_zistepu, d_sdivzstepv, d_tdivzstepv, d_zistepv;
float d_sdivzorigin, d_tdivzorigin, d_ziorigin;
fixed16_t sadjust, tadjust, bbextents, bbextentt;
int cachewidth, d_scantable[MAXHEIGHT], *sintable, *r_turb_turb;
pixel_t *cacheblock, *d_viewbuffer;
short *d_pzbuffer;
unsigned int d_zwidth;
byte palmap2[64][64][64];
cvar_t *sw_stipplealpha;
unsigned short *sw_sky_overlay;
vec3_t vec3_origin;
unsigned d_refsoft_8to24table[256];
const byte r_spread[4][4];
int r_look;

static vec3_t axis[3];	/* right, up, forward */
static byte picture[(HEIGHT + 2 * GUARD) * WIDTH], sprite[64 * 64];
static short depth[(HEIGHT + 2 * GUARD) * WIDTH];

void TransformVector(vec3_t in, vec3_t out)
{
   out[0] = DotProduct(in, axis[0]);
   out[1] = DotProduct(in, axis[1]);
   out[2] = DotProduct(in, axis[2]);
}

void CrossProduct(vec3_t a, vec3_t b, vec3_t out)
{
   out[0] = a[1] * b[2] - a[2] * b[1];
   out[1] = a[2] * b[0] - a[0] * b[2];
   out[2] = a[0] * b[1] - a[1] * b[0];
}

void VectorScale(const vec3_t in, vec_t scale, vec3_t out)
{
   out[0] = in[0] * scale;
   out[1] = in[1] * scale;
   out[2] = in[2] * scale;
}

vec_t VectorNormalize(vec3_t v)
{
   float length = (float)sqrt(DotProduct(v, v));

   if (length)
      VectorScale(v, 1 / length, v);
   return length;
}

int D_FitMipLevel(msurface_t *surface, int miplevel)
{
   return miplevel;
}

void AngleVectors(vec3_t angles, vec3_t forward, vec3_t right, vec3_t up)
{
}

surfcache_t *D_CacheSurface(msurface_t *surface, int miplevel)
{
   (void)surface;
   (void)miplevel;
   return NULL;
}

byte *SWR_LitWater(const msurface_t *surf, byte *pixels, int count)
{
   (void)surf;
   (void)count;
   return pixels;
}

void SWR_MixPixel(pixel_t *dest, unsigned short *over, int r, int g, int b, int a, int spill)
{
}

static unsigned seed = 2463534242u;
static float chance(void)
{
   seed ^= seed << 13;
   seed ^= seed >> 17;
   seed ^= seed << 5;
   return (seed & 0xffffff) / (float)0xffffff;
}

int main(void)
{
   int i, k, drawn = 0, outside = 0;

   xcenter = WIDTH / 2 - 0.5f;
   ycenter = HEIGHT / 2 - 0.5f;
   xscale = yscale = WIDTH / 2;
   xscaleinv = yscaleinv = 1 / xscale;
   r_refdef.vrectright = WIDTH;
   r_refdef.vrectbottom = HEIGHT;
   r_refdef.fvrectx_adj = r_refdef.fvrecty_adj = -0.5f;
   r_refdef.fvrectright_adj = WIDTH - 0.5f;
   r_refdef.fvrectbottom_adj = HEIGHT - 0.5f;
   d_viewbuffer = picture + GUARD * WIDTH;
   d_pzbuffer = depth + GUARD * WIDTH;
   d_zwidth = WIDTH;
   for (i = 0; i < MAXHEIGHT; i++)
      d_scantable[i] = i * WIDTH;
   memset(sprite, 7, sizeof(sprite));

   for (i = 0; i < 6000; i++)
   {
      float yaw = chance() * 6.2831853f, pitch = (chance() - 0.5f) * 3;
      float away = 0.002f + chance() * 0.1f;
      vec3_t center;

      axis[2][0] = (float)(cos(pitch) * cos(yaw));
      axis[2][1] = (float)(cos(pitch) * sin(yaw));
      axis[2][2] = (float)-sin(pitch);
      axis[0][0] = (float)sin(yaw);
      axis[0][1] = (float)-cos(yaw);
      axis[0][2] = 0;
      CrossProduct(axis[0], axis[2], axis[1]);

      for (k = 0; k < 3; k++)
      {
         r_refsoft_origin[k] = (chance() - 0.5f) * 6000;
         center[k] = r_refsoft_origin[k] + axis[2][k] * away;
      }
      for (k = 0; k < 4; k++)
      {
         float *side = axis[k >> 1], half = (k >> 1) ? HEIGHT / 2.0f : WIDTH / 2.0f;
         float sign = (k & 1) ? -1.0f : 1.0f;
         vec3_t normal;
         int c;

         for (c = 0; c < 3; c++)
            normal[c] = sign * side[c] * xscale + axis[2][c] * half;
         VectorNormalize(normal);
         VectorCopy(normal, view_clipplanes[k].normal);
         view_clipplanes[k].dist = DotProduct(r_refsoft_origin, normal);
      }

      r_polydesc.nump = 4;
      r_polydesc.pixels = sprite;
      r_polydesc.pixel_width = r_polydesc.pixel_height = 64;
      r_polydesc.dist = 0;
      r_polydesc.s_offset = r_polydesc.t_offset = 32;
      VectorCopy(axis[0], r_polydesc.vright);
      VectorScale(axis[1], -1, r_polydesc.vup);
      VectorCopy(axis[2], r_polydesc.vpn);
      VectorSubtract(r_refsoft_origin, center, modelorg);
      VectorCopy(modelorg, r_polydesc.viewer_position);
      for (k = 0; k < 4; k++)
      {
         float x = (k == 1 || k == 2) ? 32.0f : -32.0f, y = (k < 2) ? 32.0f : -32.0f;
         int c;

         for (c = 0; c < 3; c++)
            r_clip_verts[0][k][c] = center[c] + axis[0][c] * x + axis[1][c] * y;
         r_clip_verts[0][k][3] = x + 32;
         r_clip_verts[0][k][4] = 32 - y;
      }
      r_polydesc.pverts = NULL;
      R_ClipAndDrawPoly(1.0f, false, true);
      if (!r_polydesc.pverts)
         continue;

      drawn++;
      for (k = 0; k < r_polydesc.nump; k++)
         if (r_polydesc.pverts[k].u < r_refdef.fvrectx_adj || r_polydesc.pverts[k].u > r_refdef.fvrectright_adj
            || r_polydesc.pverts[k].v < r_refdef.fvrecty_adj || r_polydesc.pverts[k].v > r_refdef.fvrectbottom_adj)
         {
            outside++;
            break;
         }
   }

   for (i = 0; i < GUARD * WIDTH; i++)
      if (picture[i] || picture[(HEIGHT + GUARD) * WIDTH + i])
         break;
   if (i < GUARD * WIDTH || outside || drawn < 3000)
   {
      printf("FAIL software: polygons at the eye stay in the view: %d of %d were outside it%s\n", outside, drawn,
         i < GUARD * WIDTH ? ", and drew there" : "");
      return 1;
   }
   printf("ok   software: polygons at the eye stay in the view\n");
   return 0;
}
