
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <libretro_file.h>
#include <string/stdstring.h>

/* rvorbis' s16 read is fixed-point from the inverse MDCT on, so the
 * music path stays int16 end to end: decoded straight into the stream the
 * mixer resamples it out of (client/snd_resample.h). */
#include <formats/rvorbis.h>

#include "../game/q_shared.h"
#include "../client/cdaudio.h"
#include "../client/snd_resample.h"

extern char g_music_dir[1024];
extern bool cdaudio_enabled;
/* Output sample rate in force this session (resolved in libretro.c from the
 * "Sound Samplerate (Hint)" core option); the OGG stream is resampled to it. */
extern int audio_sample_rate;

/* What is decoded and not yet played, and the resampler's reach back:
 * a frame of output's worth is decoded at a time */
#define CD_PAIRS 8192

static rvorbis       *cd_vf      = NULL;
static void          *cd_file    = NULL;   /* owned ogg bytes */
/* a WAV file's samples, instead: where they lie, how many pairs, and the
 * next */
static const uint8_t *cd_pcm     = NULL;
static int            cd_pairs   = 0;
static int            cd_at      = 0;
static bool           cd_playing = false;
static bool           cd_loop    = false;
static bool           cd_mono    = false;
static bool           cd_ended   = false;  /* decoded to its end */

static int16_t        cd_buf[CD_PAIRS * 2];
static s_stream_t     cd_stream;

static void cd_close(void)
{
   if (cd_vf)
      rvorbis_close(cd_vf);
   cd_vf      = NULL;
   cd_pcm     = NULL;
   cd_playing = false;
   cd_ended   = false;
   if (cd_file)
      free(cd_file);
   cd_file    = NULL;
}

static unsigned wav_16(const uint8_t *p) { return p[0] | ((unsigned)p[1] << 8); }
static unsigned wav_32(const uint8_t *p) { return wav_16(p) | (wav_16(p + 2) << 16); }

/* Finds the samples of a WAV file of 16 bits; returns its rate, 0: it is
 * none that is played */
static long cd_wav(const uint8_t *p, int64_t len)
{
   int64_t at = 12;
   long rate  = 0;

   if (len < 12 || memcmp(p, "RIFF", 4) || memcmp(p + 8, "WAVE", 4))
      return 0;
   while (at + 8 <= len)
   {
      int64_t size = wav_32(p + at + 4);

      if (size > len - at - 8)
         size = len - at - 8;
      if (!memcmp(p + at, "fmt ", 4) && size >= 16 && wav_16(p + at + 8) == 1
            && wav_16(p + at + 22) == 16 && wav_16(p + at + 10) - 1u < 2)
      {
         rate    = (long)(wav_32(p + at + 12) & 0xfffff);
         cd_mono = wav_16(p + at + 10) == 1;
      }
      else if (!memcmp(p + at, "data", 4))
      {
         cd_pcm   = p + at + 8;
         cd_pairs = (int)(size / (cd_mono ? 2 : 4));
         cd_at    = 0;
         return cd_pairs ? rate : 0;
      }
      at += 8 + size + (size & 1);
   }
   return 0;
}

/* Decodes up to @pairs into @dst as stereo; returns how many.  The
 * decoder copies channels across and leaves the rest silent, so a mono
 * stream is read as one channel and spread here; of more than two, the
 * first two are taken. */
static int cd_decode(int16_t *dst, int pairs)
{
   int frames, k;

   if (cd_pcm)
   {
      const uint8_t *in = cd_pcm + (size_t)cd_at * (cd_mono ? 2 : 4);

      frames = pairs < cd_pairs - cd_at ? pairs : cd_pairs - cd_at;
      for (k = 0; k < frames; k++, in += cd_mono ? 2 : 4)
      {
         dst[k * 2]     = (int16_t)wav_16(in);
         dst[k * 2 + 1] = (int16_t)wav_16(in + (cd_mono ? 0 : 2));
      }
      cd_at += frames;
      return frames;
   }
   if (cd_mono)
   {
      frames = rvorbis_get_samples_s16_interleaved(cd_vf, 1, dst, pairs);
      for (k = frames - 1; k >= 0; k--)
         dst[k * 2] = dst[k * 2 + 1] = dst[k];
   }
   else
      frames = rvorbis_get_samples_s16_interleaved(cd_vf, 2, dst, pairs * 2);
   return frames;
}

int CDAudio_Init(void)
{
   cd_close();
   return 1;
}

void CDAudio_Shutdown(void)
{
   cd_close();
}

void CDAudio_Play(int track, qboolean looping)
{
   static const char *const names[] = { "%02i.ogg", "track%02i.ogg", "%02i.wav", "track%02i.wav" };
   size_t       k;
   char         file_name[32];
   char         file_path[1024];
   void        *file_contents = NULL;
   int64_t      file_len      = 0;
   rvorbis_info vi;
   int          err           = 0;
   long         rate;

   cd_close();

   if (!cdaudio_enabled || string_is_empty(g_music_dir))
      return;

   for (k = 0; k < sizeof(names) / sizeof(names[0]); k++)
   {
      snprintf(file_name, sizeof(file_name), names[k], track);
      fill_pathname_join(file_path, g_music_dir, file_name, sizeof(file_path));
      if (path_is_valid(file_path))
         break;
   }
   if (k == sizeof(names) / sizeof(names[0]))
      return;

   if (!filestream_read_file(file_path, &file_contents, &file_len) ||
       file_len < 1)
   {
      if (file_contents)
         free(file_contents);
      return;
   }

   if (file_len > 0x7fffffff)
   {
      free(file_contents);
      return;
   }

   /* The decoder reads the file where it lies, so it is kept. */
   cd_file = file_contents;
   cd_mono = false;
   rate    = k < 2 ? 0 : cd_wav((const uint8_t *)file_contents, file_len);
   if (k < 2)
   {
      cd_vf = rvorbis_open_memory((const unsigned char *)file_contents,
            (int)file_len, &err, NULL);
      if (cd_vf)
      {
         vi      = rvorbis_get_info(cd_vf);
         cd_mono = (vi.channels == 1);
         rate    = (vi.sample_rate > 0) ? (long)vi.sample_rate : audio_sample_rate;
      }
   }
   if (!rate)
   {
      cd_close();
      return;
   }
   /* (more than four times the output's rate is not music) */
   if (rate > (long)audio_sample_rate * 4)
   {
      cd_close();
      return;
   }

   S_StreamReset(&cd_stream, cd_buf, CD_PAIRS, (int)rate, audio_sample_rate);
   cd_loop    = (looping != false);
   cd_ended   = false;
   cd_playing = true;
}

void CDAudio_Stop(void)
{
   cd_close();
}

void CDAudio_Update(void)
{
}

/* Adds @frames of the track to @acc (snd_resample.h's accumulator) at
 * @gain (0-256); returns how many it had. What they take is decoded now,
 * into the stream, and no more. */
int CDAudio_Paint(int *acc, int frames, int gain)
{
   int need, n;

   if (!cd_playing || !acc || frames <= 0)
      return 0;

   need = S_StreamNeed(&cd_stream, frames);
   while (need > 0 && !cd_ended)
   {
      int16_t *dst = S_StreamSpace(&cd_stream, need);
      int      got;

      if (!dst)
         break;
      got = cd_decode(dst, need);
      if (got <= 0 && cd_loop)
      {
         cd_at = 0;
         if (cd_vf)
            rvorbis_seek_start(cd_vf);
         got = cd_decode(dst, need);
      }
      if (got <= 0)
      {
         /* the end: silence behind it for the resampler's reach */
         cd_ended = true;
         if (cd_stream.reach)
         {
            dst = S_StreamSpace(&cd_stream, cd_stream.reach);
            if (dst)
            {
               memset(dst, 0, (size_t)cd_stream.reach * 2 * sizeof(int16_t));
               S_StreamAdd(&cd_stream, cd_stream.reach);
            }
         }
         break;
      }
      S_StreamAdd(&cd_stream, got);
      need -= got;
   }

   n = S_StreamPaint(&cd_stream, acc, frames, gain);
   if (n < frames && cd_ended)
      cd_close();
   return n;
}

qboolean CDAudio_Playing(void)
{
   return (qboolean)cd_playing;
}
