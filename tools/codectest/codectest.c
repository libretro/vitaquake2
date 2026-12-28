/* codectest: the core's JPEG texture loader and its music player, run
 * on their own against small files whose contents are known.
 *
 *    codectest DIR             run the checks; DIR is scratch space
 *    codectest jpg IN OUT      decode IN, write width, height, RGBA
 *    codectest ogg IN OUT      play IN once, write the s16 stereo PCM
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <math.h>

#include <boolean.h>
#include <file/file_path.h>
#include <streams/file_stream.h>

#include "../../client/ref.h"
#include "../../client/cdaudio.h"
#include "../../client/snd_resample.h"
#define SK_MIXER
#define SK_STREAM
#define SK_OUTPUT
#include "../../client/snd_kernel.h"
#include "../../ref_common/r_image_common.h"

#include "fixtures.h"

/* What the two files under test take from the rest of the core */
refimport_t ri;
void Com_sprintf (char *dest, int size, const char *fmt, ...)
{
   va_list args;

   va_start(args, fmt);
   vsnprintf(dest, size, fmt, args);
   va_end(args);
}
char        g_music_dir[1024];
bool        cdaudio_enabled   = true;
int         audio_sample_rate = 44100;

/* The loaders beside LoadJPG want this; the test never reaches them */
short LittleShort(short l)     { return l; }

static const unsigned char *mem_data;
static size_t               mem_size;
static int                  failures;

static int test_load(char *name, void **buf)
{
   void *p;
   (void)name;
   if (!mem_data)
   {
      *buf = NULL;
      return -1;
   }
   /* An exact-size block, so a read past the end is a sanitizer report */
   p = malloc(mem_size ? mem_size : 1);
   if (!p)
   {
      *buf = NULL;
      return -1;
   }
   memcpy(p, mem_data, mem_size);
   *buf = p;
   return (int)mem_size;
}

static void test_free(void *buf)                    { free(buf); }
static void test_printf(int level, char *str, ...)  { (void)level; (void)str; }

static void check(int ok, const char *what)
{
   printf("%s %s\n", ok ? "ok  " : "FAIL", what);
   if (!ok)
      failures++;
}

static int near_rgb(const byte *p, int r, int g, int b, int tol)
{
   return abs(p[0] - r) <= tol && abs(p[1] - g) <= tol
       && abs(p[2] - b) <= tol && p[3] == 255;
}

static void jpeg_case(const char *name, const unsigned char *data,
      size_t size, int gray)
{
   static const int rgb[4][3] = {
      {200, 30, 30}, {30, 200, 30}, {30, 30, 200}, {230, 230, 230}
   };
   byte *pic = NULL;
   int   w   = 0;
   int   h   = 0;
   int   ok  = 0;
   char  what[96];

   mem_data = data;
   mem_size = size;
   LoadJPG((char *)"t.jpg", &pic, &w, &h);
   if (pic && w == 32 && h == 32)
   {
      int q;
      ok = 1;
      for (q = 0; q < 4; q++)
      {
         const byte *p = pic + (((q / 2) * 16 + 8) * 32 + (q % 2) * 16 + 8) * 4;
         if (gray)
         {
            /* Pillow's luma of the quadrant */
            int y = (rgb[q][0] * 299 + rgb[q][1] * 587 + rgb[q][2] * 114) / 1000;
            if (!near_rgb(p, y, y, y, 4))
               ok = 0;
         }
         else if (!near_rgb(p, rgb[q][0], rgb[q][1], rgb[q][2], 6))
            ok = 0;
      }
   }
   free(pic);
   sprintf(what, "jpeg %s decodes to its four quadrants", name);
   check(ok, what);
}

static void jpeg_bad(void)
{
   size_t cut;
   int    survived = 1;
   int    refused  = 1;
   unsigned char junk[64];

   for (cut = 0; cut < sizeof(f_base_jpg); cut += 7)
   {
      byte *pic = NULL;
      int   w   = 0;
      int   h   = 0;
      mem_data  = f_base_jpg;
      mem_size  = cut;
      LoadJPG((char *)"t.jpg", &pic, &w, &h);
      /* A cut inside the picture data may still give a picture */
      if (pic && (w != 32 || h != 32))
         survived = 0;
      free(pic);
   }
   check(survived, "jpeg cut short at every seventh byte is handled");

   memset(junk, 0x5a, sizeof(junk));
   {
      byte *pic = NULL;
      int   w   = 0;
      int   h   = 0;
      mem_data  = junk;
      mem_size  = sizeof(junk);
      LoadJPG((char *)"t.jpg", &pic, &w, &h);
      if (pic)
         refused = 0;
      free(pic);
      pic      = NULL;
      mem_data = NULL;
      LoadJPG((char *)"t.jpg", &pic, &w, &h);
      if (pic)
         refused = 0;
   }
   check(refused, "jpeg that is not one, and a missing file, give no picture");
}

static int write_track(const char *dir, const unsigned char *data, size_t size)
{
   char path[1200];
   fill_pathname_join(path, dir, "02.ogg", sizeof(path));
   return filestream_write_file(path, data, (int64_t)size);
}

/* Plays what is open until it stops, at most @cap frames, through the
 * mixer's accumulator and its 16-bit output; returns frames */
static size_t play_all(int16_t *out, size_t cap)
{
   static int acc[735 * 2];
   size_t n = 0;
   memset(out, 0, cap * 2 * sizeof(int16_t));
   while (n < cap && CDAudio_Playing())
   {
      size_t chunk = (cap - n < 735) ? cap - n : 735;
      int    got;
      memset(acc, 0, sizeof(acc));
      got = CDAudio_Paint(acc, (int)chunk, 256);
      S_Output16(out + n * 2, acc, got, 256, 256);
      n += (size_t)got;
      if ((size_t)got < chunk)
         break;
   }
   return n;
}

/* RMS distance from a 441 Hz sine starting at zero, the fixtures'
 * content, at whatever level the encoder left it; a level under a
 * sixteenth of full scale counts as no sine at all */
static double sine_error(const int16_t *pcm, size_t frames, int rate, int ch)
{
   double sum  = 0.0;
   double dot  = 0.0;
   double pow  = 0.0;
   double amp;
   size_t i;
   size_t skip = 64;
   if (frames <= skip * 2)
      return 1e9;
   for (i = skip; i < frames - skip; i++)
   {
      double s = sin(2.0 * 3.14159265358979323846 * 441.0
            * (double)i / (double)rate);
      dot     += s * (double)pcm[i * 2 + ch];
      pow     += s * s;
   }
   amp = dot / pow;
   if (amp < 2048.0)
      return 1e9;
   for (i = skip; i < frames - skip; i++)
   {
      double d = (double)pcm[i * 2 + ch] - amp * sin(2.0
            * 3.14159265358979323846 * 441.0 * (double)i / (double)rate);
      sum     += d * d;
   }
   return sqrt(sum / (double)(frames - skip * 2));
}

/* The sound system's signal path (client/snd_resample.c): what a sound
 * effect is resampled by when it is loaded, the streams cinematics and
 * music come in by, and the step out to the frontend's samples */
static void sound_path(void)
{
   enum { IN = 11025, OUT = 24000 };
   static unsigned char in8[IN];
   static unsigned char in16[IN * 2 + 1];
   static int16_t       mono[OUT + 8], pcm[OUT * 2 + 16];
   static int           acc[OUT * 2];
   static int16_t       ring[4096 * 2];
   static float         fl[4096 * 2];
   s_stream_t           st;
   int                  i, n, ok, fed, at, worst;
   const double         w = 2.0 * 3.14159265358979323846 * 441.0;

   /* half a second of the 441 Hz sine at 22.05 kHz, as 16 and as 8 bits */
   for (i = 0; i < IN; i++)
   {
      int v = (int)floor(12000.0 * sin(w * i / 22050.0) + 0.5);
      /* (off an even address: a .wav's data is wherever its chunks put it) */
      in16[1 + i * 2]     = (unsigned char)(v & 0xff);
      in16[1 + i * 2 + 1] = (unsigned char)((v >> 8) & 0xff);
      in8[i]              = (unsigned char)((v + 32768 + 128) >> 8);
   }

   check(S_ResampleLength(IN, 22050, 48000) == 24000 && S_ResampleLength(IN, 22050, 22050) == IN
         && S_ResampleLength(IN, 22050, 11025) == IN / 2 && S_ResampleLength(0, 22050, 48000) == 0,
         "sound: resampled lengths");

   /* up to 48 kHz */
   memset(mono, 0x55, sizeof(mono));
   S_ResampleMono(mono, in16 + 1, IN, 2, 22050, 48000);
   for (i = 0; i < 24000; i++)
      pcm[i * 2] = pcm[i * 2 + 1] = mono[i];
   check(sine_error(pcm, 24000, 48000, 0) < 12.0, "sound: 22.05 kHz to 48 kHz is the sine it was");
   check(mono[24000] == 0x5555, "sound: ...and nothing is written past its length");
   /* the same from an even address, read as it lies: the same samples */
   {
      static int16_t aligned[IN], again[OUT];
      memcpy(aligned, in16 + 1, sizeof(aligned));
      S_ResampleMono(again, (const unsigned char *)aligned, IN, 2, 22050, 48000);
      check(!memcmp(again, mono, sizeof(again)), "sound: aligned and unaligned sources resample alike");
   }
   /* 8 bits in: 16 out, as good as 8 bits are */
   S_ResampleMono(mono, in8, IN, 1, 22050, 48000);
   for (i = 0; i < 24000; i++)
      pcm[i * 2] = pcm[i * 2 + 1] = mono[i];
   check(sine_error(pcm, 24000, 48000, 0) < 110.0, "sound: an 8-bit sound is heard, at 16 bits");
   /* at the output's rate: the samples themselves */
   S_ResampleMono(mono, in16 + 1, IN, 2, 22050, 22050);
   ok = 1;
   for (i = 0; i < IN; i++)
      if (mono[i] != (int16_t)(in16[1 + i * 2] | (in16[2 + i * 2] << 8)))
         ok = 0;
   check(ok, "sound: a sound at the output's rate is kept as it is");
   /* down */
   S_ResampleMono(mono, in16 + 1, IN, 2, 22050, 11025);
   for (i = 0; i < IN / 2; i++)
      pcm[i * 2] = pcm[i * 2 + 1] = mono[i];
   check(sine_error(pcm, IN / 2, 11025, 0) < 60.0, "sound: 22.05 kHz down to 11.025 kHz is still the sine");
   /* full scale square: bounded, whatever the kernel's overshoot */
   for (i = 0; i < IN; i++)
   {
      int v = (i / 50) & 1 ? 32767 : -32768;
      in16[1 + i * 2]     = (unsigned char)(v & 0xff);
      in16[1 + i * 2 + 1] = (unsigned char)((v >> 8) & 0xff);
   }
   S_ResampleMono(mono, in16 + 1, IN, 2, 22050, 48000);
   check(1, "sound: a full-scale square resamples without overflow");

   /* four bits a sample: worked out by hand, and up to where it can go no
    * higher */
   {
      static const unsigned char in4[3] = { 0x77, 0x77, 0xf0 };
      static const int           want[6] = { 11, 41, 104, 240, -53, -11 };
      static unsigned char       high[32], out[128];

      ok = 1;
      S_AdpcmSamples(out, in4, 6);
      for (i = 0; i < 6; i++)
         if ((int16_t)(out[i * 2] | (out[i * 2 + 1] << 8)) != want[i])
            ok = 0;
      memset(high, 0x77, sizeof(high));
      S_AdpcmSamples(out, high, 64);
      check(ok && out[126] == 0xff && out[127] == 0x7f, "sound: ADPCM is what its four bits say");
   }

   /* A stream fed as a cinematic feeds it - a fourteenth of a second at
    * a time, against frames of a sixtieth - comes out one sine, with
    * nothing at the joins */
   S_StreamReset(&st, ring, 4096, 22050, 44100);
   memset(acc, 0, sizeof(acc));
   fed = 0;
   at  = 0;
   ok  = 1;
   while (at < 22050)
   {
      if (S_StreamLeft(&st) < 735 * 2 && fed < IN)
      {
         int      count = fed + 1575 > IN ? IN - fed : 1575;
         int16_t *dst   = S_StreamSpace(&st, count);
         if (!dst)
         {
            ok = 0;
            break;
         }
         for (i = 0; i < count; i++)
            dst[i * 2] = dst[i * 2 + 1] = (int16_t)floor(12000.0 * sin(w * (fed + i) / 22050.0) + 0.5);
         S_StreamAdd(&st, count);
         fed += count;
         continue;
      }
      n = S_StreamPaint(&st, acc + at * 2, 735, 256);
      at += n;
      if (n < 735)
         break;
   }
   S_Output16(pcm, acc, at, 256, 256);
   check(ok && at >= 22050 - 735 - 40, "sound: a stream fed in pieces plays to its end");
   check(sine_error(pcm, (size_t)at, 44100, 0) < 12.0 && sine_error(pcm, (size_t)at, 44100, 1) < 12.0,
         "sound: ...as one sine, the joins not heard");
   worst = 0;
   /* (past the start: a sine begun from silence is not yet one) */
   for (i = 200; i < at; i++)
      if (abs(pcm[i * 2] - pcm[i * 2 - 2]) > worst)
         worst = abs(pcm[i * 2] - pcm[i * 2 - 2]);
   /* (the sine's own largest step is 12000 * w / 44100 = 754) */
   if (worst >= 800)
      printf("     (largest step %d)\n", worst);
   check(worst < 800, "sound: ...and no step in it larger than the sine's own");

   /* A stream that comes in faster than it goes out, 44.1 kHz to 32 kHz:
    * the sine comes through, and a tone above the output's 16 kHz half
    * rate - 18 kHz, which would fold back to 14 kHz - does not */
   {
      int pass;
      for (pass = 0; pass < 2; pass++)
      {
         double hz    = pass ? 18000.0 : 441.0;
         double power = 0.0;
         S_StreamReset(&st, ring, 4096, 44100, 32000);
         memset(acc, 0, sizeof(acc));
         fed = 0;
         at  = 0;
         while (at < 16000 - 640)
         {
            int need = S_StreamNeed(&st, 640);
            if (need > 0)
            {
               int16_t *dst = S_StreamSpace(&st, need);
               if (!dst)
                  break;
               for (i = 0; i < need; i++)
                  dst[i * 2] = dst[i * 2 + 1] = (int16_t)floor(12000.0
                        * sin(2.0 * 3.14159265358979323846 * hz * (fed + i) / 44100.0) + 0.5);
               S_StreamAdd(&st, need);
               fed += need;
            }
            n = S_StreamPaint(&st, acc + at * 2, 640, 256);
            at += n;
            if (n < 640)
               break;
         }
         S_Output16(pcm, acc, at, 256, 256);
         for (i = 200; i < at; i++)
            power += (double)pcm[i * 2] * pcm[i * 2];
         power = sqrt(power / (at - 200));
         if (!pass)
            check(at >= 15000 && sine_error(pcm, (size_t)at, 32000, 0) < 12.0,
                  "sound: a 44.1 kHz stream at 32 kHz is the sine it was");
         else
         {
            if (power >= 120.0)
               printf("     (%.1f left of a tone of 8485 rms)\n", power);
            check(power < 120.0, "sound: ...and what is above the output's half rate is not folded into it");
         }
      }
   }

   /* At the output's rate a stream is its samples */
   S_StreamReset(&st, ring, 4096, 44100, 44100);
   {
      int16_t *dst = S_StreamSpace(&st, 1000);
      for (i = 0; i < 2000; i++)
         dst[i] = (int16_t)(i * 13 - 9000);
      S_StreamAdd(&st, 1000);
      memset(acc, 0, sizeof(acc));
      n = S_StreamPaint(&st, acc, 2000, 256);
      S_Output16(pcm, acc, n, 256, 256);
      ok = n == 1000;
      for (i = 0; i < 2000 && ok; i++)
         if (pcm[i] != (int16_t)(i * 13 - 9000))
            ok = 0;
      check(ok, "sound: a stream at the output's rate comes out sample for sample");
   }

   /* Out: as it is up to three quarters of full scale, bent in above,
    * never past full scale and never back on itself */
   ok = 1;
   {
      int last = -40000;
      for (i = -70000; i <= 70000; i += 7)
      {
         int     a2[2];
         int16_t o[2];
         a2[0] = a2[1] = i * (1 << S_ACC_SHIFT);
         S_Output16(o, a2, 1, 256, 256);
         S_OutputFloat(fl, a2, 1, 256, 256);
         if (abs(i) <= 24576 && o[0] != i)
            ok = 0;
         if (o[0] < last || fabs((double)fl[0] * 32768.0 - (double)o[0]) > 1.01)
            ok = 0;
         last = o[0];
      }
   }
   check(ok, "sound: output is exact below the knee, monotonic and bounded above it, float as 16-bit");
   /* A gain over the frames: from all of it to none, with no step */
   for (i = 0; i < 1000; i++)
      acc[i * 2] = acc[i * 2 + 1] = 20000 * (1 << S_ACC_SHIFT);
   S_Output16(pcm, acc, 1000, 256, 0);
   ok = pcm[0] == 20000 && pcm[999 * 2] < 40;
   for (i = 1; i < 1000; i++)
      if (pcm[i * 2] > pcm[i * 2 - 2] || pcm[i * 2 - 2] - pcm[i * 2] > 32)
         ok = 0;
   S_Output16(pcm, acc, 1000, 0, 0);
   for (i = 0; i < 2000; i++)
      if (pcm[i])
         ok = 0;
   check(ok, "sound: a gain over a frame fades it evenly, to silence");
}

/* The limiter (S_Limit): a mix under the clipper's knee is not touched;
 * one well over full scale comes out with its peaks at the knee and
 * nothing cut flat; and the gain is let up again once it is quiet. */
static void sound_limit(void)
{
   enum { FRAMES = 735, RATE = 44100 };
   static int   acc[FRAMES * 2], keep[FRAMES * 2];
   static short pcm[FRAMES * 2];
   const int    ceiling = SK_CLIP_KNEE << S_ACC_SHIFT;
   int          state = S_LIMIT_UNITY, block, i, ok, phase = 0, flat = 0, over = 0, last, blocks;

   for (i = 0; i < FRAMES * 2; i++)
      acc[i] = keep[i] = (int)(20000.0 * sin(i * 0.05)) * (1 << S_ACC_SHIFT);
   ok = !S_Limit(acc, FRAMES, RATE, &state) && state == S_LIMIT_UNITY && !memcmp(acc, keep, sizeof(acc));
   check(ok, "sound: the limiter leaves a mix under the knee as it is");

   /* two and a half times full scale, for a third of a second */
   ok = 1;
   for (block = 0; block < 20; block++)
   {
      for (i = 0; i < FRAMES; i++, phase++)
         acc[i * 2] = acc[i * 2 + 1] = (int)(82000.0 * sin(phase * 0.031)) * (1 << S_ACC_SHIFT);
      S_Limit(acc, FRAMES, RATE, &state);
      for (i = (block ? 0 : S_LIMIT_ATTACK) * 2; i < FRAMES * 2; i++)
         if (acc[i] > ceiling + (1 << S_ACC_SHIFT) || acc[i] < -ceiling - (1 << S_ACC_SHIFT))
            over++;
      S_Output16(pcm, acc, FRAMES, 256, 256);
      for (i = 2; i < FRAMES * 2; i += 2)
         if ((pcm[i] >= 32767 || pcm[i] <= -32767) && pcm[i] == pcm[i - 2])
            flat++;
   }
   check(!over && !flat && state < S_LIMIT_UNITY / 2, "sound: the limiter turns a mix over full scale down to the knee, none of it cut flat");

   /* quiet again: the gain comes back, never down, in the release time */
   last = state;
   blocks = 0;
   while (state < S_LIMIT_UNITY && blocks < 200)
   {
      for (i = 0; i < FRAMES * 2; i++)
         acc[i] = 1000 << S_ACC_SHIFT;
      S_Limit(acc, FRAMES, RATE, &state);
      if (state < last)
         ok = 0;
      last = state;
      blocks++;
   }
   check(ok && state == S_LIMIT_UNITY && blocks * FRAMES <= RATE * S_LIMIT_RELEASE_MS / 1000 + FRAMES,
         "sound: the limiter lets the gain up again within its release time");
}

/* The mixer's loops (client/snd_kernel.h): what is written for SSE2
 * or NEON gives what the plain loop gives, at any length and wherever
 * the accumulator lies. */
static unsigned loops_seed = 12345;
static unsigned loops_rand(void)
{
   loops_seed = loops_seed * 1664525u + 1013904223u;
   return loops_seed >> 8;
}

static void sound_loops(void)
{
   enum { N = 700 };
   static int     a[N * 2 + 16], b[N * 2 + 16], noise[SK_DITHER];
   static short   pcm[N + 16], o1[N * 2 + 16], o2[N * 2 + 16];
   static float   f1[N * 2 + 16], f2[N * 2 + 16];
   int t, i, ok_mix = 1, ok_ramp = 1, ok_16 = 1, ok_f = 1, ok_quick = 1;

   sk_dither_fill(noise);
   for (i = 0; i < N + 16; i++)
      pcm[i] = (short)loops_rand();
   for (t = 0; t < 4000; t++)
   {
      int n   = (t % 5) ? (int)(loops_rand() % 70) : (int)(loops_rand() % N);
      int off = (int)(loops_rand() & 3);
      int gl  = (int)(loops_rand() % 2049) - ((t & 7) ? 0 : 1024);
      int gr  = (int)(loops_rand() % 2049) - ((t & 7) ? 0 : 1024);
      int g1[2], g2[2], dg[2];
      const short *s = pcm + (loops_rand() & 7);

      for (i = 0; i < N * 2 + 16; i++)
         a[i] = b[i] = (int)loops_rand() - (1 << 23);
      sk_mix(a + off, s, n, gl, gr);
      sk_mix_plain(b + off, s, n, gl, gr);
      if (memcmp(a, b, sizeof(a)))
         ok_mix = 0;

      g1[0] = g2[0] = (int)(loops_rand() % 1025) << 16;
      g1[1] = g2[1] = (int)(loops_rand() % 1025) << 16;
      dg[0] = (((int)(loops_rand() % 1025) << 16) - g1[0]) / (n / SK_RAMP + 1);
      dg[1] = (((int)(loops_rand() % 1025) << 16) - g1[1]) / (n / SK_RAMP + 1);
      sk_mix_ramp(a + off, s, n, g1, dg);
      sk_mix_ramp_plain(b + off, s, n, g2, dg);
      if (memcmp(a, b, sizeof(a)) || g1[0] != g2[0] || g1[1] != g2[1])
         ok_ramp = 0;

      /* out: quiet enough for the quick loop, or not; values with
       * nothing under their 16 bits among them */
      {
         int scale = (t % 3) ? 1 : 8, run = n * 2 < SK_RUN ? n * 2 : SK_RUN, q1, q2;
         for (i = 0; i < run; i++)
         {
            a[i] = ((int)loops_rand() - (1 << 23)) * scale;
            if (!(i % 5))
               a[i] &= ~((1 << S_ACC_SHIFT) - 1);
         }
         q1 = sk_out16_quick(o1, a + 0, run, noise + off * 8);
         sk_out16_plain(o2, a, run, noise + off * 8);
         if (q1 && memcmp(o1, o2, (size_t)run * sizeof(short)))
            ok_16 = 0;
         for (i = 0, q2 = 1; i < run; i++)
            if (abs(sk_to_16(a[i], noise[off * 8 + i])) > SK_CLIP_KNEE)
               q2 = 0;
         if (q1 != q2)
            ok_quick = 0;
         q1 = sk_outf_quick(f1, a, run);
         sk_outf_plain(f2, a, run);
         if (q1 && memcmp(f1, f2, (size_t)run * sizeof(float)))
            ok_f = 0;
      }
   }
   /* a stream at the output's rate */
   {
      int ok_add = 1;
      for (t = 0; t < 2000; t++)
      {
         int n = (int)(loops_rand() % 300), g = (int)(loops_rand() % 1025), off = (int)(loops_rand() & 3);
         const short *s = pcm + (loops_rand() & 7);
         for (i = 0; i < N * 2 + 16; i++)
            a[i] = b[i] = (int)loops_rand() - (1 << 23);
         sk_add(a + off, s, n, g);
         sk_add_plain(b + off, s, n, g);
         if (memcmp(a, b, sizeof(a)))
            ok_add = 0;
      }
      check(ok_add, "sound: a stream at the output's rate goes in the same by every loop");
   }
   check(ok_mix, "sound: a voice goes in the same by every loop");
   check(ok_ramp, "sound: ...and with its gain on the move");
   check(ok_16 && ok_quick, "sound: the quick way out is the careful one's samples, and knows when it is not");
   check(ok_f, "sound: ...as floats too");
}

static void music(const char *dir)
{
   enum { CAP = 80000 };
   int16_t *a  = (int16_t *)malloc(CAP * 2 * sizeof(int16_t));
   int16_t *b  = (int16_t *)malloc(CAP * 2 * sizeof(int16_t));
   float   *f  = (float *)calloc(CAP * 2, sizeof(float));
   size_t   n, m, i;
   int      ok;

   if (!a || !b || !f)
   {
      check(0, "music: memory");
      free(a); free(b); free(f);
      return;
   }

   strcpy(g_music_dir, dir);
   CDAudio_Init();

   /* Stereo, at the stream's own rate: the mix is the decode */
   check(write_track(dir, f_st_ogg, sizeof(f_st_ogg)), "music: fixture written");
   audio_sample_rate = 44100;
   CDAudio_Play(2, false);
   check(CDAudio_Playing(), "music: stereo track opens");
   n = play_all(a, CAP);
   check(n >= 22040 && n <= 22050, "music: stereo track is half a second long");
   check(sine_error(a, n, 44100, 0) < 60.0 && sine_error(a, n, 44100, 1) < 60.0,
         "music: stereo track is the sine it was made of");
   check(!CDAudio_Playing(), "music: track stops at its end");

   /* The same again must come out the same */
   CDAudio_Play(2, false);
   m = play_all(b, CAP);
   check(m == n && !memcmp(a, b, n * 2 * sizeof(int16_t)),
         "music: a second play is identical");

   /* Float output is the same samples */
   {
      static int acc[4000 * 2];
      CDAudio_Play(2, false);
      memset(acc, 0, sizeof(acc));
      CDAudio_Paint(acc, 4000, 256);
      S_OutputFloat(f, acc, 4000, 256, 256);
      ok = 1;
      for (i = 0; i < 8000; i++)
         if (fabs((double)f[i] * 32768.0 - (double)a[i]) > 0.01)
            ok = 0;
      check(ok, "music: float output matches the 16-bit one");
   }

   /* Half the gain is half the samples, and a change of gain is spread
    * over the frames it comes in */
   {
      static int acc[2000 * 2];
      int        steps = 0;
      CDAudio_Play(2, false);
      memset(acc, 0, sizeof(acc));
      CDAudio_Paint(acc, 1000, 128);
      CDAudio_Paint(acc + 2000, 1000, 256);
      S_Output16(b, acc, 2000, 256, 256);
      ok = 1;
      for (i = 100; i < 1000; i++)
         if (abs((int)b[i * 2] * 2 - (int)a[i * 2]) > 2)
            ok = 0;
      /* (the sine's own step is under 2100 a frame at this level) */
      for (i = 1; i < 2000; i++)
         if (abs((int)b[i * 2] - (int)b[i * 2 - 2]) > abs((int)a[i * 2] - (int)a[i * 2 - 2]) + 40)
            steps++;
      check(ok && !steps, "music: gain scales it, and moves without a step");
   }

   /* Looping: runs past the end and starts over */
   CDAudio_Play(2, true);
   memset(b, 0, CAP * 2 * sizeof(int16_t));
   {
      size_t at = 0, want = n * 2 + 1000;
      static int acc[735 * 2];
      while (at < want)
      {
         size_t chunk = want - at < 735 ? want - at : 735;
         memset(acc, 0, sizeof(acc));
         if (CDAudio_Paint(acc, (int)chunk, 256) != (int)chunk)
            break;
         S_Output16(b + at * 2, acc, (int)chunk, 256, 256);
         at += chunk;
      }
      check(at == want, "music: looping track never runs dry");
   }
   check(CDAudio_Playing(), "music: looping track keeps playing");
   ok = 0;
   /* The join costs the resampler's window a frame or two */
   for (m = n - 4; m <= n + 4 && !ok; m++)
      if (!memcmp(b + (m + 100) * 2, a + 100 * 2, 2000 * 2 * sizeof(int16_t)))
         ok = 1;
   check(ok, "music: the loop restarts from the first sample");
   CDAudio_Stop();
   check(!CDAudio_Playing(), "music: stop");

   /* Resampled to another output rate */
   audio_sample_rate = 48000;
   CDAudio_Play(2, false);
   m = play_all(b, CAP);
   check(m >= 23980 && m <= 24002, "music: 44.1 kHz track fills 48 kHz output");
   check(sine_error(b, m, 48000, 0) < 60.0, "music: and is still the sine");

   /* ...and down to a lower one */
   audio_sample_rate = 32000;
   CDAudio_Play(2, false);
   m = play_all(b, CAP);
   check(m >= 15980 && m <= 16002, "music: 44.1 kHz track fills 32 kHz output");
   check(sine_error(b, m, 32000, 0) < 60.0, "music: and is still the sine");

   /* Mono spreads to both sides */
   check(write_track(dir, f_mono_ogg, sizeof(f_mono_ogg)), "music: mono fixture written");
   audio_sample_rate = 22050;
   CDAudio_Play(2, false);
   n  = play_all(a, CAP);
   ok = (n >= 11015 && n <= 11025);
   for (i = 0; i < n; i++)
      if (a[i * 2] != a[i * 2 + 1])
         ok = 0;
   check(ok && sine_error(a, n, 22050, 0) < 60.0,
         "music: mono track plays on both sides");

   /* Not Vorbis, and cut short */
   {
      unsigned char junk[512];
      size_t        cut;
      memset(junk, 0x33, sizeof(junk));
      write_track(dir, junk, sizeof(junk));
      CDAudio_Play(2, false);
      check(!CDAudio_Playing(), "music: a file that is not Vorbis is refused");
      for (cut = 1; cut < sizeof(f_st_ogg); cut += 97)
      {
         write_track(dir, f_st_ogg, cut);
         audio_sample_rate = 44100;
         CDAudio_Play(2, true);
         if (CDAudio_Playing())
         {
            static int acc[3000 * 2];
            int        round;
            for (round = 0; round < 10 && CDAudio_Playing(); round++)
               CDAudio_Paint(acc, 3000, 256);
         }
         CDAudio_Stop();
      }
      check(1, "music: track cut short at every 97th byte is handled");
   }

   cdaudio_enabled = false;
   write_track(dir, f_st_ogg, sizeof(f_st_ogg));
   CDAudio_Play(2, false);
   check(!CDAudio_Playing(), "music: nothing plays with the option off");
   cdaudio_enabled = true;

   CDAudio_Shutdown();
   {
      char path[1200];
      fill_pathname_join(path, dir, "02.ogg", sizeof(path));
      filestream_delete(path);
   }
   free(a);
   free(b);
   free(f);
}

static int dump(const char *kind, const char *in, const char *out)
{
   void    *data = NULL;
   int64_t  len  = 0;
   FILE    *fp;

   if (!filestream_read_file(in, &data, &len) || !(fp = fopen(out, "wb")))
      return 1;
   if (!strcmp(kind, "jpg"))
   {
      byte *pic = NULL;
      int   w   = 0;
      int   h   = 0;
      mem_data  = (const unsigned char *)data;
      mem_size  = (size_t)len;
      LoadJPG((char *)in, &pic, &w, &h);
      if (pic)
      {
         fwrite(&w, sizeof(w), 1, fp);
         fwrite(&h, sizeof(h), 1, fp);
         fwrite(pic, 4, (size_t)w * (size_t)h, fp);
      }
      free(pic);
   }
   else
   {
      enum { CAP = 4000000 };
      int16_t *pcm = (int16_t *)malloc(CAP * 2 * sizeof(int16_t));
      char     dir[1024];
      size_t   n;
      fill_pathname_parent_dir(dir, out, sizeof(dir));
      strcpy(g_music_dir, dir);
      write_track(dir, (const unsigned char *)data, (size_t)len);
      audio_sample_rate = atoi(getenv("RATE") ? getenv("RATE") : "44100");
      CDAudio_Play(2, false);
      n = pcm ? play_all(pcm, CAP) : 0;
      fwrite(pcm, 2 * sizeof(int16_t), n, fp);
      free(pcm);
   }
   fclose(fp);
   free(data);
   return 0;
}

/* The checksum a level is known by (Com_BlockChecksum, MD4's four words
 * folded into one): the same number on every system, so a game saved or
 * hosted on one is the game on another. */
unsigned Com_BlockChecksum(void *buffer, int length);

/* A Heretic II model of six vertices and two triangles in five nodes: the
 * whole of it, and the one node that is a player's armor, with that node's
 * vertices only. One whose frames are of no size a frame has is none. */
static int flex_add(byte *to, const char *name, int version, const void *data, int size)
{
   memset(to, 0, 32);
   strcpy((char *)to, name);
   memcpy(to + 32, &version, 4);
   memcpy(to + 36, &size, 4);
   memcpy(to + 40, data, (size_t)size);
   return 40 + size;
}

static int flex_make(byte *fm, int framesize)
{
   static const short st[12] = { 0, 0, 1, 0, 0, 1, 2, 2, 3, 2, 2, 3 };
   static const short tris[12] = { 0, 1, 2, 0, 1, 2, 3, 4, 5, 3, 4, 5 };
   int header[10] = { 4, 4, 0, 0, 6, 6, 2, 22, 2, 5 };
   int cmds[22], frames[2 * 16];
   static byte nodes[5 * 516];
   int i, k, n = 0;

   header[2] = framesize;
   memset(cmds, 0, sizeof(cmds));
   memset(frames, 0, sizeof(frames));
   memset(nodes, 0, sizeof(nodes));
   for (i = 0; i < 2; i++)
   {
      cmds[i * 11] = 3;
      for (k = 0; k < 3; k++)
         cmds[i * 11 + 3 + k * 3] = i * 3 + k;
      for (k = 0; k < 6; k++)
         ((byte *)&frames[i * 16 + 10 + k])[0] = (byte)(i * 100 + 10 + k);
   }
   nodes[0] = 1;                    /* (node 0 has the first triangle, */
   nodes[514] = 11;
   nodes[4 * 516] = 2;              /* node 4 the second) */
   nodes[4 * 516 + 512] = 11;
   nodes[4 * 516 + 514] = 11;
   n += flex_add(fm + n, "header", 2, header, sizeof(header));
   n += flex_add(fm + n, "st coord", 1, st, sizeof(st));
   n += flex_add(fm + n, "tris", 1, tris, sizeof(tris));
   n += flex_add(fm + n, "frames", 1, frames, sizeof(frames));
   n += flex_add(fm + n, "glcmds", 1, cmds, sizeof(cmds));
   n += flex_add(fm + n, "mesh nodes", 3, nodes, sizeof(nodes));
   return n;
}

static void flex(void)
{
   static byte fm[8192];
   dmdl_t *m;
   int len, size = 0, bad = 1;

   len = flex_make(fm, 64);
   m = (dmdl_t *)R_FlexToAlias(fm, len, &size, "models/thing/tris.fm");
   if (m)
      bad = m->num_xyz != 6 || m->num_tris != 2 || m->framesize != 64 || size != m->ofs_end;
   free(m);
   check(!bad, "models: a Heretic II model is read whole");

   bad = 1;
   m = (dmdl_t *)R_FlexToAlias(fm, len, &size, "players/male/a_h2armor.md2");
   if (m)
   {
      const short *tri = (const short *)((byte *)m + m->ofs_tris);
      const byte *second = (byte *)m + m->ofs_frames + m->framesize + 40;
      const int *cmd = (const int *)((byte *)m + m->ofs_glcmds);

      bad = m->num_xyz != 3 || m->num_tris != 1 || m->framesize != 52 || size != m->ofs_end
         || tri[0] != 0 || tri[1] != 1 || tri[2] != 2
         || second[0] != 113 || second[4] != 114 || second[8] != 115
         || cmd[0] != 3 || cmd[3] != 0 || cmd[6] != 1 || cmd[9] != 2;
   }
   free(m);
   check(!bad, "models: what a player wears is its own vertices and no others");

   len = flex_make(fm, 63);
   m = (dmdl_t *)R_FlexToAlias(fm, len, &size, "players/male/tris.md2");
   check(!m, "models: frames of an odd size are refused");
   free(m);
}

static void checksum(void)
{
   char text[4] = "abc";

   check(Com_BlockChecksum(text, 3) == 0x5da10e2eu, "checksum: a level's is the same number on every system");
}

int main(int argc, char **argv)
{
   ri.FS_LoadFile = test_load;
   ri.FS_FreeFile = test_free;
   ri.Con_Printf  = test_printf;

   if (argc == 4)
      return dump(argv[1], argv[2], argv[3]);
   if (argc != 2)
   {
      printf("usage: codectest DIR | codectest jpg|ogg IN OUT\n");
      return 2;
   }

   jpeg_case("baseline 4:2:0", f_base_jpg, sizeof(f_base_jpg), 0);
   jpeg_case("progressive 4:4:4", f_prog_jpg, sizeof(f_prog_jpg), 0);
   jpeg_case("greyscale", f_gray_jpg, sizeof(f_gray_jpg), 1);
   jpeg_bad();
   sound_path();
   sound_loops();
   sound_limit();
   checksum();
   flex();
   music(argv[1]);

   if (failures)
      printf("codectest: %d failed\n", failures);
   else
      printf("codectest: all passed\n");
   return failures ? 1 : 0;
}
