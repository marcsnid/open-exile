#!/usr/bin/env python3
"""Add decoded Exile III handler reward calls to extracted town events."""

from __future__ import annotations

import argparse
from collections import Counter
import json
from pathlib import Path
from typing import Any


INPUT_PATH = Path("/tmp/exile3-reward-calls.json")

# Audited rewards omitted by handler extraction. Town 90 event 1 is the direct
# write at decompilation 163096-163101 (lRam11500004 += 100). Town 35 events
# 4-6 share event 7's target, and town 21 event 14 shares event 15's target.
# Town 91 events 14-17 share event 17's target and messages; its loop uses raw
# priest ids 130..134, 138..142, 146..150, and 154..158. Raw id R maps to R-100.
AUDITED_REWARDS: dict[str, list[dict[str, Any]]] = {
    "90/1": [{"gold": 100}],
    "35/4": [{"action": "xp", "value": 5}],
    "35/5": [{"action": "xp", "value": 5}],
    "35/6": [{"action": "xp", "value": 5}],
    "21/14": [{"action": "local_message", "slot": 10}],
    "91/14": [
        {"action": "local_message", "slot": 12},
        {"action": "local_message", "slot": 13},
        {"action": "local_message", "slot": 14},
        {"action": "spell", "school": "priest", "spell": 30},
        {"action": "spell", "school": "priest", "spell": 31},
        {"action": "spell", "school": "priest", "spell": 32},
        {"action": "spell", "school": "priest", "spell": 33},
        {"action": "spell", "school": "priest", "spell": 34},
    ],
    "91/15": [
        {"action": "local_message", "slot": 12},
        {"action": "local_message", "slot": 13},
        {"action": "local_message", "slot": 14},
        {"action": "spell", "school": "priest", "spell": 38},
        {"action": "spell", "school": "priest", "spell": 39},
        {"action": "spell", "school": "priest", "spell": 40},
        {"action": "spell", "school": "priest", "spell": 41},
        {"action": "spell", "school": "priest", "spell": 42},
    ],
    "91/16": [
        {"action": "local_message", "slot": 12},
        {"action": "local_message", "slot": 13},
        {"action": "local_message", "slot": 14},
        {"action": "spell", "school": "priest", "spell": 46},
        {"action": "spell", "school": "priest", "spell": 47},
        {"action": "spell", "school": "priest", "spell": 48},
        {"action": "spell", "school": "priest", "spell": 49},
        {"action": "spell", "school": "priest", "spell": 50},
    ],
    "91/17": [
        {"action": "spell", "school": "priest", "spell": 54},
        {"action": "spell", "school": "priest", "spell": 55},
        {"action": "spell", "school": "priest", "spell": 56},
        {"action": "spell", "school": "priest", "spell": 57},
        {"action": "spell", "school": "priest", "spell": 58},
    ],
    # Direct 10d8:00ec calls whose item selectors were not in the reward dump.
    # Instruction citations: towns 24/2 and 49/5-6 at 1070:1e74 / 1070:1485,
    # town 153/7 at 1080:2dae.
    "24/2": [{"action": "give_item", "item": 330}],
    "49/5": [{"action": "give_item", "item": 306}],
    "49/6": [{"action": "give_item", "item": 348}],
    "153/7": [{"action": "give_item", "item": 162}],
}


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


def record_reward(
    data: dict[str, Any],
    reward_calls: dict[str, Any],
    town: str,
    sid: str,
    reward: dict[str, Any],
) -> bool:
    """Record a reward unless an equal action is already recorded."""
    recorded = reward_calls.get(town, {}).get(sid, [])
    if reward in recorded:
        return False
    if "action" in reward:
        section = data.setdefault("events", {})
    else:
        section = data.setdefault("writes", {})
    section.setdefault(town, {}).setdefault(sid, []).append(reward)
    reward_calls.setdefault(town, {}).setdefault(sid, []).append(reward)
    return True


def apply_rewards(
    data: dict[str, Any], calls: dict[str, Any]
) -> tuple[int, int, int, Counter[str], dict[str, dict[str, list[str]]]]:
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
            if not record_reward(data, reward_calls, town, sid, reward):
                already_applied += 1
                continue
            counts[call["action"]["kind"]] += 1
            added += 1

    for key in sorted(AUDITED_REWARDS, key=call_key):
        town, sid = key.split("/")
        for reward in AUDITED_REWARDS[key]:
            if not record_reward(data, reward_calls, town, sid, reward):
                already_applied += 1
                continue
            if reward.get("action") == "spell":
                counts[f'{reward["school"]}_spell'] += 1
            elif "gold" in reward:
                counts["gold"] += 1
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
