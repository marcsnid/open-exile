#!/usr/bin/env python3
"""Extract town handler text-message actions from decompilation text files."""

import argparse
import json
import re
from pathlib import Path


CALL_RE = re.compile(r"\bFUN_1020_54f6\s*\(([^)]*)\)")
TOWN_RE = re.compile(r"(\d+)\.c\.txt$")
SWITCH_RE = re.compile(r"\bswitch\s*\(\s*param_2\s*\)")
IF_RE = re.compile(
    r"\b(?:else\s+)?if\s*\(\s*param_2\s*==\s*"
    r"(0[xX][0-9a-fA-F]+|\d+)\s*\)\s*\{"
)
CASE_RE = re.compile(r"\bcase\s+(0[xX][0-9a-fA-F]+|\d+)\s*:")
DEFAULT_RE = re.compile(r"\s*default\s*:")


def extract(directory, messages=None):
    calls = 0
    skipped_dynamic = 0
    skipped_unattributed = 0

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
                for match in CALL_RE.finditer(line):
                    args = [arg.strip() for arg in match.group(1).split(",")]
                    try:
                        if len(args) != 4:
                            raise ValueError
                        values = [int(arg, 0) for arg in args]
                    except ValueError:
                        skipped_dynamic += 1
                        continue
                    _, b, c, _ = values
                    if not 2000 <= b < 2100 or not 0 <= c < 100:
                        continue
                    string_id = (b - 2000) * 100 + 900 + c
                    for sid in attribution or [None]:
                        calls += 1
                        sid_text = "?" if sid is None else str(sid)
                        if sid is None:
                            skipped_unattributed += 1
                        print(
                            f"{town} {line_number} sid={sid_text} "
                            f"string_id={string_id}"
                        )
                        if messages is not None and sid is not None:
                            messages.append((town, sid, string_id))

                depth += line.count("{") - line.count("}")
                while branch_stack and depth < branch_stack[-1][0]:
                    branch_stack.pop()
                if switch_depth is not None and depth < switch_depth:
                    switch_depth = None
                    pending.clear()
                    active.clear()

    return calls, skipped_dynamic, skipped_unattributed


def apply_messages(path, messages):
    data = json.loads(path.read_text(encoding="utf-8"))
    events = data["events"]
    original_town_keys = list(events)
    original_sid_keys = {
        town: list(town_events) for town, town_events in events.items()
    }

    grouped = {}
    for town, sid, string_id in messages:
        if sid is None or sid == "?":
            continue
        grouped.setdefault((town, sid), []).append(string_id)

    towns_updated = set()
    events_updated = 0
    new_events = 0
    message_actions_written = 0
    for (town, sid), string_ids in grouped.items():
        town_key = str(town)
        sid_key = str(sid)
        if town_key not in events:
            events[town_key] = {}
        town_events = events[town_key]
        if sid_key in town_events:
            events_updated += 1
        else:
            town_events[sid_key] = []
            new_events += 1
        actions = [
            action for action in town_events[sid_key]
            if action.get("action") != "message"
        ]
        message_actions = [
            {"action": "message", "string_id": string_id}
            for string_id in string_ids
        ]
        town_events[sid_key] = message_actions + actions
        towns_updated.add(town_key)
        message_actions_written += len(message_actions)

    new_town_keys = sorted(
        (key for key in events if key not in original_town_keys), key=int
    )
    ordered_events = {}
    for town in original_town_keys + new_town_keys:
        town_events = events[town]
        old_sids = original_sid_keys.get(town, [])
        new_sids = sorted(
            (sid for sid in town_events if sid not in old_sids), key=int
        )
        ordered_events[town] = {
            sid: town_events[sid] for sid in old_sids + new_sids
        }
    data["events"] = ordered_events
    path.write_text(json.dumps(data, indent=2) + "\n", encoding="utf-8")
    return len(towns_updated), events_updated, new_events, message_actions_written


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--decomp-dir", type=Path, default=Path("/tmp"))
    parser.add_argument(
        "--json", type=Path, default=Path("scripts/exile2/town_events.json")
    )
    parser.add_argument("--apply", action="store_true")
    args = parser.parse_args()
    messages = []
    calls, skipped_dynamic, skipped_unattributed = extract(
        args.decomp_dir, messages
    )
    if not args.apply:
        print(
            f"summary: calls={calls} skipped_dynamic={skipped_dynamic} "
            f"skipped_unattributed={skipped_unattributed}"
        )
        return
    towns_updated, events_updated, new_events, messages_written = apply_messages(
        args.json, messages
    )
    print(
        f"summary: towns_updated={towns_updated} events_updated={events_updated} "
        f"new_events={new_events} message_actions_written={messages_written} "
        f"skipped_dynamic={skipped_dynamic} "
        f"skipped_unattributed={skipped_unattributed}"
    )


if __name__ == "__main__":
    main()
