#!/usr/bin/env python3
"""Extract outdoor special-handler message actions from decompilation text.

The low-id outdoor special handlers are FUN_1048_0044 (sectors 0..24) and
FUN_1050_00f9 (sectors 25..55). Their top-level switch is on param_4 (the
sector index) and the inner switch is on param_3 (the special id). Message
calls use string id base + offset.
"""

import argparse
import json
import re
from pathlib import Path


CALL_RE = re.compile(
    r"(?:FUN_1020_54f6|func_0x102054f6)\s*\(([^)]*)\)"
)
CASE_RE = re.compile(r"\bcase\s+(0[xX][0-9a-fA-F]+|\d+)\s*:")
IF_SID_RE = re.compile(
    r"\b(?:else\s+)?if\s*\([^)]*\bparam_3\s*==\s*"
    r"(0[xX][0-9a-fA-F]+|\d+)"
)
OUTDOOR_HANDLER_FILES = (
    Path("/tmp/exile2-outdoor-handler-1048.c"),
    Path("/tmp/exile2-outdoor-handler-1050.c"),
)


def extract(path: Path) -> list[tuple[int, int, int]]:
    results: list[tuple[int, int, int]] = []
    sector = None
    sid = None
    depth = 0
    branch_stack: list[tuple[int, int]] = []
    for line in path.read_text(encoding="utf-8", errors="replace").splitlines():
        indent = len(line) - len(line.lstrip())
        labels = [int(match.group(1), 0) for match in CASE_RE.finditer(line)]
        if labels and indent == 2:
            sector = labels[0]
            sid = None
        elif labels and indent == 4:
            sid = labels[0]
        branch_match = IF_SID_RE.search(line)
        if branch_match:
            prefix = line[: branch_match.start()]
            branch_depth = depth + prefix.count("{") - prefix.count("}") + 1
            while branch_stack and branch_stack[-1][0] > branch_depth - 1:
                branch_stack.pop()
            branch_stack.append((branch_depth, int(branch_match.group(1), 0)))
        active_sid = branch_stack[-1][1] if branch_stack else sid
        for match in CALL_RE.finditer(line):
            args = [arg.strip() for arg in match.group(1).split(",")]
            try:
                values = [int(arg, 0) for arg in args]
            except ValueError:
                continue
            if len(values) != 4:
                continue
            _, base, offset, _ = values
            if not (2900 <= base < 4000 and 0 <= offset < 200):
                continue
            if sector is None or active_sid is None:
                continue
            results.append((sector, active_sid, base + offset))
        depth += line.count("{") - line.count("}")
        while branch_stack and depth < branch_stack[-1][0]:
            branch_stack.pop()
    return results


def apply_messages(path: Path, messages: dict[tuple[int, int], list[int]]) -> None:
    data = json.loads(path.read_text(encoding="utf-8"))
    outdoor = data.setdefault("outdoor_events", {})
    for (sector, sid), string_ids in sorted(messages.items()):
        sector_key = str(sector)
        sid_key = str(sid)
        events = outdoor.setdefault(sector_key, {})
        events[sid_key] = [
            {"action": "message", "string_id": string_id}
            for string_id in string_ids
        ]
    path.write_text(json.dumps(data, indent=2) + "\n", encoding="utf-8")


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--json", type=Path, default=Path("scripts/exile2/town_events.json")
    )
    parser.add_argument("--apply", action="store_true")
    args = parser.parse_args()

    by_pair: dict[tuple[int, int], list[int]] = {}
    for handler_path in OUTDOOR_HANDLER_FILES:
        if not handler_path.is_file():
            continue
        for sector, sid, string_id in extract(handler_path):
            by_pair.setdefault((sector, sid), []).append(string_id)
    for string_ids in by_pair.values():
        # Preserve source order, avoiding duplicate entries.
        seen = set()
        unique = []
        for string_id in string_ids:
            if string_id not in seen:
                unique.append(string_id)
                seen.add(string_id)
        string_ids[:] = unique

    print(
        f"summary: sectors={len({s for s, _ in by_pair})} "
        f"events={len(by_pair)} messages={sum(len(v) for v in by_pair.values())} "
        f"apply={str(args.apply).lower()}"
    )
    if args.apply:
        apply_messages(args.json, by_pair)


if __name__ == "__main__":
    main()
