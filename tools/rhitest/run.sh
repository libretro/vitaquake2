#!/bin/sh
# The hardware renderers' tests (ref_gl/rhi): the shaders are what the
# generator writes, and every renderer draws what OpenGL draws.
#
#   sh tools/rhitest/run.sh [shaders] [linux] [deko3d] [metal] [windows]     (all of them by default)
#
# shaders  tools/shadergen builds, its output is the committed one
#          (ref_gl/rhi/shaders/*.inc), and the validators that are there
#          take it: spirv-val, vkd3d-compiler (DXBC), dxv (DXIL; DXV=path).
#          The deko3d renderer's are of the GLSL there is, and what uam
#          and uam2 make of it where there is one (UAM=path, UAM2=path).
#          Metal's AIR is read by the LLVM there is (llvm-dis, LLVM_DIS=path)
#          and verified by the one it is the bitcode of (OPT35=path to the
#          opt of LLVM 3.5, where one was built).
# linux    a scene drawn through the qgl table as ref_gl draws, by OpenGL
#          itself (Mesa, off screen) and by the Vulkan renderer (any Vulkan
#          driver; lavapipe will do), under the validation layer when it
#          is installed: the pictures compared, and with an upscaler asking
#          for frames the motion vectors checked. Then the core itself
#          (CORE_SO, ./vitaquake2_libretro.so) on a stand-in for the game's
#          data, on OpenGL and on Vulkan: the same picture again. And
#          each game module in the core - the base game and the three
#          mission packs - is started from a directory of its name, and
#          saves a game and loads it.
# deko3d   the same scene by the deko3d renderer over a stand-in for
#          deko3d (deko3d/model.c), which draws and holds it to deko3d's
#          rules, and the core on it: built here with HAVE_DEKO3D=1, by
#          CORE_CC (cc).
# metal    the same scene by the Metal renderer over a stand-in for Metal
#          and the Objective-C runtime (metal/mtlsim.c), which holds it to
#          Metal's rules and draws by running the AIR the core carries
#          (metal/air_native.py makes this machine's code of it: llvm-dis
#          and clang), and the core on it: built here with HAVE_METAL=1 by
#          CORE_CC (cc), and once more with no other hardware renderer, as
#          iOS and tvOS have it. The real thing is .github/workflows/metal.yml.
# windows  the same scene by Direct3D 9, 11 and 12 and the core's Windows
#          build (CORE_DLL, ./vitaquake2_libretro.dll) on each, under wine
#          (mingw-w64 builds the hosts).
#
# Needs: cc, python3, libOSMesa, libvulkan and a driver; for windows,
# x86_64-w64-mingw32-gcc, wine (wine64) and an X display or Xvfb.
# KEEP=1 keeps the pictures, in $TMPDIR/rhitest.<pid>.
set -u
cd "$(dirname "$0")/../.."
ROOT=$(pwd)
WORK=${TMPDIR:-/tmp}/rhitest.$$
mkdir -p "$WORK"
trap '[ -n "${XVFB_PID:-}" ] && kill $XVFB_PID 2>/dev/null; [ -n "${KEEP:-}" ] || rm -rf "$WORK"' EXIT
[ $# -gt 0 ] || set -- shaders linux deko3d metal windows
fails=0
T=tools/rhitest
GAMES="baseq2 rogue xatrix zaero ctf"
INC="-Ilibretro-common/include -Ideps/vulkan-headers/include"

check() { # check NAME COMMAND...: one line a test
   name=$1; shift
   if "$@" > "$WORK/out.txt" 2>&1; then
      echo "ok    $name$(sed -n 's/^\(compare\|motion\|core\|depth\):/ -/p' "$WORK/out.txt" | tr '\n' ' ')"
   else
      echo "FAIL  $name"
      sed 's/^/      /' "$WORK/out.txt" | tail -12
      fails=$((fails + 1))
   fi
}

same() { python3 $T/compare.py "$@"; }
colour() { python3 $T/colour.py "$@"; }
darker() { # darker A.rgba B.rgba LEAST MOST: so many pixels of A are, and none is lighter
   python3 -c "
import sys
a, b = (open(n, 'rb').read() for n in sys.argv[1:3])
d = [sum(b[i:i + 3]) - sum(a[i:i + 3]) for i in range(0, len(a), 4)]
n, more = sum(v > 12 for v in d), sum(v < -12 for v in d)
print('darker: %d pixels, lighter: %d' % (n, more))
sys.exit(len(a) != len(b) or not int(sys.argv[3]) <= n <= int(sys.argv[4]) or more > 0)" "$@"
}
# (a brush model - a door, a lift - is lit by its lightmap: the room's
# panel is magenta, 255 0 255, its sample is 40, a texture is made twice as
# bright and the core's option is twice as bright again when it is not changed:
# 40 is 80. That is Quake II's; see "the panel" for the others)
door() { # door NAME PICTURE: after a run on the "door" data
   check "core on $1: a brush model is lit by its lightmap" colour "$2" 960 544 80 0 80 10000
   check "core on $1: ...none of it at full brightness" colour "$2" 960 544 255 0 255 0 0
}

# (the core's time is its frames: what a second of play is does not depend
# on how long the machine took over it, so nothing of the core's own reads
# a clock or the date, or sleeps)
no_clock() {
   found=$(grep -rnE '\b(time|localtime|gmtime|clock|gettimeofday|clock_gettime|timeGetTime|GetTickCount|GetTickCount64|QueryPerformanceCounter|GetSystemTime|GetLocalTime|cpu_features_get_time_usec|cpu_features_get_perf_counter|retro_sleep|retro_sleep_us|usleep|nanosleep|Sleep|strftime|ftime|rtime_localtime) *\(' \
      --include='*.c' --include='*.h' client game libretro qcommon ref_common ref_gl ref_soft rogue server xatrix zaero ctf \
      | grep -vE '^[^:]+:[0-9]+:[[:space:]]*(/\*|\*|//)')
   [ -z "$found" ] || { echo "$found"; return 1; }
}
# (what the core has to say goes to the frontend's log, and nothing of the
# core's own ends the process)
no_stdio() {
   found=$(grep -rnE '(^|[^_a-zA-Z0-9.>])(printf|fprintf|vprintf|vfprintf|puts|fputs|putchar|perror|abort|exit|_exit) *\(' \
      --include='*.c' --include='*.h' client game libretro qcommon ref_common ref_gl ref_soft rogue server xatrix zaero ctf \
      | grep -vE '^[^:]+:[0-9]+:[[:space:]]*(/\*|\*|//)')
   [ -z "$found" ] || { echo "$found"; return 1; }
}
# (the core's random numbers are its own, the same on every platform: the
# C library's are another sequence on each)
# (random() is the game modules' own macro, over their generator)
no_libc_rand() {
   found=$(grep -rnE '(^|[^_a-zA-Z0-9.>])(rand|srand|drand48|lrand48) *\( *\)' \
      --include='*.c' client game libretro qcommon ref_common ref_gl ref_soft rogue server xatrix zaero ctf \
      | grep -vE '^[^:]+:[0-9]+:[[:space:]]*(/\*|\*|//)' | grep -vE '//.*rand *\(')
   [ -z "$found" ] || { echo "$found"; return 1; }
}
# (...and so two runs are the same to the sample and the pixel)
same_run() { # same_run COMMAND...: twice
   "$@" | grep hash > "$WORK/run1.txt"; "$@" | grep hash > "$WORK/run2.txt"
   [ -s "$WORK/run1.txt" ] && cmp "$WORK/run1.txt" "$WORK/run2.txt"
}

soft_after() { # soft_after RUN...: RUN runs a host on the data: in software it is the same after a game of the host's renderer
   alone=$(RHITEST_RENDERER=software "$@") || return 1
   after=$(RHITEST_RENDERER=software RHITEST_BEFORE_RENDERER=auto RHITEST_BEFORE="$SOFT_BEFORE" "$@") || { echo "$after"; return 1; }
   [ -n "$alone" ] && [ "$alone" = "$after" ] || { echo "alone: $alone, after: $after"; return 1; }
}

static_memory() { # static_memory CORE MB: the core's zero-initialised data is no larger
   bss=$(size "$1" | awk 'NR == 2 { print $3 }')
   echo "core: $((bss / 1048576)) MB of static memory"
   [ -n "$bss" ] && [ "$bss" -le $(($2 * 1048576)) ]
}

# (a game loaded from the menu as a player loads one when the core has
# just started: over the film the game opens with, by the pad, the button
# held for three frames. What is loaded is played: with the stick forward
# the player walks, and no menu is up again with the game paused under it -
# the picture is not the one of a stick left alone)
menu_load() { # menu_load RUN DIR: RUN DIR FRAMES... runs host_soft on $WORK/DIR's data
   python3 $T/make_pak.py "$WORK/$2" hub || return 1
   $1 $2 420 960x544 960 544 > /dev/null || return 1
   python3 $T/make_pak.py "$WORK/$2" attract || return 1
   RHITEST_PAD="20:3,30:8,40:5,50:5,60:5,70:8,80:8"; export RHITEST_PAD
   walked=$(RHITEST_VERBOSE=1; RHITEST_STICK=140:100; export RHITEST_VERBOSE RHITEST_STICK; $1 $2 260 960x544 960 544 2>&1)
   stood=$($1 $2 260 960x544 960 544 2>&1)
   unset RHITEST_PAD
   echo "$walked" | grep -a -q "Loading game" || { echo "no game was loaded"; return 1; }
   walked=$(echo "$walked" | grep -a "picture hash")
   stood=$(echo "$stood" | grep -a "picture hash")
   [ -n "$walked" ] && [ "$walked" != "$stood" ] || { echo "the player did not move: $walked"; return 1; }
}

# (a game saved with a mover about the player, and loaded. A lift's cage
# has its rider inside its bounds and in none of its solid: it is where it
# was saved, and so is the rider. A door's slab with the player in its
# solid is moved to where it is open, said so once, and the player, who
# could not take a step before, walks)
JOBS=${JOBS:-$(nproc 2>/dev/null || echo 2)}
several() { # several FUNCTION THING...: FUNCTION of each THING, as many at once as there are processors; what they print
   f=$1; shift
   n=0; pids=""
   while [ $n -lt "$JOBS" ]; do
      ( i=0
        for thing in "$@"; do
           [ $((i % JOBS)) != $n ] || "$f" "$thing"
           i=$((i + 1))
        done ) > "$WORK/several.$n" 2>&1 &
      pids="$pids $!"
      n=$((n + 1))
   done
   # (not all there is to wait for: an X server of ours may be there)
   for pid in $pids; do wait $pid || printf ' a job failed'; done
   n=0
   while [ $n -lt "$JOBS" ]; do cat "$WORK/several.$n"; n=$((n + 1)); done
}

one_damaged() { # one_damaged DIR: the name of it when the core did not survive it
   case "$run" in
      *host_gl) RHITEST_RENDERER=opengl timeout 60 "$run" "$1.rgba" 30 "$CORE" "$1/$game/$pack" > "$1.txt" 2>&1 ;;
      *) timeout 60 "$run" "$CORE" "$1/$game/$pack" 60 320x240 320 240 > "$1.txt" 2>&1 ;;
   esac
   # (a sanitizer ends it with the 1 of a picture that is empty)
   { [ $? -le 1 ] && ! grep -a -q "Sanitizer\|runtime error" "$1.txt"; } || printf ' %s' "${1##*/}"
}

damaged() { # damaged RUN NAME COUNT [DIR GAME [PACK]]: the core survives COUNT damaged copies of the pack's NAME, run by host_soft or (RUN ending in host_gl) on OpenGL
   rm -rf "$WORK/damaged"
   dir=${4:-data}; game=${5:-baseq2}; pack=${6:-pak0.pak}; run=$1
   python3 $T/damaged_files.py "$WORK/$dir/$game/$pack" "$2" "$3" "$WORK/damaged" 11 $game > /dev/null || return 1
   bad=$(several one_damaged "$WORK"/damaged/*)
   rm -rf "$WORK/damaged"
   [ -z "$bad" ] || { echo "the core did not survive:$bad"; return 1; }
}

menu_page() { # menu_page NAME PICTURE: after a run on the "sofpage" data, or on "sofmenu" to there
   check "$1: ...as large as the picture is high" colour "$2" 960 544 255 0 0 300000 335000
   check "$1: ...with a model on it" colour "$2" 960 544 0 255 0 12000 15000
   check "$1: ...another on that one, words and a border" colour "$2" 960 544 0 0 255 2300 6500
}

effects() { # effects NAME PICTURE R G B: after a run on the "sofeffect" data; the mark is lit to that
   check "$1: ...one that stays" colour "$2" 960 544 0 255 255 14000 15000
   check "$1: ...the trail of one that falls" colour "$2" 960 544 0 0 255 100 400
   check "$1: ...what lies where it landed" colour "$2" 960 544 128 0 255 1600 2000
   check "$1: ...and its mark there" colour "$2" 960 544 $3 $4 $5 3000 4400
}

plays_same() { # plays_same RUN DIR: host_soft draws $WORK/DIR's data as it draws $WORK/data's
   want=$("$1" "$CORE" "$WORK/data/baseq2/pak0.pak" 120 320x240 320 240 2>&1 | grep "^picture hash") || return 1
   got=$("$1" "$CORE" "$WORK/$2/baseq2/pak0.pak" 120 320x240 320 240 2>&1 | grep "^picture hash") || return 1
   [ -n "$want" ] && [ "$want" = "$got" ] || { echo "$2: $got, the level it was made from: $want"; return 1; }
}

mover_load() { # mover_load RUN DIR: RUN DIR FRAMES... runs host_soft on $WORK/DIR's data
   python3 $T/make_pak.py "$WORK/$2" cage || return 1
   out=$(RHITEST_VERBOSE=1; export RHITEST_VERBOSE; $1 $2 700 960x544 960 544 2>&1)
   at=$(echo "$out" | grep -a -o "(-\?[0-9]* -\?[0-9]* -\?[0-9]*) : " | tr '\n' ' ')
   set -- "$1" "$2" $(echo "$at" | sed 's/) : /)/g; s/ //g; s/)(/) (/g')
   [ $# -eq 5 ] && [ "$3" = "$4" ] && [ "$4" != "$5" ] || { echo "a lift's rider was moved by the load: $at"; return 1; }
   echo "$out" | grep -a -q "moved clear" && { echo "a lift was taken from under its rider"; return 1; }
   python3 $T/make_pak.py "$WORK/$2" crush || return 1
   out=$(RHITEST_VERBOSE=1; export RHITEST_VERBOSE; $1 $2 700 960x544 960 544 2>&1)
   at=$(echo "$out" | grep -a -o "(-\?[0-9]* -\?[0-9]* -\?[0-9]*) : " | tr '\n' ' ')
   n=$(echo "$out" | grep -a -c "moved clear")
   set -- "$1" "$2" $(echo "$at" | sed 's/) : /)/g; s/ //g; s/)(/) (/g')
   [ $# -eq 6 ] && [ "$3" = "$4" ] && [ "$5" != "$6" ] && [ "$n" -eq 1 ] || { echo "a door's slab in the player: $at, moved clear $n times"; return 1; }
}

hub_load() { # hub_load RUN DIR: the autosave of the way back into a level left with its lift moving
   python3 $T/make_pak.py "$WORK/$2" hubload || return 1
   out=$(RHITEST_VERBOSE=1; export RHITEST_VERBOSE; $1 $2 900 960x544 960 544 2>&1) || { echo "$out" | tail -3; return 1; }
   echo "$out" | grep -a -q "Loading game" || { echo "the autosave was not loaded"; return 1; }
   echo "$out" | grep -a -q " died" && { echo "the lift came down on the player the load put there"; return 1; }
   return 0
}

other_arch() { # other_arch RUN: a game file as a build of another word size writes it is refused, and nothing of it is used
   python3 $T/make_pak.py "$WORK/arch" save && python3 $T/make_pak.py "$WORK/arch2" load || return 1
   $1 arch 400 960x544 960 544 > /dev/null 2>&1 || return 1
   rm -rf "$WORK/arch2/baseq2/save" && cp -r "$WORK/arch/baseq2/save" "$WORK/arch2/baseq2/" || return 1
   # (the pointer among the game's fields, four bytes wide, and no seal
   # for the file to be held to: the game's own check is what refuses it)
   python3 -c "
import sys
b = open(sys.argv[1], 'rb').read()
o = 128 + 512 + 512 + 8
assert b[-8:-4] == b'Q2SL'
open(sys.argv[1], 'wb').write(b[:o] + b[o + 4:-8])" "$WORK/arch2/baseq2/save/rhitest/game.ssv" || return 1
   out=$(RHITEST_VERBOSE=1; export RHITEST_VERBOSE; $1 arch2 400 960x544 960 544 2>&1) || { echo "$out" | tail -3; return 1; }
   echo "$out" | grep -a -q "Savegame from another architecture" || { echo "the game file was taken"; return 1; }
}

one_unsealed() { # one_unsealed K: the same
   rm -rf "$WORK/uload.$1" && cp -r "$WORK/uload" "$WORK/uload.$1" && cp -r "$WORK/usave/baseq2/save" "$WORK/uload.$1/baseq2/" &&
      python3 $T/damaged_save.py "$WORK/usave/baseq2/save/rhitest/$file" $1 "$WORK/uload.$1/baseq2/save/rhitest/$file" || { printf ' %s: not made' $1; return; }
   timeout 60 "$WORK/host_soft" "$CORE" "$WORK/uload.$1/baseq2/pak0.pak" 200 320x240 320 240 > /dev/null 2>&1
   [ $? -le 1 ] || printf ' %s' $1
   rm -rf "$WORK/uload.$1"
}

unsealed_saves() { # unsealed_saves FILE COUNT: COUNT damaged copies of a saved game's FILE with no seal (as a build before the seal wrote them) are refused or loaded, and no frame fails to end
   file=$1
   python3 $T/make_pak.py "$WORK/usave" save && python3 $T/make_pak.py "$WORK/uload" load || return 1
   "$WORK/host_soft" "$CORE" "$WORK/usave/baseq2/pak0.pak" 400 320x240 320 240 > /dev/null 2>&1 || return 1
   [ -f "$WORK/usave/baseq2/save/rhitest/$1" ] || { echo "no $1 was saved"; return 1; }
   bad=$(several one_unsealed $(seq 0 $(($2 - 1))))
   rm -rf "$WORK/usave" "$WORK/uload"
   [ -z "$bad" ] || { echo "the core did not survive:$bad"; return 1; }
}

damaged_saves() { # damaged_saves RUN: damaged copies of a saved game's two files are refused or survived, and the whole one loads
   python3 $T/make_pak.py "$WORK/dsave" save && python3 $T/make_pak.py "$WORK/dload" load || return 1
   $1 dsave 400 960x544 960 544 > /dev/null 2>&1 || return 1
   for f in game.ssv box.sav; do
      rm -rf "$WORK/dvar" && mkdir -p "$WORK/dvar" || return 1
      python3 -c "
import random, sys
sys.path.insert(0, sys.argv[1])
from damaged_files import variants
data = open(sys.argv[2], 'rb').read()
assert data[-8:-4] == b'Q2SL'
out = [v for v in variants(data, random.Random(5), 16) if v != data]
# (and as a build before the seal wrote it, cut short)
out += [data[:-8][:n] for n in (len(data) // 3, len(data) - 40)]
for i, v in enumerate(out):
    open('%s/%02d' % (sys.argv[3], i), 'wb').write(v)" $T "$WORK/dsave/baseq2/save/rhitest/$f" "$WORK/dvar" || return 1
      for v in "$WORK"/dvar/*; do
         rm -rf "$WORK/dload/baseq2/save" && cp -r "$WORK/dsave/baseq2/save" "$WORK/dload/baseq2/" && cp "$v" "$WORK/dload/baseq2/save/rhitest/$f" || return 1
         out=$(RHITEST_VERBOSE=1; export RHITEST_VERBOSE; $1 dload 120 960x544 960 544 2>&1) || { echo "damaged $f $(basename "$v"):"; echo "$out" | tail -4; return 1; }
         echo "$out" | grep -a -q "saved game is damaged\|Savegame \|Game Error" || { echo "damaged $f $(basename "$v") was loaded"; return 1; }
      done
   done
   rm -rf "$WORK/dload/baseq2/save" && cp -r "$WORK/dsave/baseq2/save" "$WORK/dload/baseq2/" || return 1
   out=$(RHITEST_VERBOSE=1; export RHITEST_VERBOSE; $1 dload 120 960x544 960 544 2>&1) || return 1
   echo "$out" | grep -a -q "damaged\|Game Error" && { echo "the whole save was refused"; return 1; }
   return 0
}

save_names() { # each function that is put into an entity is in its module's savegame/tables/gamefunc_list.h
   for game in game rogue xatrix zaero ctf; do
      python3 - $game <<'END' || return 1
import glob, re, sys
m = sys.argv[1]
text = {f: open(f, encoding='latin1').read() for f in glob.glob(m + '/**/*.c', recursive=True)}
# (Zaero's developers' tools are not built)
text = {f: re.sub(r'/\*.*?\*/|//[^\n]*', '', s, flags=re.S) for f, s in text.items() if '_Z_TESTMODE' not in s[:200]}
known = set(re.findall(r'\{"(\w+)"', open(m + '/savegame/tables/gamefunc_list.h').read()))
fields = 'prethink|think|blocked|touch|use|pain|die|endfunc|stand|idle|search|walk|run|dodge|attack|melee|sight|checkattack'
used = set(n for s in text.values() for n in re.findall(r'(?:->|\.)(?:%s)\s*=\s*&?(\w+)\s*;' % fields, s))
made = set(n for s in text.values() for n in re.findall(r'(?m)^(?:[a-z_][\w \t\*]*\s)?(\w+)[ \t]*\([^;{}()]*\)\s*\{', s))
missing = sorted((used & made) - known)
if missing:
    print('%s: not in its saved games: %s' % (m, ' '.join(missing)))
sys.exit(bool(missing) or len(used & known) < 50)
END
   done
}

layouts() { # every game module lays out what it shares with the engine as the base game does
   want=
   for game in game rogue xatrix zaero ctf; do
      ${CC:-cc} -w -DGAME_NO_RENAME -D__LIBRETRO__ -Dlayout_sink=printf -I. -Ilibretro -Ilibretro-common/include \
         -DHDR="\"$game/header/shared.h\"" -DHDR2="\"$game/header/game.h\"" tools/gamesyms/layout.c -o "$WORK/layout" || return 1
      got=$("$WORK/layout") || return 1
      [ -n "$want" ] || want=$got
      [ "$got" = "$want" ] || { echo "$game: $got"; echo "the base game: $want"; return 1; }
   done
}

# (what of a level lies on the GPU is drawn from there: a room with as much
# in view as a level has, by a run that says how much of it was, and what
# the CPU still wrote; and the same room with all of it drawn from arrays
# the CPU fills, as OpenGL 1.1 is drawn to, is the same picture)
on_gpu() { # on_gpu NAME MODE MEAN APART RUN...: RUN PICTURE MODE runs the core on $WORK/MODE's data; NAME names its files
   pic=$WORK/gpu_$1_$2; mode=$2; mean=$3; apart=$4; shift 4
   "$@" "${pic}arrays.rgba" "${mode}arrays" > "$WORK/gpu.txt" 2>&1 || { tail -5 "$WORK/gpu.txt"; return 1; }
   RHITEST_VERBOSE=1; export RHITEST_VERBOSE
   "$@" "$pic.rgba" "$mode" > "$WORK/gpu.txt" 2>&1; ran=$?
   unset RHITEST_VERBOSE
   [ $ran -eq 0 ] || { tail -5 "$WORK/gpu.txt"; return 1; }
   # ([vulkan] a frame: B bytes of vertices and I of indices written, M
   # models, F faces and P particles drawn from what the GPU has. OpenGL's
   # are of the whole run, and its bytes are not counted)
   tr '\r' '\n' < "$WORK/gpu.txt" | grep -a -o "a frame: .* what the GPU has\|\[opengl\] drew .* what the GPU has" | head -1 > "$WORK/gpu_said.txt"
   echo "core: $(cat "$WORK/gpu_said.txt")"
   sed 's/\[opengl\] drew/0 0/; s/[^0-9 ]//g' "$WORK/gpu_said.txt" | awk '
      NF >= 5 && $1 < 100000 && $2 < 60000 && $3 >= 20 && $4 >= 1000 && $5 >= 50 { ok = 1 } END { exit !ok }' \
      || { echo "the level is not drawn from the GPU"; return 1; }
   same "${pic}arrays.rgba" "$pic.rgba" 960 544 $mean $apart
}

shaders() {
   cc -std=c89 -pedantic -Wall -Wextra -Werror -Wno-long-long -Itools/shadergen tools/shadergen/shadergen.c \
      tools/shadergen/spirv_gen.c tools/shadergen/dxbc_gen.c tools/shadergen/dxil_gen.c \
      tools/shadergen/d3d9_gen.c tools/shadergen/air_gen.c tools/shadergen/vertex_ir.c -o "$WORK/shadergen" \
      || { fails=$((fails + 1)); return; }
   check "shaders: the committed bytecode is the generator's" "$WORK/shadergen" check ref_gl/rhi/shaders
   check "shaders: the committed DKSH is of the committed GLSL" sh tools/shadergen/deko3d.sh check
   mkdir -p "$WORK/blobs"
   "$WORK/shadergen" dump "$WORK/blobs"
   if command -v spirv-val > /dev/null; then
      for f in "$WORK"/blobs/*.spv; do check "shaders: spirv-val $(basename "$f")" spirv-val --target-env vulkan1.0 "$f"; done
   fi
   if command -v vkd3d-compiler > /dev/null; then
      for f in "$WORK"/blobs/*.dxbc; do check "shaders: vkd3d reads $(basename "$f")" vkd3d-compiler -x dxbc-tpf -b spirv-binary "$f" -o "$f.spv"; done
   fi
   if [ -n "${DXV:-}" ]; then
      for f in "$WORK"/blobs/*.dxil; do check "shaders: dxv $(basename "$f")" "$DXV" "$f"; done
   fi
   # (Metal's: the bitcode in each library, for iOS and for macOS)
   dis=${LLVM_DIS:-$(command -v llvm-dis || command -v llvm-dis-18 || command -v llvm-dis-17 || command -v llvm-dis-19 || true)}
   if [ -n "$dis" ]; then
      for f in "$WORK"/blobs/*.air.bc; do check "shaders: llvm-dis reads $(basename "$f")" "$dis" -o /dev/null "$f"; done
   fi
   if [ -n "${OPT35:-}" ]; then
      for f in "$WORK"/blobs/*.air.bc; do check "shaders: LLVM 3.5 verifies $(basename "$f")" "$OPT35" -verify -o /dev/null "$f"; done
   fi
}

references() { # OpenGL's pictures of the scene, and of the core
   [ -x "$WORK/host_gl" ] && return 0
   cc -O1 -Wall -DSCENE_REAL_GL -D__LIBRETRO__ $INC $T/host_gl.c $T/scene.c $T/qgl_defs.c -o "$WORK/host_gl" -lOSMesa -lm -ldl || return 1
   for step in 0 2 3; do "$WORK/host_gl" "$WORK/gl$step.rgba" $step || return 1; done
   python3 $T/make_pak.py "$WORK/data" && python3 $T/make_pak.py "$WORK/console" console || return 1
   # (the mission packs: the same data in a directory of the pack's name,
   # beside the base game's; and a set that saves the game and loads it)
   python3 $T/make_pak.py "$WORK/save" save || return 1
   python3 $T/make_pak.py "$WORK/longline" longline || return 1
   python3 $T/make_pak.py "$WORK/door" door || return 1
   python3 $T/make_pak.py "$WORK/heavy" heavy || return 1
   for busy in busy busyarrays still stillarrays; do python3 $T/make_pak.py "$WORK/$busy" $busy || return 1; done
   python3 $T/unalign_bsp.py "$WORK/data/baseq2/pak0.pak" "$WORK/unaligned" || return 1
   for film in cin cincut cinheader; do python3 $T/make_pak.py "$WORK/$film" $film || return 1; done
   for link in linkhost linkjoin linkjoin1 linkjoin2 linkcoop linkcoopsave linkidle linkmenu menustart hub; do python3 $T/make_pak.py "$WORK/$link" $link || return 1; done
   for game in $GAMES; do
      [ $game = baseq2 ] && continue
      mkdir -p "$WORK/data/$game" "$WORK/save/$game"
      cp "$WORK/data/baseq2/pak0.pak" "$WORK/data/$game/" && cp "$WORK/save/baseq2/pak0.pak" "$WORK/save/$game/" || return 1
   done
}

logs() { # logs TEXT COMMAND...: the core's log has TEXT in it
   text=$1; shift
   RHITEST_VERBOSE=1 "$@" > "$WORK/log.txt" 2>&1 || { tail -5 "$WORK/log.txt"; return 1; }
   grep -a -q "$text" "$WORK/log.txt" || { echo "no \"$text\" in the core's log"; return 1; }
   grep -a "^core:" "$WORK/log.txt"
}

saved() { # saved DIR: a game was saved there, and loading it made it the current one
   [ -f "$1/rhitest/server.ssv" ] && cmp -s "$1/rhitest/server.ssv" "$1/current/server.ssv"
}

state_whole() { # state_whole FRAMES [GAME]: every variable that a frame changes is in a state, or is known not to be (state_ignore.txt)
   # (a sanitizer has what lies between them guarded, and it cannot be read)
   [ -z "${LD_PRELOAD:-}" ] || { env RHITEST_SAVES="$WORK/state.dir" "$WORK/host_state" "$CORE" "$WORK/fight/${2:-baseq2}/pak0.pak" "$1" replay 60; return; }
   env RHITEST_DUMP="$WORK/state" RHITEST_SAVES="$WORK/state.dir" "$WORK/host_state" "$CORE" "$WORK/fight/${2:-baseq2}/pak0.pak" "$1" replay 60 || return 1
   python3 $T/state_diff.py "$CORE" "$WORK/state" $T/state_ignore.txt
}

link_ahead() { # link_ahead N: what two consoles show N frames ahead is what they show then
   for data in linkhost linkjoin; do MAKE_PAK_QUIET=1 python3 $T/make_pak.py "$WORK/quiet.$data" $data || return 1; done
   for n in 0 $1; do
      RHITEST_MOVE=1 RHITEST_AHEAD=$n RHITEST_LIST="$WORK/link_$n.txt" "$WORK/host_link" "$WORK/link_a.so" "$WORK/link_b.so" "$WORK/quiet.linkhost/baseq2/pak0.pak" "$WORK/quiet.linkjoin/baseq2/pak0.pak" play || return 1
   done
   # (every 20th frame the players do something else, which no frame ahead of
   # it knows of; nor does it what the other sends then, a few frames on)
   python3 - "$WORK/link_0.txt" "$WORK/link_$1.txt" $1 <<'END'
import sys
plain, ahead = ({int(l.split()[0]): l.split()[1:] for l in open(f)} for f in sys.argv[1:3])
n = int(sys.argv[3])
seen = [(i, c) for i in ahead for c in (0, 1) if i in plain and i > 60 + n and i % 20 >= n]
bad = [(i, c) for i, c in seen if plain[i][c] != ahead[i][c]]
print("link: %d frames ahead, %d of %d pictures are others" % (n, len(bad), len(seen)))
sys.exit(len(bad) > 4 or len(seen) < 100)
END
}
session_kept() { # session_kept GAME HOST JOIN AT [MODE]: a state of two consoles is written, and loaded by two that are in no game
   rm -f "$WORK/session.state"
   session ${5:-play} "$2/$1" "$3/$1" RHITEST_SAVE=$4:"$WORK/session.state" && [ -s "$WORK/session.state" ] || return 1
   for how in RHITEST_AHEAD=0 RHITEST_AHEAD=2 RHITEST_LINK_ORDER=1; do
      session play "linkidle/$1" "linkidle/$1" RHITEST_LOAD=5:"$WORK/session.state" $how || return 1
   done
}
session_back() { # session_back HOST JOIN SAVED LOADED MODE [HOW]: ...and loaded by the same two, which are not where they were
   rm -f "$WORK/session.state"
   case $5 in coop) how=coop;; *) how=play;; esac
   [ -z "${6:-}" ] || how=play
   session $how "$1/baseq2" "$2/baseq2" RHITEST_SAVE=$3:"$WORK/session.state" && [ -s "$WORK/session.state" ] || return 1
   for how in RHITEST_AHEAD=0 RHITEST_AHEAD=2; do
      session $5 "$1/baseq2" "$2/baseq2" RHITEST_LOAD=$4:"$WORK/session.state" $how ${6:-} || return 1
   done
}
session_damaged() { # one of a session with a byte changed is taken by nobody
   session play linkhost/baseq2 linkjoin/baseq2 RHITEST_SAVE=120:"$WORK/session.state" || return 1
   for n in 1 2 3 4 5 6 7 8 9 10 11 12; do
      session play linkhost/baseq2 linkjoin/baseq2 RHITEST_LOAD=100:"$WORK/session.state" RHITEST_LOAD_BAD=$n || return 1
   done
}
session_film() { # both are in a film on the way to a level (buttons would end it)
   rm -f "$WORK/session.state"
   env RHITEST_SAVE=140:"$WORK/session.state" "$WORK/host_link" "$WORK/link_a.so" "$WORK/link_b.so" "$WORK/linkfilm/baseq2/pak0.pak" "$WORK/linkjoin/baseq2/pak0.pak" play
   [ -s "$WORK/session.state" ] || return 1
   for how in RHITEST_AHEAD=0 RHITEST_AHEAD=2; do
      # (the joiner's menu was over his: the pictures are no measure)
      env RHITEST_LOAD_ALIKE=0 RHITEST_LOAD=5:"$WORK/session.state" $how "$WORK/host_link" "$WORK/link_a.so" "$WORK/link_b.so" \
         "$WORK/linkidle/baseq2/pak0.pak" "$WORK/linkidle/baseq2/pak0.pak" play || return 1
   done
}
session_three() {
   rm -f "$WORK/session.state"
   third="$WORK/link_c.so $WORK/linkjoin2/baseq2/pak0.pak"
   session three linkhost/baseq2 linkjoin/baseq2 RHITEST_SAVE=200:"$WORK/session.state" && [ -s "$WORK/session.state" ] \
      && third="$WORK/link_c.so $WORK/linkidle/baseq2/pak0.pak" \
      && session three linkidle/baseq2 linkidle/baseq2 RHITEST_LOAD=5:"$WORK/session.state"
}
session() { # session MODE HOST JOIN NAME=VALUE...: with "three" there is $third too
   way=$1; host=$2; join=$3; shift 3
   env RHITEST_MOVE=2 "$@" "$WORK/host_link" "$WORK/link_a.so" "$WORK/link_b.so" "$WORK/$host/pak0.pak" "$WORK/$join/pak0.pak" \
      $way $([ $way != three ] || echo $third)
}
state_kept() { # state_kept FRAMES [GAME]: a state is written, and loaded by another run of the core, which has none of its files
   rm -rf "$WORK/state.a" "$WORK/state.b"; mkdir -p "$WORK/state.a" "$WORK/state.b"
   RHITEST_SAVES="$WORK/state.a" "$WORK/host_state" "$CORE" "$WORK/fight/${2:-baseq2}/pak0.pak" "$1" save "$WORK/kept.state" || return 1
   RHITEST_SAVES="$WORK/state.b" "$WORK/host_state" "$CORE" "$WORK/fight/${2:-baseq2}/pak0.pak" 30 load "$WORK/kept.state" || return 1
   # (the player's own saved games are none of a state's business)
   [ "$(ls "$WORK/state.b/${2:-baseq2}/save" | tr '\n' ' ')" = "current save0 " ]
}

film_ahead() { # film_ahead: a film's pictures and sound are the same with frames run ahead
   for n in 0 1; do
      RHITEST_IDLE=1 "$WORK/host_state" "$CORE" "$WORK/cin/baseq2/pak0.pak" 5 list $n > "$WORK/list.$n" || return 1
      # (each picture once: the next is there a frame sooner)
      awk '$1 == "shown" && $3 != last { print last = $3 }' "$WORK/list.$n" | head -12 | tail -8 > "$WORK/list.$n.u"
   done
   [ -s "$WORK/list.0.u" ] && cmp "$WORK/list.0.u" "$WORK/list.1.u"
}

film_smacker() { # one of Heretic II's, whose frames are what changes: each is another picture, and the same as without the state
   mkdir -p "$WORK/smk" && MAKE_PAK_QUIET=1 python3 $T/make_pak.py "$WORK/smk" h2base && mkdir -p "$WORK/smk/base/video" || return 1
   cc -O1 -I. tools/codectest/smktest.c client/smacker.c -o "$WORK/smktest" -lm && "$WORK/smktest" "$WORK/smk/base/video/Intro.smk" 60 || return 1
   echo 'alias d1 "map intro.smk+box"' > "$WORK/smk/base/autoexec.cfg"
   pak="$WORK/smk/base/Htic2-0.pak"
   in_film "$WORK/host_state" "$CORE" "$pak" 120 list 0 > "$WORK/smk.1" && in_film "$WORK/host_state" "$CORE" "$pak" 120 save "$WORK/smk.state" \
      && in_film RHITEST_SHOWN=1 "$WORK/host_state" "$CORE" "$pak" 300 load "$WORK/smk.state" > "$WORK/smk.2" || return 1
   for n in 1 2; do awk '$1 == "shown" && $3 != last { print last = $3 }' "$WORK/smk.$n" > "$WORK/smk.$n.u"; done
   # (the first is the one that is up, the last ones are the level's)
   sed -n '2,25p' "$WORK/smk.1.u" > "$WORK/smk.want"
   grep -A 23 -x -F "$(head -1 "$WORK/smk.want")" "$WORK/smk.2.u" | cmp - "$WORK/smk.want"
}
state_dead() {
   dead() { env RHITEST_VERBOSE=1 "$@" 2>&1; }
   rm -rf "$WORK/dead.a" "$WORK/dead.b"; mkdir -p "$WORK/dead.a" "$WORK/dead.b"
   pak="$WORK/beaten/baseq2/pak0.pak"
   dead RHITEST_IDLE=1 RHITEST_PICTURE="$WORK/dead.1" RHITEST_SAVES="$WORK/dead.a" "$WORK/host_state" "$CORE" "$pak" 1000 save "$WORK/dead.state" > "$WORK/dead.txt" || return 1
   grep -a -q "unnamed died" "$WORK/dead.txt" || { echo "the player lives"; return 1; }
   dead RHITEST_IDLE=1 RHITEST_PICTURE="$WORK/dead.2" RHITEST_SAVES="$WORK/dead.b" "$WORK/host_state" "$CORE" "$pak" 20 load "$WORK/dead.state" > "$WORK/dead.txt" || return 1
   # (he lies where he lay, and does not die again)
   grep -a -q "unnamed died" "$WORK/dead.txt" && { echo "the player lived, and died"; return 1; }
   python3 - "$WORK/dead.1" "$WORK/dead.2" <<'END' || return 1
import sys
a, b = (open(f, 'rb').read() for f in sys.argv[1:3])
def cell(p, x, y): # (a sixteenth of the picture: its green)
    v = [p[((y * 68 + j) * 480 + x * 120 + i) * 4 + 1] for j in range(0, 68, 4) for i in range(0, 120, 4)]
    return sum(v) / len(v)
d = sum(abs(cell(a, x, y) - cell(b, x, y)) for x in range(4) for y in range(4)) / 16
print('dead: %.1f unlike' % d)
sys.exit(d > 16)
END
   # (a button has him pick a saved game, as ever: the level begins again)
   dead RHITEST_SAVES="$WORK/dead.b" "$WORK/host_state" "$CORE" "$pak" 90 load "$WORK/dead.state" > "$WORK/dead.txt" || return 1
   grep -a -q "Loading game" "$WORK/dead.txt" || { echo "no game is loaded"; return 1; }
}
states() { # the frontend's save states (qcommon/savestate.c)
   cc -O1 -Wall -Ilibretro-common/include $T/host_state.c -o "$WORK/host_state" -ldl || { fails=$((fails + 1)); return; }
   python3 $T/make_pak.py "$WORK/fight" fight && python3 $T/make_pak.py "$WORK/cin" cin || { fails=$((fails + 1)); return; }
   mkdir -p "$WORK/state.dir"
   on() { env RHITEST_SAVES="$WORK/state.dir" "$WORK/host_state" "$CORE" "$WORK/fight/baseq2/pak0.pak" "$@"; }
   check "states: played again from one, all is the same" on 100 replay 60
   check "states: ...in the next level too" on 700 replay 200
   check "states: ...at 120 frames a second" env RHITEST_FPS=120 RHITEST_SAVES="$WORK/state.dir" "$WORK/host_state" "$CORE" "$WORK/fight/baseq2/pak0.pak" 300 replay 100
   check "states: they have all that a frame changes" state_whole 100
   check "states: ...later on as well" state_whole 700
   check "states: ...with a menu open that was not up" env RHITEST_MENU=1 RHITEST_SAVES="$WORK/state.dir" "$WORK/host_state" "$CORE" "$WORK/fight/baseq2/pak0.pak" 210 replay 60
   check "states: a frame run ahead is what comes" on 200 ahead 1
   check "states: ...and four" on 700 ahead 4
   check "states: ...not in a film, which goes on as it does" film_ahead
   check "states: gone back a frame at a time" on 200 rewind 200
   check "states: ...no further than to where the level began" env RHITEST_LEAST=100 RHITEST_SAVES="$WORK/state.dir" "$WORK/host_state" "$CORE" "$WORK/fight/baseq2/pak0.pak" 300 rewind 400
   # (Capture the Flag has data of its own - teams, flags, the menu)
   python3 $T/make_pak.py "$WORK/flags" flags && mkdir -p "$WORK/fight/ctf" && cp "$WORK/flags/baseq2/pak0.pak" "$WORK/fight/ctf/" || fails=$((fails + 1))
   in_ctf() { env RHITEST_SAVES="$WORK/state.dir" "$WORK/host_state" "$CORE" "$WORK/fight/ctf/pak0.pak" "$@"; }
   check "states: ctf, played again from one, with all that a frame changes" state_whole 100 ctf
   check "states: ctf, ...later on, in a team" state_whole 700 ctf
   check "states: ctf, ...run ahead" in_ctf 160 ahead 2
   check "states: ctf, ...gone back a frame at a time" in_ctf 300 rewind 200
   check "states: ctf, ...loaded by another run of the core" state_kept 700 ctf
   for game in rogue xatrix zaero; do
      mkdir -p "$WORK/fight/$game" && cp "$WORK/fight/baseq2/pak0.pak" "$WORK/fight/$game/"
      in_pack() { env RHITEST_SAVES="$WORK/state.dir" "$@"; }
      check "states: $game, played again from one" in_pack "$WORK/host_state" "$CORE" "$WORK/fight/$game/pak0.pak" 100 replay 60
      check "states: $game, ...it has all that a frame changes" state_whole 100 $game
      check "states: $game, ...and a frame is run ahead" in_pack "$WORK/host_state" "$CORE" "$WORK/fight/$game/pak0.pak" 100 ahead 2
      check "states: $game, ...loaded by another run of the core" state_kept 200 $game
   done
   # (Heretic II's and Soldier of Fortune's: spells, scripts, people who look for
   # the player, effects)
   for mode in h2spell h2scene h2lead sofalarm sofscene sofdekker sofeffect sofscope soflean sofkneel sofleg sofwrithe sofaside sofface sofheels soffoe sofshove soflit sofpasses sofchair softruck sofstand soffish softv; do
      lean=; [ $mode != soflean ] || lean=RHITEST_LEAN=1
      MAKE_PAK_QUIET=1 python3 $T/make_pak.py "$WORK/fight.$mode" $mode || { fails=$((fails + 1)); continue; }
      in_mode() { env RHITEST_SAVES="$WORK/state.dir" ${dump:-} $lean "$WORK/host_state" "$CORE" "$(ls "$WORK/fight.$mode"/base/*.pak)" "$@"; }
      mode_whole() {
         [ -z "${LD_PRELOAD:-}" ] || { in_mode 160 replay 30; return; }
         dump="RHITEST_DUMP=$WORK/state"; in_mode 160 replay 30; set -- $?; dump=
         [ $1 = 0 ] && python3 $T/state_diff.py "$CORE" "$WORK/state" $T/state_ignore.txt
      }
      mode_kept() { in_mode 200 save "$WORK/kept.state" && RHITEST_IDLE=1 in_mode 20 load "$WORK/kept.state"; }
      check "states: $mode, played again from one, with all that a frame changes" mode_whole
      check "states: $mode, ...run ahead" in_mode 160 ahead 2
      case $mode in *scene) ;; *) check "states: $mode, ...loaded by another run of the core" mode_kept;; esac
   done
   check "states: loaded by another run of the core" state_kept 200
   check "states: ...in the second level, with the first behind it" state_kept 900
   check "states: ...the first is in it" [ -f "$WORK/state.b/baseq2/save/current/box.sav" ]
   # (a player who lies dead, which no saved game of his own has)
   python3 $T/make_pak.py "$WORK/beaten" beaten || fails=$((fails + 1))
   check "states: ...of a dead player, who is still dead, and can load a game" state_dead
   check "states: ...a dead player's frames are run ahead" env RHITEST_IDLE=1 RHITEST_SAVES="$WORK/state.dir" "$WORK/host_state" "$CORE" "$WORK/beaten/baseq2/pak0.pak" 1000 ahead 2
   # (a film is played again from where it was)
   in_film() { env RHITEST_IDLE=1 RHITEST_SAVES="$WORK/state.dir" "$@"; }
   film_kept() { # film_kept FRAMES
      in_film RHITEST_KEEP="$WORK/film.state" "$WORK/host_state" "$CORE" "$WORK/cin/baseq2/pak0.pak" $1 film 100 || return 1
      for n in 1 12 200 500; do in_film "$WORK/host_state" "$CORE" "$WORK/cin/baseq2/pak0.pak" $n filmed "$WORK/film.state" || return 1; done
   }
   check "states: a film goes on where it was: while it is on, when it is over, in another run" film_kept 60
   check "states: ...near its end" film_kept 150
   check "states: ...Heretic II's" film_smacker
   check "states: damaged ones do no harm" on 300 damage
}

state_data() { # what drawn_states plays
   for mode in fight h2lead sofalarm sofeffect; do
      MAKE_PAK_QUIET=1 python3 $T/make_pak.py "$WORK/fight.$mode" $mode || fails=$((fails + 1))
   done
}

drawn_states() { # drawn_states NAME HOST...: with states saved and loaded, and with frames run ahead, a renderer draws what it draws without
   on=$1; shift
   for mode in fight h2lead sofalarm sofeffect; do
      pak=$(cd "$WORK/fight.$mode" && ls base*/*.pak)
      drawn() { out=$1; count=$2; shift 2; "$@" "$out" $count $MODE "$GAMECORE" "$GAMEROOT/fight.$mode/$pak"; }
      drawn "$WORK/st_0.rgba" 120 "$@" > "$WORK/st.txt" 2>&1 && drawn "$WORK/st_2.rgba" 122 "$@" > "$WORK/st.txt" 2>&1 \
         || { echo "FAIL  states on $on: $mode"; tail -5 "$WORK/st.txt"; fails=$((fails + 1)); continue; }
      rm -f "$WORK/st_s.rgba" "$WORK/st_a.rgba"
      RHITEST_STATE=20; export RHITEST_STATE
      check "states on $on: $mode, saved and loaded" drawn "$WORK/st_s.rgba" 120 "$@"
      unset RHITEST_STATE; RHITEST_AHEAD=2; export RHITEST_AHEAD
      check "states on $on: $mode, run ahead" drawn "$WORK/st_a.rgba" 120 "$@"
      unset RHITEST_AHEAD
      check "states on $on: $mode, ...loaded, the picture is the same" same "$WORK/st_0.rgba" "$WORK/st_s.rgba" 960 544 0.05 0.001
      check "states on $on: $mode, ...run ahead, it is the one to come" same "$WORK/st_2.rgba" "$WORK/st_a.rgba" 960 544 0.5 0.005
   done
}

games() { # games NAME HOST...: every game module in the core starts, saves and loads
   on=$1; shift
   for game in $GAMES; do
      check "core on $on: $game is run by its own game module" logs "game module $game " "$@" "$WORK/game_$game.rgba" 120 $MODE "$GAMECORE" "$GAMEROOT/data/$game/pak0.pak"
      # (Capture the Flag is played against others, and has no saved games)
      [ $game = ctf ] && continue
      rm -rf "$WORK/save_$game.rgba.dir"
      check "core on $on: $game, a game saved and loaded" "$@" "$WORK/save_$game.rgba" 330 $MODE "$GAMECORE" "$GAMEROOT/save/$game/pak0.pak"
      check "core on $on: $game, ...the save was read back" saved "$WORK/save_$game.rgba.dir/$game/save"
      # (later in the room's time: its water and particles have moved on)
      check "core on $on: $game, ...and the room is drawn again" same "$WORK/game_$game.rgba" "$WORK/save_$game.rgba" 960 544 1.5 0.01
   done
}

linux() {
   CORE=${CORE_SO:-$ROOT/vitaquake2_libretro.so}
   cc -std=c89 -pedantic -Wall -Wextra -Werror -Wno-long-long -O1 $INC $T/pool.c -o "$WORK/pool" || { fails=$((fails + 1)); return; }
   check "textures' places in the GPU's memory" "$WORK/pool"
   cc -Wall -O1 -D__LIBRETRO__ $INC -Ilibretro -I. $T/floors.c ref_common/r_floors.c -o "$WORK/floors" -lm || { fails=$((fails + 1)); return; }
   check "the floors a shadow is laid on" "$WORK/floors"
   references || { echo "FAIL  linux: OpenGL's pictures could not be made (libOSMesa?)"; fails=$((fails + 1)); return; }
   cc -O1 -Wall -D__LIBRETRO__ -DHAVE_VULKAN $INC $T/host_vulkan.c $T/scene.c $T/qgl_defs.c ref_gl/rhi/rhi_qgl.c \
      ref_gl/rhi/rhi_vulkan.c -o "$WORK/host_vulkan" -ldl -lm || { fails=$((fails + 1)); return; }
   # (the layer's manifest: validation where it is installed)
   if ls /usr/share/vulkan/explicit_layer.d/VkLayer_khronos_validation.json > /dev/null 2>&1; then
      RHITEST_VALIDATE=1; export RHITEST_VALIDATE
   fi
   check "vulkan: scene" "$WORK/host_vulkan" "$WORK/vk0.rgba" 1
   check "vulkan: scene is OpenGL's" same "$WORK/gl0.rgba" "$WORK/vk0.rgba" 320 240 0.5 0.005
   check "vulkan: scene, 4 frames over the sync indices" "$WORK/host_vulkan" "$WORK/vk3.rgba" 4
   check "vulkan: ...is OpenGL's" same "$WORK/gl3.rgba" "$WORK/vk3.rgba" 320 240
   check "vulkan: scene for an upscaler, motion vectors" "$WORK/host_vulkan" "$WORK/vk2u.rgba" 3 upscaler
   check "vulkan: ...is OpenGL's but for the jitter" same "$WORK/gl2.rgba" "$WORK/vk2u.rgba" 320 240 3 0.06
   if [ ! -f "$CORE" ]; then
      echo "FAIL  linux: no core at $CORE (make, or CORE_SO=)"; fails=$((fails + 1)); return
   fi
   # (a sanitizer build pads its data: measured on a plain one only)
   [ -n "${LD_PRELOAD:-}" ] || check "core: static memory stays under 24 MB" static_memory "$CORE" 24
   check "core on OpenGL: the room" env RHITEST_RENDERER=opengl "$WORK/host_gl" "$WORK/core_gl.rgba" 120 "$CORE" "$WORK/data/baseq2/pak0.pak"
   # (the blaster fired at the wall: the sparks of the impact, which the
   # Windows build draws in the same places - see windows)
   python3 $T/make_pak.py "$WORK/fire" fire || return 1
   check "core on OpenGL: the blaster fired at the wall" env RHITEST_RENDERER=opengl "$WORK/host_gl" "$WORK/fire_gl.rgba" 120 "$CORE" "$WORK/fire/baseq2/pak0.pak"
   check "core on Vulkan: the blaster fired at the wall" "$WORK/host_vulkan" "$WORK/fire_vk.rgba" 120 plain "$CORE" "$WORK/fire/baseq2/pak0.pak"
   check "core on Vulkan: ...is the core's OpenGL picture, spark for spark" same "$WORK/fire_gl.rgba" "$WORK/fire_vk.rgba" 960 544 0.2 0.001
   check "core on Vulkan: the room, a context lost on the way" env RHITEST_AUDIO=900 "$WORK/host_vulkan" "$WORK/core_vk.rgba" 120 plain "$CORE" "$WORK/data/baseq2/pak0.pak"
   check "core on Vulkan: ...is the core's OpenGL picture" same "$WORK/core_gl.rgba" "$WORK/core_vk.rgba" 960 544 0.5 0.005
   # (Heretic II's files - .m8 walls and skins, .fm models - for the room's
   # own: the room is the same room)
   python3 $T/make_pak.py "$WORK/h2" h2 || fails=$((fails + 1))
   check "core on OpenGL: the room of Heretic II's files (.m8, .fm)" env RHITEST_RENDERER=opengl "$WORK/host_gl" "$WORK/core_h2gl.rgba" 120 "$CORE" "$WORK/h2/baseq2/pak0.pak"
   check "core on OpenGL: ...is the room" same "$WORK/core_gl.rgba" "$WORK/core_h2gl.rgba" 960 544 0.5 0.005
   check "core on Vulkan: the room of Heretic II's files (.m8, .fm)" "$WORK/host_vulkan" "$WORK/core_h2vk.rgba" 120 plain "$CORE" "$WORK/h2/baseq2/pak0.pak"
   check "core on Vulkan: ...is the room" same "$WORK/core_vk.rgba" "$WORK/core_h2vk.rgba" 960 544 0.5 0.005
   # (Soldier of Fortune's: the level in its version of the format, with half
   # the light samples, and 32-bit walls)
   python3 $T/make_pak.py "$WORK/sof46" sof46 && python3 $T/make_pak.py "$WORK/sof" sof && python3 $T/make_pak.py "$WORK/sofbare" sofbare || fails=$((fails + 1))
   check "core on OpenGL: the room of Soldier of Fortune's files (version 46, .m32)" env RHITEST_RENDERER=opengl "$WORK/host_gl" "$WORK/core_sofgl.rgba" 120 "$CORE" "$WORK/sof46/baseq2/pak0.pak"
   check "core on OpenGL: ...is the room" same "$WORK/core_gl.rgba" "$WORK/core_sofgl.rgba" 960 544 0.5 0.005
   check "core on Vulkan: the room of Soldier of Fortune's files (version 46, .m32)" "$WORK/host_vulkan" "$WORK/core_sofvk.rgba" 120 plain "$CORE" "$WORK/sof46/baseq2/pak0.pak"
   check "core on Vulkan: ...is the room" same "$WORK/core_vk.rgba" "$WORK/core_sofvk.rgba" 960 544 0.5 0.005
   check "core on OpenGL: Soldier of Fortune's own layout and models (.ghb)" env RHITEST_RENDERER=opengl "$WORK/host_gl" "$WORK/sof_gl.rgba" 120 "$CORE" "$WORK/sof/base/pak0.pak"
   check "core on Vulkan: Soldier of Fortune's own layout and models (.ghb)" "$WORK/host_vulkan" "$WORK/sof_vk.rgba" 120 plain "$CORE" "$WORK/sof/base/pak0.pak"
   check "core on Vulkan: ...is OpenGL's picture" same "$WORK/sof_gl.rgba" "$WORK/sof_vk.rgba" 960 544 1.0 0.01
   # (the panel is as bright as the original has it: Heretic II's as its
   # sample is, 40, and Soldier of Fortune's where 40 is on its curve, 55.
   # And lamps shine on a figure from where they are, the light about it
   # being three fifths then; the sun does not, nor one that is too large)
   check "core on OpenGL: Soldier of Fortune's walls are as light as it has them" colour "$WORK/sof_gl.rgba" 960 544 55 0 55 30000
   python3 $T/make_pak.py "$WORK/h2out" h2out && python3 $T/make_pak.py "$WORK/soflamp" soflamp || fails=$((fails + 1))
   check "core on OpenGL: Heretic II's level" env RHITEST_RENDERER=opengl "$WORK/host_gl" "$WORK/h2out_gl.rgba" 120 "$CORE" "$WORK/h2out/base/Htic2-0.pak"
   check "core on OpenGL: ...its walls are as light as it has them" colour "$WORK/h2out_gl.rgba" 960 544 40 0 40 20000
   # (the wall of water is as light as the floor under it, and no more)
   check "core on OpenGL: ...and so is their water" colour "$WORK/sof_gl.rgba" 960 544 174 3 86 18000
   check "core on OpenGL: a figure with no lamp by it" colour "$WORK/sof_gl.rgba" 960 544 214 45 218 28000 33000
   check "core on OpenGL: lamps by a figure" env RHITEST_RENDERER=opengl "$WORK/host_gl" "$WORK/lamp_gl.rgba" 120 "$CORE" "$WORK/soflamp/base/pak0.pak"
   check "core on OpenGL: ...shine on it" colour "$WORK/lamp_gl.rgba" 960 544 128 27 218 28000 33000
   check "core on Vulkan: lamps by a figure" "$WORK/host_vulkan" "$WORK/lamp_vk.rgba" 120 plain "$CORE" "$WORK/soflamp/base/pak0.pak"
   check "core on Vulkan: ...as on OpenGL" same "$WORK/lamp_gl.rgba" "$WORK/lamp_vk.rgba" 960 544 1.0 0.01
   # (its effects: one that stays, one that falls and leaves a trail, and
   # what comes of it where it lands: something lying there and a mark)
   python3 $T/make_pak.py "$WORK/sofeffect" sofeffect || fails=$((fails + 1))
   check "core on OpenGL: Soldier of Fortune's effects" env RHITEST_RENDERER=opengl "$WORK/host_gl" "$WORK/eft_gl.rgba" 200 "$CORE" "$WORK/sofeffect/base/pak0.pak"
   effects "core on OpenGL" "$WORK/eft_gl.rgba" 178 146 206
   check "core on Vulkan: Soldier of Fortune's effects" "$WORK/host_vulkan" "$WORK/eft_vk.rgba" 200 plain "$CORE" "$WORK/sofeffect/base/pak0.pak"
   effects "core on Vulkan" "$WORK/eft_vk.rgba" 178 146 206
   # (an arm that is shot off somebody, and what is under it)
   python3 $T/make_pak.py "$WORK/sofarm" sofarm || fails=$((fails + 1))
   check "core on OpenGL: an arm flies" env RHITEST_PAD=150:13:20 RHITEST_RENDERER=opengl "$WORK/host_gl" "$WORK/arm_gl.rgba" 170 "$CORE" "$WORK/sofarm/base/pak0.pak"
   check "core on OpenGL: ...his stump is seen" colour "$WORK/arm_gl.rgba" 960 544 224 0 0 1900 3500
   check "core on OpenGL: ...and the arm's own end" colour "$WORK/arm_gl.rgba" 960 544 0 0 255 800 2000
   check "core on Vulkan: an arm flies" env RHITEST_PAD=150:13:20 "$WORK/host_vulkan" "$WORK/arm_vk.rgba" 170 plain "$CORE" "$WORK/sofarm/base/pak0.pak"
   check "core on Vulkan: ...as on OpenGL" same "$WORK/arm_gl.rgba" "$WORK/arm_vk.rgba" 960 544 1.0 0.01
   # (somebody whom a lamp behind him shines on, in red, and his shadow
   # before him; and neither when the game's own settings say so)
   python3 $T/make_pak.py "$WORK/sofshine" sofshine || fails=$((fails + 1))
   check "core on OpenGL: what shines, and a shadow" env RHITEST_RENDERER=opengl "$WORK/host_gl" "$WORK/shine_gl.rgba" 120 "$CORE" "$WORK/sofshine/base/pak0.pak"
   check "core on OpenGL: ...he shines" colour "$WORK/shine_gl.rgba" 960 544 154 124 92 26000 33000
   check "core on OpenGL: ...his shadow is on the floor" colour "$WORK/shine_gl.rgba" 960 544 31 25 0 3000 4300 360 512 240 32
   # (what the shadows are drawn from is lost with the context)
   check "core on Vulkan: what shines, and a shadow, a context lost on the way" "$WORK/host_vulkan" "$WORK/shine_vk.rgba" 120 plain "$CORE" "$WORK/sofshine/base/pak0.pak"
   check "core on Vulkan: ...as on OpenGL" same "$WORK/shine_gl.rgba" "$WORK/shine_vk.rgba" 960 544 1.0 0.01
   printf 'set ghl_shadows 0\nset ghl_specular 0\n' > "$WORK/sofshine/base/autoexec.cfg"
   check "core on OpenGL: neither of them" env RHITEST_RENDERER=opengl "$WORK/host_gl" "$WORK/dull_gl.rgba" 120 "$CORE" "$WORK/sofshine/base/pak0.pak"
   check "core on OpenGL: ...he does not shine" colour "$WORK/dull_gl.rgba" 960 544 154 124 92 0 0
   check "core on OpenGL: ...nor has he a shadow" colour "$WORK/dull_gl.rgba" 960 544 31 25 0 0 0 360 512 240 32
   # (the player looks down, on his own shadow, and has none when it is set so)
   python3 $T/make_pak.py "$WORK/sofself" sofself || fails=$((fails + 1))
   self_gl() { # self_gl HOST VALUE PICTURE [ARGUMENTS]
      printf 'set ghl_player_shadow %s\n+lookdown\n' $2 > "$WORK/sofself/base/autoexec.cfg"
      rm -rf "$WORK/sofself/base/save"
      env RHITEST_RENDERER=opengl "$WORK/$1" "$3" 150 ${4:-} "$CORE" "$WORK/sofself/base/pak0.pak"
   }
   check "core on OpenGL: the player's own shadow" self_gl host_gl 1 "$WORK/self_gl.rgba"
   check "core on OpenGL: ...and none" self_gl host_gl 0 "$WORK/noself_gl.rgba"
   check "core on OpenGL: Soldier of Fortune's health, all of it" colour "$WORK/noself_gl.rgba" 960 544 255 0 135 3000 3060
   check "core on OpenGL: ...the trays are up, with what he has" colour "$WORK/noself_gl.rgba" 960 544 255 135 0 43000 44000
   check "core on OpenGL: ...and no armor" colour "$WORK/noself_gl.rgba" 960 544 0 255 135 0 0
   check "core on OpenGL: ...is on the floor behind him" darker "$WORK/self_gl.rgba" "$WORK/noself_gl.rgba" 100000 140000
   check "core on Vulkan: the player's own shadow" self_gl host_vulkan 1 "$WORK/self_vk.rgba" plain
   check "core on Vulkan: ...as on OpenGL" same "$WORK/self_gl.rgba" "$WORK/self_vk.rgba" 960 544 1.0 0.01
   # (a hull in a box that is half holes, a gun that looks up from it, its
   # origin in a wall, and a crate that leans to one side)
   python3 $T/make_pak.py "$WORK/sofglass" sofglass || fails=$((fails + 1))
   check "core on OpenGL: a helicopter and what is on it" env RHITEST_RENDERER=opengl "$WORK/host_gl" "$WORK/glass_gl.rgba" 200 "$CORE" "$WORK/sofglass/base/pak0.pak"
   check "core on OpenGL: ...its gun is where it is, and lit" colour "$WORK/glass_gl.rgba" 960 544 41 186 247 6800 8000
   check "core on OpenGL: ...the hull is seen through the holes" colour "$WORK/glass_gl.rgba" 960 544 104 78 104 2000 2500 400 200 100 34
   check "core on OpenGL: ...the crate leans as the game has it" colour "$WORK/glass_gl.rgba" 960 544 214 51 218 8000 9200 170 260 160 135
   check "core on Vulkan: a helicopter and what is on it" "$WORK/host_vulkan" "$WORK/glass_vk.rgba" 200 plain "$CORE" "$WORK/sofglass/base/pak0.pak"
   check "core on Vulkan: ...as on OpenGL" same "$WORK/glass_gl.rgba" "$WORK/glass_vk.rgba" 960 544 1.0 0.01
   # (a room in a fog: what is near is seen through it, a crate stands in it,
   # and the wall it would end at is none)
   python3 $T/make_pak.py "$WORK/soffog" soffog && python3 $T/make_pak.py "$WORK/sofedge" sofedge || fails=$((fails + 1))
   check "core on OpenGL: Soldier of Fortune's fog" env RHITEST_RENDERER=opengl "$WORK/host_gl" "$WORK/fog_gl.rgba" 60 "$CORE" "$WORK/soffog/base/pak0.pak"
   check "core on OpenGL: ...hides what is far, and what stands there" colour "$WORK/fog_gl.rgba" 960 544 200 0 200 340000 420000
   check "core on OpenGL: ...less so what is near" colour "$WORK/fog_gl.rgba" 960 544 207 22 209 27000 34000
   check "core on Vulkan: Soldier of Fortune's fog" "$WORK/host_vulkan" "$WORK/fog_vk.rgba" 60 plain "$CORE" "$WORK/soffog/base/pak0.pak"
   check "core on Vulkan: ...as on OpenGL" same "$WORK/fog_gl.rgba" "$WORK/fog_vk.rgba" 960 544 1.0 0.01
   check "core on OpenGL: where a fog ends is no wall" env RHITEST_RENDERER=opengl "$WORK/host_gl" "$WORK/edge_gl.rgba" 60 "$CORE" "$WORK/sofedge/base/pak0.pak"
   check "core on OpenGL: ...what is behind it is seen" colour "$WORK/edge_gl.rgba" 960 544 255 0 128 120000 150000
   check "core on OpenGL: damaged levels with a fog" damaged "$WORK/host_gl" maps/box.bsp 24 soffog base
   # (a page of Soldier of Fortune's menus, before and after the context is
   # lost)
   python3 $T/make_pak.py "$WORK/sofpage" sofpage || fails=$((fails + 1))
   check "core on OpenGL: Soldier of Fortune's menus" env RHITEST_RENDERER=opengl "$WORK/host_gl" "$WORK/page_gl.rgba" 140 "$CORE" "$WORK/sofpage/base/pak0.pak"
   menu_page "core on OpenGL" "$WORK/page_gl.rgba"
   check "core on Vulkan: Soldier of Fortune's menus" "$WORK/host_vulkan" "$WORK/page_vk.rgba" 140 plain "$CORE" "$WORK/sofpage/base/pak0.pak"
   menu_page "core on Vulkan" "$WORK/page_vk.rgba"
   # (Heretic II: a fog that is over the level while the player has it, the
   # sky too; and a barrel whose skin is half a hole)
   python3 $T/make_pak.py "$WORK/h2fog" h2fog && python3 $T/make_pak.py "$WORK/h2holes" h2holes || fails=$((fails + 1))
   check "core on OpenGL: Heretic II's fog" env RHITEST_RENDERER=opengl "$WORK/host_gl" "$WORK/h2fog_gl.rgba" 200 "$CORE" "$WORK/h2fog/base/Htic2-0.pak"
   check "core on OpenGL: ...hides what is far, and the sky" colour "$WORK/h2fog_gl.rgba" 960 544 204 51 51 300000 350000
   check "core on Vulkan: Heretic II's fog" "$WORK/host_vulkan" "$WORK/h2fog_vk.rgba" 200 plain "$CORE" "$WORK/h2fog/base/Htic2-0.pak"
   check "core on Vulkan: ...as on OpenGL" same "$WORK/h2fog_gl.rgba" "$WORK/h2fog_vk.rgba" 960 544 1.0 0.01
   check "core on OpenGL: damaged levels with it" damaged "$WORK/host_gl" maps/box.bsp 24 h2fog base Htic2-0.pak
   check "core on OpenGL: a skin with a hole in it" env RHITEST_RENDERER=opengl "$WORK/host_gl" "$WORK/holes_gl.rgba" 200 "$CORE" "$WORK/h2holes/base/Htic2-0.pak"
   check "core on OpenGL: ...is seen through there" colour "$WORK/holes_gl.rgba" 960 544 223 65 26 0 400 440 300 110 80
   check "core on OpenGL: ...and not where there is none" colour "$WORK/holes_gl.rgba" 960 544 217 18 24 1200 2200 440 300 110 80
   check "core on Vulkan: a skin with a hole in it" "$WORK/host_vulkan" "$WORK/holes_vk.rgba" 200 plain "$CORE" "$WORK/h2holes/base/Htic2-0.pak"
   check "core on Vulkan: ...as on OpenGL" same "$WORK/holes_gl.rgba" "$WORK/holes_vk.rgba" 960 544 1.0 0.01
   python3 $T/make_pak.py "$WORK/h2base" h2base || fails=$((fails + 1))
   check "core on OpenGL: Heretic II's own layout (base/Htic2-0.pak, no palette)" env RHITEST_RENDERER=opengl "$WORK/host_gl" "$WORK/core_h2bgl.rgba" 120 "$CORE" "$WORK/h2base/base/Htic2-0.pak"
   # (Heretic II is seen from behind its player: the player's model is in
   # the picture, which is then not the room's own)
   h2_third() {
      grep -a -q "players/male/tris.md2" "$WORK/h2third.txt" || { echo "the player's model was not loaded"; return 1; }
      same "$WORK/core_gl.rgba" "$WORK/core_h2bgl.rgba" 960 544 3.0 0.03 > /dev/null 2>&1 && { echo "the picture is the room with nobody in it"; return 1; }
      return 0
   }
   # (...and the one core that is loaded plays both, one after the other)
   check "core on OpenGL: Quake II after Heretic II" env RHITEST_BEFORE="$WORK/h2base/base/Htic2-0.pak" RHITEST_RENDERER=opengl "$WORK/host_gl" "$WORK/core_aftergl.rgba" 120 "$CORE" "$WORK/data/baseq2/pak0.pak"
   check "core on OpenGL: ...is what it is by itself" cmp "$WORK/core_gl.rgba" "$WORK/core_aftergl.rgba"
   check "core on Vulkan: Quake II after Heretic II" env RHITEST_BEFORE="$WORK/h2base/base/Htic2-0.pak" "$WORK/host_vulkan" "$WORK/core_aftervk.rgba" 120 plain "$CORE" "$WORK/data/baseq2/pak0.pak"
   check "core on Vulkan: ...is what it is by itself" cmp "$WORK/core_vk.rgba" "$WORK/core_aftervk.rgba"
   # (...and when the game before was drawn by another renderer, or was to be
   # and its context never came)
   other_before() { # other_before HOST BEFORE'S OPTION CONTEXT("" where it comes up) ALONE [MODE]: Quake II after Heretic II on another renderer
      ( RHITEST_BEFORE="$WORK/h2base/base/Htic2-0.pak"; RHITEST_BEFORE_RENDERER=$2; export RHITEST_BEFORE RHITEST_BEFORE_RENDERER
        [ -z "$3" ] || { RHITEST_BEFORE_CONTEXT=1; export RHITEST_BEFORE_CONTEXT; }
        [ $1 = host_gl ] && { RHITEST_RENDERER=opengl; export RHITEST_RENDERER; }
        "$WORK/$1" "$WORK/other.rgba" 120 ${5:-} "$CORE" "$WORK/data/baseq2/pak0.pak" ) && cmp "$4" "$WORK/other.rgba"
   }
   check "core on OpenGL: after a game in software" other_before host_gl software "" "$WORK/core_gl.rgba"
   check "core on OpenGL: after a game on Vulkan" other_before host_gl vulkan 1 "$WORK/core_gl.rgba"
   check "core on Vulkan: after a game in software" other_before host_vulkan software "" "$WORK/core_vk.rgba" plain
   check "core on Vulkan: after a game on OpenGL" other_before host_vulkan opengl 1 "$WORK/core_vk.rgba" plain
   SOFT_BEFORE="$WORK/h2base/base/Htic2-0.pak"
   check "core in software: after a game on OpenGL" soft_after "$WORK/host_gl" "$WORK/soft.rgba" 60 "$CORE" "$WORK/data/baseq2/pak0.pak"
   check "core in software: after a game on Vulkan" soft_after "$WORK/host_vulkan" "$WORK/soft.rgba" 60 plain "$CORE" "$WORK/data/baseq2/pak0.pak"
   RHITEST_VERBOSE=1 RHITEST_RENDERER=opengl "$WORK/host_gl" "$WORK/core_h2bgl.rgba" 120 "$CORE" "$WORK/h2base/base/Htic2-0.pak" > "$WORK/h2third.txt" 2>&1
   check "core on OpenGL: ...and its player is seen from behind" h2_third
   check "core on Vulkan: drawn for an upscaler" "$WORK/host_vulkan" "$WORK/core_vku.rgba" 120 upscaler "$CORE" "$WORK/data/baseq2/pak0.pak"
   check "core on Vulkan: the console" "$WORK/host_vulkan" "$WORK/console_vk.rgba" 20 plain "$CORE" "$WORK/console/baseq2/pak0.pak"
   check "core on OpenGL: the console" env RHITEST_RENDERER=opengl "$WORK/host_gl" "$WORK/console_gl.rgba" 20 "$CORE" "$WORK/console/baseq2/pak0.pak"
   check "core on OpenGL: a level with lumps at odd addresses" env RHITEST_RENDERER=opengl "$WORK/host_gl" "$WORK/unaligned_gl.rgba" 120 "$CORE" "$WORK/unaligned/baseq2/pak0.pak"
   check "core on OpenGL: ...is the room" same "$WORK/core_gl.rgba" "$WORK/unaligned_gl.rgba" 960 544 0.5 0.005
   # (the hardware loaders have their own copies of the level, model and
   # picture code: the same damaged files go through them)
   for f in maps/box.bsp models/objects/barrels/tris.md2 textures/rhitest/wall.wal pics/conchars.pcx pics/colormap.pcx env/rhitestrt.tga; do
      check "core on OpenGL: damaged $f is survived" damaged "$WORK/host_gl" $f 60
   done
   check "core on Vulkan: ...is the core's OpenGL console" same "$WORK/console_gl.rgba" "$WORK/console_vk.rgba" 960 544 0.5 0.005
   check "core on Vulkan: asked for by name" env RHITEST_RENDERER=vulkan "$WORK/host_vulkan" "$WORK/core_vkn.rgba" 20 plain "$CORE" "$WORK/console/baseq2/pak0.pak"
   check "core on Vulkan: config lines longer than a command line" "$WORK/host_vulkan" "$WORK/core_long.rgba" 120 plain "$CORE" "$WORK/longline/baseq2/pak0.pak"
   check "core on Vulkan: ...and the room is drawn all the same" same "$WORK/core_vk.rgba" "$WORK/core_long.rgba" 960 544 0.5 0.005
   gpu_gl() { RHITEST_RENDERER=opengl "$WORK/host_gl" "$1" 120 "$CORE" "$WORK/$2/baseq2/pak0.pak"; }
   gpu_vk() { "$WORK/host_vulkan" "$1" 120 plain "$CORE" "$WORK/$2/baseq2/pak0.pak"; }
   check "core on OpenGL: a busy room is drawn from the GPU's memory, and is the picture the CPU's arrays make" on_gpu gl busy 0.01 0.0001 gpu_gl
   check "core on Vulkan: a busy room is drawn from the GPU's memory, and is the picture the CPU's arrays make" on_gpu vk busy 0.01 0.0001 gpu_vk
   # (a shadow is a model flattened: its triangles lie in one another, and
   # which is before which is the last bit of their depths - on OpenGL, and
   # between any two renderers, it is dark in other places)
   check "core on OpenGL: ...and with the models' shadows" on_gpu gl still 0.25 0.02 gpu_gl
   check "core on Vulkan: ...and with the models' shadows" on_gpu vk still 0.01 0.0001 gpu_vk
   # (what lies in one another is drawn in its order, however many hands
   # the GPU has)
   threads() {
      for n in 1 8; do LP_NUM_THREADS=$n gpu_vk "$WORK/threads$n.rgba" busy || return 1; done
      cmp "$WORK/threads1.rgba" "$WORK/threads8.rgba"
   }
   check "core on Vulkan: particles over one another are the same picture on one thread and on eight" threads
   # (an upscaler is told where a model's vertices were, in the poses of
   # the frame before: nothing else in this room moves)
   check "core on Vulkan: models that move only between their poses have motion vectors" env RHITEST_POSED=1 "$WORK/host_vulkan" "$WORK/posed.rgba" 200 upscaler "$CORE" "$WORK/still/baseq2/pak0.pak"
   # (fast-forward: the frontend skips frames with its sync index where it
   # was, and the GPU has not run the frame before when the next begins)
   check "core on Vulkan: the room with nothing tinting the view" "$WORK/host_vulkan" "$WORK/door_vk.rgba" 120 plain "$CORE" "$WORK/door/baseq2/pak0.pak"
   door Vulkan "$WORK/door_vk.rgba"
   check "core on OpenGL: the room with nothing tinting the view" env RHITEST_RENDERER=opengl "$WORK/host_gl" "$WORK/door_gl.rgba" 120 "$CORE" "$WORK/door/baseq2/pak0.pak"
   door OpenGL "$WORK/door_gl.rgba"
   check "core on Vulkan: frames the frontend skips, the GPU behind" env RHITEST_SKIP=3 "$WORK/host_vulkan" "$WORK/core_skip.rgba" 120 plain "$CORE" "$WORK/data/baseq2/pak0.pak"
   check "core on Vulkan: ...and the room is drawn all the same" same "$WORK/core_vk.rgba" "$WORK/core_skip.rgba" 960 544 0.5 0.005
   # (a GPU that stops for a third of a second: the frames it has no room
   # for are run and heard, not waited for)
   check "core on Vulkan: a level is in play within a twentieth of a second" env RHITEST_AUDIO=900 RHITEST_LOAD=50 "$WORK/host_vulkan" "$WORK/core_load.rgba" 120 plain "$CORE" "$WORK/data/baseq2/pak0.pak"
   # (a level that names three hundred textures and a hundred and twenty
   # sounds, as one of the game's does: in play as soon, and the same room)
   check "core on Vulkan: a level of hundreds of textures and sounds is in play as soon, its textures in a few blocks of memory" env RHITEST_AUDIO=900 RHITEST_LOAD=50 RHITEST_MEMORY=150 "$WORK/host_vulkan" "$WORK/core_heavy.rgba" 120 plain "$CORE" "$WORK/heavy/baseq2/pak0.pak"
   check "core on Vulkan: ...and is the same room" same "$WORK/core_vk.rgba" "$WORK/core_heavy.rgba" 960 544 0.5 0.005
   # (...whose textures go up once: 2500 copies or so with their mip levels,
   # where the first frame made every one of them anew)
   check "core on Vulkan: a level's textures are uploaded once" env RHITEST_UPLOADS=3200 "$WORK/host_vulkan" "$WORK/core_once.rgba" 6 plain "$CORE" "$WORK/heavy/baseq2/pak0.pak"
   check "core on Vulkan: the GPU stalled, no frame of play waits for it" env RHITEST_STALL=150:170 RHITEST_AUDIO=900 "$WORK/host_vulkan" "$WORK/core_stall.rgba" 240 plain "$CORE" "$WORK/data/baseq2/pak0.pak"
   check "core on Vulkan: more skipped than there is to record with" env RHITEST_SKIP=7 "$WORK/host_vulkan" "$WORK/core_skip7.rgba" 120 plain "$CORE" "$WORK/data/baseq2/pak0.pak"
   check "core on Vulkan: ...and the room is drawn all the same" same "$WORK/core_vk.rgba" "$WORK/core_skip7.rgba" 960 544 0.5 0.005
   # (...and told which frames those are, as RetroArch tells: not drawn)
   check "core on Vulkan: frames it is told are skipped are not drawn" env RHITEST_SKIP=3 RHITEST_HINT=1 "$WORK/host_vulkan" "$WORK/core_hint.rgba" 120 plain "$CORE" "$WORK/data/baseq2/pak0.pak"
   check "core on Vulkan: ...and the room is drawn all the same" same "$WORK/core_vk.rgba" "$WORK/core_hint.rgba" 960 544 0.5 0.005
   check "core on OpenGL: frames it is told are skipped are not drawn" env RHITEST_RENDERER=opengl RHITEST_SKIP=3 RHITEST_HINT=1 "$WORK/host_gl" "$WORK/core_glhint.rgba" 120 "$CORE" "$WORK/data/baseq2/pak0.pak"
   check "core on OpenGL: ...and the room is drawn all the same" same "$WORK/core_gl.rgba" "$WORK/core_glhint.rgba" 960 544 0.5 0.005
   check "games: each mission pack's names are prefixed (header/rename.h)" sh tools/gamesyms/gen.sh check
   MODE=plain; GAMECORE=$CORE; GAMEROOT=$WORK
   games Vulkan "$WORK/host_vulkan"
   state_data
   drawn_states Vulkan "$WORK/host_vulkan"
   MODE=; RHITEST_RENDERER=opengl; export RHITEST_RENDERER
   drawn_states OpenGL "$WORK/host_gl"
   unset RHITEST_RENDERER; MODE=plain
   # (a frontend with no context to give: the core falls back to software,
   # which draws no larger than 1920x1200 whatever resolution is set)
   cc -O1 -Wall -Ilibretro-common/include $T/host_soft.c -o "$WORK/host_soft" -ldl -lm || { fails=$((fails + 1)); return; }
   check "core in software, no context to be had: the room" "$WORK/host_soft" "$CORE" "$WORK/data/baseq2/pak0.pak" 60 960x544 960 544
   # The game's files, damaged (damaged_files.py): each loader holds what a
   # file says of itself against the file (qcommon/qcheck.h) and drops it.
   for f in maps/box.bsp models/objects/barrels/tris.md2 textures/rhitest/wall.wal pics/conchars.pcx pics/colormap.pcx env/rhitestrt.pcx env/rhitestrt.tga; do
      check "core in software: damaged $f is survived" damaged "$WORK/host_soft" $f 120
   done
   # A level whose lumps are at odd addresses (a tool that does not pad
   # them): the loaders read ints and floats where a lump lies, which
   # some machines fault on, so such a level is copied to where they can.
   # (Under UBSan, as CI also runs this, a read at an odd address ends the run.)
   check "core in software: a level with lumps at odd addresses plays as the level" plays_same "$WORK/host_soft" unaligned
   check "core in software: a resolution above its limit is brought down" "$WORK/host_soft" "$CORE" "$WORK/data/baseq2/pak0.pak" 60 3840x2160 1920 1200
   check "core in software: frames it is told are skipped are not drawn" env RHITEST_SKIP=3 RHITEST_HINT=1 "$WORK/host_soft" "$CORE" "$WORK/data/baseq2/pak0.pak" 120 960x544 960 544
   # (sound: the room's are low tones - loops, and cries cut off by their
   # end and by the next - so a click is a step far larger than a tone's
   # own, 470 at most here; and every frame hands over its share of the
   # rate, whatever the two are)
   snd() { on=$1; shift; check "core's sound: $on" env RHITEST_AUDIO=900 "$@" "$WORK/host_soft" "$CORE" "$WORK/data/baseq2/pak0.pak" 600 960x544 960 544; }
   snd "ten seconds without a click, to the frame"
   # (a level is in play - heard - two frames after it is asked for: its
   # connection is a matter of turns between client and server, all taken
   # in the frame, where each took a tenth of a second; 817 ms before)
   check "core: a level is in play within a twentieth of a second" env RHITEST_AUDIO=900 RHITEST_LOAD=50 "$WORK/host_soft" "$CORE" "$WORK/data/baseq2/pak0.pak" 120 960x544 960 544
   snd "...as float samples" RHITEST_FLOAT=1
   # (a frontend that takes none of a frame's sound now and then is offered
   # it again: none of it is given up, and it is still without a click)
   snd "...kept for a frontend that takes none of it now and then" RHITEST_LUMPY=1
   snd "...the same as float samples" RHITEST_LUMPY=1 RHITEST_FLOAT=1
   snd "...at 144 fps and 48 kHz" RHITEST_FPS=144 RHITEST_RATE=48000
   snd "...at 240 fps and 44.1 kHz" RHITEST_FPS=240 RHITEST_RATE=44100
   snd "...at 30 fps and 96 kHz" RHITEST_FPS=30 RHITEST_RATE=96000
   snd "...at 50 fps and 32 kHz" RHITEST_FPS=50 RHITEST_RATE=32000
   # (a film: its sound is one tone from the first frame to the last, a
   # step of 150 at most, so a join between two frames' sound or a frame
   # that came late is heard as more; then the room, the film's sound let
   # down and not cut; and one that is cut short or lies ends, no more)
   film() { on=$1; data=$2; n=$3; lim=$4; shift 4; check "core's film: $on" env RHITEST_AUDIO=$lim "$@" "$WORK/host_soft" "$CORE" "$WORK/$data/baseq2/pak0.pak" $n 960x544 960 544; }
   film "its sound is whole" cin 200 300
   film "...at 144 fps and 48 kHz" cin 480 300 RHITEST_FPS=144 RHITEST_RATE=48000
   film "...at 50 fps and 32 kHz" cin 160 300 RHITEST_FPS=50 RHITEST_RATE=32000
   film "...and gives way to the room without a click" cin 600 900
   film "one cut short ends and the room follows" cincut 300 900
   film "one with a header that lies is not played" cinheader 300 900
   check "core in software: a level of hundreds of textures and sounds is in play as soon" env RHITEST_AUDIO=900 RHITEST_LOAD=50 "$WORK/host_soft" "$CORE" "$WORK/heavy/baseq2/pak0.pak" 60 960x544 960 544
   # (a unit of two levels walked back and forth: the autosave slot, kept
   # up to date with what each change of level wrote and no more, holds
   # every file the game in progress does, byte for byte)
   hub() {
      # (...and a change takes two frames: the game's sound is held back
      # for a moment, where it was for the second the client took to
      # acknowledge what the server had told it)
      env RHITEST_AUDIO=900 RHITEST_SILENCE=100 RHITEST_VERBOSE=1 "$WORK/host_soft" "$CORE" "$WORK/hub/baseq2/pak0.pak" 420 960x544 960 544 > "$WORK/hub.txt" 2>&1 || { tail -5 "$WORK/hub.txt"; return 1; }
      grep -a "^audio\|silence" "$WORK/hub.txt"
      # (...with no "loading" plaque put up for them: the picture is the
      # level left until it is the level entered. The stand-in data has no
      # such picture, and the core says so when it draws one)
      if grep -a -q "Can't find pic: loading" "$WORK/hub.txt"; then echo "a loading plaque was drawn"; return 1; fi
      n=0
      for f in "$WORK"/hub/baseq2/save/current/*; do
         cmp "$f" "$WORK/hub/baseq2/save/save0/$(basename "$f")" || return 1
         n=$((n + 1))
      done
      [ $n -eq 6 ] && [ "$(ls "$WORK/hub/baseq2/save/save0" | wc -l)" -eq 6 ]
   }
   check "core: levels changed back and forth in two frames each, the autosave slot the game in progress" hub
   # (an error the game cannot go on after: the frontend is asked to shut
   # the core down, once, and nothing of the game runs in the frames it
   # still calls for)
   fatal() {
      python3 $T/make_pak.py "$WORK/fatal" fatal || return 1
      RHITEST_VERBOSE=1 "$WORK/host_soft" "$CORE" "$WORK/fatal/baseq2/pak0.pak" 120 960x544 960 544 > "$WORK/fatal.txt" 2>&1 || return 1
      [ "$(grep -a -c "Sys_Error" "$WORK/fatal.txt")" -eq 1 ] && grep -a -q "rhitest-fatal" "$WORK/fatal.txt"
   }
   check "core: an error that ends the game ends it once, and nothing runs after" fatal
   # (a button that is up and was up is no event: nothing is queued and
   # run for it each frame. One pressed for three frames is pressed once
   # and let go once)
   keyup() {
      python3 $T/make_pak.py "$WORK/keyup" keyup || return 1
      RHITEST_VERBOSE=1 RHITEST_PAD=60:10 "$WORK/host_soft" "$CORE" "$WORK/keyup/baseq2/pak0.pak" 120 960x544 960 544 > "$WORK/keyup.txt" 2>&1 || return 1
      n=$(grep -a -c 'Unknown command "-rhitest' "$WORK/keyup.txt")
      p=$(grep -a -c 'Unknown command "+rhitest' "$WORK/keyup.txt")
      [ "$n" -eq 1 ] && [ "$p" -eq 1 ] || { echo "a button pressed once was pressed $p times and let go $n times"; return 1; }
   }
   check "core: a button runs its command when pressed and when let go, and none while left alone" keyup
   # (a quarter of a second's walk with the stick ends in the same place
   # at 60 frames a second, at 240 and at 600 - each of them the rate the
   # core then runs at, which the host checks: a move is sent no shorter
   # than it works at)
   walk() {
      python3 $T/make_pak.py "$WORK/walk" walk || return 1
      first=
      for fps in 60 240 600; do
         n=$((fps * 2)); [ $n -lt 1100 ] && n=1100
         at=$(RHITEST_VERBOSE=1 RHITEST_FPS=$fps RHITEST_STICK="$((fps / 2)):$((fps / 4))" "$WORK/host_soft" "$CORE" "$WORK/walk/baseq2/pak0.pak" $n 960x544 960 544 2>&1) || { echo "$at" | tail -3; return 1; }
         at=$(echo "$at" | grep -a -o "([-0-9 ]*) : " | tail -1 | tr -d '():')
         [ -n "$at" ] || { echo "no position at $fps"; return 1; }
         [ -n "$first" ] || first=$at
         set -- $first $at
         dx=$(($1 - $4)); dy=$(($2 - $5))
         [ ${dx#-} -le 3 ] && [ ${dy#-} -le 3 ] || { echo "the walk ends at ($at) at $fps frames a second, at ($first) at 60"; return 1; }
      done
   }
   check "core: a walk is as long at 600 frames a second as at 60" walk
   # (the Options menu's "always run": turned on with the pad, the
   # variable is on and the frontend's option is told)
   autorun() {
      python3 $T/make_pak.py "$WORK/autorun" autorun || return 1
      RHITEST_VERBOSE=1 RHITEST_PAD=60:7 "$WORK/host_soft" "$CORE" "$WORK/autorun/baseq2/pak0.pak" 200 960x544 960 544 > "$WORK/autorun.txt" 2>&1 || return 1
      grep -a -q '"cl_run" is "1"' "$WORK/autorun.txt" && grep -a -q "the core set vitaquakeii_cl_run to enabled" "$WORK/autorun.txt"
   }
   check "core: always run is turned on from the Options menu, and the frontend's option with it" autorun
   # (keyboard and mouse: the console is typed in, a number key is its
   # weapon, the wheel is what it is bound to, W walks, and Escape is the
   # menu)
   keyboard() {
      python3 $T/make_pak.py "$WORK/keyboard" keyboard || return 1
      keys=; at=60
      type_keys() { # type_keys TEXT...: each word's letters, a space between words
         first_word=1
         for word in "$@"; do
            [ -n "$first_word" ] || { keys="$keys$at:32:2,"; at=$((at + 4)); }
            first_word=
            rest=$word
            while [ -n "$rest" ]; do
               char=${rest%"${rest#?}"}; rest=${rest#?}
               keys="$keys$at:$(printf '%d' "'$char"):2,"; at=$((at + 4))
            done
         done
      }
      key() { keys="$keys$at:$1:${2:-2},"; at=$((at + ${2:-2} + 4)); }
      key 96; type_keys echo kbok; key 13                     # ` echo kbok Enter
      type_keys bind mwheeldown rhiw; key 13; key 96          # ...and the console away
      key 51                                                  # 3
      wheel=$at; at=$((at + 8))
      key 119 30                                              # W, half a second
      key 96; type_keys viewpos; key 13; key 96
      before=${keys%,}
      key 27                                                  # Escape
      RHITEST_VERBOSE=1 RHITEST_KEYS="${keys%,}" RHITEST_MOUSE="$wheel:5:1" "$WORK/host_soft" "$CORE" "$WORK/keyboard/baseq2/pak0.pak" $((at + 30)) 960x544 960 544 > "$WORK/keyboard.txt" 2>&1 || { tail -3 "$WORK/keyboard.txt"; return 1; }
      grep -a -q "^kbok" "$WORK/keyboard.txt" || { echo "nothing typed in the console was run"; return 1; }
      grep -a -q "Super Shotgun" "$WORK/keyboard.txt" || { echo "the 3 key is not its weapon"; return 1; }
      # (a word the game does not know is said: "unnamed: rhiw", once)
      [ "$(grep -a -c ': rhiw' "$WORK/keyboard.txt")" -eq 1 ] || { echo "a notch of the wheel is not one press of what it is bound to"; return 1; }
      x=$(grep -a -o "(-\?[0-9]* -\?[0-9]* -\?[0-9]*) : " "$WORK/keyboard.txt" | tail -1 | tr -d '():' | cut -d' ' -f1)
      [ -n "$x" ] && [ "$x" -gt -40 ] || { echo "W did not walk: at x $x"; return 1; }
      # (seen: the picture is another one than without it)
      up=$(grep -a "^picture hash" "$WORK/keyboard.txt")
      rm -rf "$WORK/keyboard/baseq2/save"
      down=$(RHITEST_KEYS="$before" RHITEST_MOUSE="$wheel:5:1" "$WORK/host_soft" "$CORE" "$WORK/keyboard/baseq2/pak0.pak" $((at + 30)) 960x544 960 544 2>&1 | grep -a "^picture hash")
      [ -n "$up" ] && [ -n "$down" ] && [ "$up" != "$down" ] || { echo "Escape did not bring the menu up"; return 1; }
   }
   check "core: keyboard and mouse - console, weapon keys, wheel, walking, menu" keyboard
   soft_in() { dir=$1; shift; "$WORK/host_soft" "$CORE" "$WORK/$dir/baseq2/pak0.pak" "$@"; }
   # (and laid out as the game itself is - base/Htic2-0.pak, no palette or
   # colour map, the console's letters in pics/misc: the level is up)
   # (what the view is mixed with - here the red of a wound - is mixed with
   # the walls too, which are drawn in more colours than the palette's: the
   # room is the redder for it, and has not half the green)
   python3 $T/make_pak.py "$WORK/unhurt" unhurt || fails=$((fails + 1))
   soft_flash() {
      hurt=$("$WORK/host_soft" "$CORE" "$WORK/data/baseq2/pak0.pak" 120 960x544 960 544 2>&1 | grep -a "picture's light") || return 1
      well=$("$WORK/host_soft" "$CORE" "$WORK/unhurt/baseq2/pak0.pak" 120 960x544 960 544 2>&1 | grep -a "picture's light") || return 1
      echo "$hurt $well" | awk '{ if ($5 < $11*0.5) exit 0; print "hurt:", $4, $5, $6, "not:", $10, $11, $12; exit 1 }'
   }
   check "core in software: a wound's flash is over the walls as well" soft_flash
   # (Soldier of Fortune's own layout: base/pak0.pak, a pottery whose model
   # has a frame to each chunk, and a chair of two pieces, which are in the
   # picture; without their files the level is up all the same)
   python3 $T/make_pak.py "$WORK/sof46" sof46 && python3 $T/make_pak.py "$WORK/sof" sof && python3 $T/make_pak.py "$WORK/sofbare" sofbare || fails=$((fails + 1))
   check "core in software: the room of Soldier of Fortune's files (version 46, .m32) is the room" plays_same "$WORK/host_soft" sof46
   sof_base() {
      for d in sof sofbare; do
         RHITEST_VERBOSE=1 "$WORK/host_soft" "$CORE" "$WORK/$d/base/pak0.pak" 120 960x544 960 544 > "$WORK/log.txt" 2>&1 || { tail -5 "$WORK/log.txt"; return 1; }
         tr '\r' '\n' < "$WORK/log.txt" > "$WORK/$d.txt"
         grep -a -q "game module base (Soldier of Fortune)" "$WORK/$d.txt" || { echo "the game was not taken for Soldier of Fortune"; return 1; }
         grep -a "doesn't have a spawn function" "$WORK/$d.txt" && return 1
         grep -a "ERROR\|is not a model\|is not a texture" "$WORK/$d.txt" && return 1
      done
      grep -a "no ghoul" "$WORK/sof.txt" && return 1
      [ "$(grep -a -c "no ghoul" "$WORK/sofbare.txt")" = 3 ] || { echo "what has no model is not told of"; return 1; }
      [ "$(grep -a "picture hash" "$WORK/sof.txt")" != "$(grep -a "picture hash" "$WORK/sofbare.txt")" ] || { echo "the models are not in the picture"; return 1; }
      return 0
   }
   check "core in software: Soldier of Fortune's own layout has its level up, and its models in it" sof_base
   # (its pistol, whose shots are in its model's sequences: held, two of them
   # break the pane, which says so; left alone it stands)
   sof_shot() {
      RHITEST_VERBOSE=1 "$WORK/host_soft" "$CORE" "$WORK/sof/base/pak0.pak" 300 960x544 960 544 > "$WORK/log.txt" 2>&1 || { tail -5 "$WORK/log.txt"; return 1; }
      tr '\r' '\n' < "$WORK/log.txt" | grep -a -q "is broken" && { echo "the pane broke by itself"; return 1; }
      RHITEST_VERBOSE=1 RHITEST_PAD=120:13:150 "$WORK/host_soft" "$CORE" "$WORK/sof/base/pak0.pak" 300 960x544 960 544 > "$WORK/log.txt" 2>&1 || { tail -5 "$WORK/log.txt"; return 1; }
      tr '\r' '\n' < "$WORK/log.txt" | grep -a -q "is broken" || { echo "the pane stands, shot at"; return 1; }
      return 0
   }
   check "core in software: Soldier of Fortune's pistol: its shots break a pane" sof_shot
   # (a man who has not noticed the player: he lives till he is shot, and one
   # who is not where the shot goes is not hit by it. One who has kills him)
   python3 $T/make_pak.py "$WORK/sofman" sofman && python3 $T/make_pak.py "$WORK/sofpast" sofpast && python3 $T/make_pak.py "$WORK/soffoe" soffoe || fails=$((fails + 1))
   sof_people() {
      met() { mode=$1; frames=$2; shift 2; env RHITEST_VERBOSE=1 "$@" "$WORK/host_soft" "$CORE" "$WORK/$mode/base/pak0.pak" $frames 960x544 960 544 > "$WORK/log.txt" 2>&1 || { tail -5 "$WORK/log.txt"; return 1; }
         tr '\r' '\n' < "$WORK/log.txt" > "$WORK/met.txt"; }
      met sofman 300 A=1 || return 1
      grep -a "no ghoul\|man is dead\| died" "$WORK/met.txt" && { echo "the man did not just stand there"; return 1; }
      met sofman 300 RHITEST_PAD=120:13:150 || return 1
      grep -a -q "man is dead" "$WORK/met.txt" || { echo "the man lives, shot at"; return 1; }
      met sofman 400 RHITEST_PAD=120:13:150,350:2:4 || return 1
      grep -a -q '"stat_guyskilled" is "1 .(1)"' "$WORK/met.txt" || { echo "the man was shot, and is not counted"; return 1; }
      met sofpast 300 RHITEST_PAD=120:13:150 || return 1
      grep -a -q "man is dead" "$WORK/met.txt" && { echo "the shots that went past the man killed him"; return 1; }
      grep -a -q "is broken" "$WORK/met.txt" || { echo "the shots that went past the man went nowhere"; return 1; }
      met soffoe 1500 A=1 || return 1
      grep -a -q " died" "$WORK/met.txt" || { echo "who has seen the player does nothing to him"; return 1; }
      return 0
   }
   check "core in software: Soldier of Fortune's people: one is shot, one is missed, and one shoots" sof_people
   # (one with his back to the player hears a pistol, and not a rifle that
   # makes no noise)
   python3 $T/make_pak.py "$WORK/sofhear" sofhear && python3 $T/make_pak.py "$WORK/sofhush" sofhush || fails=$((fails + 1))
   sof_hears() {
      met sofhear 1500 A=1 && ! grep -a " died" "$WORK/met.txt" || { echo "he hears what is not there"; return 1; }
      met sofhear 1500 RHITEST_PAD=120:13:4 && grep -a -q " died" "$WORK/met.txt" || { echo "he hears no shot"; return 1; }
      met sofhush 1500 RHITEST_PAD=120:13:4 && ! grep -a " died" "$WORK/met.txt" || { echo "he hears a silent shot"; return 1; }
   }
   check "core in software: ...one hears a shot behind his back, but no silent one" sof_hears
   # (one behind a panel, which the player can lean past to his left)
   python3 $T/make_pak.py "$WORK/soflean" soflean || fails=$((fails + 1))
   sof_leans() {
      # (lives|dies|FILE FRAMES NAME=VALUE...)
      leans() { what=$1; frames=$2; shift 2; rm -rf "$WORK/soflean/base/save"
         env RHITEST_VERBOSE=1 RHITEST_PICTURE="$WORK/lean.rgba" "$@" "$WORK/host_soft" "$CORE" "$WORK/soflean/base/pak0.pak" $frames 960x544 960 544 > "$WORK/log.txt" 2>&1 || { tail -5 "$WORK/log.txt"; return 1; }
         case $what in
            lives) ! grep -a -q " died" "$WORK/log.txt" || { echo "he is shot: $*"; return 1; };;
            dies) grep -a -q " died" "$WORK/log.txt" || { echo "he is not shot: $*"; return 1; };;
            *) mv "$WORK/lean.rgba" "$WORK/$what.rgba";;
         esac; }
      leans key_none 120 A=1 && leans key_left 120 RHITEST_KEYS=60:122:60 && leans key_right 120 RHITEST_KEYS=60:120:60 &&
      leans pad_left 120 RHITEST_PAD=60:8:60 RHITEST_STICK=61:59:l && leans pad_right 120 RHITEST_PAD=60:8:60 RHITEST_STICK=61:59:r || return 1
      cmp "$WORK/key_left.rgba" "$WORK/pad_left.rgba" && cmp "$WORK/key_right.rgba" "$WORK/pad_right.rgba" || return 1
      for a in "left right" "none left" "none right"; do
         ! cmp -s "$WORK/key_${a% *}.rgba" "$WORK/key_${a#* }.rgba" || { echo "the same: $a"; return 1; }
      done
      leans lives 1500 A=1 && leans lives 1500 RHITEST_KEYS=60:120:1400 && leans dies 1500 RHITEST_KEYS=60:122:1400
   }
   # (he goes down on his knee to shoot, if he has the movement; and rolls
   # aside when he is shot at and missed, not without)
   python3 $T/make_pak.py "$WORK/sofkneel" sofkneel && python3 $T/make_pak.py "$WORK/sofroll" sofroll || fails=$((fails + 1))
   sof_heard() { rm -rf "$WORK/$1/base/save"; env RHITEST_AUDIO=1500 RHITEST_TONES=230:500 RHITEST_PAD=$2 "$WORK/host_soft" "$CORE" "$WORK/$1/base/pak0.pak" 400 320x240 320 240; }
   not_heard() { ! sof_heard "$@"; }
   check "core's sound: ...one shoots on his knee" sof_heard sofkneel 1:7:1
   check "core's sound: ...one rolls out of the way of shots" sof_heard sofroll 200:13:150
   check "core's sound: ...and not when there are none" not_heard sofroll 1:7:1
   # (his forearm is hit: his gun is on the floor; his leg: he hops on the
   # other; a flash pack goes off before him: he sees nothing; and he loses
   # sight of the player, and shoots at where he was)
   for m in sofhand sofleg sofdark sofblind; do python3 $T/make_pak.py "$WORK/$m" $m || fails=$((fails + 1)); done
   check "core's sound: ...one has his weapon shot out of his hand" sof_heard sofhand 150:13:4
   check "core's sound: ...and holds on to it when he is not" not_heard sofhand 1:7:1
   check "core's sound: ...one hops on one leg when the other was hit" sof_heard sofleg 150:13:4
   check "core's sound: ...and not when it was not" not_heard sofleg 1:7:1
   check "core's sound: ...one is dazzled" sof_heard sofdark 120:7:4
   check "core's sound: ...and not without a flash" not_heard sofdark 1:7:1
   # (who walks is heard on what he walks on, and leaves prints in the snow;
   # so is somebody else. The player is hit, or only just not; and what his
   # round was in falls down)
   for m in sofsteps sofheels soffoe sofmiss sofcase; do python3 $T/make_pak.py "$WORK/$m" $m || fails=$((fails + 1)); done
   steps() { # steps MODE STICK
      rm -rf "$WORK/$1/base/save"
      env RHITEST_STICK=$2 RHITEST_AUDIO=1500 RHITEST_TONES=230:130 RHITEST_PICTURE="$WORK/seen.rgba" "$WORK/host_soft" "$CORE" "$WORK/$1/base/pak0.pak" 400 960x544 960 544
   }
   no_steps() { ! steps "$@"; }
   check "core's sound: ...the player is heard as he walks" steps sofsteps 150:30:l
   check "core in software: ...and seen in the snow" colour "$WORK/seen.rgba" 960 544 99 48 66 4000 9000
   check "core's sound: ...and not when he stands" no_steps sofsteps 9000:1
   check "core in software: ...nor seen" colour "$WORK/seen.rgba" 960 544 99 48 66 0 0
   check "core's sound: ...somebody else is heard as he walks" steps sofheels 9000:1
   check "core's sound: ...a shot that hits the player" sof_heard soffoe 1:7:1
   check "core's sound: ...one that goes by him" sof_heard sofmiss 1:7:1
   check "core's sound: ...his weapon's cases fall down" sof_heard sofcase 130:13:100
   check "core's sound: ...and not when he does not shoot" not_heard sofcase 1:7:1
   # (a barrel is pushed away, a lamp is switched on, a camera sees him, a
   # screen is shot; and a death that is to be seen only from a side is not)
   for m in sofshove soflit sofwatch sofscreen softurned; do python3 $T/make_pak.py "$WORK/$m" $m || fails=$((fails + 1)); done
   shoves() {
      rm -rf "$WORK/sofshove/base/save"
      env RHITEST_STICK=$1 RHITEST_PICTURE="$WORK/seen.rgba" "$WORK/host_soft" "$CORE" "$WORK/sofshove/base/pak0.pak" 420 960x544 960 544 > "$WORK/log.txt" 2>&1 &&
         colour "$WORK/seen.rgba" 960 544 214 44 218 $2 $3
   }
   turned() {
      env RHITEST_VERBOSE=1 RHITEST_PAD=120:13:150,350:2:4 "$WORK/host_soft" "$CORE" "$WORK/softurned/base/pak0.pak" 400 320x240 320 240 > "$WORK/log.txt" 2>&1 || return 1
      tr '\r' '\n' < "$WORK/log.txt" > "$WORK/met.txt"
      grep -a -q '"stat_guyskilled" is "1 .(1)"' "$WORK/met.txt" && ! grep -a "man is dead" "$WORK/met.txt"
   }
   check "core in software: ...a barrel stands before the player" shoves 9000:1 20000 50000
   check "core in software: ...and he pushes it away" shoves 150:200 0 9000
   check "core's sound: ...a lamp is switched on, and is heard" sof_heard soflit 1:7:1
   check "core's sound: ...a camera sees the player" sof_heard sofwatch 1:7:1
   check "core's sound: ...a screen breaks" env RHITEST_AUDIO=1500 RHITEST_TONES=230:300 RHITEST_PAD=130:13:20 "$WORK/host_soft" "$CORE" "$WORK/sofscreen/base/pak0.pak" 400 320x240 320 240
   check "core's sound: ...and not by itself" not_heard sofscreen 1:7:1
   check "core in software: ...what goes by how somebody looks as he dies does" turned
   # (a train runs him over; and a chair leans when two of its legs are shot off;
   # a shelf is shot out of its case, whose box is before it)
   for m in sofrail sofchair sofshelf; do python3 $T/make_pak.py "$WORK/$m" $m || fails=$((fails + 1)); done
   chair() {
      rm -rf "$WORK/sofchair/base/save"
      env RHITEST_PAD=$1 RHITEST_PICTURE="$WORK/seen.rgba" "$WORK/host_soft" "$CORE" "$WORK/sofchair/base/pak0.pak" 320 960x544 960 544 > "$WORK/log.txt" 2>&1 &&
         colour "$WORK/seen.rgba" 960 544 165 0 239 $2 $3
   }
   check "core's sound: ...a train comes, and hits the player" sof_heard sofrail 1:7:1
   check "core in software: ...a chair stands on its legs" chair 1:7:1 7000 9000
   check "core in software: ...and leans when two are gone" chair 130:13:4,160:13:4,190:13:4 3500 6000
   shelf() {
      rm -rf "$WORK/sofshelf/base/save"
      env RHITEST_PAD=$1 RHITEST_PICTURE="$WORK/seen.rgba" "$WORK/host_soft" "$CORE" "$WORK/sofshelf/base/pak0.pak" 320 960x544 960 544 > "$WORK/log.txt" 2>&1 &&
         colour "$WORK/seen.rgba" 960 544 41 101 57 $2 $3
   }
   check "core in software: ...a bookcase has its shelves" shelf 1:7:1 27000 28500
   check "core in software: ...and one is shot out" shelf 130:13:4 30000 31500
   # (a truck drives up, its wheels turning - each is a box above where it
   # turns, and hangs lower then - and what lay on a stand is thrown about)
   for m in softruck sofstand; do python3 $T/make_pak.py "$WORK/$m" $m || fails=$((fails + 1)); done
   prop() { # prop MODE PAD R G B AT_LEAST AT_MOST [X Y W H]
      game=$1; pad=$2; shift 2
      rm -rf "$WORK/$game/base/save"
      env RHITEST_PAD=$pad RHITEST_PICTURE="$WORK/seen.rgba" "$WORK/host_soft" "$CORE" "$WORK/$game/base/pak0.pak" 300 960x544 960 544 > "$WORK/log.txt" 2>&1 &&
         colour "$WORK/seen.rgba" 960 544 "$@"
   }
   check "core in software: ...a truck drives to where it stops" prop softruck 1:7:1 173 0 239 13500 15500
   check "core in software: ...on wheels that turn" colour "$WORK/seen.rgba" 960 544 41 162 255 200 9000 0 370 960 30
   check "core in software: ...there is fruit on a stand" prop sofstand 1:7:1 41 166 255 17500 20500
   check "core in software: ...which is all about when that breaks" prop sofstand 130:13:4 41 166 255 1000 9000
   # (a lamp's light is no wall; a fish swims from its left to its right)
   for m in sofroom soffish; do python3 $T/make_pak.py "$WORK/$m" $m || fails=$((fails + 1)); done
   passes() { ( RHITEST_STICK=130:160; export RHITEST_STICK; prop sofroom 1:7:1 173 0 239 0 0 ); }
   check "core in software: ...a lamp hangs beside the player" prop sofroom 1:7:1 173 0 239 8000 13000
   check "core in software: ...who walks by it" passes
   check "core in software: ...a fish swims" prop soffish 1:7:1 202 0 239 5000 30000 500 0 460 544
   # (a TV on the ceiling, which a shot turns to one side and the next takes down)
   python3 $T/make_pak.py "$WORK/softv" softv || fails=$((fails + 1))
   check "core in software: ...a TV hangs from the ceiling" prop softv 1:7:1 173 0 239 27000 31000
   check "core in software: ...and turns when it is broken" prop softv 130:13:4 173 0 239 7000 11000
   check "core in software: ...and comes down" prop softv 130:13:4,220:13:4 173 0 239 0 0
   # (who is no foe says something when he is talked to; and who wore armor
   # leaves it, for the player to put on)
   for m in sofgreet sofarmor; do python3 $T/make_pak.py "$WORK/$m" $m || fails=$((fails + 1)); done
   greeted() { ( RHITEST_KEYS=120:101:4; export RHITEST_KEYS; sof_heard sofgreet 1:7:1 ); }
   check "core's sound: ...one greets who talks to him" greeted
   check "core's sound: ...and not without that" not_heard sofgreet 1:7:1
   check "core in software: ...one leaves his armor" env RHITEST_STICK=250:120 RHITEST_PAD=120:13:4 RHITEST_PICTURE="$WORK/seen.rgba" "$WORK/host_soft" "$CORE" "$WORK/sofarmor/base/pak0.pak" 420 960x544 960 544
   check "core in software: ...and the player wears it" colour "$WORK/seen.rgba" 960 544 0 255 134 3000 6000
   # (what he does once in a while, he does when he is shot then, or then)
   for m in sofdown sofwrithe sofaside; do python3 $T/make_pak.py "$WORK/$m" $m || fails=$((fails + 1)); done
   sometimes() { # sometimes MODE HELD: it is heard, with the trigger held so long
      for t in 120 130 140 150 160 170 180 190 200 210; do
         rm -rf "$WORK/$1/base/save"
         env RHITEST_AUDIO=1500 RHITEST_TONES=230:300 RHITEST_PAD=$t:13:$2 "$WORK/host_soft" "$CORE" "$WORK/$1/base/pak0.pak" 500 320x240 320 240 && return 0
      done
      return 1
   }
   check "core's sound: ...one is thrown on his back, and gets up" sometimes sofdown 400
   check "core's sound: ...and not when nobody shoots" not_heard sofdown 1:7:1
   check "core's sound: ...one writhes before he is dead" sometimes sofwrithe 30
   check "core's sound: ...one goes aside where there is a wall behind him" sof_heard sofaside 1:7:1
   check "core's sound: ...one shoots at where he saw the player" env RHITEST_KEYS=60:122:200 RHITEST_AUDIO=1500 RHITEST_TONES=230:500 "$WORK/host_soft" "$CORE" "$WORK/sofblind/base/pak0.pak" 500 320x240 320 240
   check "core's sound: ...and at nobody he has not seen" not_heard sofblind 1:7:1
   # (seen for a while: he comes around the panel by the level's places to
   # where he last saw the player, and one who is to stay where he is does not)
   python3 $T/make_pak.py "$WORK/soffirm" soffirm || fails=$((fails + 1))
   sof_hunts() {
      met soflean 1500 RHITEST_KEYS=60:122:260 && grep -a -q " died" "$WORK/met.txt" || { echo "he does not come after the player"; return 1; }
      met soffirm 1500 RHITEST_KEYS=60:122:260 && ! grep -a " died" "$WORK/met.txt" || { echo "he leaves his place"; return 1; }
   }
   check "core in software: ...who has seen the player comes after him, unless he is to stay" sof_hunts
   check "core in software: ...who leans out from behind a panel is seen and shot, and not on its other side" sof_leans
   # (what is shot off somebody: his head is gone, and red where it was;
   # an arm flies, blue where it was on him; a grenade leaves nothing of him; and one of
   # them throws one, which is heard)
   for m in sofhead sofarm sofsleeve sofmask sofhalf sofblown sofgren sofbreak; do python3 $T/make_pak.py "$WORK/$m" $m || fails=$((fails + 1)); done
   sof_seen() { # sof_seen MODE PAD FRAMES R G B LEAST [MOST]...: so much of these colours is there
      mode=$1 pad=$2 frames=$3; shift 3
      rm -rf "$WORK/$mode/base/save"
      RHITEST_PAD=$pad RHITEST_PICTURE="$WORK/seen.rgba" "$WORK/host_soft" "$CORE" "$WORK/$mode/base/pak0.pak" $frames 960x544 960 544 > "$WORK/log.txt" 2>&1 || { tail -5 "$WORK/log.txt"; return 1; }
      while [ $# -ge 5 ]; do
         colour "$WORK/seen.rgba" 960 544 $1 $2 $3 $4 $5 || return 1
         shift 5
      done
   }
   # (his face: angry at the player, and with his mouth open as he talks)
   python3 $T/make_pak.py "$WORK/sofface" sofface || fails=$((fails + 1))
   unhurt() { ! colour "$WORK/seen.rgba" 960 544 189 0 220 100 999999; }
   talking() { ( RHITEST_KEYS=120:101:4; export RHITEST_KEYS; sof_seen sofgreet 1:7:1 142 0 0 218 3000 999999 ); }
   check "core in software: ...one looks angry" sof_seen sofface 1:7:1 90 189 0 0 20000 999999
   check "core in software: ...and has no wound for that" unhurt
   check "core in software: ...one's mouth moves when he talks" talking
   check "core in software: Soldier of Fortune's people: one with his head on" sof_seen sofhead 1:7:1 119 214 162 57 14000 16000 222 0 0 0 0
   # (in the room's light he is as OpenGL has him; without colored light, as
   # the palette has him)
   plain_light() { export RHITEST_COLORED=disabled; "$@"; set -- $?; unset RHITEST_COLORED; return $1; }
   check "core in software: ...without colored light" plain_light sof_seen sofhead 1:7:1 119 255 206 49 14000 16000 214 162 57 0 0
   check "core in software: ...it is shot off him" sof_seen sofhead 150:13:20 300 214 162 57 0 0 222 0 0 2000 3500 115 134 107 90000 120000
   check "core in software: ...an arm flies" sof_seen sofarm 150:13:20 170 222 150 57 6000 9000 0 0 255 800 2000 222 0 0 1700 3500
   check "core in software: ...one out of a jacket: that sleeve's stump" sof_seen sofsleeve 150:13:20 170 222 0 0 1700 3500 0 190 255 0 0
   check "core in software: ...and a gas mask keeps the head on" sof_seen sofmask 150:13:20 300 214 162 57 12000 27000 222 0 0 0 0
   check "core in software: somebody who is cut in two: the upper half flies" sof_seen sofhalf 1:7:1 44 132 146 107 3500 6500
   check "core in software: ...and the legs stay, with a stump" sof_seen sofhalf 1:7:1 300 255 0 0 1500 2500 132 146 107 0 0
   check "core's sound: ...and it is heard to land" env RHITEST_PAD=1:7:1 RHITEST_AUDIO=1500 RHITEST_TONES=230:150 "$WORK/host_soft" "$CORE" "$WORK/sofhalf/base/pak0.pak" 200 320x240 320 240
   check "core in software: ...a grenade leaves nothing of him" sof_seen sofblown 120:7:4 420 132 134 107 0 100 247 166 57 0 0
   check "core in software: ...one stands where none was thrown" sof_seen sofblown 1:7:1 420 132 134 107 21000 25000
   # (one who shines, with a shadow, and without either)
   python3 $T/make_pak.py "$WORK/sofshine" sofshine || fails=$((fails + 1))
   rm -f "$WORK/sofshine/base/autoexec.cfg"
   check "core in software: one shines, in the lamp's light" sof_seen sofshine 1:7:1 119 148 117 90 31000 39000
   check "core in software: ...his shadow is on the floor" colour "$WORK/seen.rgba" 960 544 33 26 0 2400 3600 360 512 240 32
   printf 'set ghl_shadows 0\nset ghl_specular 0\n' > "$WORK/sofshine/base/autoexec.cfg"
   check "core in software: ...and he does not when it is set so" sof_seen sofshine 1:7:1 119 148 117 90 0 0
   check "core in software: ...nor has he a shadow" colour "$WORK/seen.rgba" 960 544 33 26 0 0 0 360 512 240 32
   # (what is so thin that it is hardly there is no wall; and the player's
   # own shadow, as he looks down)
   python3 $T/make_pak.py "$WORK/sofself" sofself || fails=$((fails + 1))
   rm -f "$WORK/sofself/base/autoexec.cfg"
   check "core in software: something thin stands there" sof_seen sofself 1:7:1 150
   check "core in software: ...and is seen through" colour "$WORK/seen.rgba" 960 544 0 101 0 0 1000 500 440 240 80
   check "core in software: his health and the trays, as on OpenGL" colour "$WORK/seen.rgba" 960 544 255 0 136 3000 3060
   check "core in software: ...which are up" colour "$WORK/seen.rgba" 960 544 255 136 0 43000 47000
   check "core in software: ...and shut after a while" sof_seen sofself 1:7:1 300 4 105 198 2400 4500 255 136 0 0 3000
   printf '+lookdown\n' > "$WORK/sofself/base/autoexec.cfg"
   check "core in software: the player's own shadow" sof_seen sofself 1:7:1 150
   cp "$WORK/seen.rgba" "$WORK/self.rgba"
   printf 'set ghl_player_shadow 0\n+lookdown\n' > "$WORK/sofself/base/autoexec.cfg"
   check "core in software: ...and none" sof_seen sofself 1:7:1 150
   check "core in software: ...is on the floor behind him" darker "$WORK/self.rgba" "$WORK/seen.rgba" 100000 140000
   check "core's sound: ...and one of them throws one" env RHITEST_AUDIO=1500 RHITEST_TONES=230:300 "$WORK/host_soft" "$CORE" "$WORK/sofgren/base/pak0.pak" 1000 320x240 320 240
   check "core in software: a pane comes apart into pieces that fly" sof_seen sofbreak 120:13:40 156 0 190 255 3000 9000
   check "core in software: ...and is whole till then" sof_seen sofbreak 1:7:1 156 0 190 255 0 0
   for of in "ghoul/enemy/meso/meso.ghb sofarm" "ghoul/objects/generic/chunks_glass/glass_med.ghb sofbreak"; do
      check "core in software: damaged ${of% *} is survived" damaged "$WORK/host_soft" ${of% *} 40 ${of#* } base
   done
   # (a scene that is saved and loaded in the middle: every line of it is
   # said once, its picture is up, the man goes from corner to corner, and
   # the next level is there when he has; and one beside it is cut short)
   python3 $T/make_pak.py "$WORK/sofscene" sofscene || fails=$((fails + 1))
   sof_scene() {
      RHITEST_VERBOSE=1 "$WORK/host_soft" "$CORE" "$WORK/sofscene/base/pak0.pak" 1500 960x544 960 544 > "$WORK/log.txt" 2>&1 || { tail -5 "$WORK/log.txt"; return 1; }
      tr '\r' '\n' < "$WORK/log.txt" > "$WORK/scene.txt"
      grep -a "no ghoul" "$WORK/scene.txt" && return 1
      for line in 'SAM: Say "hello" to him' 'JOHN: This is said' 'It is over'; do
         n=$(grep -a -c "$line" "$WORK/scene.txt")
         [ "$n" = 1 ] || { echo "$line: said $n times, not once"; return 1; }
      done
      grep -a -q "console/conchars" "$WORK/scene.txt" && { echo "a credit is a picture, and was said"; return 1; }
      grep -a -q "script rhitest/cut: stopped" "$WORK/scene.txt" || { echo "a script cut short was not found out"; return 1; }
      grep -a -q "Map: box2" "$WORK/scene.txt" || { echo "the man did not get there, or the next level was not there after it"; return 1; }
      # (a button pressed: the rest of the scene at once, and unsaid)
      rm -rf "$WORK/sofscene/base/save"
      RHITEST_VERBOSE=1 RHITEST_PAD=260:13:6 "$WORK/host_soft" "$CORE" "$WORK/sofscene/base/pak0.pak" 700 960x544 960 544 > "$WORK/log.txt" 2>&1 || { tail -5 "$WORK/log.txt"; return 1; }
      tr '\r' '\n' < "$WORK/log.txt" > "$WORK/scene.txt"
      grep -a -q "JOHN: This is said" "$WORK/scene.txt" && { echo "the scene was not skipped"; return 1; }
      grep -a -q "It is over" "$WORK/scene.txt" || { echo "the scene, skipped, was not ended"; return 1; }
      return 0
   }
   check "core in software: Soldier of Fortune's scripts: a scene, whom it sends, and the level after it" sof_scene
   # (each sound a tone of its own: that of one part of the level and then of
   # another, what is heard there now and then, an engine near by, no clock
   # too far off and no alarm not yet given; and the music, left and right)
   python3 $T/make_pak.py "$WORK/sofsound" sofsound || fails=$((fails + 1))
   check "core's sound: Soldier of Fortune's levels sound as they say, and their music" env RHITEST_AUDIO=1500 \
      RHITEST_TONES=60:800,80:200,100:800,140:300,160:-60,180:-60,40:300,50:300 "$WORK/host_soft" "$CORE" "$WORK/sofsound/base/pak0.pak" 720 320x240 320 240
   for f in sound/sound.ams sound/music/BOX.dms sound/music/BOX/lTension.adp; do
      check "core in software: damaged $f is survived" damaged "$WORK/host_soft" $f 40 sofsound base
   done
   python3 $T/make_pak.py "$WORK/sofeffect" sofeffect || fails=$((fails + 1))
   check "core in software: Soldier of Fortune's effects" env RHITEST_PICTURE="$WORK/eft_soft.rgba" "$WORK/host_soft" "$CORE" "$WORK/sofeffect/base/pak0.pak" 200 960x544 960 544
   effects "core in software" "$WORK/eft_soft.rgba" 255 255 255
   check "core in software: ...of a shot" env RHITEST_PAD=120:13:400 RHITEST_PICTURE="$WORK/eft_shot.rgba" "$WORK/host_soft" "$CORE" "$WORK/sofeffect/base/pak0.pak" 400 960x544 960 544
   check "core in software: ...a flash at the end of the weapon" colour "$WORK/eft_shot.rgba" 960 544 255 0 128 1500 1700
   check "core in software: ...and holes in the wall" colour "$WORK/eft_shot.rgba" 960 544 96 96 96 100 1500 430 240 100 80
   # (the pad's right throws a grenade, which breaks the panel; its X puts a
   # scope before the eye, black but for a round piece; and a shot is
   # heard to the end of what its weapon does)
   sof_walls() { # sof_walls GAME R G B: its panel is that light
      RHITEST_PICTURE="$WORK/walls.rgba" "$WORK/host_soft" "$CORE" "$WORK/$1" 120 960x544 960 544 > "$WORK/log.txt" 2>&1 || { tail -5 "$WORK/log.txt"; return 1; }
      colour "$WORK/walls.rgba" 960 544 $2 $3 $4 20000
   }
   check "core in software: Soldier of Fortune's walls are as light as it has them" sof_walls sof/base/pak0.pak 55 0 55
   check "core in software: ...and so is their water" sof_walls sof/base/pak0.pak 4 38 70
   check "core in software: ...and Heretic II's" sof_walls h2out/base/Htic2-0.pak 40 0 40
   python3 $T/make_pak.py "$WORK/sofequip" sofequip || fails=$((fails + 1))
   # (the same games on a disc and out of archives: disctest has the many
   # ways of that)
   same_disc() { # same_disc DATA/GAME PACK HOW IMAGE: plays as the directory does
      rm -rf "$WORK/disc"
      python3 tools/disctest/make_discs.py "$WORK/disc" "$WORK/$1" $3 || return 1
      want=$("$WORK/host_soft" "$CORE" "$WORK/$1/$2" 120 960x544 960 544 2>&1 | grep "^picture hash") || return 1
      got=$("$WORK/host_soft" "$CORE" "$WORK/disc/$4" 120 960x544 960 544 2>&1 | grep "^picture hash") || return 1
      [ -n "$want" ] && [ "$want" = "$got" ] || { echo "$4: $got, the directory: $want"; return 1; }
   }
   check "core in software: Quake II is played off its disc" same_disc data/baseq2 pak0.pak cue disc.cue
   check "core in software: ...Soldier of Fortune, out of the setup program's cabinet on it" same_disc sof/base pak0.pak cab disc.cue
   if [ -z "${LD_PRELOAD:-}" ] && cc -O1 -shared -fPIC $T/alloc_count.c -o "$WORK/alloc_count.so" -ldl; then
      check "core in software: ...with nothing allocated in a frame of play" env RHITEST_PAD=120:13:150 LD_PRELOAD="$WORK/alloc_count.so" "$WORK/host_soft" "$CORE" "$WORK/disc/disc.cue" 300 960x544 960 544
   fi
   check "core in software: ...Heretic II, out of a ZIP" same_disc h2out/base Htic2-0.pak zip disc.zip
   check "core in software: ...a RAR" same_disc h2out/base Htic2-0.pak rar disc.rar
   check "core in software: ...and a 7z" same_disc h2out/base Htic2-0.pak 7z disc.7z
   no_disc() { echo nothing > "$WORK/disc/none.iso"; ! "$WORK/host_soft" "$CORE" "$WORK/disc/none.iso" 10 960x544 960 544; }
   check "core in software: a disc with no game on it is refused" no_disc
   # (a game with no demos to begin with has its menu up, in words where it
   # has no pictures of them; and a film before a level is passed over)
   rm -rf "$WORK/h2menu" "$WORK/h2film" && cp -r "$WORK/h2out" "$WORK/h2menu" && cp -r "$WORK/h2out" "$WORK/h2film"
   python3 -c "
import sys
p = sys.argv[1] + '/h2menu/base/Htic2-0.pak'
data = open(p, 'rb').read()
assert b'alias d1 ' in data
open(p, 'wb').write(data.replace(b'alias d1 ', b'alias e1 '))
open(sys.argv[1] + '/h2film/base/autoexec.cfg', 'w').write('alias d1 \"map intro.smk+box\"\n')" "$WORK" || fails=$((fails + 1))
   h2_menu() {
      one=$("$WORK/host_soft" "$CORE" "$WORK/h2menu/base/Htic2-0.pak" 60 960x544 960 544 2>&1 | grep "^picture hash") || return 1
      two=$(RHITEST_PAD=30:5:3 "$WORK/host_soft" "$CORE" "$WORK/h2menu/base/Htic2-0.pak" 60 960x544 960 544 2>&1 | grep "^picture hash")
      [ -n "$two" ] && [ "$one" != "$two" ] || { echo "no menu is seen: $one"; return 1; }
   }
   check "core in software: a game with no demos begins with its menu" h2_menu
   h2_film() {
      RHITEST_VERBOSE=1 "$WORK/host_soft" "$CORE" "$WORK/h2film/base/Htic2-0.pak" 120 960x544 960 544 > "$WORK/log.txt" 2>&1 || return 1
      ! grep -a "smk" "$WORK/log.txt"
   }
   check "core in software: ...and a film that is not there is passed over for the level behind it" h2_film
   # (...one that is there, in the capitals it came with, is played: much
   # of it is five colours. Then the level behind it is up; and the
   # one a game begins with, which its Default.cfg names, has the menu)
   if cc -O1 -I. tools/codectest/smktest.c client/smacker.c -o "$WORK/smktest" -lm; then
      mkdir -p "$WORK/h2film/base/video" "$WORK/h2menu/base/video"
      "$WORK/smktest" "$WORK/h2film/base/video/Intro.smk" 60 && cp "$WORK/h2film/base/video/Intro.smk" "$WORK/h2menu/base/video/Bumper.smk" || fails=$((fails + 1))
      h2_plays() { # h2_plays DIRECTORY FRAMES AT_LEAST AT_MOST: the film's red in the picture, and no click in the sound
         RHITEST_AUDIO=1500 RHITEST_PICTURE="$WORK/h2film.rgba" "$WORK/host_soft" "$CORE" "$WORK/$1/base/Htic2-0.pak" $2 960x544 960 544 || return 1
         colour "$WORK/h2film.rgba" 960 544 203 0 0 $3 $4
      }
      check "core in software: ...one that is there is played" h2_plays h2film 150 45000 75000
      check "core in software: ...and gives way to the level" h2_plays h2film 420 0 200
      check "core on OpenGL: Heretic II's film" env RHITEST_RENDERER=opengl "$WORK/host_gl" "$WORK/h2film_gl.rgba" 150 "$CORE" "$WORK/h2film/base/Htic2-0.pak"
      check "core on OpenGL: ...as large" colour "$WORK/h2film_gl.rgba" 960 544 203 0 0 45000 75000
      python3 -c "
import re, struct, sys
base = sys.argv[1] + '/h2menu/base/'
pak = bytearray(open(base + 'Htic2-0.pak', 'rb').read())
at, size = struct.unpack_from('<2i', pak, 4)
for entry in range(at, at + size, 64):
    if pak[entry:entry + 12] == b'default.cfg\0':
        first, length = struct.unpack_from('<2i', pak, entry + 56)
        text = bytes(pak[first:first + length])
        pak[entry:entry + 11] = b'nothing.cfg'
open(base + 'Htic2-0.pak', 'wb').write(pak)
open(base + 'Default.cfg', 'wb').write(text + b'\nalias demo_loop \"map bumper.smk@menu_main\"\n')" "$WORK" || fails=$((fails + 1))
      check "core in software: ...the one a game begins with is played" h2_plays h2menu 150 45000 75000
      h2_menu_after() {
         one=$("$WORK/host_soft" "$CORE" "$WORK/h2menu/base/Htic2-0.pak" 420 960x544 960 544 2>&1 | grep "^picture hash") || return 1
         two=$(RHITEST_PAD=380:5:3 "$WORK/host_soft" "$CORE" "$WORK/h2menu/base/Htic2-0.pak" 420 960x544 960 544 2>&1 | grep "^picture hash")
         [ -n "$two" ] && [ "$one" != "$two" ] || { echo "no menu is seen: $one"; return 1; }
      }
      check "core in software: ...and has the menu behind it" h2_menu_after
   else
      fails=$((fails + 1))
   fi
   sof_throw() {
      rm -rf "$WORK/sofequip/base/save"
      RHITEST_VERBOSE=1 RHITEST_PAD=$1 "$WORK/host_soft" "$CORE" "$WORK/sofequip/base/pak0.pak" 420 960x544 960 544 > "$WORK/log.txt" 2>&1 || { tail -5 "$WORK/log.txt"; return 1; }
      tr '\r' '\n' < "$WORK/log.txt" | grep -a -q "is broken"
   }
   not_thrown() { ! sof_throw 1:7:1; }
   check "core in software: Soldier of Fortune's grenade is thrown and goes off" sof_throw 120:7:4
   check "core in software: ...and does not by itself" not_thrown
   check "core in software: ...a rifle's scope" env RHITEST_PAD=120:9:4 RHITEST_PICTURE="$WORK/scope.rgba" "$WORK/host_soft" "$CORE" "$WORK/sofequip/base/pak0.pak" 420 960x544 960 544
   check "core in software: ...is black but for a round piece" colour "$WORK/scope.rgba" 960 544 0 0 0 300000 340000
   check "core in software: ...with six rounds" colour "$WORK/scope.rgba" 960 544 0 219 0 7800 7950
   check "core in software: ...it is there again after he has reloaded, with what is left" sof_seen sofequip 120:9:60,200:13:150 520 0 0 0 300000 340000 0 219 0 5200 5300
   rm -rf "$WORK/sofequip/base/save"
   check "core in software: ...as far as it was opened" colour "$WORK/scope.rgba" 960 544 0 125 0 3800 5500
   check "core in software: ...nearer with the pad's up" sof_seen sofequip 120:9:4,200:4:100 420 0 125 0 0 0 0 219 0 7800 7950
   check "core in software: ...and far again with its down" sof_seen sofequip 120:9:4,200:4:100,310:5:100 420 0 125 0 3800 5500 0 219 0 7800 7950
   sof_keyed() { RHITEST_KEYS=$1 RHITEST_MOUSE=120:3:4; shift; export RHITEST_KEYS RHITEST_MOUSE; sof_seen sofequip 1:7:1 "$@"; got=$?; unset RHITEST_KEYS RHITEST_MOUSE; return $got; }
   check "core in software: ...nearer with the keyboard's '" sof_keyed 200:39:100 420 0 125 0 0 0 0 219 0 7800 7950
   check "core in software: ...and far again with its ;" sof_keyed 200:39:100,310:59:100 420 0 125 0 3800 5500 0 219 0 7800 7950
   rm -rf "$WORK/sofequip/base/save"
   check "core on OpenGL: ...a rifle's scope" env RHITEST_PAD=120:9:4 RHITEST_RENDERER=opengl "$WORK/host_gl" "$WORK/scope_gl.rgba" 420 "$CORE" "$WORK/sofequip/base/pak0.pak"
   check "core on OpenGL: ...is black but for a round piece" colour "$WORK/scope_gl.rgba" 960 544 0 0 0 300000 340000
   check "core on OpenGL: ...with six rounds" colour "$WORK/scope_gl.rgba" 960 544 0 220 0 7800 7950
   python3 $T/make_pak.py "$WORK/sofscope" sofscope || fails=$((fails + 1))
   check "core in software: ...a camera's has all its rounds, and no health" sof_seen sofscope 1:7:1 250 0 0 0 300000 340000 0 219 0 7800 7950 255 0 135 0 0
   check "core's sound: ...and a shot is heard to its end" env RHITEST_AUDIO=1500 RHITEST_TONES=230:1500 RHITEST_PAD=120:13:300 "$WORK/host_soft" "$CORE" "$WORK/sofequip/base/pak0.pak" 400 320x240 320 240
   # (a dog in reach of the player bites him, which is heard, and dies of
   # his shots; and a mission: a helicopter goes where a script sends it,
   # which waits for it, a tank is blown up and time runs out)
   python3 $T/make_pak.py "$WORK/sofdog" sofdog || fails=$((fails + 1))
   check "core's sound: Soldier of Fortune's dog bites" env RHITEST_AUDIO=1500 RHITEST_TONES=230:800 "$WORK/host_soft" "$CORE" "$WORK/sofdog/base/pak0.pak" 400 320x240 320 240
   sof_says() { # sof_says MODE PAD FRAMES LINE...: each of them is said
      mode=$1 pad=$2 frames=$3; shift 3
      rm -rf "$WORK/$mode/base/save"
      RHITEST_VERBOSE=1 RHITEST_PAD=$pad "$WORK/host_soft" "$CORE" "$WORK/$mode/base/pak0.pak" $frames 960x544 960 544 > "$WORK/log.txt" 2>&1 || { tail -5 "$WORK/log.txt"; return 1; }
      tr '\r' '\n' < "$WORK/log.txt" > "$WORK/said.txt"
      grep -a "doesn't have a spawn function\|stopped at" "$WORK/said.txt" && return 1
      for line in "$@"; do
         grep -a -q "$line" "$WORK/said.txt" || { echo "not said: $line"; return 1; }
      done
      return 0
   }
   # (what is counted: with a shot into it, his throat or where it hurts most,
   # and not his head; and what there is for him, at the skill it is)
   for m in sofneck sofgroin sofsaves; do python3 $T/make_pak.py "$WORK/$m" $m || fails=$((fails + 1)); done
   check "core in software: Soldier of Fortune's statistics: a shot into the throat" sof_says sofneck 150:13:20,350:2:4 400 '"stat_throatshots" is "1 .(1)"' '"stat_nutshots" is "0 .(0)"' '"stat_headshots" is "0 .(0)"' '"stat_guyskilled" is "1 .(1)"' '"stat_cashearned" is "480 .(480)"'
   check "core in software: ...below the belt" sof_says sofgroin 150:13:20,350:2:4 400 '"stat_throatshots" is "0 .(0)"' '"stat_nutshots" is "1 .(1)"' '"stat_headshots" is "0 .(0)"'
   sof_saves() {
      sof_says sofsaves 1:7:1 700 "Another 2 of them" "One to go" "That was it" "None at all" "Saves left : 0" "Saves left : 2" "Saves left : No end" || return 1
      for slot in 1 2 3; do [ -f "$WORK/sofsaves/base/save/quick$slot/server.ssv" ] || { echo "no quick save $slot"; return 1; }; done
      ! [ -d "$WORK/sofsaves/base/save/quick0" ] || { echo "one was saved that was refused"; return 1; }
   }
   check "core in software: ...a level has as many saves as it is played with" sof_saves
   # (how much he can carry, and that he lets go of what he has: what was too
   # much is his then. And somebody comes from behind, where the alarm is up,
   # and shoots him; where a level has nobody come, he stays as he was)
   for m in sofcarry sofalarm; do python3 $T/make_pak.py "$WORK/$m" $m || fails=$((fails + 1)); done
   check "core in software: Soldier of Fortune: a weapon too many is left, and one is dropped for it" sof_says sofcarry 200:15:4,400:15:4 500 "That is too much." "Dropped a Combat shotgun" "Dropped a Heavy machine gun"
   sof_alarm() { # sof_alarm RATE FILE
      sed "s/ai_spawnfrequency 10/ai_spawnfrequency $1/" $T/make_pak.py > "$WORK/alarm_pak.py" && python3 "$WORK/alarm_pak.py" "$WORK/sofalarm" sofalarm || return 1
      RHITEST_PAD=150:13:400 RHITEST_PICTURE="$2" "$WORK/host_soft" "$CORE" "$WORK/sofalarm/base/pak0.pak" 1200 960x544 960 544
   }
   sof_alarmed() {
      sof_alarm 10 "$WORK/alarm.rgba" && sof_alarm 0 "$WORK/calm.rgba" || return 1
      python3 -c "
import sys
def bar(name):
    data = open(name, 'rb').read()
    row = data[(500 * 960 + 380) * 4:][:230 * 4]
    return sum(row[i] > 150 and row[i + 1] < 40 and row[i + 2] < 40 for i in range(0, len(row), 4))
hurt, well = bar(sys.argv[1]), bar(sys.argv[2])
print(hurt, well)
sys.exit(not (well > 190 and hurt < well - 10))" "$WORK/alarm.rgba" "$WORK/calm.rgba"
   }
   check "core in software: ...what he shoots has somebody come from behind" sof_alarmed
   check "core in software: ...damaged lists of a level's places" damaged "$WORK/host_soft" maps/box.nvb 40 sofalarm base
   dog_lives() { ! sof_says sofdog 1:7:1 400 "The dog is dead"; }
   check "core in software: ...lives if nobody shoots it" dog_lives
   check "core in software: ...and dies if somebody does" sof_says sofdog 60:13:330 400 "The dog is dead"
   # (one whose death has a script take him away before he is down, which
   # then says that the game is over)
   python3 $T/make_pak.py "$WORK/sofgone" sofgone || fails=$((fails + 1))
   check "core in software: Soldier of Fortune: a death that ends the game" sof_says sofgone 120:13:150 500 "Disconnected from server"
   # (who dies has done what he was told: a script waits for him)
   python3 $T/make_pak.py "$WORK/soforder" soforder || fails=$((fails + 1))
   not_done() { ! sof_says soforder 1:7:1 500 "He is done"; }
   check "core in software: Soldier of Fortune: who is told to go far is not there yet" not_done
   check "core in software: ...and who dies on the way is not waited for" sof_says soforder 120:13:330 500 "He is done"
   # (...and one shot is enough for whom he is told to kill)
   python3 $T/make_pak.py "$WORK/sofkill" sofkill || fails=$((fails + 1))
   check "core in software: ...who is told to kill does" sof_says sofkill 1:7:1 400 "The other is dead"
   # (a hostage, where none may die, and where three may)
   python3 $T/make_pak.py "$WORK/sofhostage" sofhostage || fails=$((fails + 1))
   python3 $T/make_pak.py "$WORK/sofhostages" sofhostages || fails=$((fails + 1))
   hostage_lives() { ! sof_says sofhostage 1:7:1 500 "died"; }
   hostages_left() { sof_says sofhostages 60:13:330 500 "Not her" && ! grep -a -q "died" "$WORK/said.txt"; }
   check "core in software: Soldier of Fortune: a mission goes on while its hostage lives" hostage_lives
   check "core in software: ...is lost with her" sof_says sofhostage 60:13:330 500 "Not her" "died"
   check "core in software: ...and is not when others may be" hostages_left
   # (a monitor: the key that leaves it does not work what he stands at, and
   # the next does; who is hurt has left it)
   python3 $T/make_pak.py "$WORK/sofmonitor" sofmonitor || fails=$((fails + 1))
   python3 $T/make_pak.py "$WORK/sofbang" sofbang || fails=$((fails + 1))
   env_keys() { # env_keys KEYS COMMAND...: with those pressed
      export RHITEST_KEYS=$1; shift
      "$@"; status=$?
      unset RHITEST_KEYS
      return $status
   }
   one_press() { ! env_keys 200:101:4 sof_says sofmonitor 1:7:1 400 "He uses it"; }
   check "core in software: Soldier of Fortune: a monitor is left by the use key alone" one_press
   check "core in software: ...once" env_keys 200:101:4,260:101:4 sof_says sofmonitor 1:7:1 400 "He uses it"
   check "core in software: ...and by who is hurt" env_keys 200:101:4 sof_says sofbang 1:7:1 400 "He uses it"
   # (what the use key is for waits for it; a locked door is unlocked by the
   # first press and opened by the second, through the one of the pair that
   # is not the first)
   python3 $T/make_pak.py "$WORK/sofuse" sofuse || fails=$((fails + 1))
   sof_key() { # sof_key KEYS UNLOCKED OPEN: how often each is said
      RHITEST_KEYS=$1 sof_says sofuse 1:7:1 300 || return 1
      a=$(grep -a -c "It is unlocked" "$WORK/said.txt"); b=$(grep -a -c "The doors are open" "$WORK/said.txt")
      [ "$a:$b" = "$2:$3" ] || { echo "said $a and $b times, not $2 and $3"; return 1; }
   }
   check "core in software: Soldier of Fortune's use key: nothing is worked without it" sof_key 10:120:1 0 0
   check "core in software: ...once, and the doors are unlocked" sof_key 100:101:5 1 0
   check "core in software: ...twice, and they are open" sof_key 100:101:5,160:101:5 1 1
   # (of what is for the key on both sides of a door, his side's is worked)
   python3 $T/make_pak.py "$WORK/sofsides" sofsides || fails=$((fails + 1))
   his_side() { env_keys 100:101:5 sof_says sofsides 1:7:1 300 "It opens" && ! grep -a -q "It is locked" "$WORK/said.txt"; }
   check "core in software: ...and the one he stands at, not the one behind the door" his_side
   # (a door slides over who lies dead in its way)
   python3 $T/make_pak.py "$WORK/sofbody" sofbody || fails=$((fails + 1))
   check "core in software: Soldier of Fortune: the dead hold up no door" sof_says sofbody 200:13:200 500 "The way is free"
   # (a gun that nobody holds turns to the player and shoots, in its second
   # skin, until it is shot to pieces; and Dekker sets one on him once he has
   # had enough, not before)
   python3 $T/make_pak.py "$WORK/sofgun" sofgun || fails=$((fails + 1))
   check "core's sound: Soldier of Fortune's automatic gun shoots at the player" env RHITEST_AUDIO=1500 RHITEST_TONES=230:800 "$WORK/host_soft" "$CORE" "$WORK/sofgun/base/pak0.pak" 400 320x240 320 240
   check "core in software: ...its skin is the one it was given" sof_seen sofgun 1:7:1 90 57 186 247 4000 6000 255 0 0 0 0
   check "core in software: ...and it is shot to pieces" sof_says sofgun 60:13:330 400 "The gun is gone"
   python3 $T/make_pak.py "$WORK/sofdekker" sofdekker || fails=$((fails + 1))
   dekker() { rm -rf "$WORK/sofdekker/base/save"; RHITEST_PAD=$1 RHITEST_AUDIO=1500 RHITEST_TONES=230:250 "$WORK/host_soft" "$CORE" "$WORK/sofdekker/base/pak0.pak" 400 320x240 320 240; }
   dekker_waits() { ! dekker 1:7:1; }
   check "core's sound: Dekker sets a gun on the player when he is hurt enough" dekker 60:13:330
   check "core's sound: ...and not before" dekker_waits
   python3 $T/make_pak.py "$WORK/sofmission" sofmission || fails=$((fails + 1))
   check "core in software: Soldier of Fortune's missions: a helicopter, a tank and a countdown" sof_says sofmission 1:7:1 400 "It is up there" "The tank is gone" "Time is up"
   # ("Countdown", in letters without accents: those are red here)
   counted() { sof_seen sofmission 1:7:1 140 206 203 206 "$@"; }
   check "core in software: ...what is said of them is in plain letters" counted 700
   check "core in software: ...the countdown among them" colour "$WORK/seen.rgba" 960 544 206 203 206 300 400 415 30 82 20
   # (a hull in a box that is half holes, a gun that looks up from it, its
   # origin in a wall, and a crate that leans to one side)
   python3 $T/make_pak.py "$WORK/sofglass" sofglass || fails=$((fails + 1))
   python3 $T/make_pak.py "$WORK/sofedge" sofedge || fails=$((fails + 1))
   python3 $T/make_pak.py "$WORK/soffog" soffog || fails=$((fails + 1))
   check "core in software: a fog hides what is far" sof_seen soffog 1:7:1 60 200 0 200 340000 420000
   check "core in software: ...and half of a crate that stands in it" colour "$WORK/seen.rgba" 960 544 206 24 214 24000 32000
   check "core in software: ...and all of what is seen through, far off in it" colour "$WORK/seen.rgba" 960 544 255 214 238 0 100
   check "core in software: damaged levels with a fog" damaged "$WORK/host_soft" maps/box.bsp 24 soffog base
   check "core in software: where a fog ends is no wall" sof_seen sofedge 1:7:1 60 0 48 206 30000 50000
   check "core in software: a helicopter's gun is where it is, and lit" sof_seen sofglass 1:7:1 200 41 186 247 7000 8300
   check "core in software: ...the hull is seen through the holes" colour "$WORK/seen.rgba" 960 544 107 77 107 2000 2500 400 200 100 34
   check "core in software: ...and what is no hole is there" colour "$WORK/seen.rgba" 960 544 255 40 57 4600 5600
   check "core in software: ...the crate leans as the game has it" colour "$WORK/seen.rgba" 960 544 214 52 222 8000 9200 170 260 160 135
   # (a tank's cannon tilts up to what it aims at; and a helicopter that is
   # told to go to its right goes no further than it may)
   for m in sofaim sofaims; do python3 $T/make_pak.py "$WORK/$m" $m || fails=$((fails + 1)); done
   check "core in software: a tank that is told nothing" sof_seen sofaims 1:7:1 300 57 227 247 2000 4000
   check "core in software: ...its cannon is level" colour "$WORK/seen.rgba" 960 544 57 227 247 700 1400 200 300 100 18
   check "core in software: a tank that aims high" sof_seen sofaim 1:7:1 400 49 227 247 1400 4000
   check "core in software: ...its cannon turns about its end" colour "$WORK/seen.rgba" 960 544 49 227 247 0 0 200 300 100 18
   check "core in software: ...a helicopter goes to its right" colour "$WORK/seen.rgba" 960 544 99 48 107 5000 8000 840 100 60 220
   check "core in software: ...as far as it may fly" colour "$WORK/seen.rgba" 960 544 99 48 107 0 0 902 100 58 220
   check "core in software: ...and what there is to do" env RHITEST_PAD=60:2:4 RHITEST_PICTURE="$WORK/brief.rgba" "$WORK/host_soft" "$CORE" "$WORK/sofmission/base/pak0.pak" 90 960x544 960 544
   check "core in software: ...is read before a darker room" colour "$WORK/brief.rgba" 960 544 0 0 0 330000 450000
   for f in strip/menu_box.sp ds/rhitest/ride.os ghoul/enemy/rottweiler/rottweiler.ghb; do
      case $f in *rott*) of=sofdog ;; *) of=sofmission ;; esac
      check "core in software: damaged $f is survived" damaged "$WORK/host_soft" $f 40 $of base
   done
   # (the menus: a page with a model on it that a button is on, arms that
   # are chosen on the next, and a way back into the level with them)
   python3 $T/make_pak.py "$WORK/sofmenu" sofmenu || fails=$((fails + 1))
   check "core in software: Soldier of Fortune's menus" env RHITEST_PAD=60:2:4 RHITEST_PICTURE="$WORK/page.rgba" "$WORK/host_soft" "$CORE" "$WORK/sofmenu/base/pak0.pak" 90 960x544 960 544
   menu_page "core in software" "$WORK/page.rgba"
   check "core in software: ...what is chosen there is what one has" sof_says sofmenu 60:2:4,80:7:3,90:8:3,110:5:3,120:8:3,130:5:3,140:8:3,160:4:3,170:8:3,260:2:4 300 '"shotgun" is "0"' '"shotgun" is "1"'
   page_none() { sof_says sofmenu 60:2:4,80:7:3,90:8:3,110:5:3,130:5:3,140:8:3,160:4:3,170:8:3,260:2:4 300 '"shotgun" is "0"' && ! grep -a -q '"shotgun" is "1"' "$WORK/said.txt"; }
   check "core in software: ...what is not is not" page_none
   page_away() { sof_says sofmenu 60:2:4,80:2:4,100:2:4 120 '"shotgun" is "0"' && [ $(grep -a -c '"shotgun" is' "$WORK/said.txt") = 2 ]; }
   check "core in software: ...and the same key takes the page away" page_away
   page_damaged() { RHITEST_PAD=20:2:4,34:7:3,40:8:3 damaged "$@"; }
   for f in menus/objectives.rmf menus/said.rmf menus/outfit.rmf menus/tints.rmf strip/menu_rhi.sp pics/menus/fonts/font1.fnt pics/menus/fonts/font1.m32 ghoul/menus/panel.ghb ghoul/menus/knob.ghb; do
      check "core in software: damaged $f is survived" page_damaged "$WORK/host_soft" $f 40 sofmenu base
   done
   for f in effects/rhitest/glow.eft effects/rhitest/drop.eft effects/rhitest/land.eft; do
      check "core in software: damaged $f is survived" damaged "$WORK/host_soft" $f 40 sofeffect base
   done
   python3 $T/make_pak.py "$WORK/h2base" h2base || fails=$((fails + 1))
   h2_base() {
      RHITEST_VERBOSE=1 "$WORK/host_soft" "$CORE" "$WORK/h2base/base/Htic2-0.pak" 120 960x544 960 544 > "$WORK/log.txt" 2>&1 || { tail -5 "$WORK/log.txt"; return 1; }
      grep -a -q "game module base " "$WORK/log.txt" || { echo "the game was not taken for Heretic II"; return 1; }
      grep -a -q "Added packfile .*Htic2-0.pak" "$WORK/log.txt" || { echo "Htic2-0.pak was not loaded"; return 1; }
      grep -a -q "models/weapons/v_blast/tris.md2\|models/objects/barrel/normal/tris.fm" "$WORK/log.txt" || { echo "the level was not loaded"; return 1; }
      grep -a -q "models/objects/barrel/normal/tris.fm" "$WORK/log.txt" || { echo "the level's barrel (obj_barrel) is not there"; return 1; }
      grep -a "doesn't have a spawn function" "$WORK/log.txt" && return 1
      grep -a "ERROR\|is not a model\|is not a texture" "$WORK/log.txt" && return 1
      return 0
   }
   check "core in software: Heretic II's own layout (base/Htic2-0.pak, no palette) has its level up" h2_base
   # (its font has green letters where Quake II's has the bright ones)
   h2_words() { # h2_words MENU
      rm -rf "$WORK/h2words" && cp -r "$WORK/h2base" "$WORK/h2words" && echo "alias d1 \"$1\"" > "$WORK/h2words/base/autoexec.cfg"
      RHITEST_PICTURE="$WORK/h2words.rgba" "$WORK/host_soft" "$CORE" "$WORK/h2words/base/Htic2-0.pak" 200 960x544 960 544 > /dev/null 2>&1 || return 1
      colour "$WORK/h2words.rgba" 960 544 49 255 49 0 0
   }
   check "core in software: ...its menus have the letters that it has" h2_words menu_options
   check "core in software: ...and so do its credits" h2_words menu_credits
   # (the pad's A pushes what the player stands before: a lever, which
   # breaks the panel, which says so - and nothing does until it is pushed)
   h2_lever() {
      RHITEST_VERBOSE=1 "$WORK/host_soft" "$CORE" "$WORK/h2base/base/Htic2-0.pak" 200 960x544 960 544 > "$WORK/log.txt" 2>&1 || { tail -5 "$WORK/log.txt"; return 1; }
      tr '\r' '\n' < "$WORK/log.txt" | grep -a -q "is broken" && { echo "the lever was thrown with nobody pushing it"; return 1; }
      RHITEST_VERBOSE=1 RHITEST_PAD=100:8 "$WORK/host_soft" "$CORE" "$WORK/h2base/base/Htic2-0.pak" 200 960x544 960 544 > "$WORK/log.txt" 2>&1 || { tail -5 "$WORK/log.txt"; return 1; }
      tr '\r' '\n' < "$WORK/log.txt" | grep -a -q "The panel" || { echo "the lever was pushed and nothing came of it"; return 1; }
      tr '\r' '\n' < "$WORK/log.txt" | grep -a -q "panel@is" && { echo "the message is shown as it is in the file"; return 1; }
      return 0
   }
   check "core in software: Heretic II's lever is pushed with the pad's A, and breaks what it is to" h2_lever
   # (a wall two of Corvus's shots break: Y takes the next weapon after
   # his staff, whose blows do not reach it, and R2 casts it)
   python3 $T/make_pak.py "$WORK/h2shot" h2shot || fails=$((fails + 1))
   h2_shot() {
      RHITEST_VERBOSE=1 RHITEST_PAD=100:13:120 "$WORK/host_soft" "$CORE" "$WORK/h2shot/base/Htic2-0.pak" 260 960x544 960 544 > "$WORK/log.txt" 2>&1 || { tail -5 "$WORK/log.txt"; return 1; }
      tr '\r' '\n' < "$WORK/log.txt" | grep -a -q "is broken" && { echo "the staff broke a wall it does not reach"; return 1; }
      RHITEST_VERBOSE=1 RHITEST_PAD=90:1,110:13:120 "$WORK/host_soft" "$CORE" "$WORK/h2shot/base/Htic2-0.pak" 260 960x544 960 544 > "$WORK/log.txt" 2>&1 || { tail -5 "$WORK/log.txt"; return 1; }
      tr '\r' '\n' < "$WORK/log.txt" | grep -a -q "is broken" || { echo "the wall stands, shot at"; return 1; }
      return 0
   }
   check "core in software: Heretic II's weapons: a wall is broken by a spell, out of the staff's reach" h2_shot
   # (a rat across the room sees the player, comes for him, and runs onto
   # his staff; left alone with his hands at his sides, it lives)
   python3 $T/make_pak.py "$WORK/h2rat" h2rat || fails=$((fails + 1))
   h2_rat() {
      RHITEST_VERBOSE=1 "$WORK/host_soft" "$CORE" "$WORK/h2rat/base/Htic2-0.pak" 400 960x544 960 544 > "$WORK/log.txt" 2>&1 || { tail -5 "$WORK/log.txt"; return 1; }
      grep -a "monster_rat" "$WORK/log.txt" && return 1
      tr '\r' '\n' < "$WORK/log.txt" | grep -a -q "is broken" && { echo "the rat died with nobody striking it"; return 1; }
      grep -a -q "NULL skin" "$WORK/log.txt" && { echo "the rat is not to be seen: its picture is smaller than its skin"; return 1; }
      RHITEST_VERBOSE=1 RHITEST_PAD=60:13:330 "$WORK/host_soft" "$CORE" "$WORK/h2rat/base/Htic2-0.pak" 400 960x544 960 544 > "$WORK/log.txt" 2>&1 || { tail -5 "$WORK/log.txt"; return 1; }
      tr '\r' '\n' < "$WORK/log.txt" | grep -a -q "is broken" || { echo "the rat did not come, or did not die"; return 1; }
      return 0
   }
   check "core in software: Heretic II's monsters: a rat comes for the player and dies on his staff" h2_rat
   # (the same rat, and the player only casts: the meteors about him, saved
   # and loaded, go for it by themselves)
   python3 $T/make_pak.py "$WORK/h2spell" h2spell || fails=$((fails + 1))
   h2_spell() {
      RHITEST_VERBOSE=1 "$WORK/host_soft" "$CORE" "$WORK/h2spell/base/Htic2-0.pak" 600 960x544 960 544 > "$WORK/log.txt" 2>&1 || { tail -5 "$WORK/log.txt"; return 1; }
      tr '\r' '\n' < "$WORK/log.txt" | grep -a -q "is broken" || { echo "the meteors did not go for the rat"; return 1; }
      return 0
   }
   check "core in software: Heretic II's defensive spells: a meteor swarm, saved and loaded, kills by itself" h2_spell
   # (one of the leaders: he lives if nothing is done to him, and dies of
   # the fire of the player's fists)
   python3 $T/make_pak.py "$WORK/h2lead" h2lead || fails=$((fails + 1))
   h2_lead() {
      RHITEST_VERBOSE=1 "$WORK/host_soft" "$CORE" "$WORK/h2lead/base/Htic2-0.pak" 180 960x544 960 544 > "$WORK/log.txt" 2>&1 || { tail -5 "$WORK/log.txt"; return 1; }
      tr '\r' '\n' < "$WORK/log.txt" | grep -a -q "is broken" && { echo "the leader died with nobody striking him"; return 1; }
      RHITEST_VERBOSE=1 RHITEST_PAD=50:1,70:13:200 "$WORK/host_soft" "$CORE" "$WORK/h2lead/base/Htic2-0.pak" 300 960x544 960 544 > "$WORK/log.txt" 2>&1 || { tail -5 "$WORK/log.txt"; return 1; }
      tr '\r' '\n' < "$WORK/log.txt" | grep -a -q "is broken" || { echo "the leader did not die, shot at"; return 1; }
      return 0
   }
   check "core in software: Heretic II's leaders: the mutant ssithra stands till he is shot dead" h2_lead
   # (a rope he hangs on once "use" is pushed by it, climbs hand over hand
   # - the poses 647 to 650 and 926 to 929, which the stand-in model has not
   # - and still hangs on when the game is loaded; a jump takes him off)
   python3 $T/make_pak.py "$WORK/h2rope" h2rope || fails=$((fails + 1))
   h2_rope() {
      poses() { RHITEST_VERBOSE=1 "$WORK/host_soft" "$CORE" "$WORK/h2rope/base/Htic2-0.pak" $1 960x544 960 544 > "$WORK/log.txt" 2>&1 && tr '\r' '\n' < "$WORK/log.txt" | grep -a "male/tris.md2: no such thisframe" > "$WORK/poses.txt"; }
      RHITEST_KEYS= poses 160 || { tail -5 "$WORK/log.txt"; return 1; }
      grep -a -q "thisframe 6[45]" "$WORK/poses.txt" && { echo "he hangs on a rope he did not take hold of"; return 1; }
      # (E is "use" and W ahead; F6 saves and F7 loads)
      RHITEST_KEYS=40:101:8,60:119:60,140:287:3,160:288:3 poses 260 || { tail -5 "$WORK/log.txt"; return 1; }
      grep -a -q "thisframe 92" "$WORK/poses.txt" || { echo "he does not climb"; return 1; }
      tail -n 1 "$WORK/poses.txt" | grep -a -q "thisframe \(6[45]\|92\)" || { echo "the game was loaded, and he is off the rope"; return 1; }
      RHITEST_KEYS=40:101:8,70:32:5 poses 95 || { tail -5 "$WORK/log.txt"; return 1; }
      tail -n 1 "$WORK/poses.txt" | grep -a -q "thisframe \(6[45]\|92\)" && { echo "he jumped, and is on the rope"; return 1; }
      return 0
   }
   check "core in software: Heretic II's ropes: taken hold of, climbed, saved and loaded on, and leapt off" h2_rope
   # (a rat is sent across the room, and what is there says it has come)
   python3 $T/make_pak.py "$WORK/h2errand" h2errand || fails=$((fails + 1))
   h2_errand() {
      RHITEST_VERBOSE=1 "$WORK/host_soft" "$CORE" "$WORK/h2errand/base/Htic2-0.pak" 60 960x544 960 544 > "$WORK/log.txt" 2>&1 || { tail -5 "$WORK/log.txt"; return 1; }
      tr '\r' '\n' < "$WORK/log.txt" | grep -a -q "is broken" && { echo "the rat is there before it was sent"; return 1; }
      RHITEST_VERBOSE=1 "$WORK/host_soft" "$CORE" "$WORK/h2errand/base/Htic2-0.pak" 500 960x544 960 544 > "$WORK/log.txt" 2>&1 || { tail -5 "$WORK/log.txt"; return 1; }
      tr '\r' '\n' < "$WORK/log.txt" | grep -a -q "is broken" || { echo "the rat did not go where it was sent"; return 1; }
      return 0
   }
   check "core in software: Heretic II's monsters: one is sent to a place, and gets there" h2_errand
   # (a fire where the player stands is there to be seen, and burns him to
   # death - 300 is his pose then, which the stand-in model has not; it does
   # neither when it is out. All are saved and loaded)
   for mode in h2fire h2lit h2out; do
      python3 $T/make_pak.py "$WORK/$mode" $mode || fails=$((fails + 1))
   done
   h2_fire() {
      for mode in h2fire h2lit h2out; do
         RHITEST_VERBOSE=1 "$WORK/host_soft" "$CORE" "$WORK/$mode/base/Htic2-0.pak" 700 960x544 960 544 > "$WORK/log.txt" 2>&1 || { tail -5 "$WORK/log.txt"; return 1; }
         tr '\r' '\n' < "$WORK/log.txt" > "$WORK/$mode.txt"
      done
      grep -a -q "lastframe 300" "$WORK/h2fire.txt" || { echo "the fire burnt nobody"; return 1; }
      grep -a -q "lastframe 300" "$WORK/h2lit.txt" "$WORK/h2out.txt" && { echo "a fire that burns nobody did"; return 1; }
      lit=$(grep -a "picture hash" "$WORK/h2lit.txt"); out=$(grep -a "picture hash" "$WORK/h2out.txt")
      [ -n "$lit" ] && [ "$lit" != "$out" ] || { echo "the fire is not to be seen"; return 1; }
      return 0
   }
   check "core in software: Heretic II's effects: a fire is seen, burns the player, and does neither when it is out" h2_fire
   # (the one core has every game in it: Quake II, Heretic II, a mission
   # pack and a film with no level behind it, one after the other, the core
   # loaded once, are each what they are when they come first)
   python3 $T/make_pak.py "$WORK/one_q2" soft && python3 $T/make_pak.py "$WORK/one_h2" h2base && python3 $T/make_pak.py "$WORK/one_film" cin && python3 $T/make_pak.py "$WORK/one_sof" sof || fails=$((fails + 1))
   mkdir -p "$WORK/one_rogue/rogue" && cp "$WORK/one_q2/baseq2/pak0.pak" "$WORK/one_rogue/rogue/" && cp -r "$WORK/one_q2/baseq2" "$WORK/one_rogue/"
   one_core() {
      q2="$WORK/one_q2/baseq2/pak0.pak"; h2="$WORK/one_h2/base/Htic2-0.pak"; rogue="$WORK/one_rogue/rogue/pak0.pak"; film="$WORK/one_film/baseq2/pak0.pak"; sof="$WORK/one_sof/base/pak0.pak"
      for game in "$q2" "$h2" "$rogue" "$film" "$sof"; do
         "$WORK/host_soft" "$CORE" "$game" 60 960x544 960 544 > "$WORK/log.txt" 2>&1 || { tail -5 "$WORK/log.txt"; return 1; }
         alone=$(grep -a "all there was" "$WORK/log.txt")
         for before in "$q2" "$h2" "$rogue" "$film" "$sof"; do
            RHITEST_BEFORE="$before" "$WORK/host_soft" "$CORE" "$game" 60 960x544 960 544 > "$WORK/log.txt" 2>&1 || { tail -5 "$WORK/log.txt"; return 1; }
            [ -n "$alone" ] && [ "$(grep -a "all there was" "$WORK/log.txt")" = "$alone" ] || { echo "$game is not the same after $before"; return 1; }
         done
         # (...one that was put away as it was starting, at another size)
         for played in 0 1 2 3; do
            RHITEST_BEFORE="$q2" RHITEST_BEFORE_FRAMES=$played RHITEST_BEFORE_SIZE=480x272 "$WORK/host_soft" "$CORE" "$game" 60 960x544 960 544 > "$WORK/log.txt" 2>&1 || { tail -5 "$WORK/log.txt"; return 1; }
            [ "$(grep -a "all there was" "$WORK/log.txt")" = "$alone" ] || { echo "$game is not the same after $played frames of another"; return 1; }
         done
      done
      return 0
   }
   check "core in software: Quake II, Heretic II, Soldier of Fortune and a mission pack, one after the other in the one core, each frame and its sound" one_core
   # (...and one that is no game is refused, and nothing comes of it)
   mkdir -p "$WORK/nogame" && cp "$WORK/one_q2/baseq2/pak0.pak" "$WORK/nogame/"
   refused() {
      RHITEST_REFUSED="$WORK/nogame/pak0.pak" "$WORK/host_soft" "$CORE" "$WORK/one_sof/base/pak0.pak" 60 960x544 960 544
   }
   check "core in software: a content that is refused, and then a game" refused
   # (a script moves the panel and has someone act, each waited for, and
   # is saved and loaded as it does; one beside it never ends, and one is
   # cut short)
   python3 $T/make_pak.py "$WORK/h2scene" h2scene || fails=$((fails + 1))
   h2_scene() {
      RHITEST_VERBOSE=1 "$WORK/host_soft" "$CORE" "$WORK/h2scene/base/Htic2-0.pak" 700 960x544 960 544 > "$WORK/log.txt" 2>&1 || { tail -5 "$WORK/log.txt"; return 1; }
      tr '\r' '\n' < "$WORK/log.txt" > "$WORK/h2scene.txt"
      ran=$(grep -a -c "It was run" "$WORK/h2scene.txt")
      [ "$ran" = 1 ] || { echo "a script that had ended was run $ran times, not once"; return 1; }
      grep -a -q "script rhitest/cut: stopped" "$WORK/h2scene.txt" || { echo "a script cut short was not found out"; return 1; }
      played=$(grep -a -c "The panel" "$WORK/h2scene.txt"); over=$(grep -a -c "It is open" "$WORK/h2scene.txt")
      [ "$played" = 1 ] || { echo "the scene was played to its end $played times, not once"; return 1; }
      [ "$over" = 1 ] || { echo "the scene was over $over times, not once"; return 1; }
      # (a button pressed: the rest of it at once, and unsaid)
      rm -rf "$WORK/h2scene/base/save"
      RHITEST_VERBOSE=1 RHITEST_PAD=260:13:6 "$WORK/host_soft" "$CORE" "$WORK/h2scene/base/Htic2-0.pak" 700 960x544 960 544 > "$WORK/log.txt" 2>&1 || { tail -5 "$WORK/log.txt"; return 1; }
      tr '\r' '\n' < "$WORK/log.txt" > "$WORK/h2scene.txt"
      grep -a -q "The panel" "$WORK/h2scene.txt" && { echo "the scene was not skipped"; return 1; }
      grep -a -q "It is open" "$WORK/h2scene.txt" || { echo "the scene, skipped, was not ended"; return 1; }
      return 0
   }
   check "core in software: Heretic II's scripts: a scene saved and loaded in the middle is played to its end" h2_scene
   # (what breaks throws out a key, and the lock the player stands at
   # asks for it, and opens for it - once)
   h2_key() {
      RHITEST_VERBOSE=1 RHITEST_PAD=100:8,240:8,340:8 "$WORK/host_soft" "$CORE" "$WORK/h2base/base/Htic2-0.pak" 420 960x544 960 544 > "$WORK/log.txt" 2>&1 || { tail -5 "$WORK/log.txt"; return 1; }
      tr '\r' '\n' < "$WORK/log.txt" > "$WORK/h2key.txt"
      asked=$(grep -a -c "You need the key" "$WORK/h2key.txt"); opened=$(grep -a -c "It is open" "$WORK/h2key.txt")
      [ "$asked" = 1 ] || { echo "the lock asked for its key $asked times, not once"; return 1; }
      [ "$opened" = 1 ] || { echo "the lock opened $opened times, not once"; return 1; }
      return 0
   }
   check "core in software: Heretic II's lock asks for its key, and opens for it" h2_key
   h2_soft() {
      want=$("$WORK/host_soft" "$CORE" "$WORK/data/baseq2/pak0.pak" 120 960x544 960 544 2>&1 | grep "^picture hash") || return 1
      got=$("$WORK/host_soft" "$CORE" "$WORK/h2/baseq2/pak0.pak" 120 960x544 960 544 2>&1 | grep "^picture hash") || return 1
      [ "$want" = "$got" ] || { echo "the room of Heretic II's files is another picture: $got, not $want"; return 1; }
   }
   check "core in software: the room of Heretic II's files (.m8, .fm) is the room" h2_soft
   check "core: a game loaded from the menu over the opening film is played, not paused under a menu" menu_load soft_in attract
   check "core: a game loaded on a lift has the lift; a door's slab in the player is moved clear" mover_load soft_in mover
   check "core: the autosave of a level come back to is that level ten seconds on, as it was" hub_load soft_in hubload
   check "core: a saved game of a build of another word size is refused" other_arch soft_in
   check "core: damaged saved games are refused, the whole one loaded" damaged_saves soft_in
   states
   # (a save with no seal is given to the game as it is: what the game
   # then does with a damaged level - a laser's beam that never moves on -
   # must still end)
   check "core: a damaged saved level with no seal ends no frame" unsealed_saves box.sav 80
   check "core: a damaged saved game with no seal ends no frame" unsealed_saves game.ssv 40
   check "core: reads no clock" no_clock
   check "core: prints nothing itself and ends nothing" no_stdio
   check "core: its random numbers are its own" no_libc_rand
   check "core: a function an entity has is known to the module's saved games by name" save_names
   check "core: every game module shares the engine's structures as the base game lays them out" layouts
   # (two consoles of the core on a link bus, tools/rhitest/host_link.c:
   # one hosts a game, the other finds it in the join menu and joins it,
   # and is in play two frames after asking - 13 runs in, with the ten the
   # test waits; a console that goes, and messages that are no game's, leave
   # the other running. Two copies of the core's file: one file is one core)
   cc -O1 -Wall -Wextra -Ilibretro-common/include $T/host_link.c -o "$WORK/host_link" -ldl -lpthread || { fails=$((fails + 1)); return; }
   cp "$CORE" "$WORK/link_a.so" && cp "$CORE" "$WORK/link_b.so" && cp "$CORE" "$WORK/link_c.so" || return 1
   link() { on=$1; mode=$2; shift 2; check "link: $on" env "$@" "$WORK/host_link" "$WORK/link_a.so" "$WORK/link_b.so" "$WORK/linkhost/baseq2/pak0.pak" "$WORK/linkjoin/baseq2/pak0.pak" $mode; }
   link "a hosted game is found, joined in two frames and played" play
   link "...with the joiner's console run first" play RHITEST_LINK_ORDER=1
   link "the host's console goes: the joiner runs on" hostgone
   link "the joiner's console goes: the host runs on" joingone
   link "garbage on the bus is survived, and the game goes on" garbage
   link "a frontend without a link bus: nothing is joined, nothing breaks" play RHITEST_NO_LINK=1
   # (a console's place on the bus is not who it is: a third one that only
   # has its menu up leaves, host and joiner both move, the game goes on)
   check "link: a bystander's console goes, the two in the game move on the bus and play on" "$WORK/host_link" "$WORK/link_a.so" "$WORK/link_b.so" "$WORK/linkhost/baseq2/pak0.pak" "$WORK/linkjoin1/baseq2/pak0.pak" bystander "$WORK/link_c.so" "$WORK/linkidle/baseq2/pak0.pak"
   # (a cooperative game: the host takes it to the unit's other level and
   # the joiner is in it two frames on, both by their names)
   check "link: a cooperative game changes level with the joiner in it" "$WORK/host_link" "$WORK/link_a.so" "$WORK/link_b.so" "$WORK/linkcoop/baseq2/pak0.pak" "$WORK/linkjoin/baseq2/pak0.pak" coop
   check "link: a cooperative game is saved and loaded with the joiner in it" "$WORK/host_link" "$WORK/link_a.so" "$WORK/link_b.so" "$WORK/linkcoopsave/baseq2/pak0.pak" "$WORK/linkjoin/baseq2/pak0.pak" coop
   # (the same hosted game from directories named ctf: Capture the Flag's
   # module is the one that runs it)
   mkdir -p "$WORK/ctfhost" "$WORK/ctfjoin" && rm -rf "$WORK/ctfhost/ctf" "$WORK/ctfjoin/ctf" \
      && cp -r "$WORK/linkhost/baseq2" "$WORK/ctfhost/ctf" && cp -r "$WORK/linkjoin/baseq2" "$WORK/ctfjoin/ctf" || fails=$((fails + 1))
   ctf_link() {
      RHITEST_VERBOSE=1 "$WORK/host_link" "$WORK/link_a.so" "$WORK/link_b.so" "$WORK/ctfhost/ctf/pak0.pak" "$WORK/ctfjoin/ctf/pak0.pak" play > "$WORK/log.txt" 2>&1 || { tail -5 "$WORK/log.txt"; return 1; }
      grep -a -q "game module ctf " "$WORK/log.txt" || { echo "the game was not run by Capture the Flag's module"; return 1; }
      grep -a "^link:" "$WORK/log.txt"
   }
   check "link: a hosted game of Capture the Flag's module is joined and played" ctf_link
   check "link: a game of three, both joiners in it" "$WORK/host_link" "$WORK/link_a.so" "$WORK/link_b.so" "$WORK/linkhost/baseq2/pak0.pak" "$WORK/linkjoin/baseq2/pak0.pak" three "$WORK/link_c.so" "$WORK/linkjoin2/baseq2/pak0.pak"
   # (states of the whole session, as the frontend takes them for run-ahead
   # and rewind: gone back to, everything comes again as it was, and frames
   # that are run ahead and taken back change nothing of what follows)
   for m in linkflags linkflagged; do
      python3 $T/make_pak.py "$WORK/$m" $m && mkdir -p "$WORK/$m/ctf" && cp "$WORK/$m/baseq2/pak0.pak" "$WORK/$m/ctf/" || fails=$((fails + 1))
   done
   link "...a frame run ahead" play RHITEST_MOVE=1 RHITEST_AHEAD=1
   link "...three, the joiner's console first" play RHITEST_MOVE=1 RHITEST_AHEAD=3 RHITEST_LINK_ORDER=1
   link "...run ahead, and the host's console goes" hostgone RHITEST_AHEAD=2
   link "...run ahead, and the joiner's console goes" joingone RHITEST_AHEAD=2
   link "...run ahead, with garbage on the bus" garbage RHITEST_AHEAD=2
   link "...gone back to a state, and played again" play RHITEST_MOVE=1 RHITEST_AGAIN=30
   check "link: a frame run ahead is what comes, on both consoles" link_ahead 2
   linked() {
      on=$1; host=$2; join=$3; mode=$4; how=$5; shift 5
      [ $mode != three ] || set -- "$WORK/link_c.so" "$WORK/linkjoin2/baseq2/pak0.pak"
      check "link: $on" env RHITEST_MOVE=1 $how "$WORK/host_link" "$WORK/link_a.so" "$WORK/link_b.so" "$WORK/$host/pak0.pak" "$WORK/$join/pak0.pak" $mode "$@"
   }
   linked "a cooperative game run ahead, over a change of level" linkcoop/baseq2 linkjoin/baseq2 coop RHITEST_AHEAD=2
   linked "...gone back to a state, and played again" linkcoop/baseq2 linkjoin/baseq2 coop RHITEST_AGAIN=30
   linked "...saved and loaded, run ahead" linkcoopsave/baseq2 linkjoin/baseq2 coop RHITEST_AHEAD=2
   linked "a game of three run ahead" linkhost/baseq2 linkjoin/baseq2 three RHITEST_AHEAD=2
   linked "...gone back to a state, and played again" linkhost/baseq2 linkjoin/baseq2 three RHITEST_AGAIN=30
   linked "Capture the Flag, a team each, run ahead" linkflags/ctf linkflagged/ctf play RHITEST_AHEAD=2
   linked "...gone back to a state, and played again" linkflags/ctf linkflagged/ctf play RHITEST_AGAIN=30
   # (one that is loaded where its level is not up: the host's console brings
   # it up again, the others join it again, and everybody is where he was)
   for m in linkleaves linkaway linkfilm; do python3 $T/make_pak.py "$WORK/$m" $m || fails=$((fails + 1)); done
   for game in rogue zaero ctf; do
      for m in linkhost linkjoin linkidle; do mkdir -p "$WORK/$m/$game" && cp "$WORK/$m/baseq2/pak0.pak" "$WORK/$m/$game/" || fails=$((fails + 1)); done
   done
   check "link: a state is loaded by another run of the cores" session_kept baseq2 linkhost linkjoin 120
   check "link: ...of a cooperative game" session_kept baseq2 linkcoop linkjoin 170 coop
   check "link: ...of a deathmatch of Rogue's" session_kept rogue linkhost linkjoin 120
   check "link: ...of a deathmatch of Zaero's" session_kept zaero linkhost linkjoin 130
   check "link: ...of Capture the Flag" session_kept ctf linkflags linkflagged 130
   check "link: ...of three" session_three
   check "link: ...of a film between two levels" session_film
   check "link: a state is loaded on another level" session_back linkcoop linkjoin 170 400 coop
   check "link: ...with the joiner gone from the game" session_back linkhost linkleaves 120 220 garbage RHITEST_LEAVE=140
   check "link: ...and the host on another level" session_back linkcoop linkleaves 120 400 coop RHITEST_LEAVE=140
   check "link: ...and the joiner in a game of his own" session_back linkhost linkaway 120 230 garbage RHITEST_LEAVE=140
   check "link: a damaged one is loaded by nobody" session_damaged
   check "core: a menu opened with no level up is drawn" "$WORK/host_soft" "$CORE" "$WORK/menustart/baseq2/pak0.pak" 60 960x544 960 544
   check "link: the multiplayer and join menus without a link bus" "$WORK/host_soft" "$CORE" "$WORK/linkmenu/baseq2/pak0.pak" 180 960x544 960 544
   check "core: two runs are the same sample for sample, pixel for pixel" same_run env RHITEST_AUDIO=900 "$WORK/host_soft" "$CORE" "$WORK/data/baseq2/pak0.pak" 300 960x544 960 544
   # (no allocation in a frame of play: counted by a preloaded malloc,
   # which a sanitizer's own preload leaves no room for)
   if [ -z "${LD_PRELOAD:-}" ] && cc -O1 -shared -fPIC $T/alloc_count.c -o "$WORK/alloc_count.so" -ldl; then
      check "core in software: nothing is allocated in a frame of play" env LD_PRELOAD="$WORK/alloc_count.so" "$WORK/host_soft" "$CORE" "$WORK/data/baseq2/pak0.pak" 240 960x544 960 544
      # (its figures are loaded with the level, and what is under none of
      # a picture's names is looked for once)
      check "core in software: ...nor in one of Soldier of Fortune's, shooting" env RHITEST_PAD=120:13:150 LD_PRELOAD="$WORK/alloc_count.so" "$WORK/host_soft" "$CORE" "$WORK/sof/base/pak0.pak" 300 960x544 960 544
      check "core in software: ...nor when somebody is shot there" env RHITEST_PAD=250:13:150 LD_PRELOAD="$WORK/alloc_count.so" "$WORK/host_soft" "$CORE" "$WORK/sofman/base/pak0.pak" 330 960x544 960 544
      check "core in software: ...nor when an arm is shot off" env RHITEST_PAD=150:13:150 LD_PRELOAD="$WORK/alloc_count.so" "$WORK/host_soft" "$CORE" "$WORK/sofarm/base/pak0.pak" 330 960x544 960 544
      check "core in software: ...nor when a grenade goes off by somebody" env RHITEST_PAD=120:7:4 LD_PRELOAD="$WORK/alloc_count.so" "$WORK/host_soft" "$CORE" "$WORK/sofblown/base/pak0.pak" 420 960x544 960 544
      check "core in software: ...nor when a pane comes apart" env RHITEST_PAD=120:13:40 LD_PRELOAD="$WORK/alloc_count.so" "$WORK/host_soft" "$CORE" "$WORK/sofbreak/base/pak0.pak" 260 960x544 960 544
      # (one that is no .m8 was looked for as one each time it was drawn)
      rm -rf "$WORK/sofscene/base/save"
      check "core in software: ...nor when a picture of theirs is up in a scene" env LD_PRELOAD="$WORK/alloc_count.so" "$WORK/host_soft" "$CORE" "$WORK/sofscene/base/pak0.pak" 400 960x544 960 544
      check "core in software: ...nor with effects that come and go" env LD_PRELOAD="$WORK/alloc_count.so" "$WORK/host_soft" "$CORE" "$WORK/sofeffect/base/pak0.pak" 120 320x240 320 240
      check "core in software: ...nor as shots go into a wall" env RHITEST_PAD=120:13:300 LD_PRELOAD="$WORK/alloc_count.so" "$WORK/host_soft" "$CORE" "$WORK/sofeffect/base/pak0.pak" 400 320x240 320 240
      check "core in software: ...nor with their music, and seventy things in view" env LD_PRELOAD="$WORK/alloc_count.so" "$WORK/host_soft" "$CORE" "$WORK/sofsound/base/pak0.pak" 720 320x240 320 240
      rm -rf "$WORK/sofscene/base/save"
      check "core on Vulkan: ...nor there" env LD_PRELOAD="$WORK/alloc_count.so" "$WORK/host_vulkan" "$WORK/core_alloc.rgba" 400 plain "$CORE" "$WORK/sofscene/base/pak0.pak"
      check "core on Vulkan: the core allocates nothing in a frame of play" env LD_PRELOAD="$WORK/alloc_count.so" "$WORK/host_vulkan" "$WORK/core_alloc.rgba" 240 plain "$CORE" "$WORK/data/baseq2/pak0.pak"
      check "core on Vulkan: ...nor in the busy room's" env LD_PRELOAD="$WORK/alloc_count.so" "$WORK/host_vulkan" "$WORK/core_alloc.rgba" 240 plain "$CORE" "$WORK/busy/baseq2/pak0.pak"
   fi
}

deko3d() {
   # (a build of the core of its own, linked with the stand-in, and of a
   # copy: the objects of the one beside this are not its)
   DK=$WORK/deko3d
   mkdir -p "$DK/tree"
   cc -O1 -Wall -Wextra -Wno-missing-field-initializers -shared -fPIC -I$T/deko3d $T/deko3d/model.c -o "$DK/libdeko3d.so" -lOSMesa \
      || { echo "FAIL  deko3d: the stand-in did not build (libOSMesa?)"; fails=$((fails + 1)); return; }
   cc -O1 -Wall -D__LIBRETRO__ -DHAVE_DEKO3D $INC -I$T/deko3d $T/host_deko3d.c $T/scene.c $T/qgl_defs.c ref_gl/rhi/rhi_qgl.c \
      ref_gl/rhi/rhi_deko3d.c -o "$DK/host" -L"$DK" -ldeko3d -Wl,-rpath,"$DK" -lm -ldl || { fails=$((fails + 1)); return; }
   references || { echo "FAIL  deko3d: OpenGL's pictures could not be made (libOSMesa?)"; fails=$((fails + 1)); return; }
   check "deko3d: scene" "$DK/host" "$DK/scene0.rgba" 1
   check "deko3d: scene is OpenGL's" same "$WORK/gl0.rgba" "$DK/scene0.rgba" 320 240 0.02 0.0002
   check "deko3d: scene, 4 frames over the sync indices, resized on the way" "$DK/host" "$DK/scene3.rgba" 4
   check "deko3d: ...is OpenGL's" same "$WORK/gl3.rgba" "$DK/scene3.rgba" 320 240
   core_build() {
      tar --exclude=./.git --exclude='*.o' --exclude='*.so' --exclude='*.dll' -cf - . | tar -xf - -C "$DK/tree" || return 1
      ( unset LD_PRELOAD
        make -C "$DK/tree" -j"$(nproc)" platform=unix HAVE_VULKAN=0 HAVE_DEKO3D=1 CC="${CORE_CC:-cc} -Werror=implicit-function-declaration -I$ROOT/$T/deko3d" \
           GL_LIB="-L$DK -ldeko3d -Wl,-rpath,$DK" )
   }
   check "core with the deko3d renderer builds" core_build
   # (a frontend built without the library has the core all the same)
   weakly() { ! nm -D "$DK/tree/vitaquake2_libretro.so" | grep " U dk[A-Z]"; }
   check "core with the deko3d renderer: the library is referred to weakly (DK_LIBRARY)" weakly
   CORE=$DK/tree/vitaquake2_libretro.so
   [ -f "$CORE" ] || return
   # (the picture it is held to: the same build's on OpenGL)
   dkgl() { RHITEST_RENDERER=opengl "$WORK/host_gl" "$DK/gl_$1.rgba" $2 "$CORE" "$WORK/$1/baseq2/pak0.pak"; }
   dk() { # dk NAME DATA FRAMES [VAR=VALUE...]: the core on deko3d, its picture $DK/NAME.rgba
      pic=$1; data=$2; n=$3; shift 3
      env "$@" "$DK/host" "$DK/$pic.rgba" $n plain "$CORE" "$WORK/$data/baseq2/pak0.pak"
   }
   python3 $T/make_pak.py "$WORK/fire" fire || return 1
   for d in "data 120" "fire 120" "console 20"; do
      set -- $d
      check "core on OpenGL: $1" dkgl $1 $2
   done
   check "core on deko3d: the room, a context lost on the way" dk room data 120 RHITEST_AUDIO=900
   check "core on deko3d: ...is the core's OpenGL picture" same "$DK/gl_data.rgba" "$DK/room.rgba" 960 544 0.5 0.005
   check "core on deko3d: the blaster fired at the wall" dk fire fire 120
   check "core on deko3d: ...is the core's OpenGL picture, spark for spark" same "$DK/gl_fire.rgba" "$DK/fire.rgba" 960 544 0.2 0.001
   check "core on deko3d: the console, asked for by name" dk console console 20 RHITEST_RENDERER=deko3d
   check "core on deko3d: ...is the core's OpenGL console" same "$DK/gl_console.rgba" "$DK/console.rgba" 960 544 0.5 0.005
   check "core on deko3d: the room with nothing tinting the view" dk door door 120
   door deko3d "$DK/door.rgba"
   gpu_dk() { "$DK/host" "$1" 120 plain "$CORE" "$WORK/$2/baseq2/pak0.pak"; }
   check "core on deko3d: a busy room is drawn from the GPU's memory, and is the picture the CPU's arrays make" on_gpu dk busy 0.01 0.0001 gpu_dk
   check "core on deko3d: ...and with the models' shadows" on_gpu dk still 0.25 0.02 gpu_dk
   check "core on deko3d: a level of hundreds of textures and sounds is in play within a twentieth of a second, its textures in a few blocks of memory" \
      dk heavy heavy 120 RHITEST_AUDIO=900 RHITEST_LOAD=50 RHITEST_MEMORY=120
   check "core on deko3d: ...and is the same room" same "$DK/room.rgba" "$DK/heavy.rgba" 960 544 0.5 0.005
   check "core on deko3d: a level's textures are uploaded once" dk once heavy 6 RHITEST_UPLOADS=3200
   check "core on deko3d: the GPU stalled, no frame of play waits for it" dk stall data 240 RHITEST_STALL=150:170 RHITEST_AUDIO=900
   for skip in 3 7; do
      check "core on deko3d: $skip frames in $((skip + 1)) the frontend skips, the GPU behind" dk skip data 120 RHITEST_SKIP=$skip
      check "core on deko3d: ...and the room is drawn all the same" same "$DK/room.rgba" "$DK/skip.rgba" 960 544 0.5 0.005
   done
   check "core on deko3d: frames it is told are skipped are not drawn" dk hint data 120 RHITEST_SKIP=3 RHITEST_HINT=1
   check "core on deko3d: ...and the room is drawn all the same" same "$DK/room.rgba" "$DK/hint.rgba" 960 544 0.5 0.005
   # (the Switch's frontend has the core in it for good: one game after another)
   python3 $T/make_pak.py "$DK/h2base" h2base || fails=$((fails + 1))
   check "core on deko3d: Quake II after Heretic II" dk after data 120 RHITEST_BEFORE="$DK/h2base/base/Htic2-0.pak"
   check "core on deko3d: ...is what it is by itself" cmp "$DK/room.rgba" "$DK/after.rgba"
   check "core with the deko3d renderer: a frontend with no such context gets OpenGL's" dkgl data 120
   if [ -z "${LD_PRELOAD:-}" ] && cc -O1 -shared -fPIC $T/alloc_count.c -o "$DK/alloc_count.so" -ldl; then
      check "core on deko3d: the core allocates nothing in a frame of play" dk alloc data 240 LD_PRELOAD="$DK/alloc_count.so"
   fi
}

metal() {
   # (a build of the core of its own, linked with the stand-in, and of a
   # copy: the objects of the one beside this are not its)
   MT=$WORK/metal
   mkdir -p "$MT/tree" "$MT/alone" "$MT/native"
   LLVM_DIS=${LLVM_DIS:-$(command -v llvm-dis || command -v llvm-dis-18 || command -v llvm-dis-17 || command -v llvm-dis-19 || true)}
   export LLVM_DIS
   CLANG=${CLANG:-$(command -v clang || command -v clang-18 || command -v clang-17 || command -v clang-19 || true)}
   [ -n "$LLVM_DIS" ] && [ -n "$CLANG" ] || { echo "FAIL  metal: llvm-dis and clang make the shaders this machine's code, and one is not here"; fails=$((fails + 1)); return; }
   # (the libraries are taken apart as Metal takes them: the container,
   # the hash of the bitcode, what each function says it takes and gives)
   check "metal: the AIR the core carries is libraries of functions with what they take" \
      python3 $T/metal/air_native.py "$MT/native" ref_gl/rhi/shaders/q2_air.inc
   for f in "$MT"/native/*.ll; do
      "$CLANG" -O2 -w -fPIC -c -x ir "$f" -o "${f%.ll}.o" || { echo "FAIL  metal: $(basename "$f") did not compile"; fails=$((fails + 1)); return; }
   done
   cc -O2 -Wall -Wextra -shared -fPIC -I$T/metal $T/metal/mtlsim.c "$MT/native/air_native.c" "$MT"/native/*.o -o "$MT/libmtlsim.so" -lm \
      || { echo "FAIL  metal: the stand-in did not build"; fails=$((fails + 1)); return; }
   cc -O1 -Wall -D__LIBRETRO__ -DHAVE_METAL -DHOST_MTLSIM $INC -isystem $T/metal $T/host_metal.c $T/scene.c $T/qgl_defs.c ref_gl/rhi/rhi_qgl.c \
      ref_gl/rhi/rhi_metal.c -o "$MT/host" -L"$MT" -lmtlsim -Wl,-rpath,"$MT" -lm -ldl || { fails=$((fails + 1)); return; }
   c89() {
      cc -std=c89 -ansi -pedantic -Werror=pedantic -Werror=declaration-after-statement -Wno-long-long -Wno-variadic-macros -Wall -Werror \
         -D__LIBRETRO__ $INC -isystem $T/metal -DHAVE_METAL -c ref_gl/rhi/rhi_metal.c -o /dev/null
   }
   check "metal: the renderer is C89" c89
   references || { echo "FAIL  metal: OpenGL's pictures could not be made (libOSMesa?)"; fails=$((fails + 1)); return; }
   check "metal: scene" "$MT/host" "$MT/scene0.rgba" 1
   check "metal: scene is OpenGL's" same "$WORK/gl0.rgba" "$MT/scene0.rgba" 320 240 0.5 0.005
   # (...with a frame whose uploads and draws come by turns, as lights
   # over walls make them: each draw has the texture as it was then, in the
   # one pass the frame stays)
   check "metal: scene, 4 frames over the sync indices, resized on the way, the GPU with no room for some" "$MT/host" "$MT/scene3.rgba" 4
   check "metal: ...is OpenGL's" same "$WORK/gl3.rgba" "$MT/scene3.rgba" 320 240
   # (a GPU that is not Apple's has no tile memory for the depth, takes
   # constants at multiples of 256 and has the level copied into its own)
   check "metal: the same on a GPU that is not Apple's" env MTLSIM_TILED=0 "$MT/host" "$MT/scene3u.rgba" 4
   check "metal: ...is the same picture" cmp "$MT/scene3.rgba" "$MT/scene3u.rgba"
   core_build() { # core_build DIR MAKE-ARGUMENTS...
      dir=$1; shift
      tar --exclude=./.git --exclude='*.o' --exclude='*.so' --exclude='*.dll' -cf - . | tar -xf - -C "$dir" || return 1
      ( unset LD_PRELOAD
        make -C "$dir" -j"$(nproc)" platform=unix HAVE_VULKAN=0 HAVE_METAL=1 "$@" \
           CC="${CORE_CC:-cc} -Werror=implicit-function-declaration -isystem $ROOT/$T/metal" \
           METAL_LIB="-L$MT -lmtlsim -Wl,-rpath,$MT" )
   }
   check "core with the Metal renderer builds" core_build "$MT/tree"
   # (what it asks the system for is the Objective-C runtime, and no
   # framework: Metal's objects come from the frontend)
   runtime_alone() {
      nm -D --undefined-only "$MT/tree/vitaquake2_libretro.so" | grep -q " objc_msgSend" || return 1
      ! nm -D --undefined-only "$MT/tree/vitaquake2_libretro.so" | grep " MTL"
   }
   check "core with the Metal renderer: it links the Objective-C runtime, and not Metal" runtime_alone
   CORE=$MT/tree/vitaquake2_libretro.so
   [ -f "$CORE" ] || return
   # (the picture it is held to: the same build's on OpenGL)
   mtgl() { RHITEST_RENDERER=opengl "$WORK/host_gl" "$MT/gl_$1.rgba" $2 "$CORE" "$WORK/$1/${3:-baseq2}/pak0.pak"; }
   mt() { # mt NAME DATA FRAMES [VAR=VALUE...]: the core on Metal, its picture $MT/NAME.rgba
      pic=$1; data=$2; n=$3; shift 3
      env "$@" "$MT/host" "$MT/$pic.rgba" $n plain "$CORE" "$WORK/$data/${MT_GAME:-baseq2}/pak0.pak"
   }
   python3 $T/make_pak.py "$WORK/fire" fire || return 1
   for d in "data 120" "fire 120" "console 20"; do
      set -- $d
      check "core on OpenGL: $1" mtgl $1 $2
   done
   check "core on Metal: the room, a context lost on the way" mt room data 120 RHITEST_AUDIO=900
   check "core on Metal: ...is the core's OpenGL picture" same "$MT/gl_data.rgba" "$MT/room.rgba" 960 544 0.5 0.005
   check "core on Metal: the blaster fired at the wall" mt fire fire 120
   check "core on Metal: ...is the core's OpenGL picture, spark for spark" same "$MT/gl_fire.rgba" "$MT/fire.rgba" 960 544 0.2 0.001
   check "core on Metal: the console, asked for by name" mt console console 20 RHITEST_RENDERER=metal
   check "core on Metal: ...is the core's OpenGL console" same "$MT/gl_console.rgba" "$MT/console.rgba" 960 544 0.5 0.005
   check "core on Metal: the room with nothing tinting the view" mt door door 120
   door Metal "$MT/door.rgba"
   # (the other games' files and models, and Soldier of Fortune's effects)
   python3 $T/make_pak.py "$WORK/h2" h2 && python3 $T/make_pak.py "$WORK/sof46" sof46 && python3 $T/make_pak.py "$WORK/sof" sof \
      && python3 $T/make_pak.py "$WORK/sofeffect" sofeffect || fails=$((fails + 1))
   check "core on Metal: the room of Heretic II's files (.m8, .fm)" mt h2 h2 120
   check "core on Metal: ...is the room" same "$MT/room.rgba" "$MT/h2.rgba" 960 544 0.5 0.005
   check "core on Metal: the room of Soldier of Fortune's files (version 46, .m32)" mt sof46 sof46 120
   check "core on Metal: ...is the room" same "$MT/room.rgba" "$MT/sof46.rgba" 960 544 0.5 0.005
   check "core on OpenGL: Soldier of Fortune's own layout and models (.ghb)" mtgl sof 120 base
   check "core on Metal: Soldier of Fortune's own layout and models (.ghb)" "$MT/host" "$MT/sof.rgba" 120 plain "$CORE" "$WORK/sof/base/pak0.pak"
   check "core on Metal: ...is OpenGL's picture" same "$MT/gl_sof.rgba" "$MT/sof.rgba" 960 544 1.0 0.01
   check "core on Metal: Soldier of Fortune's effects" "$MT/host" "$MT/eft.rgba" 200 plain "$CORE" "$WORK/sofeffect/base/pak0.pak"
   effects "core on Metal" "$MT/eft.rgba" 178 146 206
   # (a film: its picture is a texture made anew every frame)
   check "core on OpenGL: a film" mtgl cin 100
   check "core on Metal: a film" mt cin cin 100
   check "core on Metal: ...is the core's OpenGL picture" same "$MT/gl_cin.rgba" "$MT/cin.rgba" 960 544 0.5 0.005
   gpu_mt() { "$MT/host" "$1" 120 plain "$CORE" "$WORK/$2/baseq2/pak0.pak"; }
   check "core on Metal: a busy room is drawn from the GPU's memory, and is the picture the CPU's arrays make" on_gpu mt busy 0.01 0.0001 gpu_mt
   check "core on Metal: ...and with the models' shadows" on_gpu mt still 0.25 0.02 gpu_mt
   check "core on Metal: a level of hundreds of textures and sounds is in play within a twentieth of a second" \
      mt heavy heavy 120 RHITEST_AUDIO=900 RHITEST_LOAD=50
   check "core on Metal: ...and is the same room" same "$MT/room.rgba" "$MT/heavy.rgba" 960 544 0.5 0.005
   check "core on Metal: a level's textures are uploaded once" mt once heavy 6 RHITEST_UPLOADS=3200
   # (nothing of the core's waits for the GPU, in any run here: over a
   # stall the frames are run, heard and not drawn)
   check "core on Metal: the GPU stalled, no frame waits for it" mt stall data 240 RHITEST_STALL=150:170 RHITEST_AUDIO=900
   check "core on Metal: the GPU six frames behind, more than there is to record with" mt behind data 120 RHITEST_LAG=6
   check "core on Metal: ...and the room is drawn all the same" same "$MT/room.rgba" "$MT/behind.rgba" 960 544 0.5 0.005
   for skip in 3 7; do
      check "core on Metal: $skip frames in $((skip + 1)) the frontend skips, the GPU behind" mt skip data 120 RHITEST_SKIP=$skip
      check "core on Metal: ...and the room is drawn all the same" same "$MT/room.rgba" "$MT/skip.rgba" 960 544 0.5 0.005
   done
   check "core on Metal: frames it is told are skipped are not drawn" mt hint data 120 RHITEST_SKIP=3 RHITEST_HINT=1
   check "core on Metal: ...and the room is drawn all the same" same "$MT/room.rgba" "$MT/hint.rgba" 960 544 0.5 0.005
   # (the frontend restarts its video, for fullscreen say: the core keeps
   # its context, is not told, and goes on through the new interface)
   check "core on Metal: the frontend's video restarted, the context kept" mt restart data 120 RHITEST_RESTART=100
   check "core on Metal: ...and the room is drawn all the same" same "$MT/room.rgba" "$MT/restart.rgba" 960 544 0.5 0.005
   check "core on Metal: the room on a GPU that is not Apple's" mt intel data 120 MTLSIM_TILED=0
   check "core on Metal: ...is the same picture" cmp "$MT/room.rgba" "$MT/intel.rgba"
   # (every frame drawn, not the last ones alone: the pictures the
   # frontend draws from late are the ones it was handed)
   check "core on Metal: every frame of the fight drawn, each picture what it was when the frontend comes to it" mt all fire 60 RHITEST_DRAWN=60
   # (iOS and tvOS have the core in the frontend for good: one game after another)
   python3 $T/make_pak.py "$MT/h2base" h2base || fails=$((fails + 1))
   check "core on Metal: Quake II after Heretic II" mt after data 120 RHITEST_BEFORE="$MT/h2base/base/Htic2-0.pak"
   check "core on Metal: ...is what it is by itself" cmp "$MT/room.rgba" "$MT/after.rgba"
   check "core with the Metal renderer: a frontend with no such context gets OpenGL's" mtgl data 120
   # (by a fight's last quarter the renderer has every buffer and texture
   # it draws the fight with)
   check "core on Metal: no buffer or texture is made in a frame of play" mt steady fire 240 RHITEST_STEADY=1
   if [ -z "${LD_PRELOAD:-}" ] && cc -O1 -shared -fPIC $T/alloc_count.c -o "$MT/alloc_count.so" -ldl; then
      check "core on Metal: the core allocates nothing in a frame of play" mt alloc data 240 LD_PRELOAD="$MT/alloc_count.so"
   fi
   # (iOS and tvOS have no other hardware renderer: the core links without
   # OpenGL, and draws)
   check "core with the Metal renderer alone builds" core_build "$MT/alone" HAVE_OPENGL=0 DEBUG=1
   CORE=$MT/alone/vitaquake2_libretro.so
   [ -f "$CORE" ] || return
   check "core with the Metal renderer alone: the room" mt alone data 120
   check "core with the Metal renderer alone: ...is the room" same "$MT/room.rgba" "$MT/alone.rgba" 960 544 0.5 0.005
}

windows() {
   DLL=${CORE_DLL:-$ROOT/vitaquake2_libretro.dll}
   MINGW=${CC_WIN:-x86_64-w64-mingw32-gcc}
   # (the 64-bit loader itself where the distribution has it off the path:
   # its "wine" wrapper wants the 32-bit one installed as well)
   if [ -z "${WINE:-}" ]; then
      if [ -x /usr/lib/wine/wine64 ]; then WINE=/usr/lib/wine/wine64
      else WINE=$(command -v wine64 || command -v wine || echo wine); fi
   fi
   if ! command -v "$MINGW" > /dev/null || ! [ -x "$WINE" ]; then
      echo "FAIL  windows: needs $MINGW and wine"; fails=$((fails + 1)); return
   fi
   references || { echo "FAIL  windows: OpenGL's pictures could not be made (libOSMesa?)"; fails=$((fails + 1)); return; }
   for api in d3d9 d3d11 d3d12; do
      libs="-l$api"; [ $api = d3d9 ] || libs="$libs -ldxguid"
      "$MINGW" -O1 -Wall -D__LIBRETRO__ -DHAVE_$(echo $api | tr a-z A-Z) -Ilibretro-common/include $T/host_$api.c $T/scene.c \
         $T/qgl_defs.c ref_gl/rhi/rhi_qgl.c ref_gl/rhi/rhi_$api.c -o "$WORK/host_$api.exe" $libs || { fails=$((fails + 1)); return; }
   done
   if [ -z "${DISPLAY:-}" ]; then
      Xvfb :93 -screen 0 800x600x24 > /dev/null 2>&1 &
      XVFB_PID=$!
      DISPLAY=:93; export DISPLAY
      sleep 2
   fi
   # (wine wants a runtime directory of the user's; a prefix of the test's own)
   XDG_RUNTIME_DIR=$WORK/run; WINEPREFIX=$WORK/wine; WINEDEBUG=-all
   # (no debugger on a crash: a crashed run ends at once, as a failure)
   WINEDLLOVERRIDES="winedbg.exe=d"
   export XDG_RUNTIME_DIR WINEPREFIX WINEDEBUG WINEDLLOVERRIDES
   mkdir -p "$XDG_RUNTIME_DIR"; chmod 700 "$XDG_RUNTIME_DIR"
   "$WINE" wineboot -i > /dev/null 2>&1
   w() { exe=$1; out=$2; shift 2; ( cd "$WORK" && timeout 600 "$WINE" "$exe" "Z:$out" "$@" ); }
   for run in "d3d9 1 -" "d3d11 1 v2" "d3d11 1 v1" "d3d12 1 v2" "d3d12 1 v1"; do
      set -- $run
      check "$1 ($3): scene" w host_$1.exe "$WORK/$1$3.rgba" $2 $3
      check "$1 ($3): scene is OpenGL's" same "$WORK/gl0.rgba" "$WORK/$1$3.rgba" 320 240 0.5 0.005
   done
   check "d3d12: scene for an upscaler, motion vectors, depth" w host_d3d12.exe "$WORK/d3d12u.rgba" 3 upscaler
   check "d3d12: ...is OpenGL's but for the jitter" same "$WORK/gl2.rgba" "$WORK/d3d12u.rgba" 320 240 3 0.06
   if [ ! -f "$DLL" ]; then
      echo "FAIL  windows: no core at $DLL (make platform=win, or CORE_DLL=)"; fails=$((fails + 1)); return
   fi
   cp "$DLL" "$WORK/core.dll"
   for run in "d3d9 -" "d3d11 v2" "d3d11 v1" "d3d12 v2" "d3d12 v1"; do
      set -- $run
      check "core on $1 ($2): the room, a context lost on the way" w host_$1.exe "$WORK/core_$1$2.rgba" 120 $2 "Z:$WORK/core.dll" "Z:$WORK/data/baseq2/pak0.pak"
      [ -f "$WORK/core_gl.rgba" ] && check "core on $1 ($2): ...is the core's OpenGL picture" same "$WORK/core_gl.rgba" "$WORK/core_$1$2.rgba" 960 544 0.5 0.005
   done
   # (the sparks of a shot are where the Linux build's are: the engine's
   # random numbers, not the C library's)
   if [ -f "$WORK/fire_gl.rgba" ]; then
      check "core on d3d11: the blaster fired at the wall" w host_d3d11.exe "$WORK/fire_d3d11.rgba" 120 v2 "Z:$WORK/core.dll" "Z:$WORK/fire/baseq2/pak0.pak"
      check "core on d3d11: ...is the Linux build's OpenGL picture, spark for spark" same "$WORK/fire_gl.rgba" "$WORK/fire_d3d11.rgba" 960 544 0.2 0.001
   fi
   gpu_win() { api=$1; how=$2; shift 2; w host_$api.exe "$1" 120 $how "Z:$WORK/core.dll" "Z:$WORK/$2/baseq2/pak0.pak"; }
   for run in "d3d9 -" "d3d11 v2" "d3d12 v2"; do
      set -- $run
      check "core on $1: a busy room is drawn from the GPU's memory, and is the picture the CPU's arrays make" on_gpu $1 busy 0.01 0.0001 gpu_win $1 $2
      check "core on $1: ...and with the models' shadows" on_gpu $1 still 0.25 0.02 gpu_win $1 $2
   done
   # (fast-forward: frames begun on the sync index of the one before)
   wskip() { RHITEST_SKIP=3 w "$@"; }
   check "core on d3d12: frames the frontend skips" wskip host_d3d12.exe "$WORK/core_d3d12skip.rgba" 120 v2 "Z:$WORK/core.dll" "Z:$WORK/data/baseq2/pak0.pak"
   check "core on d3d12: ...and the room is drawn all the same" same "$WORK/core_d3d12v2.rgba" "$WORK/core_d3d12skip.rgba" 960 544 0.5 0.005
   check "core on d3d11: the room with nothing tinting the view" w host_d3d11.exe "$WORK/door_d3d11.rgba" 120 v2 "Z:$WORK/core.dll" "Z:$WORK/door/baseq2/pak0.pak"
   door d3d11 "$WORK/door_d3d11.rgba"
   whint() { RHITEST_SKIP=3 RHITEST_HINT=1 w "$@"; }
   check "core on d3d11: frames it is told are skipped are not drawn" whint host_d3d11.exe "$WORK/core_d3d11hint.rgba" 120 v2 "Z:$WORK/core.dll" "Z:$WORK/data/baseq2/pak0.pak"
   check "core on d3d11: ...and the room is drawn all the same" same "$WORK/core_d3d11v2.rgba" "$WORK/core_d3d11hint.rgba" 960 544 0.5 0.005
   # (the one core that is loaded plays Heretic II and then Quake II)
   python3 $T/make_pak.py "$WORK/h2base_win" h2base || fails=$((fails + 1))
   wafter() { RHITEST_BEFORE="Z:$WORK/h2base_win/base/Htic2-0.pak" w "$@"; }
   # (...the first of them on the same renderer, in software, or on another
   # one whose context never came)
   wother() { RHITEST_BEFORE_RENDERER=software wafter "$@"; }
   wnever() { RHITEST_BEFORE_RENDERER=$NEVER RHITEST_BEFORE_CONTEXT=1 wafter "$@"; }
   for run in "d3d9 - d3d12" "d3d11 v2 d3d9" "d3d12 v2 d3d11"; do
      set -- $run
      api=$1; NEVER=$3; export NEVER
      for how in after other never; do
         case $how in after) said="Quake II after Heretic II" ;; other) said="...and after it in software" ;; never) said="...and after it on $3" ;; esac
         check "core on $api: $said" w$how host_$api.exe "$WORK/core_${how}_$api.rgba" 120 $2 "Z:$WORK/core.dll" "Z:$WORK/data/baseq2/pak0.pak"
         check "core on $api: ...is what it is by itself" cmp "$WORK/core_$api$2.rgba" "$WORK/core_${how}_$api.rgba"
      done
      SOFT_BEFORE="Z:$WORK/h2base_win/base/Htic2-0.pak"
      check "core in software: after a game on $api" soft_after w host_$api.exe "$WORK/soft.rgba" 60 $2 "Z:$WORK/core.dll" "Z:$WORK/data/baseq2/pak0.pak"
   done
   check "core on d3d12: drawn for an upscaler" w host_d3d12.exe "$WORK/core_d3d12u.rgba" 120 upscaler "Z:$WORK/core.dll" "Z:$WORK/data/baseq2/pak0.pak"
   check "core on d3d11: a level of hundreds of textures and sounds" w host_d3d11.exe "$WORK/core_heavy11.rgba" 60 v2 "Z:$WORK/core.dll" "Z:$WORK/heavy/baseq2/pak0.pak"
   # (...on Direct3D 12 with its textures placed in heaps, through a context
   # lost on the way: the room it draws is the one Direct3D 12 drew)
   check "core on d3d12: a level of hundreds of textures and sounds" w host_d3d12.exe "$WORK/core_heavy12.rgba" 120 v2 "Z:$WORK/core.dll" "Z:$WORK/heavy/baseq2/pak0.pak"
   check "core on d3d12: ...and is the same room" same "$WORK/core_d3d12v2.rgba" "$WORK/core_heavy12.rgba" 960 544 0.5 0.005
   check "core on d3d11: config lines longer than a command line" w host_d3d11.exe "$WORK/core_long11.rgba" 120 v2 "Z:$WORK/core.dll" "Z:$WORK/longline/baseq2/pak0.pak"
   MODE=v2; GAMECORE="Z:$WORK/core.dll"; GAMEROOT="Z:$WORK"
   games d3d11 w host_d3d11.exe
   state_data
   drawn_states d3d9 w host_d3d9.exe
   drawn_states d3d11 w host_d3d11.exe
   drawn_states d3d12 w host_d3d12.exe
   "$MINGW" -O1 -Wall -Ilibretro-common/include $T/host_soft.c -o "$WORK/host_soft.exe" || { fails=$((fails + 1)); return; }
   ws() { ( cd "$WORK" && timeout 600 "$WINE" host_soft.exe "Z:$WORK/core.dll" "Z:$WORK/data/baseq2/pak0.pak" "$@" ); }
   check "core in software, no context to be had: the room" ws 60 960x544 960 544
   check "core in software: a resolution above its limit is brought down" ws 60 3840x2160 1920 1200
   wsoft_in() { dir=$1; shift; ( cd "$WORK" && timeout 600 "$WINE" host_soft.exe "Z:$WORK/core.dll" "Z:$WORK/$dir/baseq2/pak0.pak" "$@" ); }
   check "core: a game loaded from the menu over the opening film is played, not paused under a menu" menu_load wsoft_in attract_win
   check "core: a game loaded on a lift has the lift; a door's slab in the player is moved clear" mover_load wsoft_in mover_win
   check "core: the autosave of a level come back to is that level ten seconds on, as it was" hub_load wsoft_in hubload_win
   check "core: damaged saved games are refused, the whole one loaded" damaged_saves wsoft_in
   wsnd() { RHITEST_AUDIO=900 ws "$@"; }
   check "core's sound: ten seconds without a click, to the frame" wsnd 600 960x544 960 544
   wfilm() { ( cd "$WORK" && RHITEST_AUDIO=$3 timeout 600 "$WINE" host_soft.exe "Z:$WORK/core.dll" "Z:$WORK/$1/baseq2/pak0.pak" $2 960x544 960 544 ); }
   "$MINGW" -O1 -Wall -Wextra -Ilibretro-common/include $T/host_link.c -o "$WORK/host_link.exe" || { fails=$((fails + 1)); return; }
   cp "$DLL" "$WORK/link_a.dll" && cp "$DLL" "$WORK/link_b.dll" && cp "$DLL" "$WORK/link_c.dll" || return 1
   wlink() { ( cd "$WORK" && timeout 600 "$WINE" host_link.exe "Z:$WORK/link_a.dll" "Z:$WORK/link_b.dll" "Z:$WORK/linkhost/baseq2/pak0.pak" "Z:$WORK/linkjoin/baseq2/pak0.pak" $1 ); }
   check "link: a hosted game is found, joined in two frames and played" wlink play
   check "link: garbage on the bus is survived, and the game goes on" wlink garbage
   wlink3() { ( cd "$WORK" && timeout 600 "$WINE" host_link.exe "Z:$WORK/link_a.dll" "Z:$WORK/link_b.dll" "Z:$WORK/linkhost/baseq2/pak0.pak" "Z:$WORK/linkjoin1/baseq2/pak0.pak" bystander "Z:$WORK/link_c.dll" "Z:$WORK/linkidle/baseq2/pak0.pak" ); }
   check "link: a bystander's console goes, the two in the game move on the bus and play on" wlink3
   wlinkthree() { ( cd "$WORK" && timeout 600 "$WINE" host_link.exe "Z:$WORK/link_a.dll" "Z:$WORK/link_b.dll" "Z:$WORK/linkhost/baseq2/pak0.pak" "Z:$WORK/linkjoin/baseq2/pak0.pak" three "Z:$WORK/link_c.dll" "Z:$WORK/linkjoin2/baseq2/pak0.pak" ); }
   check "link: a game of three, both joiners in it" wlinkthree
   wlinkcoop() { ( cd "$WORK" && timeout 600 "$WINE" host_link.exe "Z:$WORK/link_a.dll" "Z:$WORK/link_b.dll" "Z:$WORK/linkcoop/baseq2/pak0.pak" "Z:$WORK/linkjoin/baseq2/pak0.pak" coop ); }
   check "link: a cooperative game changes level with the joiner in it" wlinkcoop
   wlinkcoopsave() { ( cd "$WORK" && timeout 600 "$WINE" host_link.exe "Z:$WORK/link_a.dll" "Z:$WORK/link_b.dll" "Z:$WORK/linkcoopsave/baseq2/pak0.pak" "Z:$WORK/linkjoin/baseq2/pak0.pak" coop ); }
   check "link: a cooperative game is saved and loaded with the joiner in it" wlinkcoopsave
   wlinked() { ( cd "$WORK" && env RHITEST_MOVE=1 "$1" timeout 600 "$WINE" host_link.exe "Z:$WORK/link_a.dll" "Z:$WORK/link_b.dll" "Z:$WORK/linkhost/baseq2/pak0.pak" "Z:$WORK/linkjoin/baseq2/pak0.pak" play ); }
   check "link: ...a frame run ahead" wlinked RHITEST_AHEAD=1
   check "link: ...gone back to a state, and played again" wlinked RHITEST_AGAIN=30
   # (the state's file is where the program is run)
   wsession() { host=$1; join=$2; shift 2; ( cd "$WORK" && env RHITEST_MOVE=2 "$@" timeout 600 "$WINE" host_link.exe "Z:$WORK/link_a.dll" "Z:$WORK/link_b.dll" "Z:$WORK/$host/pak0.pak" "Z:$WORK/$join/pak0.pak" play ); }
   wkept() { # wkept GAME HOST JOIN AT
      rm -f "$WORK/session.state"
      wsession "$2/$1" "$3/$1" RHITEST_SAVE=$4:session.state && [ -s "$WORK/session.state" ] || return 1
      wsession "linkidle/$1" "linkidle/$1" RHITEST_LOAD=5:session.state && wsession "linkidle/$1" "linkidle/$1" RHITEST_LOAD=5:session.state RHITEST_AHEAD=2
   }
   for m in linkflags linkflagged linkidle; do
      python3 $T/make_pak.py "$WORK/$m" $m && mkdir -p "$WORK/$m/ctf" && cp "$WORK/$m/baseq2/pak0.pak" "$WORK/$m/ctf/" || fails=$((fails + 1))
   done
   check "link: a state is loaded by another run of the cores" wkept baseq2 linkhost linkjoin 120
   check "link: ...of Capture the Flag" wkept ctf linkflags linkflagged 130
   check "core's film: its sound is whole" wfilm cin 200 300
   check "core's film: one cut short ends and the room follows" wfilm cincut 300 900
}

for part in "$@"; do
   case $part in
      shaders) shaders ;;
      linux) linux ;;
      deko3d) deko3d ;;
      metal) metal ;;
      windows) windows ;;
      *) echo "usage: run.sh [shaders] [linux] [deko3d] [metal] [windows]"; exit 2 ;;
   esac
done
if [ $fails -ne 0 ]; then
   echo "rhitest: $fails failed"
   exit 1
fi
echo "rhitest: all passed"
