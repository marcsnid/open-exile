#!/usr/bin/env python3
"""Extract town handler writes from decompilation text files."""

import argparse
import json
import re
import sys
from pathlib import Path


sys.path.insert(0, str(Path(__file__).resolve().parent))
import exile2_format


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
BOUND = r"(?:0[xX][0-9a-fA-F]+|\d+)"
FOR_RE = re.compile(
    rf"\bfor\s*\(\s*([A-Za-z_]\w*)\s*=\s*({BOUND})\s*;"
    rf"[^;]*\b\1\s*<\s*({BOUND})\s*;"
    rf"[^;]*\b\1\s*=\s*\1\s*\+\s*1\s*\)"
)
MAP_READ_RE = re.compile(
    r"\*\(char \*\)\(\s*([A-Za-z_]\w*)\s*\*\s*0x40\s*\+\s*"
    r"([A-Za-z_]\w*)\s*\+\s*0x3b78\)\s*==\s*"
    r"('(?:\\.|[^'\\])*'|-?0[xX][0-9a-fA-F]+|-?\d+)"
)
MAP_WRITE_RE = re.compile(
    r"\*\(undefined1 \*\)\(\s*([A-Za-z_]\w*)\s*\*\s*0x40\s*\+\s*"
    r"([A-Za-z_]\w*)\s*\+\s*0x3b78\)\s*=\s*([^;]+);"
)


def parse_char_value(text):
    text = text.strip()
    if not text.startswith("'"):
        return int(text, 0) & 0xFF
    value = text[1:-1]
    if value.startswith("\\x"):
        return int(value[2:], 16)
    if value.startswith("\\"):
        escapes = {"0": 0, "n": 10, "r": 13, "t": 9}
        return escapes.get(value[1:], ord(value[1]))
    return ord(value)


def extract(
    directory,
    found_writes=None,
    town_data_path=Path("build/exile2-game/TOWN.DAT"),
    loop_stats=None,
):
    candidate_lines = 0
    town_data = None

    def town_record(town):
        nonlocal town_data
        if town_data is None:
            town_data = Path(town_data_path).read_bytes()
        return exile2_format.read_town(town_data, int(town))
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
        loop_stack = []
        pending_loop = None
        with path.open(encoding="utf-8") as source:
            for line_number, line in enumerate(source, 1):
                map_write_match = MAP_WRITE_RE.search(line)
                if (
                    pending_loop is not None
                    and line_number != pending_loop[4]
                    and map_write_match is None
                ):
                    pending_loop = None
                for_match = FOR_RE.search(line)
                if for_match and "{" in line:
                    loop_stack.append(
                        (
                            for_match.group(1),
                            int(for_match.group(2), 0),
                            int(for_match.group(3), 0),
                            depth + 1,
                        )
                    )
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

                map_read_match = MAP_READ_RE.search(line)
                if map_read_match and len(loop_stack) >= 2:
                    outer_loop, inner_loop = loop_stack[-2:]
                    if (outer_loop[0], inner_loop[0]) == (
                        map_read_match.group(1),
                        map_read_match.group(2),
                    ):
                        pending_loop = (
                            outer_loop,
                            inner_loop,
                            parse_char_value(map_read_match.group(3)),
                            list(attribution),
                            line_number,
                        )

                if pending_loop is not None and map_write_match:
                    outer_loop, inner_loop, source_value, sids, _ = pending_loop
                    if (outer_loop[0], inner_loop[0]) == (
                        map_write_match.group(1),
                        map_write_match.group(2),
                    ):
                        record = town_record(town)
                        x_start, x_end = outer_loop[1:3]
                        y_start, y_end = inner_loop[1:3]
                        if (
                            0 <= x_start < x_end <= record.dim
                            and 0 <= y_start < y_end <= record.dim
                        ):
                            target = int(map_write_match.group(3).strip(), 0)
                            for x in range(x_start, x_end):
                                for y in range(y_start, y_end):
                                    if record.terrain[x][y] != source_value:
                                        continue
                                    for sid in sids or [None]:
                                        sid_text = "?" if sid is None else str(sid)
                                        print(
                                            f"{town} {line_number} sid={sid_text} "
                                            f"x={x} y={y} ter={target}"
                                        )
                                        if found_writes is not None:
                                            found_writes.append(
                                                (town, sid_text, x, y, target)
                                            )
                            if loop_stats is not None:
                                loop_stats["handled_candidates"] = (
                                    loop_stats.get("handled_candidates", 0) + 2
                                )
                                loop_stats["loops_extracted"] = (
                                    loop_stats.get("loops_extracted", 0) + 1
                                )
                    pending_loop = None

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
                while loop_stack and depth < loop_stack[-1][3]:
                    loop_stack.pop()
                if switch_depth is not None and depth < switch_depth:
                    switch_depth = None
                    pending.clear()
                    active.clear()
    return candidate_lines


def apply_writes(
    path, found_writes, candidate_lines, remaining_candidates=None
):
    data = json.loads(path.read_text(encoding="utf-8"))
    events = data["events"]
    writes = data.setdefault("writes", {})
    generated = {}
    skipped_sid = 0

    for town, sid, x, y, ter in found_writes:
        if sid == "?":
            skipped_sid += 1
            continue
        generated.setdefault((town, sid), []).append(
            {"change_ter": {"x": x, "y": y, "ter": ter}}
        )

    for (town, sid), change_ters in sorted(
        generated.items(), key=lambda item: (int(item[0][0]), int(item[0][1]))
    ):
        town_events = events.setdefault(town, {})
        town_events.setdefault(sid, [])
        town_writes = writes.setdefault(town, {})
        preserved = [
            write
            for write in town_writes.get(sid, [])
            if "change_ter" not in write
        ]
        town_writes[sid] = preserved + change_ters

    path.write_text(json.dumps(data, indent=2) + "\n", encoding="utf-8")

    writes_written = sum(len(entries) for entries in generated.values())
    if remaining_candidates is None:
        remaining_candidates = candidate_lines
    print(
        f"summary: towns_updated={len({town for town, _ in generated})} "
        f"events_updated={len(generated)} writes_written={writes_written} "
        f"writes_skipped={skipped_sid} "
        f"skipped_sid=?={skipped_sid} "
        f"computed_loop_0x3b78_candidates={candidate_lines} "
        f"remaining_loop_candidates={remaining_candidates}"
    )


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--decomp-dir", type=Path, default=Path("/tmp"))
    parser.add_argument(
        "--json", type=Path, default=Path("scripts/exile2/town_events.json")
    )
    parser.add_argument(
        "--town-data",
        type=Path,
        default=Path("build/exile2-game/TOWN.DAT"),
    )
    parser.add_argument("--apply", action="store_true")
    args = parser.parse_args()
    found_writes = []
    loop_stats = {}
    candidate_lines = extract(
        args.decomp_dir,
        found_writes,
        town_data_path=args.town_data,
        loop_stats=loop_stats,
    )
    remaining_candidates = candidate_lines - loop_stats.get(
        "handled_candidates", 0
    )
    if args.apply:
        apply_writes(
            args.json,
            found_writes,
            candidate_lines,
            remaining_candidates,
        )


if __name__ == "__main__":
    main()
