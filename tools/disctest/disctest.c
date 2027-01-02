/* disctest: libretro/disc.c by itself, on images that make_discs.py made.
 *
 *    disctest <their directory>            each has the files it is made of
 *    disctest <their directory> <image> n  n damaged ones of it are survived
 *
 * Each file is held against the same in a directory: read whole, in uneven
 * pieces, and from here and there in it. */

#include <retro_posix_source.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <compat/strl.h>
#include <file/file_path.h>
#include <retro_dirent.h>
#include <streams/file_stream.h>

#include "disc.h"

static int failed;
static char said[4096];

static void Log(enum retro_log_level level, const char *text, ...)
{
   va_list args;

   (void)level;
   va_start(args, text);
   vsnprintf(said, sizeof(said), text, args);
   va_end(args);
}

static unsigned Rand(void)
{
   static unsigned seed = 12345;

   seed = seed * 1103515245u + 12345u;
   return seed >> 8;
}

static void *Whole(const char *path, int64_t *size)
{
   void *data = NULL;

   *size = 0;
   return filestream_read_file(path, &data, size) ? data : NULL;
}

/* The file on the disc is the one in the directory */
static bool Same(const char *disc, const char *real)
{
   int64_t want, got, n, at;
   uint8_t *a = (uint8_t *)Whole(real, &want), *b, piece[30000];
   RFILE *f = filestream_open(disc, RETRO_VFS_FILE_ACCESS_READ, RETRO_VFS_FILE_ACCESS_HINT_NONE);
   bool ok = f && a && filestream_get_size(f) == want && path_get_size(disc) == want;
   int i;

   b = (uint8_t *)malloc((size_t)want + 1);
   if (ok)
      ok = filestream_read(f, b, want) == want && !memcmp(a, b, (size_t)want);
   if (ok)
      filestream_seek(f, 0, RETRO_VFS_SEEK_POSITION_START);
   for (at = 0; ok && at < want; at += got)
   {
      got = filestream_read(f, piece, 1 + Rand() % sizeof(piece));
      ok  = got > 0 && at + got <= want && !memcmp(a + at, piece, (size_t)got);
   }
   for (i = 0; ok && want && i < 200; i++)
   {
      at = Rand() % want;
      n  = 1 + Rand() % sizeof(piece);
      if (n > want - at)
         n = want - at;
      filestream_seek(f, at, RETRO_VFS_SEEK_POSITION_START);
      ok = filestream_read(f, piece, n) == n && !memcmp(a + at, piece, (size_t)n);
   }
   if (f)
      filestream_close(f);
   free(a);
   free(b);
   if (!ok)
      printf("   %s is not %s\n", disc, real);
   return ok;
}

/* ...and so for all that is in it. How many files; -1: not all are */
static int SameDirectory(const char *disc, const char *real)
{
   struct RDIR *d = retro_opendir(real);
   char a[2048], b[2048];
   int count = 0, n;

   while (d && count >= 0 && retro_readdir(d))
   {
      const char *name = retro_dirent_get_name(d);

      if (name[0] == '.')
         continue;
      snprintf(a, sizeof(a), "%s/%s", disc, name);
      snprintf(b, sizeof(b), "%s/%s", real, name);
      if (path_is_directory(b))
         n = path_is_directory(a) ? SameDirectory(a, b) : -1;
      else
         n = Same(a, b) ? 1 : -1;
      count = n < 0 ? -1 : count + n;
   }
   if (d)
      retro_closedir(d);
   return count;
}

/* How many files a directory is said to have */
static int Listed(const char *path)
{
   struct RDIR *d = retro_opendir(path);
   int n = 0;

   while (d && retro_readdir(d))
      if (retro_dirent_get_name(d)[0] != '.' && !retro_dirent_is_dir(d, path))
         n++;
   if (d)
      retro_closedir(d);
   return n;
}

static void Check(const char *what, bool ok)
{
   printf("%s %s\n", ok ? "ok  " : "FAIL", what);
   if (!ok)
   {
      printf("   %s", said);
      failed++;
   }
}

static void Images(const char *dir)
{
   char path[2048], real[2048], disc[2048], *text, *line, *next, *game, *pack;
   int64_t size;

   snprintf(path, sizeof(path), "%s/list.txt", dir);
   text = (char *)Whole(path, &size);
   for (line = text; line && *line; line = next)
   {
      bool ok;

      next = line + strcspn(line, "\r\n");
      while (*next == '\r' || *next == '\n')
         *next++ = 0;
      game = strchr(line, '\t');
      *game++ = 0;
      pack = strchr(game, '\t');
      *pack++ = 0;
      snprintf(path, sizeof(path), "%s/%s", dir, line);
      snprintf(real, sizeof(real), "%s/as/%s", dir, game);
      said[0] = 0;
      ok = Disc_IsImage(path) && Disc_Mount(path, NULL, Log);
      if (*pack == '-')
      {
         snprintf(disc, sizeof(disc), "%s: is refused", line);
         Check(disc, !ok && said[0]);
         continue;
      }
      if (ok)
      {
         snprintf(disc, sizeof(disc), DISC_ROOT "/%s", pack);
         ok = !strcmp(Disc_Pack(), disc) && SameDirectory(DISC_ROOT, real) > 0;
         path_basedir(disc);
         strlcat(real, disc + sizeof(DISC_ROOT) - 1, sizeof(real));
         ok = ok && Listed(disc) == Listed(real);
         Disc_Unmount();
      }
      Check(line, ok);
   }
   free(text);
}

/* What lies beside a disc, and what is written */
static void Beside(const char *dir)
{
   char path[2048], home[2048];
   void *data;
   int64_t size = 0;
   bool ok;

   snprintf(path, sizeof(path), "%s/two.iso", dir);
   snprintf(home, sizeof(home), "%s/home", dir);
   path_mkdir(home);
   ok = Disc_Mount(path, NULL, Log);
   Disc_SetHome(home);
   ok = ok && filestream_write_file(DISC_ROOT "/baseq2/a.txt", "written", 7)
      && path_mkdir(DISC_ROOT "/baseq2/save") && path_mkdir(DISC_ROOT "/baseq2/save") && !path_is_valid(DISC_ROOT "/baseq2/a.txt");
   Disc_Unmount();
   snprintf(home, sizeof(home), "%s/home/a.txt", dir);
   data = Whole(home, &size);
   Check("what the game writes is written to its directory", ok && size == 7 && !memcmp(data, "written", 7));
   free(data);
   snprintf(home, sizeof(home), "%s/home/save", dir);
   Check("...and so are its directories", path_is_directory(home));
   Check("a disc that was taken out is gone", !path_is_valid(DISC_ROOT "/baseq2/pak0.pak"));

   snprintf(home, sizeof(home), "%s/baseq2", dir);
   path_mkdir(home);
   strlcat(home, "/pak0.pak", sizeof(home));
   filestream_write_file(home, "newer", 5);
   ok = Disc_Mount(path, NULL, Log);
   data = Whole(DISC_ROOT "/baseq2/pak0.pak", &size);
   Check("a file beside the disc goes before its own", ok && size == 5 && !memcmp(data, "newer", 5));
   free(data);
   Check("...and the others are the disc's", path_get_size(DISC_ROOT "/baseq2/pak1.pak") > 1000000);
   Disc_Unmount();
   filestream_delete(home);
   path_basedir(home);
   snprintf(home, sizeof(home), "%s/base", dir);
   path_mkdir(home);
   strlcat(home, "/pak0.pak", sizeof(home));
   filestream_write_file(home, "other", 5);
   snprintf(path, sizeof(path), "%s/dir.zip", dir);
   ok = Disc_Mount(path, NULL, Log) && !path_is_valid(DISC_ROOT "/base/pak0.pak");
   Disc_Unmount();
   Check("another game's directory of that name is not looked in", ok);
   filestream_delete(home);
}

/* All that can be read is */
static void Read_All(const char *path)
{
   struct RDIR *d = retro_opendir(path);
   char name[2048];
   uint8_t piece[4096];
   int n = 0;

   while (d && n++ < 200 && retro_readdir(d))
   {
      snprintf(name, sizeof(name), "%s/%s", path, retro_dirent_get_name(d));
      if (!retro_dirent_is_dir(d, path))
      {
         RFILE *f = filestream_open(name, RETRO_VFS_FILE_ACCESS_READ, RETRO_VFS_FILE_ACCESS_HINT_NONE);
         int64_t size = f ? filestream_get_size(f) : 0, at;

         for (at = 0; at < size; at += size / 8 + 1)
         {
            filestream_seek(f, at, RETRO_VFS_SEEK_POSITION_START);
            filestream_read(f, piece, sizeof(piece));
         }
         if (f)
            filestream_close(f);
      }
   }
   if (d)
      retro_closedir(d);
}

static void Damaged(const char *dir, const char *image, int count)
{
   static const unsigned extremes[] = { 0, 0xffffffffu, 0x7fffffffu, 0x80000000u, 0x10000u, 0xffffu };
   char path[2048], hurt[2048];
   int64_t size;
   uint8_t *good, *bad;
   int i, k, mounted = 0;

   snprintf(path, sizeof(path), "%s/%s", dir, image);
   snprintf(hurt, sizeof(hurt), "%s/hurt%s", dir, strrchr(image, '.'));
   /* (the first of some volumes, with the others beside it as they are) */
   if (strstr(image, ".part1."))
   {
      snprintf(hurt, sizeof(hurt), "%s/hurt.part1.rar", dir);
      for (i = 2; i < 100; i++)
      {
         void *other;

         snprintf(path, sizeof(path), "%s/%.*s.part%d.rar", dir, (int)strcspn(image, "."), image, i);
         if (!(other = Whole(path, &size)))
            break;
         snprintf(path, sizeof(path), "%s/hurt.part%d.rar", dir, i);
         filestream_write_file(path, other, size);
         free(other);
      }
   }
   else if (!strncmp(image, "old", 3))
      for (i = 0; i < 100; i++)
      {
         void *other;

         snprintf(path, sizeof(path), "%s/%.*s.r%02d", dir, (int)strcspn(image, "."), image, i);
         if (!(other = Whole(path, &size)))
            break;
         snprintf(path, sizeof(path), "%s/hurt.r%02d", dir, i);
         filestream_write_file(path, other, size);
         free(other);
      }
   snprintf(path, sizeof(path), "%s/%s", dir, image);
   good = (uint8_t *)Whole(path, &size);
   bad  = (uint8_t *)malloc((size_t)size);
   /* (as it is it has one, or what is hurt of it tells nothing) */
   filestream_write_file(hurt, good, size);
   Check("its game is found while nothing is damaged", Disc_Mount(hurt, NULL, Log));
   Disc_Unmount();
   for (i = 0; i < count; i++)
   {
      int64_t n = size, at;

      memcpy(bad, good, (size_t)size);
      if (i % 8 == 7)
         n = Rand() % size;
      for (k = 1 + Rand() % 6; k > 0; k--)
      {
         /* (what tells of the others lies at the beginning, or at the end) */
         at = Rand() % 3 == 0 ? Rand() % size : Rand() & 1 ? Rand() % (size < 65536 ? size : 65536)
            : size - 1 - Rand() % (size < 8192 ? size : 8192);
         if (Rand() & 1)
            bad[at] = (uint8_t)Rand();
         else if (at + 4 <= size)
         {
            const unsigned v = extremes[Rand() % 6];
            bad[at]     = (uint8_t)v;
            bad[at + 1] = (uint8_t)(v >> 8);
            bad[at + 2] = (uint8_t)(v >> 16);
            bad[at + 3] = (uint8_t)(v >> 24);
         }
      }
      filestream_write_file(hurt, bad, n);
      if (Disc_Mount(hurt, NULL, Log))
      {
         char games[64];

         mounted++;
         strlcpy(games, Disc_Pack(), sizeof(games));
         path_basedir(games);
         Read_All(games);
         Disc_Unmount();
      }
   }
   filestream_delete(hurt);
   free(good);
   free(bad);
   printf("ok   %s: %d damaged ones, %d of them with a game still\n", image, count, mounted);
}

int main(int argc, char **argv)
{
   if (argc > 3)
      Damaged(argv[1], argv[2], atoi(argv[3]));
   else
   {
      Images(argv[1]);
      Beside(argv[1]);
   }
   printf(failed ? "disctest: %d FAILED\n" : "disctest: all passed\n", failed);
   return failed != 0;
}
