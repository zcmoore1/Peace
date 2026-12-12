#!/bin/sh
# The real game with no screen: builds the client and plays lines in it
# (realgame_test.py). Linux only: it needs xvfb-run, SDL2's headers and Mesa's
# software GL (Ubuntu: xvfb libsdl2-dev libgl1-mesa-dri). REALGAME_ENGINE
# names a client already built; REALGAME_KEEP=1 keeps every run's pictures
# and logs in the scratch directory, whose path is printed.
set -eu
cd "$(dirname "$0")/../.."
if [ -z "${REALGAME_ENGINE:-}" ]; then
	B=out/realgame
	mkdir -p out
	cmake -S . -B "$B" -DCMAKE_BUILD_TYPE=Release -DBUILD_CLIENT=ON -DBUILD_SERVER=OFF \
		-DBUILD_RENDERER_GL1=ON -DBUILD_RENDERER_GL2=OFF -DBUILD_GAME_LIBRARIES=ON -DBUILD_GAME_QVMS=OFF \
		-DUSE_INTERNAL_SDL=OFF -DUSE_OPENAL=OFF -DUSE_HTTP=OFF -DUSE_VOIP=OFF -DUSE_MUMBLE=OFF \
		-DUSE_CODEC_OPUS=OFF -DUSE_CODEC_VORBIS=OFF > out/realgame-configure.log 2>&1 || { cat out/realgame-configure.log; exit 1; }
	cmake --build "$B" --parallel 4 > out/realgame-build.log 2>&1 || { tail -40 out/realgame-build.log; exit 1; }
	REALGAME_ENGINE=$B/Release/ioquake3
fi
T=$(mktemp -d)
echo "scratch: $T"
if [ -n "${REALGAME_KEEP:-}" ]; then
	python3 dev/tests/realgame_test.py --engine "$REALGAME_ENGINE" --scratch "$T" --keep
else
	python3 dev/tests/realgame_test.py --engine "$REALGAME_ENGINE" --scratch "$T"
	rm -rf "$T"
fi
