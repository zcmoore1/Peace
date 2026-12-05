#!/bin/sh
# Starts NetRadiant-custom as Peace's editor (Linux): mapping/tools/peacemap.py radiant [MAP]
# readlink -f: also when started through a symlink (e.g. one in ~/.local/bin)
here=$(dirname "$(readlink -f "$0" 2>/dev/null || printf '%s' "$0")")
exec python3 "$here/tools/peacemap.py" radiant "$@"
