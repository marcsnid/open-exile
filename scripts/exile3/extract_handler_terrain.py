#!/usr/bin/env python3
"""Extract unconditional Exile III handler terrain changes.

``1078:1b76`` writes a terrain id at a map coordinate.  Handler cases call it
with three literal arguments: terrain id, y, x.  This script adds those calls
as ``change_ter`` writes for every town whose special id shares the handler
case.  Calls guarded by a branch are left for a branch-aware pass.

Input is the instruction dump at /tmp/exile3-handler-ins.json.  Without
--apply the run is read-only; with --apply the JSON event table is updated.
"""

from __future__ import annotations

import argparse
from collections import defaultdict
import json
from pathlib import Path
import re
from typing import Any


INPUT_PATH = Path("/tmp/exile3-handler-ins.json")
TERRAIN_CALL = "1078:1b76"
JCC = (
    "je", "jne", "jg", "jge", "jl", "jle", "ja", "jae", "jb", "jbe",
    "js", "jns", "jo", "jno", "jp", "jnp", "jz", "jnz",
)


def literal_number(operand: str) -> int | None:
    operand = operand.strip()
    try:
        return int(operand, 0)
    except ValueError:
        return None


def analyze_case(instructions: list[dict[str, Any]], case_target: int) -> list[tuple[int, int, int, bool]]:
    """Return (x, y, terrain, mandatory) calls to the terrain writer."""
    records = [r for r in instructions if r.get("case_target") == case_target]
    by_address = {r["address"]: r for r in records}
    order = sorted(by_address)
    predecessors: dict[int, list[int]] = defaultdict(list)
    successors: dict[int, list[Any]] = {}
    exits: set[int] = set()

    for index, address in enumerate(order):
        parts = by_address[address].get("text", "").split(None, 1)
        mnemonic = parts[0] if parts else ""
        operand = parts[1] if len(parts) == 2 else ""
        if mnemonic in ("ret", "retf"):
            successors[address] = []
            exits.add(address)
            continue
        if mnemonic == "jmp":
            target = literal_number(operand)
            if target in by_address:
                successors[address] = [target]
                predecessors[target].append(address)
            else:
                successors[address] = []
                exits.add(address)
            continue
        if mnemonic in JCC:
            target = literal_number(operand)
            next_address = order[index + 1] if index + 1 < len(order) else None
            targets: list[Any] = []
            if next_address is not None:
                targets.append(next_address)
                predecessors[next_address].append(address)
            if target in by_address:
                targets.append(target)
                predecessors[target].append(address)
            elif target is not None:
                targets.append(("exit", target))
            successors[address] = targets
            continue
        next_address = order[index + 1] if index + 1 < len(order) else None
        if next_address is None:
            successors[address] = []
            exits.add(address)
        else:
            successors[address] = [next_address]
            predecessors[next_address].append(address)

    calls: list[tuple[int, int, int, bool]] = []
    entry = case_target if case_target in by_address else None
    if entry is None:
        return calls

    def reaches_exit_without(blocked: int) -> bool:
        seen: set[int] = set()
        stack: list[Any] = [entry]
        while stack:
            node = stack.pop()
            if node == blocked or node in seen:
                continue
            if isinstance(node, tuple):
                return True
            seen.add(node)
            if node in exits:
                return True
            for target in successors.get(node, []):
                if target == blocked:
                    continue
                if isinstance(target, tuple):
                    return True
                if target in by_address and target not in seen:
                    stack.append(target)
        return False

    for call_address in sorted(
        address for address, record in by_address.items()
        if record.get("call") == TERRAIN_CALL
    ):
        mandatory = not reaches_exit_without(call_address)
        preds = set(predecessors.get(call_address, []))
        if len(preds) != 1:
            continue
        pred = next(iter(preds))
        pred_index = order.index(pred)
        pred_mnemonic = by_address[pred].get("text", "").split(None, 1)[0]
        start_index = pred_index - 1 if pred_mnemonic == "jmp" else pred_index
        pushes: list[str] = []
        for address in reversed(order[: start_index + 1]):
            text = by_address[address].get("text", "")
            parts = text.split(None, 1)
            mnemonic = parts[0] if parts else ""
            if mnemonic in JCC or mnemonic in (
                "jmp", "ret", "retf", "call", "lcall"
            ):
                break
            if mnemonic == "push" and len(parts) == 2:
                pushes.append(parts[1].strip())
        pushes.reverse()
        if len(pushes) != 3:
            continue
        values = [literal_number(operand) for operand in pushes]
        if any(value is None for value in values):
            continue
        terrain, y, x = values  # type: ignore[misc]
        calls.append((x, y, terrain, mandatory))
    return calls


def reorder_section(
    data: dict[str, Any],
    section: str,
    original: dict[str, list[str]],
) -> None:
    values = data[section]
    new_towns = sorted(set(values) - set(original), key=int)
    ordered = {}
    for town in list(original) + new_towns:
        old_sids = original.get(town, [])
        new_sids = sorted(set(values[town]) - set(old_sids), key=int)
        ordered[town] = {
            sid: values[town][sid] for sid in old_sids + new_sids
        }
    data[section] = ordered


def apply_terrain(
    data: dict[str, Any],
    handlers: list[dict[str, Any]],
    towns: dict[int, Any],
) -> tuple[int, int]:
    events = data.setdefault("events", {})
    writes = data.setdefault("writes", {})
    original = {
        section: {
            town: list(sids) for town, sids in data.get(section, {}).items()
        }
        for section in ("events", "writes")
    }
    added_events = 0
    added_writes = 0
    seen: set[tuple[int, int, int, int, int]] = set()

    for handler in handlers:
        instructions = handler.get("instructions", [])
        town_ids = handler.get("handler", {}).get("towns", [])
        targets: dict[int, set[int]] = defaultdict(set)
        for target in handler.get("targets", []):
            targets[target["target"]].add(target["id"])
        for case_target, sids in targets.items():
            for x, y, terrain, mandatory in analyze_case(instructions, case_target):
                if not mandatory:
                    continue
                for town in town_ids:
                    record = towns.get(town)
                    if record is None:
                        continue
                    if not (0 <= x < record.layout.dim and 0 <= y < record.layout.dim):
                        continue
                    for sid in sids:
                        if not any(
                            loc != (0, 0) and value == sid
                            for loc, value in zip(record.special_locs, record.spec_id)
                        ):
                            continue
                        key = (town, sid, x, y, terrain)
                        if key in seen:
                            continue
                        seen.add(key)
                        town_key, sid_key = str(town), str(sid)
                        if sid_key not in events.get(town_key, {}):
                            events.setdefault(town_key, {})[sid_key] = []
                            added_events += 1
                        write = {
                            "change_ter": {"x": x, "y": y, "ter": terrain}
                        }
                        entry_writes = writes.setdefault(town_key, {}).setdefault(
                            sid_key, []
                        )
                        if write not in entry_writes:
                            entry_writes.append(write)
                            added_writes += 1

    for section in ("events", "writes"):
        reorder_section(data, section, original[section])
    return added_events, added_writes


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--json",
        type=Path,
        default=Path("scripts/exile3/town_events.json"),
        help="event JSON path to update with --apply",
    )
    parser.add_argument(
        "--ins",
        type=Path,
        default=INPUT_PATH,
        help="handler instruction dump",
    )
    parser.add_argument("--apply", action="store_true")
    return parser.parse_args()


def main() -> None:
    args = parse_args()
    import sys

    root = Path(__file__).resolve().parents[2]
    sys.path.insert(0, str(root / "scripts" / "exile3"))
    sys.path.insert(0, str(root / "scripts"))
    from exile3 import exile3_format as ex3

    game = Path.home() / "Downloads" / "Exile Anthology" / "Exile 3"
    data = ex3.load_exile3(game)
    towns = {town.index: town for town in data.towns if town is not None}
    handlers = json.loads(args.ins.read_text(encoding="utf-8"))
    table = json.loads(args.json.read_text(encoding="utf-8"))
    added_events, added_writes = apply_terrain(table, handlers, towns)
    if args.apply and (added_events or added_writes):
        args.json.write_text(json.dumps(table, indent=2) + "\n", encoding="utf-8")
    print(
        f"summary: added_events={added_events} added_writes={added_writes} "
        f"applied={str(args.apply).lower()}"
    )


if __name__ == "__main__":
    main()
