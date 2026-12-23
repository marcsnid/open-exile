#! /bin/bash

# Call this script from the repository root:
# ./test/replays.sh <no_fail_fast: optional> <thoroughness: default 1>

# examples:
# ./test/replays.sh no_fail_fast 1
# ./test/replays.sh 0

# thoroughness values (these can add huge wait times):
#  0: short
#  1: short + long

# Use Git Bash on Windows.

# Build with CMake first; the executable is expected under build/cmake/bin.
#
# Replay mode is fail-fast: when actions run out or a replay error occurs, the
# game exits instead of opening a modal dialog and waiting for input. The
# timeout below is a final safety net.

# Replays are silent by default (BOE_MUTE=1) so automated runs don't blast
# sound. Set BOE_MUTE=0 to hear them while debugging audio.
export BOE_MUTE="${BOE_MUTE:-1}"

fail_fast="true"
thoroughness=0
flags=""
if [ "$1" = "no_fail_fast" ]; then
    fail_fast="false"
    thoroughness="${2:-1}"
else
    thoroughness="${1:-1}"
fi

# Speed up replays by raising the framerate cap. This does not change game
# logic; it only controls how quickly recorded actions are processed.
REPLAY_SPEED="${REPLAY_SPEED:-1000}"
flags="--replay-speed $REPLAY_SPEED"

# Run every replay against a scratch data directory: replays write a prefs file
# and may write saves, so pointing them at the player's real data directory
# would overwrite their preferences and saves.
if [ -z "${BOE_DATA_DIR:-}" ]; then
    BOE_DATA_DIR="$(mktemp -d "${TMPDIR:-/tmp}/boe-replay-data.XXXXXX")"
    export BOE_DATA_DIR
    OWN_DATA_DIR=1
fi

status=$(git diff-index --quiet HEAD -- && echo "clean" || echo "modified")
# TODO don't update success if the repo is modified

EXE_DIR="build/cmake/bin"
EXE="Blades of Exile"

if [ "$(uname)" = "Windows_NT" ]; then
    EXE="${EXE}.exe"
fi

if [ ! -f "$EXE_DIR/$EXE" ]; then
    echo "Build Blades of Exile with CMake first"
    exit 1
fi

# Prefer timeout(1) or gtimeout(1); fall back to running without one.
TIMEOUT_BIN=""
if command -v timeout >/dev/null 2>&1; then
    TIMEOUT_BIN="timeout"
elif command -v gtimeout >/dev/null 2>&1; then
    TIMEOUT_BIN="gtimeout"
fi
REPLAY_TIMEOUT="${REPLAY_TIMEOUT:-180}"

# Close any game window left behind by a timeout or crash.
cleanup() {
    pkill -f "$EXE" 2>/dev/null || true
    if [ "${OWN_DATA_DIR:-0}" = "1" ]; then
        rm -rf "$BOE_DATA_DIR"
    fi
}
trap cleanup EXIT INT TERM

# Known baseline failures; see M0-BASELINE.md.
known_failures=" bad-item-graphic.xml CallOnUse.xml CallOnUse-legacy.xml "

run_replay() {
    local replay="$1"
    if [ -n "$TIMEOUT_BIN" ]; then
        (cd "$EXE_DIR" && "$TIMEOUT_BIN" "$REPLAY_TIMEOUT" "./$EXE" --replay "$replay" $flags)
    else
        (cd "$EXE_DIR" && "./$EXE" --replay "$replay" $flags)
    fi
}

test_folder() {
    local folder
    folder="$(pwd)/test/replays/$1"
    local replays=("$folder"/*.xml)
    local replay name
    for replay in "${replays[@]}"; do
        name="$(basename "$replay")"
        if run_replay "$replay"; then
            if [ "$known_failures" != "${known_failures/ $name /}" ]; then
                echo "XPASS $name (was a known failure)"
            else
                echo "PASS  $name"
            fi
        else
            if [ "$known_failures" != "${known_failures/ $name /}" ]; then
                echo "XFAIL $name (known baseline failure)"
            else
                echo "FAIL  $name"
                if [ "$fail_fast" = "true" ]; then
                    exit 1
                fi
            fi
        fi
    done
}

case $thoroughness in
    0)
        test_folder short
        ;;
    1)
        test_folder short
        test_folder long
        ;;
    2)
        flags="$flags --strict"
        test_folder short
        test_folder long
        ;;
esac
