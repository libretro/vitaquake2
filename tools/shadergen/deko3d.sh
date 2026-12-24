#!/bin/sh
# The deko3d renderer's shaders: ref_gl/rhi/shaders/deko3d/*.glsl as uam
# (devkitPro's compiler, github.com/devkitPro/uam) makes them, in
# ref_gl/rhi/shaders/q2_dksh.inc. No build of the core runs this.
#
#   deko3d.sh update   writes the include (after a change to the GLSL)
#   deko3d.sh check    fails unless the include is of the GLSL there is
#                      and, where there is a uam, is what it makes of it
#
# UAM names the compiler: $DEVKITPRO/tools/bin/uam or the path's own
# when it is not set.
set -eu
cd "$(dirname "$0")/../.."
DIR=ref_gl/rhi/shaders
OUT=$DIR/q2_dksh.inc
if [ -z "${UAM:-}" ]; then
   UAM=${DEVKITPRO:-/opt/devkitpro}/tools/bin/uam
   [ -x "$UAM" ] || UAM=$(command -v uam || true)
fi
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT

# (what the GLSL was when the include was made, for a check with no uam)
stamp() { echo "/* of: vsh $(cksum < $DIR/deko3d/q2_vsh.glsl), fsh $(cksum < $DIR/deko3d/q2_fsh.glsl) */"; }

words() { # words NAME FILE
   echo "static const uint32_t $1[$(($(wc -c < "$2") / 4))] ="
   echo "{"
   od -An -v -tx1 "$2" | tr -s ' \n' '\n\n' | awk '
      NF { w = $1 w; if (++b % 4 == 0) { line = line (line ? ", " : "") "0x" w; w = "" }
           if (b % 24 == 0) { print "   " line ","; line = "" } }
      END { if (line) print "   " line }'
   echo "};"
}

make_include() {
   "$UAM" -s vert -o "$TMP/v.dksh" $DIR/deko3d/q2_vsh.glsl
   "$UAM" -s frag -o "$TMP/f.dksh" $DIR/deko3d/q2_fsh.glsl
   echo "/* DKSH for deko3d. Written by tools/shadergen/deko3d.sh with uam: do not"
   echo " * edit; change the GLSL (shaders/deko3d) and run \`deko3d.sh update\`. */"
   stamp
   words q2_vsh_dksh "$TMP/v.dksh"
   words q2_fsh_dksh "$TMP/f.dksh"
}

case "${1:-}" in
   update)
      [ -n "$UAM" ] || { echo "deko3d.sh: no uam (UAM=path)" >&2; exit 1; }
      make_include > "$TMP/out.inc"
      cp "$TMP/out.inc" $OUT
      ;;
   check)
      grep -qxF "$(stamp)" $OUT || { echo "$OUT was made of other GLSL: run deko3d.sh update"; exit 1; }
      [ -n "$UAM" ] || { echo "(no uam here: the GLSL's checksums alone)"; exit 0; }
      make_include > "$TMP/out.inc"
      cmp "$TMP/out.inc" $OUT
      ;;
   *)
      echo "usage: deko3d.sh update|check" >&2
      exit 2
      ;;
esac
