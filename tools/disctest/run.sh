#!/bin/sh
# Builds and runs disctest: natively, and for Windows under wine when a
# mingw-w64 compiler and wine are there.  Run from the repository root.
#    CC=..., CFLAGS=... (say, sanitizers) apply to the native build.
set -e
T=${TMPDIR:-/tmp}/disctest.$$
mkdir -p "$T"
trap 'rm -rf "$T"' EXIT

LC=libretro-common
SRC="tools/disctest/disctest.c libretro/disc.c
 $LC/compat/compat_posix_string.c $LC/compat/compat_snprintf.c $LC/compat/compat_strcasestr.c
 $LC/compat/compat_strl.c $LC/compat/fopen_utf8.c $LC/encodings/encoding_crc32.c $LC/encodings/encoding_deflate.c
 $LC/encodings/encoding_utf.c $LC/features/features_cpu.c $LC/file/file_path.c
 $LC/file/file_path_io.c $LC/file/retro_dirent.c $LC/streams/file_stream.c
 $LC/string/rstrtod.c $LC/string/stdstring.c $LC/time/rtime.c $LC/vfs/vfs_implementation.c
 $LC/formats/rar/rrar_archive.c $LC/formats/rar/rrar_ppmd7.c $LC/formats/7z/r7z_archive.c
 $LC/formats/7z/r7z_bcj2.c $LC/formats/7z/r7z_filters.c $LC/formats/7z/r7z_lzma.c
 $LC/formats/7z/r7z_lzma2.c $LC/formats/7z/r7z_lzma_stream.c
 $LC/formats/chd/rchd.c $LC/formats/flac/rflac.c $LC/encodings/encoding_huffman.c
 $LC/encodings/encoding_rzstd.c $LC/encodings/encoding_xxh64.c"
INC="-I$LC/include -Ilibretro"
DEF="-D__LIBRETRO__ -DHAVE_RAR -DHAVE_7ZIP -DHAVE_CHD -DHAVE_RCHD_DEFLATE -DHAVE_RCHD_LZMA -DHAVE_RCHD_FLAC -DHAVE_RCHD_ZSTD"

python3 tools/disctest/make_discs.py "$T/discs"
${CC:-cc} -O1 -g $CFLAGS $DEF $INC $SRC -o "$T/disctest" -lm
"$T/disctest" "$T/discs"
for image in cab64.iso cabsplit.iso cabmarked.iso cabsixsplit.iso apart.iso linux.iso plain.iso cab.bin dir.zip dir.rar dir.7z iso.zip split.part1.rar four.part1.rar old.rar game5.part1.rar disc4.part1.rar cooked.cue music.cue music.chd flat.chd dvd.chd; do
   "$T/disctest" "$T/discs" "$image" ${DAMAGED:-150}
done

MINGW=${MINGW:-x86_64-w64-mingw32-gcc}
WINE=${WINE:-}
if [ -z "$WINE" ]; then
   for w in /usr/lib/wine/wine64 wine64 wine; do
      if command -v "$w" >/dev/null 2>&1; then WINE=$w; break; fi
   done
fi
if [ -n "$WINE" ] && command -v "$MINGW" >/dev/null 2>&1; then
   "$MINGW" -O1 $DEF $INC $SRC -o "$T/disctest.exe" -lm -static
   (cd "$T" && WINEDEBUG=${WINEDEBUG:--all} "$WINE" ./disctest.exe discs)
else
   echo "disctest: no mingw-w64 or no wine - Windows not run"
fi
