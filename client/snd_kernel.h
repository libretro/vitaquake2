/*
 * The mixer's inner loops, apart from the rest of the engine so that
 * tools/codectest can run them alone: a voice added to the accumulator,
 * and the accumulator written out.  Each is written for SSE2, for NEON
 * and plainly; the plain one is the reference and the others give what
 * it gives, bit for bit.
 *
 * A frame of sound is mixed once a call of the frame loop with nothing
 * of it in the cache.  What it costs is what it touches and how many
 * steps it takes, so a voice goes in sixteen samples a step and the
 * accumulator goes out eight values a step for as long as nothing in it
 * is over the clipper's knee, which is nearly always.
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 */
#ifndef SND_KERNEL_H
#define SND_KERNEL_H

#include <stddef.h>

#include "snd_resample.h"

#if !defined(SND_KERNEL_NO_SIMD)
#if defined(__SSE2__) || defined(_M_X64) || (defined(_M_IX86_FP) && _M_IX86_FP >= 2)
#include <emmintrin.h>
#define SK_SSE2 1
#elif defined(__ARM_NEON) || defined(__ARM_NEON__) || defined(_M_ARM64)
#include <arm_neon.h>
#define SK_NEON 1
#endif
#endif

/* Asks for the memory at p to be on its way: a voice's samples, asked
 * for together before the loop that reads them, come in side by side
 * and not a line at a time as the loop gets to them. */
#if defined(__GNUC__) || defined(__clang__)
#define SK_FETCH(p) __builtin_prefetch((p), 0, 3)
#elif defined(SK_SSE2)
#define SK_FETCH(p) _mm_prefetch((const char *)(p), _MM_HINT_T0)
#else
#define SK_FETCH(p) ((void)0)
#endif

/* A voice's gain as the loops take it: one part in 1 << S_ACC_SHIFT, so
 * that a sample times it is in the accumulator's units as it stands. */
#define SK_GAIN(g) ((g) >> (16 - S_ACC_SHIFT))

/* Define SK_MIXER, SK_STREAM, SK_OUTPUT or any of them before
 * including, for the parts that are wanted. */

#if defined(SK_MIXER)
/* ------------------------------------------------------------------ */
/* A voice into the accumulator                                        */
/* ------------------------------------------------------------------ */

/* acc[i * 2] += s[i] * gl and acc[i * 2 + 1] += s[i] * gr for n samples;
 * the gains fit 16 bits with their sign. */
static void sk_mix_plain(int *acc, const short *s, int n, int gl, int gr)
{
   int i;
   for (i = 0; i < n; i++)
   {
      acc[i * 2]     += s[i] * gl;
      acc[i * 2 + 1] += s[i] * gr;
   }
}

#if defined(SK_SSE2)
/* A sample beside a zero, twice over, times the two gains each beside a
 * zero: PMADDWD makes of that the pair the accumulator holds, two pairs
 * an instruction.  LD and ST are the accumulator's load and store. */
#define SK_MIX8(LD, ST) do { \
   const __m128i x_ = _mm_loadu_si128((const __m128i *)s); \
   const __m128i a_ = _mm_unpacklo_epi16(x_, zero); \
   const __m128i b_ = _mm_unpackhi_epi16(x_, zero); \
   ST((__m128i *)acc, _mm_add_epi32(_mm_madd_epi16(_mm_unpacklo_epi32(a_, a_), gv), \
            LD((const __m128i *)acc))); \
   ST((__m128i *)(acc + 4), _mm_add_epi32(_mm_madd_epi16(_mm_unpackhi_epi32(a_, a_), gv), \
            LD((const __m128i *)(acc + 4)))); \
   ST((__m128i *)(acc + 8), _mm_add_epi32(_mm_madd_epi16(_mm_unpacklo_epi32(b_, b_), gv), \
            LD((const __m128i *)(acc + 8)))); \
   ST((__m128i *)(acc + 12), _mm_add_epi32(_mm_madd_epi16(_mm_unpackhi_epi32(b_, b_), gv), \
            LD((const __m128i *)(acc + 12)))); \
   s += 8; acc += 16; n -= 8; \
} while (0)
#endif

static void sk_mix(int *acc, const short *s, int n, int gl, int gr)
{
#if defined(SK_SSE2)
   const __m128i zero = _mm_setzero_si128();
   /* (each gain's upper half is the zero beside it, or all ones for a
    * negative one, which the zero beside the sample takes) */
   const __m128i gv = _mm_unpacklo_epi32(_mm_set1_epi32(gl), _mm_set1_epi32(gr));
   if (!((size_t)acc & 7))
   {
      /* on a 16 byte line, after one pair if need be: added to where
       * it lies */
      if (((size_t)acc & 15) && n > 0)
      {
         sk_mix_plain(acc, s, 1, gl, gr);
         acc += 2; s++; n--;
      }
      while (n >= 8)
         SK_MIX8(_mm_load_si128, _mm_store_si128);
   }
   while (n >= 8)
      SK_MIX8(_mm_loadu_si128, _mm_storeu_si128);
#elif defined(SK_NEON)
   const int16x4_t gl4 = vdup_n_s16((short)gl), gr4 = vdup_n_s16((short)gr);
   for (; n >= 8; n -= 8, s += 8, acc += 16)
   {
      const int16x8_t x = vld1q_s16(s);
      int32x4x2_t a = vld2q_s32(acc), b = vld2q_s32(acc + 8);
      a.val[0] = vmlal_s16(a.val[0], vget_low_s16(x), gl4);
      a.val[1] = vmlal_s16(a.val[1], vget_low_s16(x), gr4);
      b.val[0] = vmlal_s16(b.val[0], vget_high_s16(x), gl4);
      b.val[1] = vmlal_s16(b.val[1], vget_high_s16(x), gr4);
      vst2q_s32(acc, a);
      vst2q_s32(acc + 8, b);
   }
#endif
   sk_mix_plain(acc, s, n, gl, gr);
}

/* The same with the gains moving, a step every SK_RAMP samples: the
 * samples from i * SK_RAMP on are taken at gain (g[0] + i * dg[0]) >> 16
 * and (g[1] + i * dg[1]) >> 16.  (A gain is a whole number, so one that
 * moves across a frame moves in steps however often it is worked out;
 * sixteen samples are a third of a millisecond.)  Leaves in g what the
 * samples after these would be taken at, were they @n more. */
#define SK_RAMP 16

static void sk_mix_ramp_plain(int *acc, const short *s, int n, int *g, const int *dg)
{
   int i, gl = g[0], gr = g[1];
   for (i = 0; i < n; i++)
   {
      if (i && !(i & (SK_RAMP - 1)))
      {
         gl += dg[0];
         gr += dg[1];
      }
      acc[i * 2]     += s[i] * (gl >> 16);
      acc[i * 2 + 1] += s[i] * (gr >> 16);
   }
   if (n > 0 && !(n & (SK_RAMP - 1)))
   {
      gl += dg[0];
      gr += dg[1];
   }
   g[0] = gl;
   g[1] = gr;
}

static void sk_mix_ramp(int *acc, const short *s, int n, int *g, const int *dg)
{
#if defined(SK_SSE2) || defined(SK_NEON)
   /* whole runs at the gain each has, by the loop for a gain that is
    * still; what is left over plainly */
   while (n >= SK_RAMP)
   {
      sk_mix(acc, s, SK_RAMP, g[0] >> 16, g[1] >> 16);
      g[0] += dg[0];
      g[1] += dg[1];
      acc += SK_RAMP * 2;
      s   += SK_RAMP;
      n   -= SK_RAMP;
   }
#endif
   sk_mix_ramp_plain(acc, s, n, g, dg);
}

#endif /* SK_MIXER */

#if defined(SK_STREAM)
/* ------------------------------------------------------------------ */
/* A stream into the accumulator                                        */
/* ------------------------------------------------------------------ */

/* @n values of a stream at the output's rate, each times @g (which fits
 * 16 bits with its sign), added to the accumulator */
static void sk_add_plain(int *acc, const short *s, int n, int g)
{
   int i;
   for (i = 0; i < n; i++)
      acc[i] += s[i] * g;
}

static void sk_add(int *acc, const short *s, int n, int g)
{
#if defined(SK_SSE2)
   const __m128i zero = _mm_setzero_si128(), gv = _mm_set1_epi32(g);
   for (; n >= 8; n -= 8, s += 8, acc += 8)
   {
      const __m128i x = _mm_loadu_si128((const __m128i *)s);
      _mm_storeu_si128((__m128i *)acc, _mm_add_epi32(
               _mm_madd_epi16(_mm_unpacklo_epi16(x, zero), gv),
               _mm_loadu_si128((const __m128i *)acc)));
      _mm_storeu_si128((__m128i *)(acc + 4), _mm_add_epi32(
               _mm_madd_epi16(_mm_unpackhi_epi16(x, zero), gv),
               _mm_loadu_si128((const __m128i *)(acc + 4))));
   }
#elif defined(SK_NEON)
   const int16x4_t gv = vdup_n_s16((short)g);
   for (; n >= 8; n -= 8, s += 8, acc += 8)
   {
      const int16x8_t x = vld1q_s16(s);
      vst1q_s32(acc,     vmlal_s16(vld1q_s32(acc),     vget_low_s16(x),  gv));
      vst1q_s32(acc + 4, vmlal_s16(vld1q_s32(acc + 4), vget_high_s16(x), gv));
   }
#endif
   sk_add_plain(acc, s, n, g);
}

#endif /* SK_STREAM */

#if defined(SK_OUTPUT)
/* ------------------------------------------------------------------ */
/* The accumulator, out                                                 */
/* ------------------------------------------------------------------ */

/* Up to three quarters of full scale a sample goes out as it is; from
 * there a parabola, meeting the line at its slope, takes what is over
 * into the last quarter, reaching full scale at 1.25 of it. Nothing is
 * cut square, and nothing below the knee is touched. */
#define SK_CLIP_KNEE 24576
#define SK_CLIP_MAX  32767
#define SK_CLIP_END  40958
#define SK_CLIP_DEN  32764

static int sk_soft_clip(int v)
{
   int d;
   if (v >= 0)
   {
      if (v <= SK_CLIP_KNEE)
         return v;
      if (v >= SK_CLIP_END)
         return SK_CLIP_MAX;
      d = SK_CLIP_END - v;
      return SK_CLIP_MAX - (d * d) / SK_CLIP_DEN;
   }
   if (v >= -SK_CLIP_KNEE)
      return v;
   if (v <= -SK_CLIP_END)
      return -32768;
   d = SK_CLIP_END + v;
   return -(SK_CLIP_MAX - (d * d) / SK_CLIP_DEN);
}

static float sk_soft_clip_f(float v)
{
   const float knee = SK_CLIP_KNEE / 32768.0f, most = SK_CLIP_MAX / 32768.0f;
   const float end = SK_CLIP_END / 32768.0f, inv = 32768.0f / SK_CLIP_DEN;
   float d;
   if (v >= 0.0f)
   {
      if (v <= knee)
         return v;
      if (v >= end)
         return most;
      d = end - v;
      return most - d * d * inv;
   }
   if (v >= -knee)
      return v;
   if (v <= -end)
      return -1.0f;
   d = end + v;
   return -(most - d * d * inv);
}

/* The accumulator holds S_ACC_SHIFT bits more than a 16-bit sample does.
 * Cut off, they come back as distortion that follows the signal - a
 * quiet tail turns gritty as it fades. So the sample is rounded, with
 * noise of a triangular spread of one step either side added first:
 * the error is then noise, the same whatever is playing. A value with
 * nothing under its 16 bits has nothing to lose and is left as it is,
 * so silence stays silence and a 16-bit source alone at full volume
 * comes out bit for bit.
 *
 * The noise is a table: SK_DITHER values, each the difference of two
 * uniform numbers under a step plus the half step that makes the shift
 * round, read in short runs from places of the caller's choosing. Small,
 * so that it is at hand in the cache. */
#define SK_DITHER 512
/* (the most one run reads: a run starts under SK_DITHER - SK_RUN) */
#define SK_RUN    256

static void sk_dither_fill(int *table)
{
   unsigned x = 0x9E3779B9u;
   int i;
   for (i = 0; i < SK_DITHER; i++)
   {
      int a, b;
      x ^= x << 13; x ^= x >> 17; x ^= x << 5;
      a = (int)(x & ((1 << S_ACC_SHIFT) - 1));
      b = (int)((x >> 16) & ((1 << S_ACC_SHIFT) - 1));
      table[i] = a - b + (1 << (S_ACC_SHIFT - 1));
   }
}

static int sk_to_16(int v, int noise)
{
   if (v & ((1 << S_ACC_SHIFT) - 1))
      v += noise;
   return v >> S_ACC_SHIFT;
}

/* @n values of the accumulator as 16-bit samples, clipped softly */
static void sk_out16_plain(short *out, const int *acc, int n, const int *dither)
{
   int i;
   for (i = 0; i < n; i++)
      out[i] = (short)sk_soft_clip(sk_to_16(acc[i], dither[i]));
}

/* The same for as long as none of them is over the knee, where the
 * clipper has nothing to do: false if one was (what was written is then
 * to be written again, by the loop above). */
static int sk_out16_quick(short *out, const int *acc, int n, const int *dither)
{
   int i = 0;
#if defined(SK_SSE2)
   const __m128i low = _mm_set1_epi32((1 << S_ACC_SHIFT) - 1), zero = _mm_setzero_si128();
   __m128i mx = zero, mn = zero;
   short t[8];
   int k;
   for (; i + 8 <= n; i += 8)
   {
      __m128i a = _mm_loadu_si128((const __m128i *)(acc + i));
      __m128i b = _mm_loadu_si128((const __m128i *)(acc + i + 4));
      /* (the noise only where there is something under the 16 bits) */
      const __m128i ma = _mm_cmpeq_epi32(_mm_and_si128(a, low), zero);
      const __m128i mb = _mm_cmpeq_epi32(_mm_and_si128(b, low), zero);
      a = _mm_add_epi32(a, _mm_andnot_si128(ma, _mm_loadu_si128((const __m128i *)(dither + i))));
      b = _mm_add_epi32(b, _mm_andnot_si128(mb, _mm_loadu_si128((const __m128i *)(dither + i + 4))));
      a = _mm_packs_epi32(_mm_srai_epi32(a, S_ACC_SHIFT), _mm_srai_epi32(b, S_ACC_SHIFT));
      mx = _mm_max_epi16(mx, a);
      mn = _mm_min_epi16(mn, a);
      _mm_storeu_si128((__m128i *)(out + i), a);
   }
   _mm_storeu_si128((__m128i *)t, mx);
   for (k = 0; k < 8; k++)
      if (t[k] > SK_CLIP_KNEE)
         return 0;
   _mm_storeu_si128((__m128i *)t, mn);
   for (k = 0; k < 8; k++)
      if (t[k] < -SK_CLIP_KNEE)
         return 0;
#elif defined(SK_NEON)
   const int32x4_t low = vdupq_n_s32((1 << S_ACC_SHIFT) - 1);
   int16x8_t mx = vdupq_n_s16(0), mn = vdupq_n_s16(0);
   short t[8];
   int k;
   for (; i + 8 <= n; i += 8)
   {
      int32x4_t a = vld1q_s32(acc + i), b = vld1q_s32(acc + i + 4);
      const uint32x4_t ma = vtstq_s32(a, low), mb = vtstq_s32(b, low);
      int16x8_t o;
      a = vaddq_s32(a, vandq_s32(vreinterpretq_s32_u32(ma), vld1q_s32(dither + i)));
      b = vaddq_s32(b, vandq_s32(vreinterpretq_s32_u32(mb), vld1q_s32(dither + i + 4)));
      o = vcombine_s16(vqshrn_n_s32(a, S_ACC_SHIFT), vqshrn_n_s32(b, S_ACC_SHIFT));
      mx = vmaxq_s16(mx, o);
      mn = vminq_s16(mn, o);
      vst1q_s16(out + i, o);
   }
   vst1q_s16(t, mx);
   for (k = 0; k < 8; k++)
      if (t[k] > SK_CLIP_KNEE)
         return 0;
   vst1q_s16(t, mn);
   for (k = 0; k < 8; k++)
      if (t[k] < -SK_CLIP_KNEE)
         return 0;
#endif
   for (; i < n; i++)
   {
      const int v = sk_to_16(acc[i], dither[i]);
      if (v > SK_CLIP_KNEE || v < -SK_CLIP_KNEE)
         return 0;
      out[i] = (short)v;
   }
   return 1;
}

/* @n values of the accumulator as floats, clipped softly (its bits
 * under a 16-bit sample are kept) */
#define SK_UNIT (1.0f / (32768.0f * (float)(1 << S_ACC_SHIFT)))

static void sk_outf_plain(float *out, const int *acc, int n)
{
   int i;
   for (i = 0; i < n; i++)
      out[i] = sk_soft_clip_f((float)acc[i] * SK_UNIT);
}

/* The same for as long as none of them is over the knee: false if one
 * was */
static int sk_outf_quick(float *out, const int *acc, int n)
{
   const float knee = SK_CLIP_KNEE / 32768.0f;
   int i = 0;
#if defined(SK_SSE2)
   const __m128 unit = _mm_set1_ps(SK_UNIT), sign = _mm_set1_ps(-0.0f);
   __m128 m = _mm_setzero_ps();
   float q[4];
   for (; i + 4 <= n; i += 4)
   {
      const __m128 v = _mm_mul_ps(_mm_cvtepi32_ps(_mm_loadu_si128((const __m128i *)(acc + i))), unit);
      m = _mm_max_ps(m, _mm_andnot_ps(sign, v));
      _mm_storeu_ps(out + i, v);
   }
   _mm_storeu_ps(q, m);
   if (q[0] > knee || q[1] > knee || q[2] > knee || q[3] > knee)
      return 0;
#elif defined(SK_NEON)
   const float32x4_t unit = vdupq_n_f32(SK_UNIT);
   float32x4_t m = vdupq_n_f32(0.0f);
   float q[4];
   for (; i + 4 <= n; i += 4)
   {
      const float32x4_t v = vmulq_f32(vcvtq_f32_s32(vld1q_s32(acc + i)), unit);
      m = vmaxq_f32(m, vabsq_f32(v));
      vst1q_f32(out + i, v);
   }
   vst1q_f32(q, m);
   if (q[0] > knee || q[1] > knee || q[2] > knee || q[3] > knee)
      return 0;
#endif
   for (; i < n; i++)
   {
      const float v = (float)acc[i] * SK_UNIT;
      if (v > knee || v < -knee)
         return 0;
      out[i] = v;
   }
   return 1;
}

#endif /* SK_OUTPUT */

#endif
