#!/usr/bin/env python3
"""Extract town handler writes from decompilation text files."""

import argparse
import json
import re
from pathlib import Path


WRITE_RE = re.compile(
    r"uRam1140([0-9a-fA-F]{4})\s*=\s*([^;]+);"
)
DIRECT_WRITE_RE = re.compile(r"\buRam1140[0-9a-fA-F]{4}\s*=")
TOWN_RE = re.compile(r"(\d+)\.c\.txt$")
SWITCH_RE = re.compile(r"\bswitch\s*\(\s*param_2\s*\)")
IF_RE = re.compile(
    r"\b(?:else\s+)?if\s*\(\s*param_2\s*==\s*"
    r"(0[xX][0-9a-fA-F]+|\d+)\s*\)\s*\{"
)
CASE_RE = re.compile(r"\bcase\s+(0[xX][0-9a-fA-F]+|\d+)\s*:")
DEFAULT_RE = re.compile(r"\s*default\s*:")


def extract(directory, found_writes=None):
    candidate_lines = 0
    for path in sorted(directory.glob("exile2-handler-*.c.txt")):
        town_match = TOWN_RE.search(path.name)
        if town_match is None:
            continue
        town = town_match.group(1)
        depth = 0
        switch_depth = None
        pending = []
        active = []
        branch_stack = []
        with path.open(encoding="utf-8") as source:
            for line_number, line in enumerate(source, 1):
                if (
                    "+ 0x3b78" in line
                    and "=" in line
                    and not DIRECT_WRITE_RE.search(line)
                ):
                    candidate_lines += 1
                if switch_depth is None and SWITCH_RE.search(line):
                    switch_depth = depth + 1
                    pending.clear()
                    active.clear()

                if switch_depth is not None:
                    labels = list(CASE_RE.finditer(line))
                    if labels:
                        if not pending:
                            active.clear()
                        pending.extend(
                            int(label.group(1), 0) for label in labels
                        )
                        if line[labels[-1].end():].strip():
                            active = pending
                            pending = []
                    elif line.strip():
                        if DEFAULT_RE.match(line):
                            active.clear()
                            pending.clear()
                        elif pending:
                            active = pending
                            pending = []

                branch_match = IF_RE.search(line)
                if branch_match:
                    prefix = line[:branch_match.start()]
                    branch_depth = (
                        depth + prefix.count("{") - prefix.count("}") + 1
                    )
                    while (
                        branch_stack
                        and branch_stack[-1][0] > branch_depth - 1
                    ):
                        branch_stack.pop()
                    branch_stack.append(
                        (branch_depth, int(branch_match.group(1), 0))
                    )

                attribution = (
                    [branch_stack[-1][1]] if branch_stack else active
                )
                for match in WRITE_RE.finditer(line):
                    address = int(match.group(1), 16)
                    if not 0x3B78 <= address < 0x4B78:
                        continue
                    offset = address - 0x3B78
                    x = offset // 0x40
                    y = offset % 0x40
                    ter = int(match.group(2).strip(), 0)
                    for sid in attribution or [None]:
                        sid_text = "?" if sid is None else str(sid)
                        print(
                            f"{town} {line_number} sid={sid_text} "
                            f"x={x} y={y} ter={ter}"
                        )
                        if found_writes is not None:
                            found_writes.append(
                                (town, sid_text, x, y, ter)
                            )

                depth += line.count("{") - line.count("}")
                while branch_stack and depth < branch_stack[-1][0]:
                    branch_stack.pop()
                if switch_depth is not None and depth < switch_depth:
                    switch_depth = None
                    pending.clear()
                    active.clear()
    return candidate_lines


def apply_writes(path, found_writes, candidate_lines):
    data = json.loads(path.read_text(encoding="utf-8"))
    events = data["events"]
    writes = data.setdefault("writes", {})
    generated = {}
    skipped_sid = 0
    skipped_event = 0

    for town, sid, x, y, ter in found_writes:
        if sid == "?":
            skipped_sid += 1
            continue
        if town not in events or sid not in events[town]:
            skipped_event += 1
            continue
        generated.setdefault((town, sid), []).append(
            {"change_ter": {"x": x, "y": y, "ter": ter}}
        )

    for (town, sid), change_ters in sorted(
        generated.items(), key=lambda item: (int(item[0][0]), int(item[0][1]))
    ):
        town_writes = writes.setdefault(town, {})
        preserved = [
            write
            for write in town_writes.get(sid, [])
            if "change_ter" not in write
        ]
        town_writes[sid] = preserved + change_ters

    path.write_text(json.dumps(data, indent=2) + "\n", encoding="utf-8")

    writes_written = sum(len(entries) for entries in generated.values())
    print(
        f"summary: towns_updated={len({town for town, _ in generated})} "
        f"events_updated={len(generated)} writes_written={writes_written} "
        f"writes_skipped={skipped_sid + skipped_event} "
        f"skipped_sid=?={skipped_sid} "
        f"skipped_event_not_in_events={skipped_event} "
        f"computed_loop_0x3b78_candidates={candidate_lines}"
    )


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--decomp-dir", type=Path, default=Path("/tmp"))
    parser.add_argument(
        "--json", type=Path, default=Path("scripts/exile2/town_events.json")
    )
    parser.add_argument("--apply", action="store_true")
    args = parser.parse_args()
    found_writes = []
    candidate_lines = extract(args.decomp_dir, found_writes)
    if args.apply:
        apply_writes(args.json, found_writes, candidate_lines)


if __name__ == "__main__":
    main()
