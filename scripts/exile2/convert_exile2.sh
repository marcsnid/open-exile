#!/bin/sh
# Convert extracted Exile II files into a Blades of Exile scenario.
#
#   ./scripts/exile2/convert_exile2.sh [game-dir] [out-dir]
#
# Defaults:
#   game-dir = "$root/build/exile2-game"
#   out-dir  = "$root/build/exile2-scenario"
set -eu

here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
root=$(CDPATH= cd -- "$here/../.." && pwd)

game_dir=${1:-"$root/build/exile2-game"}
out_dir=${2:-"$root/build/exile2-scenario"}

exec python3 "$here/convert_exile2.py" \
	--game-dir "$game_dir" \
	--out "$out_dir" \
	--template "$root/rsrc/scenarios/busywork"
