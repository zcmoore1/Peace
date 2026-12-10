#!/bin/sh
# Builds Peace's map checker, mapping/check/mapcheck.c (which includes
# navgraph.c and audit.c), against the engine's own collision code and the game's own
# movement: the same sources as dev/tests/run-snd.sh's sd_map test, optimised
# (-O2: the movement graph runs the real Pmove millions of times). It links
# without --gc-sections, so an external that nothing defines fails here as it
# does in MSVC's linker (run-mapcheck.cmd), which resolves every external of
# every object, used or not.
# Output: out/build/mapcheck/mapcheck.
# Any arguments run it afterwards (paths relative to where you are), e.g.
#   sh mapping/check/run-mapcheck.sh --gametype all assets/baseq3/maps/peace_sd.bsp
set -eu
root=$(cd "$(dirname "$0")/../.." && pwd)
(
  cd "$root"
  mkdir -p out/build/mapcheck
  ${CC:-cc} -std=c99 -O2 mapping/check/mapcheck.c \
    code/game/bg_loadout.c code/game/bg_misc.c code/game/bg_slidemove.c \
    code/qcommon/cm_load.c code/qcommon/cm_trace.c code/qcommon/cm_test.c \
    code/qcommon/cm_patch.c code/qcommon/cm_polylib.c code/qcommon/md4.c \
    code/qcommon/q_math.c code/qcommon/q_shared.c -lm -o out/build/mapcheck/mapcheck
)
if [ $# -gt 0 ]; then
  exec "$root/out/build/mapcheck/mapcheck" "$@"
fi
