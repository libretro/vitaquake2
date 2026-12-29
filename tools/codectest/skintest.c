/* The software renderer's models (ref_soft/r_polyse.c) by themselves:
 * small triangles with all of a skin on them, a great many times over, and
 * no texel in the picture that is not the skin's: what is before it in
 * memory and behind it is of another colour. The second half of them is
 * drawn in 16 bits, by a light that is as strong as it can be, or none. */
#include "../../ref_soft/r_polyse.c"
#include <stdio.h>

#define WIDTH 320
#define HEIGHT 240
#define SKIN 64
#define GUARD 64		/* (rows of the other colour, before and behind) */

/* (what the rest of the renderer has for it) */
viddef_t vid;
affinetridesc_t r_affinetridesc;
refdef_t r_refsoft_newrefdef;
entity_t *refsoft_currententity;
int r_aliasblendcolor, r_screenwidth, ubasestep, errorterm, erroradjustup, erroradjustdown;
pixel_t *d_viewbuffer;
short *d_pzbuffer;
unsigned int d_zwidth;
byte palmap2[64][64][64];
unsigned short *sw_sky_overlay;
const byte r_spread[4][4];

static byte picture[WIDTH * HEIGHT], shades[256 * 64], blend[256 * 256];
static byte memory[(SKIN + 2 * GUARD) * SKIN];
static short depth[WIDTH * HEIGHT];
static unsigned colors[(SKIN + 2 * GUARD) * SKIN];
static unsigned short overlay[WIDTH * HEIGHT];
static entity_t entity;

static unsigned seed = 2463534242u;
static int below(int limit)
{
   seed ^= seed << 13;
   seed ^= seed >> 17;
   seed ^= seed << 5;
   return (int)((seed & 0xffffff) % (unsigned)limit);
}

int main(void)
{
   finalvert_t v[3];
   int i, k, drawn = 0, colored = 0, wrong = 0;

   memset(v, 0, sizeof(v));
   memset(memory, 9, sizeof(memory));
   memset(memory + GUARD * SKIN, 7, SKIN * SKIN);
   for (i = 0; i < (int)sizeof(shades); i++)
      shades[i] = (byte)i;
   /* (the skin is red, what is about it green) */
   for (i = 0; i < (SKIN + 2 * GUARD) * SKIN; i++)
   {
      byte is[4] = { 0, 0, 0, 255 };

      is[i < GUARD * SKIN || i >= (GUARD + SKIN) * SKIN] = 255;
      memcpy(&colors[i], is, 4);
   }
   r_affinetridesc.prgb = colors + GUARD * SKIN;
   sw_sky_overlay = overlay;
   vid.buffer = picture;
   vid.colormap = shades;
   vid.alphamap = blend;
   r_affinetridesc.pskin = memory + GUARD * SKIN;
   r_affinetridesc.skinwidth = r_affinetridesc.skinheight = SKIN;
   refsoft_currententity = &entity;
   r_screenwidth = WIDTH;
   d_zwidth = WIDTH;
   d_viewbuffer = picture;
   d_pzbuffer = depth;
   d_pdrawspans = R_PolysetDrawSpans8_Opaque;
   R_PolysetUpdateTables();

   for (i = 0; i < 200000; i++)
   {
      int u = 20 + below(WIDTH - 60), w = 20 + below(HEIGHT - 60), lit = 0;

      if (i == 100000)
         d_pdrawspans = (void (*)(spanpackage_t *))R_PolysetDrawSpansRGB;

      for (k = 0; k < 3; k++)
      {
         v[k].u = u + below(12);
         v[k].v = w + below(12);
         /* (its very edges, as often as not) */
         v[k].s = (below(2) ? below(SKIN) : below(2) * (SKIN - 1)) << 16;
         v[k].t = (below(2) ? below(SKIN) : below(2) * (SKIN - 1)) << 16;
         v[k].zi = 1 << 24;
         v[k].rgb[0] = v[k].rgb[1] = v[k].rgb[2] = below(2) * 65536;
         lit += v[k].rgb[0] != 0;
      }
      aliastriangleparms.a = &v[0];
      aliastriangleparms.b = &v[1];
      aliastriangleparms.c = &v[2];
      memset(depth + w * WIDTH, 0, 12 * sizeof(depth[0]) * WIDTH);
      R_DrawTriangle();
      for (k = 0; k < 12 * 12; k++)
      {
         byte *at = &picture[(w + k / 12) * WIDTH + u + k % 12];
         unsigned short *over = &overlay[at - picture];

         if (i >= 100000)
         {
            /* (as red as its light is, and nothing else) */
            colored += *over != 0;
            wrong += *over && (*at != SKY_SENTINEL_INDEX || (*over & 0x7ff) || !lit || (lit == 3 && *over != 0xf800));
            *over = 0;
            *at = 0;
            continue;
         }
         drawn += *at == 7;
         wrong += *at != 7 && *at != 0;
         *at = 0;
      }
   }
   if (wrong || !drawn || !colored)
   {
      printf("skin: %d and %d pixels drawn, %d of what is not the skin's\n", drawn, colored, wrong);
      return 1;
   }
   printf("skin: ok\n");
   return 0;
}
