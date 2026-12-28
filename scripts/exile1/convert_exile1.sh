#!/bin/sh
# Convert extracted Exile I files into a Blades of Exile scenario.
#
#   ./scripts/exile1/convert_exile1.sh [game-dir] [out-dir]
#
# Defaults:
#   game-dir = "$root/build/exile1-game"
#   out-dir  = "$root/build/exile1-scenario"
set -eu

here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
root=$(CDPATH= cd -- "$here/../.." && pwd)

game_dir=${1:-"$root/build/exile1-game"}
out_dir=${2:-"$root/build/exile1-scenario"}

exec python3 "$here/convert_exile1.py" \
	--game-dir "$game_dir" \
	--out "$out_dir" \
	--template "$root/rsrc/bases/bladbase"
