#!/bin/bash

# Must be run after any converter change to validate the converted scenarios.
# Call this script from the repository root: ./test/converted_load.sh

# Use Git Bash on Windows.

# Build with CMake first; the executable is expected under build/cmake/bin.

repo_root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
exe_dir="$repo_root/build/cmake/bin"
exe="Blades of Exile"

if [ "$(uname)" = "Windows_NT" ]; then
    exe="${exe}.exe"
fi

if [ ! -f "$exe_dir/$exe" ]; then
    echo "Build Blades of Exile with CMake first"
    exit 1
fi

# The game writes preferences and may write saves. Always use a scratch data
# directory so this test cannot modify the player's real data.
scratch=$(mktemp -d "${TMPDIR:-/tmp}/boe-converted-load.XXXXXX") || exit 1
mkdir "$scratch/data" || exit 1
export BOE_DATA_DIR="$scratch/data"
export BOE_MUTE=1

current_pid=""
cleanup() {
    if [ -n "$current_pid" ]; then
        kill -9 "$current_pid" 2>/dev/null || true
        wait "$current_pid" 2>/dev/null || true
    fi
    rm -rf "$scratch"
}
trap cleanup EXIT
trap 'exit 1' INT TERM

run_engine() {
    local scenario_dir="$1"
    local log="$2"
    local ticks=0
    local alive_after_6=0
    local running_at_end=0
    local log_error=0

    (
        cd "$exe_dir" && exec "./$exe" --scenario "$scenario_dir" --start
    ) >"$log" 2>&1 &
    current_pid=$!

    # Loading should finish in a few seconds. Keep watching for delayed loader
    # errors for up to 10 seconds, and require the game to still be running at
    # the 6 second mark.
    while [ "$ticks" -lt 100 ]; do
        if ! kill -0 "$current_pid" 2>/dev/null; then
            break
        fi
        if [ "$ticks" -eq 60 ]; then
            alive_after_6=1
        fi
        if grep -E 'Failed to load scenario|XML Parse Error|There was an error loading|Error' "$log" >/dev/null 2>&1; then
            log_error=1
            break
        fi
        sleep 0.1
        ticks=$((ticks + 1))
    done

    if grep -E 'Failed to load scenario|XML Parse Error|There was an error loading|Error' "$log" >/dev/null 2>&1; then
        log_error=1
    fi
    if kill -0 "$current_pid" 2>/dev/null; then
        running_at_end=1
        kill -9 "$current_pid" 2>/dev/null || true
    fi
    wait "$current_pid" 2>/dev/null || true
    current_pid=""

    if [ "$alive_after_6" -eq 1 ] && [ "$running_at_end" -eq 1 ] && [ "$log_error" -eq 0 ]; then
        engine_ok=1
    else
        engine_ok=0
    fi
}

status=0
for name in exile1-scenario exile2-scenario exile3-scenario; do
    scenario_dir="$repo_root/build/$name"
    if [ ! -d "$scenario_dir" ]; then
        continue
    fi

    structural_log="$scratch/$name.structural.log"
    engine_log="$scratch/$name.engine.log"

    # Check the scenario reader's accepted top-level elements and ensure that
    # strings are direct children of game, town, or outdoor sector elements.
    python3 - "$scenario_dir" >"$structural_log" 2>&1 <<'PY'
import sys
import xml.etree.ElementTree as ET
from pathlib import Path

scenario_dir = Path(sys.argv[1])
scenario_path = scenario_dir / "scenario.xml"
errors = []

# Keep this list in sync with readScenarioFromXml in src/fileio/fileio_scen.cpp.
allowed_children = {
    "title", "icon", "id", "version", "language", "author", "endless",
    "ruleset", "feature-flags", "text", "ratings", "flags", "creator",
    "specials", "game", "editor",
}

if not scenario_path.is_file():
    errors.append(f"{scenario_path}: missing scenario.xml")

# These are the XML readers that accept <string>. Other converted files are
# covered by the engine load test, not by this structural check.
xml_paths = [scenario_path]
xml_paths.extend(sorted((scenario_dir / "towns").glob("*.xml")))
xml_paths.extend(sorted((scenario_dir / "out").glob("*.xml")))
for xml_path in xml_paths:
    try:
        root = ET.parse(xml_path).getroot()
    except (ET.ParseError, OSError) as exc:
        errors.append(f"{xml_path}: XML parse error: {exc}")
        continue

    if xml_path == scenario_path:
        if root.tag != "scenario":
            errors.append(f"{xml_path}: expected <scenario> root, found <{root.tag}>")
        unknown = sorted({child.tag for child in root if child.tag not in allowed_children})
        for tag in unknown:
            errors.append(f"{xml_path}: unknown <{tag}> child of <scenario>")

    parents = {child: parent for parent in root.iter() for child in parent}
    bad_string_parents = set()
    for element in root.iter("string"):
        parent = parents.get(element)
        if root.tag == "scenario":
            valid = parent is not None and parent.tag == "game" and parent in list(root)
        elif root.tag in {"town", "sector"}:
            valid = parent is root
        else:
            valid = False
        if not valid:
            bad_string_parents.add(parent.tag if parent is not None else "no parent")
    for parent_tag in sorted(bad_string_parents):
        errors.append(
            f"{xml_path}: <string> inside <{parent_tag}>; expected a direct "
            "child of <game>, <town>, or <sector>"
        )

if errors:
    print("\n".join(errors))
    sys.exit(1)
PY
    structural_status=$?

    run_engine "$scenario_dir" "$engine_log"

    if [ "$structural_status" -eq 0 ] && [ "$engine_ok" -eq 1 ]; then
        echo "PASS $name"
    else
        echo "FAIL $name"
        status=1
        if [ "$structural_status" -ne 0 ]; then
            echo "Structural check:"
            cat "$structural_log"
        fi
        if [ "$engine_ok" -ne 1 ]; then
            echo "Engine log:"
            cat "$engine_log"
        fi
    fi
done

exit "$status"
