#!/usr/bin/env python3
"""Add decoded Exile III handler reward calls to extracted town events."""

from __future__ import annotations

import argparse
from collections import Counter
import json
from pathlib import Path
from typing import Any


INPUT_PATH = Path("/tmp/exile3-reward-calls.json")


def call_key(key: str) -> tuple[int, int]:
    town, sid = key.split("/")
    return int(town), int(sid)


def reorder(
    data: dict[str, Any],
    section: str,
    original: dict[str, dict[str, list[str]]],
) -> None:
    """Keep existing town and special-id keys, appending new keys numerically."""
    values = data[section]
    original_section = original[section]
    new_towns = sorted(set(values) - set(original_section), key=int)
    ordered = {}
    for town in list(original_section) + new_towns:
        old_sids = original_section.get(town, [])
        new_sids = sorted(set(values[town]) - set(old_sids), key=int)
        ordered[town] = {
            sid: values[town][sid] for sid in old_sids + new_sids
        }
    data[section] = ordered


def reward_action(call: dict[str, Any]) -> dict[str, Any] | None:
    action = call.get("action") or {}
    kind = action.get("kind")
    value = action.get("value")
    if isinstance(value, bool) or not isinstance(value, int):
        return None
    helper_actions = {
        "10a8:1509": "hp",
        "10a8:1fb3": "sp",
        "10a8:1ff2": "xp",
    }
    helper_action = helper_actions.get(call.get("helper"))
    if helper_action is not None:
        return {"action": helper_action, "value": value}
    if kind in ("mage_spell", "priest_spell"):
        return {
            "action": "spell",
            "school": kind.split("_", 1)[0],
            "spell": value,
        }
    if kind == "item":
        return {"action": "give_item", "item": value}
    if kind in ("gold", "food"):
        return {kind: value}
    return None


def apply_rewards(
    data: dict[str, Any], calls: dict[str, Any]
) -> tuple[int, int, int, Counter[str], dict[str, dict[str, list[str]]]]:
    events = data["events"]
    writes = data.setdefault("writes", {})
    reward_calls = data.setdefault("reward_calls", {})
    sections = ("events", "writes", "reward_calls")
    original = {
        section: {
            town: list(sids)
            for town, sids in data.get(section, {}).items()
        }
        for section in sections
    }
    counts: Counter[str] = Counter()
    added = 0
    skipped = 0
    already_applied = 0

    for key in sorted(calls, key=call_key):
        town, sid = key.split("/")
        entry = calls[key]
        entry_calls = entry["calls"] if "calls" in entry else [entry]
        for call in entry_calls:
            reward = reward_action(call)
            if reward is None:
                skipped += 1
                continue
            recorded = reward_calls.get(town, {}).get(sid, [])
            if reward in recorded:
                already_applied += 1
                continue

            if "action" in reward:
                events.setdefault(town, {}).setdefault(sid, []).append(reward)
            else:
                writes.setdefault(town, {}).setdefault(sid, []).append(reward)
            reward_calls.setdefault(town, {}).setdefault(sid, []).append(reward)
            counts[call["action"]["kind"]] += 1
            added += 1

    return added, skipped, already_applied, counts, original


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--json",
        type=Path,
        default=Path("scripts/exile3/town_events.json"),
        help="event JSON path to update with --apply",
    )
    parser.add_argument("--apply", action="store_true")
    return parser.parse_args()


def main() -> None:
    args = parse_args()
    calls = json.loads(INPUT_PATH.read_text(encoding="utf-8"))
    data = json.loads(args.json.read_text(encoding="utf-8"))
    added, skipped, already_applied, counts, original = apply_rewards(data, calls)
    if args.apply and added:
        for section in ("events", "writes", "reward_calls"):
            reorder(data, section, original)
        args.json.write_text(
            json.dumps(data, indent=2) + "\n", encoding="utf-8"
        )
    print(
        f"summary: added={added} skipped={skipped} "
        f"already_applied={already_applied} "
        f"mage_spell={counts['mage_spell']} "
        f"priest_spell={counts['priest_spell']} item={counts['item']} "
        f"gold={counts['gold']} food={counts['food']} "
        f"applied={str(args.apply).lower()}"
    )


if __name__ == "__main__":
    main()
