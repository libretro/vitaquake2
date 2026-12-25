/* What the core hands the frontend to play, looked at as it goes by:
 * how much of it there is, how loud it gets, and the largest step from
 * one sample to the next. The test data's sounds are low tones, so a
 * step much larger than a tone's own is a click: a sound cut off or
 * begun mid-wave, a volume moved at once, a join in a stream. */
#ifndef RHITEST_AUDIO_CHECK_H
#define RHITEST_AUDIO_CHECK_H

#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <math.h>

static unsigned long audio_frames;
static int           audio_peak, audio_step, audio_last[2];
static unsigned long audio_step_at;
/* (the first frame that is not silence: the level is in play) */
static unsigned long audio_first = ~0ul;
/* (the longest silence once it is: a change of level holds the game's
 * sound back for as long as it takes) */
static unsigned long audio_quiet, audio_quiet_most;
/* (of every sample: two runs that read no clock have the same) */
static unsigned      audio_hash = 2166136261u;

/* RHITEST_TONES="hz:least,...": the tones listened for, each as loud as it is
 * over a second (Goertzel's filter) and the loudest it was in either ear; one
 * with less than 0 is to be no louder than that */
#define AUDIO_TONES 8
static struct { double hz, least, turn, s[2][2], most[2]; } audio_tones[AUDIO_TONES];
static int audio_tone_count = -1;

static void audio_listen(const int16_t *data, size_t frames)
{
   static unsigned at;
   const unsigned  second = 44100;
   int             t, c;
   size_t          i;
   if (audio_tone_count < 0)
   {
      const char *s = getenv("RHITEST_TONES");
      for (audio_tone_count = 0; s && *s && audio_tone_count < AUDIO_TONES; audio_tone_count++)
      {
         sscanf(s, "%lf:%lf", &audio_tones[audio_tone_count].hz, &audio_tones[audio_tone_count].least);
         audio_tones[audio_tone_count].turn = 2.0 * cos(6.283185307179586 * audio_tones[audio_tone_count].hz / second);
         s = strchr(s, ',');
         s = s ? s + 1 : s;
      }
   }
   for (t = 0; t < audio_tone_count; t++)
      for (c = 0; c < 2; c++)
      {
         double   a = audio_tones[t].s[c][0], b = audio_tones[t].s[c][1], w = audio_tones[t].turn, n;
         unsigned k = at;
         for (i = 0; i < frames; i++)
         {
            n = data[i * 2 + c] + w * a - b;
            b = a;
            a = n;
            if (++k == second)
            {
               double loud = sqrt(fabs(a * a + b * b - w * a * b)) * 2.0 / second;
               if (loud > audio_tones[t].most[c])
                  audio_tones[t].most[c] = loud;
               a = b = 0.0;
               k = 0;
            }
         }
         audio_tones[t].s[c][0] = a;
         audio_tones[t].s[c][1] = b;
      }
   at = (unsigned)((at + frames) % second);
}

static void audio_take(const int16_t *data, size_t frames)
{
   size_t i;
   int    c;
   audio_listen(data, frames);
   for (i = 0; i < frames; i++)
   {
      for (c = 0; c < 2; c++)
      {
         int v = data[i * 2 + c];
         int d = abs(v - audio_last[c]);
         if (audio_frames && d > audio_step)
         {
            audio_step    = d;
            audio_step_at = audio_frames;
         }
         if (abs(v) > audio_peak)
            audio_peak = abs(v);
         if (v && audio_first == ~0ul)
            audio_first = audio_frames;
         if (v)
            audio_quiet = 0;
         audio_last[c] = v;
         audio_hash    = (audio_hash ^ (unsigned)(v & 0xffff)) * 16777619u;
      }
      audio_frames++;
      if (audio_first != ~0ul && ++audio_quiet > audio_quiet_most)
         audio_quiet_most = audio_quiet;
   }
}

/* With RHITEST_AUDIO=LIMIT: fails when the sound is not @rate frames a
 * second over @runs frames at @fps to the frame, is silent, or steps by
 * more than LIMIT. Returns the failures. */
static int audio_report(const char *who, double rate, double fps, unsigned runs)
{
   const char   *limit    = getenv("RHITEST_AUDIO");
   unsigned long expected = fps > 0.0 ? (unsigned long)(rate * (double)runs / fps + 1e-6) : 0;
   int           fails    = 0;
   if (!limit)
      return 0;
   printf("audio: %lu frames at %.0f Hz, peak %d, largest step %d (at %lu)\n",
         audio_frames, rate, audio_peak, audio_step, audio_step_at);
   printf("audio hash: %08x\n", audio_hash);
   /* RHITEST_SILENCE=ms: no silence after the first sound is longer */
   if (getenv("RHITEST_SILENCE") && rate > 0.0)
   {
      double ms = (double)audio_quiet_most * 1000.0 / rate;
      printf("longest silence %.0f ms\n", ms);
      if (ms > atof(getenv("RHITEST_SILENCE")))
      {
         fprintf(stderr, "%s: the game was silent for %.0f ms\n", who, ms);
         fails++;
      }
   }
   /* RHITEST_LOAD=ms: the level is heard within that of the core's start */
   if (getenv("RHITEST_LOAD") && rate > 0.0)
   {
      double ms = audio_first == ~0ul ? -1.0 : (double)audio_first * 1000.0 / rate;
      printf("level in play after %.0f ms\n", ms);
      if (ms < 0.0 || ms > atof(getenv("RHITEST_LOAD")))
      {
         fprintf(stderr, "%s: the level took %.0f ms to be in play\n", who, ms);
         fails++;
      }
   }
   {
      int t;
      for (t = 0; t < audio_tone_count; t++)
      {
         double left = audio_tones[t].most[0], right = audio_tones[t].most[1], loud = left > right ? left : right;
         printf("tone of %g Hz: %.0f left, %.0f right\n", audio_tones[t].hz, left, right);
         if (audio_tones[t].least < 0.0 ? loud > -audio_tones[t].least : loud < audio_tones[t].least)
         {
            fprintf(stderr, "%s: the tone of %g Hz is %s\n", who, audio_tones[t].hz,
                  audio_tones[t].least < 0.0 ? "there" : "not there");
            fails++;
         }
      }
   }
   /* (RHITEST_LUMPY: what the frontend last refused may still be waiting
    * to be offered again, two frames' worth at most) */
   if (getenv("RHITEST_LUMPY") && fps > 0.0 && audio_frames <= expected
         && (double)(expected - audio_frames) <= 2.0 * rate / fps + 1.0)
      expected = audio_frames;
   if (audio_frames != expected)
   {
      fprintf(stderr, "%s: %lu frames of sound for %u frames at %.3f fps, not %lu\n", who, audio_frames, runs, fps, expected);
      fails++;
   }
   if (audio_peak < 1000)
   {
      fprintf(stderr, "%s: the core is silent\n", who);
      fails++;
   }
   if (audio_step > atoi(limit))
   {
      fprintf(stderr, "%s: a click: a step of %d at frame %lu\n", who, audio_step, audio_step_at);
      fails++;
   }
   return fails;
}

#endif
