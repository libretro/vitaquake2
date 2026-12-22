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
#include "../../ref_common/r_image_common.h"

#include "fixtures.h"

/* What the two files under test take from the rest of the core */
refimport_t ri;
char        g_music_dir[1024];
bool        cdaudio_enabled   = true;
int         audio_sample_rate = 44100;

/* The loaders beside LoadJPG want this; the test never reaches them */
short LittleShort(short l)     { return l; }

int   S_SoftClip(int v)        { return v; }
float S_SoftClipNormF(float v) { return v; }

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

/* Plays what is open until it stops, at most @cap frames; returns frames */
static size_t play_all(int16_t *out, size_t cap)
{
   size_t n = 0;
   memset(out, 0, cap * 2 * sizeof(int16_t));
   while (n < cap && CDAudio_Playing())
   {
      size_t        full  = (cap - n < 735) ? cap - n : 735;
      size_t        chunk = full;
      const int16_t fill  = 0x7abc;
      size_t        i;

      /* Stopping is seen by the frames after it staying untouched */
      for (i = 0; i < chunk; i++)
         out[(n + i) * 2] = out[(n + i) * 2 + 1] = fill;
      CDAudio_Mix(out + n * 2, chunk, 1.0f);
      if (!CDAudio_Playing())
      {
         for (i = chunk; i > 0 && out[(n + i - 1) * 2] == fill
               && out[(n + i - 1) * 2 + 1] == fill; i--)
            ;
         chunk = i;
         for (i = chunk; i < full; i++)
            out[(n + i) * 2] = out[(n + i) * 2 + 1] = 0;
      }
      n += chunk;
   }
   /* The mix adds; take the fill back out */
   {
      size_t i;
      for (i = 0; i < n * 2; i++)
         out[i] = (int16_t)(out[i] - 0x7abc);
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

   /* Float mix is the same samples */
   CDAudio_Play(2, false);
   CDAudio_MixF(f, 4000, 1.0f);
   ok = 1;
   for (i = 0; i < 8000; i++)
      if (fabs((double)f[i] * 32768.0 - (double)a[i]) > 0.01)
         ok = 0;
   check(ok, "music: float mix matches the 16-bit one");

   /* Looping: runs past the end and starts over */
   CDAudio_Play(2, true);
   memset(b, 0, CAP * 2 * sizeof(int16_t));
   CDAudio_Mix(b, n * 2 + 1000, 1.0f);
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
            CDAudio_Mix(b, 30000, 1.0f);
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
   music(argv[1]);

   if (failures)
      printf("codectest: %d failed\n", failures);
   else
      printf("codectest: all passed\n");
   return failures ? 1 : 0;
}
