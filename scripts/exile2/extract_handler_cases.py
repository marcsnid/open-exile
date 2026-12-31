#!/usr/bin/env python3
"""Ensure every Exile II handler case has a town event entry.

The message extractor only resolves calls whose string parameters are literal.
Several handlers branch to the same message helper with a constant loaded in a
local variable, and many remaining cases are state/helper actions with no
convertible static message.  This pass resolves simple constant assignments
for the message helper and adds an empty event entry for cases that still have
no extracted action so the event table mirrors the decompiled case table.
"""
import argparse
import json
import re
from pathlib import Path


TOWN_RE = re.compile(r"(\d+)\.c\.txt$")
SWITCH_RE = re.compile(r"\bswitch\s*\(\s*param_2\s*\)")
CASE_RE = re.compile(r"\bcase\s+(0[xX][0-9a-fA-F]+|\d+)\s*:")
CASE_BLOCK_RE = re.compile(
    r"\bcase\s+(0[xX][0-9a-fA-F]+|\d+)\s*:"
    r"(.*?)(?=\bcase\s+(?:0[xX][0-9a-fA-F]+|\d+)\s*:|\bdefault\s*:|\n\s*\})",
    re.S,
)
CALL_RE = re.compile(r"\bFUN_1020_54f6\s*\(([^)]*)\)")
ASSIGN_RE = re.compile(r"\b([A-Za-z_]\w*)\s*=\s*(0[xX][0-9a-fA-F]+|\d+)\s*;")


def literal(text):
    text = text.strip()
    try:
        return int(text, 0)
    except ValueError:
        return None


def case_ids(text):
    ids = set()
    for match in re.finditer(r"\bcase\s+(0[xX][0-9a-fA-F]+|\d+)\s*:", text):
        ids.add(int(match.group(1), 0))
    return ids


def extract_messages(text):
    messages = []
    for match in CASE_BLOCK_RE.finditer(text):
        sid = int(match.group(1), 0)
        block = match.group(2)
        env = {}
        for line in block.splitlines():
            for assign in ASSIGN_RE.finditer(line):
                value = literal(assign.group(2))
                if value is not None:
                    env[assign.group(1)] = value
            for call in CALL_RE.finditer(line):
                args = [arg.strip() for arg in call.group(1).split(",")]
                if len(args) != 4:
                    continue
                b = literal(args[1])
                if b is None and args[1] in env:
                    b = env[args[1]]
                c = literal(args[2])
                if c is None and args[2] in env:
                    c = env[args[2]]
                if b is None or c is None:
                    continue
                if 2000 <= b < 2100 and 0 <= c < 100:
                    string_id = (b - 2000) * 100 + 900 + c
                    messages.append((sid, string_id))
    return messages


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--decomp-dir", type=Path, default=Path("/tmp"))
    parser.add_argument(
        "--json", type=Path, default=Path("scripts/exile2/town_events.json")
    )
    parser.add_argument("--apply", action="store_true")
    args = parser.parse_args()
    data = json.loads(args.json.read_text(encoding="utf-8"))
    events = data.setdefault("events", {})
    added_messages = 0
    added_empty = 0
    for path in sorted(args.decomp_dir.glob("exile2-handler-*.c.txt")):
        match = TOWN_RE.search(path.name)
        if match is None:
            continue
        town = match.group(1)
        text = path.read_text(encoding="utf-8", errors="replace")
        if not SWITCH_RE.search(text):
            continue
        town_events = events.setdefault(town, {})
        for sid, string_id in extract_messages(text):
            key = str(sid)
            actions = town_events.setdefault(key, [])
            if not any(
                action.get("action") == "message"
                and action.get("string_id") == string_id
                for action in actions
            ):
                actions.insert(0, {"action": "message", "string_id": string_id})
                added_messages += 1
        for sid in sorted(case_ids(text)):
            key = str(sid)
            if key not in town_events:
                town_events[key] = []
                added_empty += 1
    if args.apply:
        args.json.write_text(json.dumps(data, indent=2) + "\n", encoding="utf-8")
    print(
        f"summary: added_messages={added_messages} "
        f"added_empty_events={added_empty} applied={str(args.apply).lower()}"
    )


if __name__ == "__main__":
    main()
