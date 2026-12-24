#!/bin/sh
# The deko3d renderer's shaders: ref_gl/rhi/shaders/deko3d/*.glsl as uam
# (devkitPro's compiler, github.com/devkitPro/uam) makes them, in
# ref_gl/rhi/shaders/q2_dksh.inc, and as uam2 (github.com/ouncebrew/uam2)
# does for the Switch 2's GPU, in q2_dksh2.inc. No build of the core runs
# this.
#
#   deko3d.sh update   writes the includes (after a change to the GLSL)
#   deko3d.sh check    fails unless they are of the GLSL there is and,
#                      where there is the compiler, are what it makes of it
#
# UAM and UAM2 name the compilers: $DEVKITPRO/tools/bin's or the path's
# own when they are not set.
set -eu
cd "$(dirname "$0")/../.."
DIR=ref_gl/rhi/shaders
compiler() { # compiler NAME: where it is, or nothing
   if [ -x "${DEVKITPRO:-/opt/devkitpro}/tools/bin/$1" ]; then
      echo "${DEVKITPRO:-/opt/devkitpro}/tools/bin/$1"
   else
      command -v "$1" || true
   fi
}
[ -n "${UAM:-}" ] || UAM=$(compiler uam)
[ -n "${UAM2:-}" ] || UAM2=$(compiler uam2)
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT

# (what the GLSL was when the include was made, for a check with no uam)
SHADERS="vsh fsh warp_vsh model_vsh particle_vsh"
stamp() {
   of=
   for s in $SHADERS; do of="$of${of:+, }$s $(cksum < $DIR/deko3d/q2_$s.glsl)"; done
   echo "/* of: $of */"
}

words() { # words NAME FILE
   echo "static const uint32_t $1[$(($(wc -c < "$2") / 4))] ="
   echo "{"
   od -An -v -tx1 "$2" | tr -s ' \n' '\n\n' | awk '
      NF { w = $1 w; if (++b % 4 == 0) { line = line (line ? ", " : "") "0x" w; w = "" }
           if (b % 24 == 0) { print "   " line ","; line = "" } }
      END { if (line) print "   " line }'
   echo "};"
}

make_include() { # make_include NAME COMPILER
   for s in $SHADERS; do
      stage=vert; [ $s = fsh ] && stage=frag
      "$2" -s $stage -o "$TMP/$s.dksh" $DIR/deko3d/q2_$s.glsl >&2
   done
   echo "/* DKSH for deko3d. Written by tools/shadergen/deko3d.sh with $1: do not"
   echo " * edit; change the GLSL (shaders/deko3d) and run \`deko3d.sh update\`. */"
   stamp
   for s in $SHADERS; do words q2_${s}_dksh "$TMP/$s.dksh"; done
}

update() { # update NAME COMPILER INCLUDE
   [ -n "$2" ] || { echo "deko3d.sh: no $1 (UAM=path, UAM2=path)" >&2; exit 1; }
   make_include "$1" "$2" > "$TMP/out.inc"
   cp "$TMP/out.inc" "$3"
}

check() { # check NAME COMPILER INCLUDE
   grep -qxF "$(stamp)" "$3" || { echo "$3 was made of other GLSL: run deko3d.sh update"; exit 1; }
   [ -n "$2" ] || { echo "(no $1 here: the GLSL's checksums alone)"; return 0; }
   make_include "$1" "$2" > "$TMP/out.inc"
   cmp "$TMP/out.inc" "$3"
}

case "${1:-}" in
   update|check)
      "$1" uam "$UAM" $DIR/q2_dksh.inc
      "$1" uam2 "$UAM2" $DIR/q2_dksh2.inc
      ;;
   *)
      echo "usage: deko3d.sh update|check" >&2
      exit 2
      ;;
esac
