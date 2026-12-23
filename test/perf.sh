#! /bin/bash

# Frame-cost budget check.
#
# Replays prove that game *logic* did not change. This script proves that the
# game does not stall: it replays a few sessions at interactive frame pacing
# (60 fps) and fails if a single action blocks the main thread for longer than
# its budget.
#
# The measurement comes from BOE_AUDIT_TIMING, which prints one line per consumed
# replay action to stderr. The "delta" in that line is the time since the
# previous action was consumed, i.e. the cost of the previous action plus one
# frame of the framerate limiter (16.7ms at 60fps).
#
# Call from the repository root, after building:
#   ./test/perf.sh
#   MAX_ACTION_MS=150 ./test/perf.sh
#   VERBOSE=1 ./test/perf.sh
#
# Exit status is non-zero if any budget is exceeded or a replay fails.

set -u

EXE_DIR="build/cmake/bin"
EXE="Blades of Exile"
if [ "$(uname)" = "Windows_NT" ]; then
	EXE="${EXE}.exe"
fi

if [ ! -f "$EXE_DIR/$EXE" ]; then
	echo "Build Blades of Exile with CMake first"
	exit 1
fi

export BOE_MUTE="${BOE_MUTE:-1}"
export BOE_AUDIT_TIMING=1

# Default per-action budget, used for any target that does not name its own.
# Also overridable from the environment for a quick experiment.
MAX_ACTION_MS="${MAX_ACTION_MS:-250}"
# Whole-session budget, checked when set (see the table below).
VERBOSE="${VERBOSE:-0}"

# replays.sh runs every replay against a scratch data directory, and some
# replays only behave identically once earlier ones have populated it. Use the
# same trick: one sandbox for the whole run, warmed up with a short replay.
if [ -z "${BOE_DATA_DIR:-}" ]; then
	BOE_DATA_DIR="$(mktemp -d "${TMPDIR:-/tmp}/boe-perf-data.XXXXXX")"
	export BOE_DATA_DIR
	OWN_DATA_DIR=1
fi

TIMEOUT_BIN=""
if command -v timeout >/dev/null 2>&1; then
	TIMEOUT_BIN="timeout"
elif command -v gtimeout >/dev/null 2>&1; then
	TIMEOUT_BIN="gtimeout"
fi
REPLAY_TIMEOUT="${REPLAY_TIMEOUT:-180}"

cleanup() {
	# Deliberately no pkill: a manually launched game may be running, and the
	# per-run timeout is the safety net for a hung replay.
	if [ "${OWN_DATA_DIR:-0}" = "1" ]; then
		rm -rf "$BOE_DATA_DIR"
	fi
}
trap cleanup EXIT INT TERM

run_replay() {
	local replay="$1"
	local log="$2"
	if [ -n "$TIMEOUT_BIN" ]; then
		(cd "$EXE_DIR" && "$TIMEOUT_BIN" "$REPLAY_TIMEOUT" "./$EXE" --replay "$replay" --replay-speed 60) \
			>/dev/null 2>"$log"
	else
		(cd "$EXE_DIR" && "./$EXE" --replay "$replay" --replay-speed 60) \
			>/dev/null 2>"$log"
	fi
}

# Warm-up: seeds the sandbox the same way ./test/replays.sh does.
run_replay "$(pwd)/test/replays/short/AskAboutNonsense.xml" /dev/null || true

status=0

# "<replay>:<max single action ms>:<wall budget ms>"
#
# The wall budget covers gameplay only; startup is excluded (see below), because
# the logo and splash are deliberate, visible, event-pumping waits.
#
# These budgets are a regression fence around today's numbers, not an
# aspiration. Raise one only together with a deliberate gameplay change, never
# to paper over a stall.
#
# Combat actions are paced by the damage-number hold in boom_space(): the frame
# is held for the boom's sound, with a 500ms floor so the number stays readable
# (and stays readable with sound off). One attack can show several booms, hence
# the ~1.5s single-action budget.
targets=(
	"short/RangedFlickerRegression.xml:1750:19000"
	"short/SpellcastPage2.xml:1400:3800"
	"short/ItemDupe.xml:400:4500"
)

for target in "${targets[@]}"; do
	replay="${target%%:*}"
	rest="${target#*:}"
	action_budget="${rest%%:*}"
	wall_budget="${rest##*:}"
	log="$(mktemp "${TMPDIR:-/tmp}/boe-perf.XXXXXX")"

	if ! run_replay "$(pwd)/test/replays/$replay" "$log"; then
		echo "FAIL  $replay (replay failed)"
		status=1
		rm -f "$log"
		continue
	fi

	python3 - "$replay" "$log" "${action_budget:-$MAX_ACTION_MS}" "$wall_budget" "$VERBOSE" <<'PY'
import re
import sys

replay, log, max_action, wall_budget, verbose = sys.argv[1:6]
max_action = float(max_action)
wall_budget = float(wall_budget)

rows = []
for line in open(log, errors="replace"):
	m = re.search(r'act=(\S+)\s+total=\s*([\d.]+)ms delta=\s*([\d.]+)ms', line)
	if m:
		rows.append((m.group(1), float(m.group(2)), float(m.group(3))))

if not rows:
	print(f"FAIL  {replay} (no timing data; is BOE_AUDIT_TIMING working?)")
	sys.exit(1)

# Startup (logo, splash, scenario-header scan) is deliberate and visible, so
# measure from the end of initialisation onwards. `srand` is the last action
# consumed by init_boe.
start = 0
for i, row in enumerate(rows):
	if row[0] == 'srand':
		start = i + 1
		break
startup_ms = rows[start - 1][1] if start else 0
rows = rows[start:]
if len(rows) < 2:
	print(f"FAIL  {replay} (replay ended during startup)")
	sys.exit(1)
t0 = rows[0][1]

# The delta printed with action N measures the cost of action N-1.
costs = [(rows[i][0], rows[i + 1][2]) for i in range(len(rows) - 1)]
wall = rows[-1][1] - t0
worst_name, worst = max(costs, key=lambda p: p[1])

problems = []
if worst > max_action:
	problems.append(f"slowest action {worst:.0f}ms > {max_action:.0f}ms ({worst_name})")
if wall > wall_budget:
	problems.append(f"total {wall:.0f}ms > {wall_budget:.0f}ms")

label = "FAIL" if problems else "PASS"
print(f"{label}  {replay}  gameplay={wall:.0f}ms  slowest={worst:.0f}ms ({worst_name})  startup={startup_ms:.0f}ms")
for problem in problems:
	print(f"        {problem}")
if verbose or problems:
	for name, ms in sorted(costs, key=lambda p: -p[1])[:10]:
		print(f"        {ms:8.0f}ms  {name}")
sys.exit(1 if problems else 0)
PY
	if [ $? -ne 0 ]; then
		status=1
	fi
	rm -f "$log"
done

exit $status
