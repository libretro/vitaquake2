/* The software renderer's vertices of a model (ref_soft/r_aliasverts.h):
 * four at a time they are what one at a time makes of them, bit for bit
 * with SSE2 and as near as rounding with NEON. "aliastest time" says how
 * long each takes. */
#include "../../ref_soft/r_local.h"
#include "../../ref_soft/r_aliasverts.h"
#include <stdio.h>
#include <math.h>
#include <time.h>

extern float r_avertexnormals[162][3];

#define VERTS 2048

static dtrivertx_t before[VERTS], after[VERTS];
static finalvert_t one[VERTS], four[VERTS];

static unsigned seed = 2463534242u;
static int below(int limit)
{
   seed ^= seed << 13;
   seed ^= seed >> 17;
   seed ^= seed << 5;
   return (int)((seed & 0xffffff) % (unsigned)limit);
}
static float between(float low, float high)
{
   return low + (high - low) * (float)below(1 << 20) / (float)(1 << 20);
}

static int near_to(float a, float b)
{
#if defined(ALIASVERTS_NEON)
   return fabs(a - b) <= 0.0005f * (1.0f + fabs(a));
#else
   return !memcmp(&a, &b, sizeof(a));
#endif
}

static int whole(int a, int b)
{
#if defined(ALIASVERTS_NEON)
   return abs(a - b) <= 1 + abs(a) / 1000;
#else
   return a == b;
#endif
}

int main(int argc, char **argv)
{
   int i, k, run, wrong = 0, clipped = 0, seen = 0;
   aliasverts_t av;

   av.normals = r_avertexnormals;
   for (run = 0; run < 3000; run++)
   {
      const int count = 1 + below(VERTS);

      for (i = 0; i < 3; i++)
      {
         const float backlerp = between(0, 1);
         for (k = 0; k < 3; k++)
            av.transform[i][k] = between(-1, 1);
         av.transform[i][3] = between(-200, 200);
         av.move[i] = between(-60, 0);
         av.back[i] = between(0.05f, 0.5f) * backlerp;
         av.front[i] = between(0.05f, 0.5f) * (1 - backlerp);
         av.light[i] = between(-1, 1);
      }
      av.shell = run & 1 ? 4.0f : 0.0f;
      av.shade = between(0, 60 * 256);
      av.ambient = below(63 * 256);
      av.zclip = 4;
      av.ziscale = (float)0x8000 * (float)0x10000;
      av.xscale = between(80, 900);
      av.yscale = between(80, 900);
      av.xcenter = between(80, 900);
      av.ycenter = between(80, 500);
      av.left = below(80);
      av.top = below(80);
      av.right = av.left + 200 + below(1000);
      av.bottom = av.top + 200 + below(600);
      for (i = 0; i < count; i++)
      {
         for (k = 0; k < 3; k++)
         {
            before[i].v[k] = (byte)below(256);
            after[i].v[k] = (byte)below(256);
         }
         before[i].lightnormalindex = after[i].lightnormalindex = (byte)below(162);
      }
      memset(one, 0, sizeof(one));
      memset(four, 0, sizeof(four));
      AliasVerts_Plain(&av, count, one, before, after);
      AliasVerts(&av, count, four, before, after);
      for (i = 0; i < VERTS; i++)
      {
         const finalvert_t *a = &one[i], *b = &four[i];
         int same = near_to(a->xyz[0], b->xyz[0]) && near_to(a->xyz[1], b->xyz[1])
            && near_to(a->xyz[2], b->xyz[2]) && whole(a->l, b->l);
         if (a->flags & ALIAS_Z_CLIP)
            clipped++;
         else
         {
            seen++;
            same = same && whole(a->u, b->u) && whole(a->v, b->v) && whole(a->zi, b->zi);
         }
#if !defined(ALIASVERTS_NEON)
         same = same && a->flags == b->flags;
#endif
         wrong += !same;
      }
   }
   if (argc > 1)
   {
      clock_t t0 = clock(), t1, t2;
      for (i = 0; i < 20000; i++)
         AliasVerts_Plain(&av, 1024, one, before, after);
      t1 = clock();
      for (i = 0; i < 20000; i++)
         AliasVerts(&av, 1024, four, before, after);
      t2 = clock();
      printf("one at a time %.1f ns a vertex, four at a time %.1f\n",
            (double)(t1 - t0) * 1e9 / CLOCKS_PER_SEC / (20000.0 * 1024), (double)(t2 - t1) * 1e9 / CLOCKS_PER_SEC / (20000.0 * 1024));
   }
   printf("aliastest: %d vertices, %d of them behind the view, %d wrong\n", seen + clipped, clipped, wrong);
   return wrong || !clipped || !seen;
}
