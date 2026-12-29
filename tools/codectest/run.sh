#!/bin/sh
# Builds and runs codectest: natively, and for Windows under wine when
# a mingw-w64 compiler and wine are there.  Run from the repository root.
#    CC=..., CFLAGS=... (say, sanitizers) apply to the native build.
set -e
T=${TMPDIR:-/tmp}/codectest.$$
mkdir -p "$T"
trap 'rm -rf "$T"' EXIT

LC=libretro-common
SRC="tools/codectest/codectest.c libretro/libretro_cdaudio.c client/snd_resample.c qcommon/md4.c ref_common/r_image_common.c
 $LC/compat/compat_posix_string.c $LC/compat/compat_snprintf.c $LC/compat/compat_strcasestr.c
 $LC/compat/compat_strl.c $LC/compat/fopen_utf8.c $LC/encodings/encoding_crc32.c
 $LC/encodings/encoding_utf.c $LC/features/features_cpu.c $LC/file/file_path.c
 $LC/file/file_path_io.c $LC/file/retro_dirent.c $LC/formats/image/image_cms.c
 $LC/formats/jpeg/rjpeg.c $LC/formats/vorbis/rvorbis.c $LC/streams/file_stream.c
 $LC/streams/file_stream_transforms.c $LC/string/rstrtod.c $LC/string/stdstring.c
 $LC/time/rtime.c $LC/vfs/vfs_implementation.c"
INC="-I$LC/include -Ilibretro -I."

${CC:-cc} -O2 -g $CFLAGS -D__LIBRETRO__ $INC $SRC -o "$T/codectest" -lm
"$T/codectest" "$T"
# (the software renderer's polygon code, by itself: polytest.c)
${CC:-cc} -O2 -g $CFLAGS -D__LIBRETRO__ $INC tools/codectest/polytest.c -o "$T/polytest" -lm
"$T/polytest"
# (...and what its models are drawn with: skintest.c)
${CC:-cc} -O2 -g $CFLAGS -D__LIBRETRO__ $INC tools/codectest/skintest.c -o "$T/skintest" -lm
"$T/skintest"
# (...and the corners they are drawn between: aliastest.c)
${CC:-cc} -O2 -g $CFLAGS -D__LIBRETRO__ $INC tools/codectest/aliastest.c ref_common/r_alias_common.c -o "$T/aliastest" -lm
"$T/aliastest"
# (...and Soldier of Fortune's models and levels: ghoultest.c)
${CC:-cc} -O2 -g $CFLAGS -D__LIBRETRO__ $INC tools/codectest/ghoultest.c qcommon/ghoul.c qcommon/bsp46.c -o "$T/ghoultest" -lm
"$T/ghoultest"
# (...and Heretic II's films: smktest.c)
${CC:-cc} -O2 -g $CFLAGS -D__LIBRETRO__ $INC tools/codectest/smktest.c client/smacker.c -o "$T/smktest" -lm
"$T/smktest"

MINGW=${MINGW:-x86_64-w64-mingw32-gcc}
WINE=${WINE:-}
if [ -z "$WINE" ]; then
   for w in /usr/lib/wine/wine64 wine64 wine; do
      if command -v "$w" >/dev/null 2>&1; then WINE=$w; break; fi
   done
fi
if command -v "$MINGW" >/dev/null 2>&1 && [ -n "$WINE" ]; then
   if [ -z "$XDG_RUNTIME_DIR" ]; then
      XDG_RUNTIME_DIR="$T/run"; mkdir -p "$XDG_RUNTIME_DIR"; chmod 700 "$XDG_RUNTIME_DIR"
      export XDG_RUNTIME_DIR
   fi
   "$MINGW" -O2 -D__LIBRETRO__ $INC $SRC -o "$T/codectest.exe" -static -lm
   (cd "$T" && WINEDEBUG=-all "$WINE" codectest.exe . 2>/dev/null)
else
   echo "codectest: no mingw-w64 or wine, Windows run skipped"
fi
