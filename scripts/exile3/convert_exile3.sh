#!/bin/sh
# Convert an Exile III installation into a Blades of Exile scenario.
#
#   ./scripts/exile3/convert_exile3.sh [game-dir] [out-dir]
#
# Defaults:
#   game-dir = "$HOME/Downloads/Exile Anthology/Exile 3"
#   out-dir  = build/exile3-scenario
set -eu

here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
root=$(CDPATH= cd -- "$here/../.." && pwd)

game_dir=${1:-"$HOME/Downloads/Exile Anthology/Exile 3"}
out_dir=${2:-"$root/build/exile3-scenario"}

exec python3 "$here/convert_exile3.py" \
	--game-dir "$game_dir" \
	--out "$out_dir" \
	--template "$root/rsrc/scenarios/busywork"
