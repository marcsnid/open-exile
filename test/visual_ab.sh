#! /bin/bash

# Visual A/B capture for rendering and client-layer changes.
#
# Captures real game frames at fixed *replay action* indices (not frame counts,
# which vary with timing), so two builds can be compared frame-for-frame.
#
# Why A/B and not committed golden images: rendered output depends on the
# platform's font rasterizer and renderer backend, so goldens captured on one
# machine are meaningless on another (and CI has no display). Capture "before"
# on your machine, make the change, capture "after" on the same machine, diff.
#
#   ./test/visual_ab.sh capture before ItemDupe.xml 3,6,9
#   ...make the change, rebuild...
#   ./test/visual_ab.sh capture after  ItemDupe.xml 3,6,9
#   ./test/visual_ab.sh diff    before after
#
# A capture writes the game window's framebuffer as <action>-main-<WxH>.bmp.
# Only the game window is captured by default: dialogs own separate windows that
# present at their own pace, which would make the set of captured frames depend
# on timing. Once dialogs are composited into the game window they appear in
# these frames too.
#
# Set BOE_SHOT_DIALOGS=1 to also capture every dialog frame, numbered in
# presentation order (d1, d2, ...). A replay opens the same dialogs in the same
# order, so these pair up reliably across builds - use them when changing the
# dialog layer itself:
#
#   BOE_SHOT_DIALOGS=1 ./test/visual_ab.sh capture /tmp/before ItemDupe.xml 8
#
# Before trusting a DIFF, measure the noise floor: capture the *same* build
# twice and diff those. Anything at or below that level is not your change.
#
# Convert a capture to PNG for viewing with sips or ImageMagick:
#   sips -s format png before/0006-main-907x645.bmp --out /tmp/frame.png
#
# TOLERANCE is the mean-absolute-difference threshold in 0-255 units (default 0,
# i.e. byte-identical). Identical builds have measured 0.000 here.

set -u

usage() {
    sed -n '2,36p' "$0" | sed 's/^# \{0,1\}//'
    exit 2
}

[ $# -ge 1 ] || usage
command="$1"
shift

EXE_DIR="build/cmake/bin"
EXE="Blades of Exile"
if [ "$(uname)" = "Windows_NT" ]; then
    EXE="${EXE}.exe"
fi

if [ "$command" = "diff" ]; then
    [ $# -eq 2 ] || usage
    exec python3 "$(dirname "$0")/imgdiff.py" "$1" "$2" ${TOLERANCE:+--tolerance=$TOLERANCE}
fi

if [ "$command" != "capture" ]; then
    usage
fi

[ $# -eq 3 ] || usage
out_dir="$1"
replay="$2"
actions="$3"

if [ ! -f "$EXE_DIR/$EXE" ]; then
    echo "Build Blades of Exile with CMake first"
    exit 1
fi

replay_path="$replay"
if [ ! -f "$replay_path" ]; then
    replay_path="$(pwd)/test/replays/short/$replay"
fi
if [ ! -f "$replay_path" ]; then
    replay_path="$(pwd)/test/replays/long/$replay"
fi
if [ ! -f "$replay_path" ]; then
    echo "Replay not found: $replay"
    exit 1
fi

rm -rf "$out_dir"
mkdir -p "$out_dir"
out_dir="$(cd "$out_dir" && pwd)"

# Replays write a prefs file and may write saves; never let a capture run touch
# the real data directory.
BOE_DATA_DIR="$(mktemp -d "${TMPDIR:-/tmp}/boe-visual-ab.XXXXXX")"
export BOE_DATA_DIR
BOE_SHOT_DIR="$out_dir"
export BOE_SHOT_DIR
BOE_SHOT_ACTIONS="$actions"
export BOE_SHOT_ACTIONS
export BOE_MUTE="${BOE_MUTE:-1}"

cleanup() {
    pkill -f "$EXE" 2>/dev/null || true
    rm -rf "$BOE_DATA_DIR"
}
trap cleanup EXIT INT TERM

TIMEOUT_BIN=""
if command -v timeout >/dev/null 2>&1; then
    TIMEOUT_BIN="timeout"
elif command -v gtimeout >/dev/null 2>&1; then
    TIMEOUT_BIN="gtimeout"
fi
REPLAY_TIMEOUT="${REPLAY_TIMEOUT:-180}"

echo "Capturing $(basename "$replay_path") at actions $actions into $out_dir"
if [ -n "$TIMEOUT_BIN" ]; then
    (cd "$EXE_DIR" && "$TIMEOUT_BIN" "$REPLAY_TIMEOUT" "./$EXE" --replay "$replay_path" \
        --replay-speed "${REPLAY_SPEED:-1000}")
else
    (cd "$EXE_DIR" && "./$EXE" --replay "$replay_path" --replay-speed "${REPLAY_SPEED:-1000}")
fi

count=$(find "$out_dir" -name '*.bmp' | wc -l | tr -d ' ')
echo "Wrote $count frame(s):"
find "$out_dir" -name '*.bmp' -exec basename {} \; | sort | sed 's/^/  /'
[ "$count" -gt 0 ] || exit 1
