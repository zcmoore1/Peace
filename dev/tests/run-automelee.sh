#!/bin/sh
# MW2's auto melee end to end (cg_automelee.c, owner's decision 4.1): the real
# client command builder (cl_input.c: CL_CreateCmd, CL_AutoMelee, the mouse
# and the pad's look; cmd.c, cvar.c, cl_keys.c), the real cg_automelee.c and
# the real Pmove on every command, at 8, 16 and 33 ms frames, with the owner's
# stored lunge.
# AUTOMELEE_TEST_FLAGS can enable ASan/UBSan or -DMISSIONPACK.
# No .cmd mirror: this links whole client and cgame files, and GNU ld's
# --gc-sections drops the functions that reach engine code it does not build.
# MSVC's linker resolves every external of every object first. Run it under
# WSL or with any gcc or clang.
set -eu
cd "$(dirname "$0")/../.."
mkdir -p out/tests
client="-Icode/qcommon -Icode/client -Icode/thirdparty/SDL2-2.32.8/include"
cc="${CC:-cc} -std=gnu99 -O0 -g -ffunction-sections -fdata-sections ${AUTOMELEE_TEST_FLAGS:-}"
for f in dev/tests/automelee_client.c code/client/cl_input.c code/client/cl_keys.c code/client/cl_gamepadaim.c code/qcommon/cmd.c code/qcommon/cvar.c; do
 $cc -c "$f" $client -o out/tests/am-$(basename "$f" .c).o
done
$cc -DCGAME dev/tests/automelee_test.c dev/tests/automelee_cgame.c code/cgame/cg_automelee.c \
 code/game/bg_pmove.c code/game/bg_loadout.c code/game/bg_misc.c code/game/bg_slidemove.c \
 code/qcommon/q_math.c code/qcommon/q_shared.c \
 out/tests/am-automelee_client.o out/tests/am-cl_input.o out/tests/am-cl_keys.o out/tests/am-cl_gamepadaim.o out/tests/am-cmd.o out/tests/am-cvar.o \
 -Wl,--gc-sections -lm -o out/tests/automelee-test
out/tests/automelee-test
