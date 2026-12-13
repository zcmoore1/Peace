#!/bin/sh
# Both module numberings. Each test matches the real ClientThink and EndFrame to a
# client selecting weapons from snapshots. GNU ld drops the unrelated game code.
set -eu
cd "$(dirname "$0")/../.."
mkdir -p out/tests
flags="-std=gnu99 -O1 -ffunction-sections -fdata-sections ${DEADWEIGHT_TEST_FLAGS:-}"
game="code/game/g_active.c code/game/g_combat.c code/game/g_weapon.c code/game/g_missile.c code/game/g_client.c code/game/g_utils.c code/game/g_items.c code/game/g_insertion.c code/game/g_cmds.c"
shared="code/game/bg_pmove.c code/game/bg_loadout.c code/game/bg_misc.c code/game/bg_slidemove.c code/qcommon/q_math.c code/qcommon/q_shared.c code/qcommon/msg.c code/qcommon/huffman.c"
${CC:-cc} $flags dev/tests/deadweight_test.c dev/tests/deadweight_client.c dev/tests/deadweight_commands.c dev/tests/deadweight_replay.c $game $shared -Wl,--gc-sections -lm -o out/tests/deadweight-test
out/tests/deadweight-test
