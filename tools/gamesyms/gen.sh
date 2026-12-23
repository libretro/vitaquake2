#!/bin/sh
# The mission packs (rogue, xatrix, zaero) and Capture the Flag (ctf) are built into the one core
# beside the base game, and all four define the same names.  Each pack's
# header/rename.h gives every name the pack defines a prefix of its own,
# and the pack's shared.h includes it.  This writes those headers from
# what the pack's sources define when compiled without them.
#
#    sh tools/gamesyms/gen.sh update     rewrite the headers
#    sh tools/gamesyms/gen.sh check      fail if one is out of date
#
# Run from the repository root.  Needs a C compiler (CC, cc) and nm (NM).
set -e
MODE=${1:-check}
T=${TMPDIR:-/tmp}/gamesyms.$$
mkdir -p "$T"
trap 'rm -rf "$T"' EXIT
STATUS=0

for PACK in rogue xatrix zaero ctf; do
   mkdir -p "$T/$PACK"
   N=0
   PIDS=
   for SRC in $(find "$PACK" -name '*.c' | LC_ALL=C sort); do
      N=$((N + 1))
      ${CC:-cc} -w -O0 -c -DGAME_NO_RENAME -D__LIBRETRO__ -I. -Ilibretro \
         -Ilibretro-common/include "$SRC" -o "$T/$PACK/$N.o" &
      PIDS="$PIDS $!"
      if [ $((N % 8)) -eq 0 ]; then wait $PIDS; PIDS=; fi
   done
   wait $PIDS
   UP=$(echo "$PACK" | tr a-z A-Z)
   {
      echo "/* Written by tools/gamesyms/gen.sh; not edited by hand."
      echo " * Every name this game module defines, given the module's prefix,"
      echo " * so that it can be linked beside the other game modules. */"
      echo "#ifndef ${UP}_RENAME_H"
      echo "#define ${UP}_RENAME_H"
      echo "#ifndef GAME_NO_RENAME"
      ${NM:-nm} -g --defined-only "$T/$PACK"/*.o | awk 'NF == 3 { print $3 }' \
         | LC_ALL=C sort -u | while read -r SYM; do
         echo "#define $SYM ${PACK}_$SYM"
      done
      echo "#endif"
      echo "#endif"
   } > "$T/$PACK.h"
   if [ "$MODE" = update ]; then
      cp "$T/$PACK.h" "$PACK/header/rename.h"
      echo "gamesyms: wrote $PACK/header/rename.h"
   elif cmp -s "$T/$PACK.h" "$PACK/header/rename.h"; then
      echo "ok    $PACK/header/rename.h matches what $PACK defines"
   else
      echo "FAIL  $PACK/header/rename.h is out of date: sh tools/gamesyms/gen.sh update"
      STATUS=1
   fi
done
exit $STATUS
