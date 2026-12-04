#!/bin/sh
# Starts NetRadiant-custom as Peace's editor (Linux): mapping/tools/peacemap.py radiant [MAP]
exec python3 "$(dirname "$0")/tools/peacemap.py" radiant "$@"
