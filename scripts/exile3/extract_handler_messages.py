#!/usr/bin/env python3
"""Extract Exile III town handler text-message actions.

The input is the instruction dump at /tmp/exile3-handler-ins.json.  Calls to
1008:37de and 1008:3812 display messages when their nearby pushes supply
literal message slots and banks.  Without --apply this is a deterministic dry
run; with --apply, the extracted messages are written to the JSON event file.
"""

from __future__ import annotations

import argparse
from collections import Counter
import json
from pathlib import Path
import re
from typing import Any


INPUT_PATH = Path("/tmp/exile3-handler-ins.json")
MESSAGE_CALL = "1008:37de"
OTHER_MESSAGE_CALL = "1008:3812"
GATED_MESSAGE_CALL = "10d8:0044"

# A call's arguments belong to the basic block immediately preceding it.  Do
# not collect pushes from before a branch, return, or another call: those may
# belong to a different control-flow path.
CONTROL_FLOW = frozenset(
    {
        "jmp",
        "je",
        "jne",
        "jg",
        "jge",
        "jl",
        "jle",
        "ja",
        "jae",
        "jb",
        "jbe",
        "js",
        "jns",
        "ret",
        "retf",
        "lcall",
        "call",
    }
)
DECIMAL_RE = re.compile(r"[+-]?\d+\Z")
HEX_RE = re.compile(r"[+-]?0[xX][0-9a-fA-F]+\Z")

Instruction = dict[str, Any]
Handler = dict[str, Any]
Record = tuple[int, int, int]


def instruction_parts(instruction: Instruction) -> list[str]:
    """Split disassembly text into mnemonic and operands, if present."""
    return instruction.get("text", "").strip().split(None, 1)


def nearby_pushes(instructions: list[Instruction], call_index: int) -> list[str]:
    """Return push operands in their original order for one call site."""
    operands: list[str] = []
    for instruction in reversed(instructions[:call_index]):
        parts = instruction_parts(instruction)
        if not parts:
            continue
        if parts[0] in CONTROL_FLOW:
            break
        if parts[0] == "push" and len(parts) == 2:
            operands.append(parts[1].strip())
    operands.reverse()
    return operands


def literal_number(operand: str) -> int | None:
    """Parse a decimal or 0x-prefixed literal, rejecting registers/exprs."""
    if DECIMAL_RE.fullmatch(operand):
        return int(operand, 10)
    if HEX_RE.fullmatch(operand):
        return int(operand, 16)
    return None


def extract_handlers(
    handlers: list[Handler],
) -> tuple[list[Record], Counter[str]]:
    """Extract (town, sid, slot) records and count call-site outcomes."""
    records: list[Record] = []
    counts: Counter[str] = Counter()

    for handler in handlers:
        instructions: list[Instruction] = handler.get("instructions", [])
        target_to_ids = {}
        for target in handler.get("targets", []):
            target_to_ids.setdefault(target["target"], []).append(target["id"])
        towns = handler.get("handler", {}).get("towns", [])

        for index, instruction in enumerate(instructions):
            call = instruction.get("call")
            if call == GATED_MESSAGE_CALL:
                counts["calls_0044"] += 1
                pushes = nearby_pushes(instructions, index)
                if len(pushes) != 6:
                    counts["skipped_dynamic"] += 1
                    continue
                slot1 = literal_number(pushes[5])
                slot2 = literal_number(pushes[4])
                if (
                    slot1 is None
                    or slot2 is None
                    or not 0 <= slot1 <= 299
                    or not 0 <= slot2 <= 299
                ):
                    counts["skipped_dynamic"] += 1
                    continue
                sids = target_to_ids.get(instruction.get("case_target"))
                if not sids:
                    counts["skipped_unattributed"] += 1
                    continue
                counts["extracted_0044"] += 1
                for sid in sids:
                    for town in towns:
                        records.append((town, sid, slot1))
                        records.append((town, sid, slot2))
                continue
            if call == OTHER_MESSAGE_CALL:
                counts["calls_3812"] += 1
                pushes = nearby_pushes(instructions, index)
                if len(pushes) != 5:
                    counts["skipped_dynamic"] += 1
                    continue

                # The chronological pushes are mode, slot2, bank2, slot1,
                # bank1.  Emit slot1 first, followed by slot2.
                slot1 = literal_number(pushes[3])
                slot2 = literal_number(pushes[1])
                if (
                    slot1 is None
                    or slot2 is None
                    or not 0 <= slot1 <= 299
                    or not 0 <= slot2 <= 299
                ):
                    counts["skipped_dynamic"] += 1
                    continue

                sids = target_to_ids.get(instruction.get("case_target"))
                if not sids:
                    counts["skipped_unattributed"] += 1
                    continue

                counts["extracted_3812"] += 1
                for sid in sids:
                    for town in towns:
                        records.append((town, sid, slot1))
                        records.append((town, sid, slot2))
                continue
            if call != MESSAGE_CALL:
                continue

            counts["calls"] += 1
            pushes = nearby_pushes(instructions, index)
            if len(pushes) < 2:
                counts["skipped_dynamic"] += 1
                continue

            # The final push is the bank and may be dynamic (for example ax).
            # The penultimate push must be a literal in the valid slot range.
            slot = literal_number(pushes[-2])
            if slot is None or not 0 <= slot <= 299:
                counts["skipped_dynamic"] += 1
                continue

            sids = target_to_ids.get(instruction.get("case_target"))
            if not sids:
                counts["skipped_unattributed"] += 1
                continue

            counts["extracted"] += 1
            for sid in sids:
                for town in towns:
                    records.append((town, sid, slot))

    deduped = []
    seen = set()
    for record in records:
        if record not in seen:
            seen.add(record)
            deduped.append(record)
    return deduped, counts


def apply_messages(path: Path, records: list[Record], add_only: bool = False) -> tuple[int, int, int, int]:
    """Write extracted local-message actions while preserving existing keys."""
    data = json.loads(path.read_text(encoding="utf-8"))
    events = data["events"]
    original_town_keys = list(events)
    original_sid_keys = {
        town: list(town_events) for town, town_events in events.items()
    }

    grouped: dict[tuple[int, int], list[int]] = {}
    for town, sid, slot in records:
        if sid is None:
            continue
        grouped.setdefault((town, sid), []).append(slot)

    towns_updated: set[str] = set()
    events_updated = 0
    new_events = 0
    message_actions_written = 0
    for (town, sid), slots in grouped.items():
        town_key = str(town)
        sid_key = str(sid)
        if town_key not in events:
            events[town_key] = {}
        town_events = events[town_key]
        if sid_key in town_events:
            if add_only:
                continue
            events_updated += 1
        else:
            town_events[sid_key] = []
            new_events += 1
        actions = [
            action for action in town_events[sid_key]
            if action.get("action") != "local_message"
        ]
        actions.extend(
            {"action": "local_message", "slot": slot} for slot in slots
        )
        town_events[sid_key] = actions
        towns_updated.add(town_key)
        message_actions_written += len(slots)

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


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--json",
        type=Path,
        default=Path("scripts/exile3/town_events.json"),
        help="event JSON path to update with --apply",
    )
    parser.add_argument("--apply", action="store_true")
    parser.add_argument(
        "--add-only",
        action="store_true",
        help="skip town/special ids that already exist in the event table",
    )
    return parser.parse_args()


def main() -> None:
    args = parse_args()
    with INPUT_PATH.open(encoding="utf-8") as source:
        handlers = json.load(source)

    records, counts = extract_handlers(handlers)
    if not args.apply:
        for town, sid, slot in records:
            print(f"town={town} sid={sid} slot={slot}")
        print(
            f"calls={counts['calls']} extracted={counts['extracted']} "
            f"skipped_dynamic={counts['skipped_dynamic']} "
            f"skipped_unattributed={counts['skipped_unattributed']} "
            f"calls_3812={counts['calls_3812']} "
            f"extracted_3812={counts['extracted_3812']} "
            f"calls_0044={counts['calls_0044']} "
            f"extracted_0044={counts['extracted_0044']}"
        )
        return

    towns_updated, events_updated, new_events, messages_written = apply_messages(
        args.json, records, args.add_only
    )
    print(
        f"summary: towns_updated={towns_updated} events_updated={events_updated} "
        f"new_events={new_events} local_message_actions_written={messages_written} "
        f"skipped_dynamic={counts['skipped_dynamic']} "
        f"skipped_unattributed={counts['skipped_unattributed']} "
        f"calls_3812={counts['calls_3812']} "
        f"extracted_3812={counts['extracted_3812']}"
    )


if __name__ == "__main__":
    main()
