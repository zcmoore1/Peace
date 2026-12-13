#!/bin/sh
# Opens a map in Radiant, Peace's editor: the same as  mapping/peace edit [MAP]
# readlink -f: also when started through a symlink (e.g. one in ~/.local/bin)
here=$(dirname "$(readlink -f "$0" 2>/dev/null || printf '%s' "$0")")
exec "$here/peace" edit "$@"
