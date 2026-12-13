#!/bin/sh
# Builds Peace's map checker, mapping/check/mapcheck.c (which includes
# navgraph.c and audit.c), against the engine's own collision code and the game's own
# movement: the sources in mapping/check/sources.txt (the list the game's own
# CMake build, cmake/mapcheck.cmake, and mapping/tools/peacemap.py compile
# too, with the same flags), optimised (-O2: the movement graph runs the real
# Pmove millions of times; -fno-strict-aliasing, as the game is built). It
# links without --gc-sections, so an external that nothing defines fails here
# as it does in MSVC's linker (run-mapcheck.cmd), which resolves every external
# of every object, used or not.
# Output: out/build/mapcheck/mapcheck. The game's build also puts one beside
# its binaries (<build>/<config>/mapcheck), and peacemap uses that one first.
# Any arguments run it afterwards (paths relative to where you are), e.g.
#   sh mapping/check/run-mapcheck.sh --gametype all assets/baseq3/maps/peace_sd.bsp
set -eu
root=$(cd "$(dirname "$0")/../.." && pwd)
(
  cd "$root"
  mkdir -p out/build/mapcheck
  # one relative path a line; # starts a comment
  sources=$(tr -d '\r' < mapping/check/sources.txt | sed -e '/^[[:space:]]*#/d' -e '/^[[:space:]]*$/d')
  # shellcheck disable=SC2086
  ${CC:-cc} -std=c99 -O2 -fno-strict-aliasing $sources -lm -o out/build/mapcheck/mapcheck
)
if [ $# -gt 0 ]; then
  exec "$root/out/build/mapcheck/mapcheck" "$@"
fi
