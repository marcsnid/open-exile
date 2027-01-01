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
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import exile2_format


CALL_RE = re.compile(
    r"(?:FUN_1020_54f6|func_0x102054f6)\s*\(([^)]*)\)"
)
DIALOG_RE = re.compile(r"FUN_1078_27b6\s*\(([^)]*)\)")
CASE_RE = re.compile(r"\bcase\s+(0[xX][0-9a-fA-F]+|\d+)\s*:")
IF_SID_RE = re.compile(
    r"\b(?:else\s+)?if\s*\([^)]*\bparam_3\s*==\s*"
    r"(0[xX][0-9a-fA-F]+|\d+)"
)
OUTDOOR_HANDLER_FILES = (
    Path("/tmp/exile2-outdoor-handler-1048.c"),
    Path("/tmp/exile2-outdoor-handler-1050.c"),
)


def extract(
    path: Path, node_index_by_id: dict[int, int]
) -> list[tuple[int, int, dict]]:
    results: list[tuple[int, int, dict]] = []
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
        calls = []
        for match in CALL_RE.finditer(line):
            calls.append((match.start(), "message", match))
        for match in DIALOG_RE.finditer(line):
            calls.append((match.start(), "show", match))
        calls.sort(key=lambda item: item[0])
        for _, kind, match in calls:
            args = [arg.strip() for arg in match.group(1).split(",")]
            try:
                values = [int(arg, 0) for arg in args]
            except ValueError:
                continue
            if sector is None or active_sid is None:
                continue
            if kind == "message":
                if len(values) != 4:
                    continue
                _, base, offset, _ = values
                if not (2900 <= base < 4000 and 0 <= offset < 200):
                    continue
                results.append((
                    sector,
                    active_sid,
                    {"action": "message", "string_id": base + offset},
                ))
            else:
                if len(values) != 2:
                    continue
                node_index = node_index_by_id.get(values[1])
                if node_index is None:
                    continue
                results.append((
                    sector,
                    active_sid,
                    {"action": "show", "node": node_index},
                ))
        depth += line.count("{") - line.count("}")
        while branch_stack and depth < branch_stack[-1][0]:
            branch_stack.pop()
    return results


def apply_messages(path: Path, actions: dict[tuple[int, int], list[dict]]) -> None:
    data = json.loads(path.read_text(encoding="utf-8"))
    outdoor = data.setdefault("outdoor_events", {})
    for (sector, sid), event_actions in sorted(actions.items()):
        sector_key = str(sector)
        sid_key = str(sid)
        events = outdoor.setdefault(sector_key, {})
        events[sid_key] = event_actions
    path.write_text(json.dumps(data, indent=2) + "\n", encoding="utf-8")


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--json", type=Path, default=Path("scripts/exile2/town_events.json")
    )
    parser.add_argument(
        "--game-dir", type=Path, default=Path("build/exile2-game")
    )
    parser.add_argument("--apply", action="store_true")
    args = parser.parse_args()

    exe_data = (args.game_dir / "EXILE2.EXE").read_bytes()
    resources = exile2_format.read_ne_resources(exe_data).get(0x8005, [])
    node_index_by_id = {
        resource_id & 0x7FFF: index
        for index, (_off, _len, resource_id) in enumerate(resources)
    }

    by_pair: dict[tuple[int, int], list[dict]] = {}
    for handler_path in OUTDOOR_HANDLER_FILES:
        if not handler_path.is_file():
            continue
        for sector, sid, action in extract(handler_path, node_index_by_id):
            by_pair.setdefault((sector, sid), []).append(action)
    for actions_list in by_pair.values():
        seen = set()
        unique = []
        for action in actions_list:
            key = json.dumps(action, sort_keys=True)
            if key not in seen:
                unique.append(action)
                seen.add(key)
        actions_list[:] = unique

    print(
        f"summary: sectors={len({s for s, _ in by_pair})} "
        f"events={len(by_pair)} actions={sum(len(v) for v in by_pair.values())} "
        f"apply={str(args.apply).lower()}"
    )
    if args.apply:
        apply_messages(args.json, by_pair)


if __name__ == "__main__":
    main()
