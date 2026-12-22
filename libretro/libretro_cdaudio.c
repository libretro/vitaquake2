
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
   cd_playing = false;
   cd_ended   = false;
   if (cd_file)
      free(cd_file);
   cd_file    = NULL;
}

/* Decodes up to @pairs into @dst as stereo; returns how many.  The
 * decoder copies channels across and leaves the rest silent, so a mono
 * stream is read as one channel and spread here; of more than two, the
 * first two are taken. */
static int cd_decode(int16_t *dst, int pairs)
{
   int frames, k;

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

   file_name[0] = file_path[0] = '\0';
   snprintf(file_name, sizeof(file_name), "%02i.ogg", track);
   fill_pathname_join(file_path, g_music_dir, file_name, sizeof(file_path));
   if (!path_is_valid(file_path))
   {
      snprintf(file_name, sizeof(file_name), "track%02i.ogg", track);
      fill_pathname_join(file_path, g_music_dir, file_name, sizeof(file_path));
      if (!path_is_valid(file_path))
         return;
   }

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
   cd_vf   = rvorbis_open_memory((const unsigned char *)file_contents,
         (int)file_len, &err, NULL);
   if (!cd_vf)
   {
      free(cd_file);
      cd_file = NULL;
      return;
   }

   vi      = rvorbis_get_info(cd_vf);
   cd_mono = (vi.channels == 1);
   rate = (vi.sample_rate > 0) ? (long)vi.sample_rate : audio_sample_rate;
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
