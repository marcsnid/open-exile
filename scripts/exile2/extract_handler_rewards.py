#!/usr/bin/env python3
"""Add decoded Exile II handler reward calls to extracted town events."""

import argparse
import json
from pathlib import Path


CALLS_PATH = Path("/tmp/exile2-reward-calls.json")


def call_key(key):
    town, sid = key.split("/")
    return int(town), int(sid)


def reorder(data, section, original):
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


def apply_rewards(data, calls):
    events = data["events"]
    writes = data.setdefault("writes", {})
    reward_calls = data.get("reward_calls", {})
    original = {
        section: {
            town: list(sids)
            for town, sids in data.get(section, {}).items()
        }
        for section in ("events", "writes", "reward_calls")
    }
    added = 0
    skipped = 0

    for key in sorted(calls, key=call_key):
        town, sid = key.split("/")
        if (
            sid in reward_calls.get(town, {})
            or sid in events.get(town, {})
            or sid in writes.get(town, {})
        ):
            skipped += 1
            continue

        call = calls[key]
        actions = call["proposed_actions"]
        show = next(
            action for action in actions if action.get("action") == "show"
        )
        deltas = [
            {kind: action[kind]}
            for action in actions
            for kind in ("gold", "food")
            if kind in action
        ]
        events.setdefault(town, {})[sid] = [
            {"action": "show", "node": show["node"]}
        ]
        if deltas:
            writes.setdefault(town, {})[sid] = deltas

        record = {"node": show["node"]}
        for delta in deltas:
            record.update(delta)
        record["dialog"] = call["string_id"]
        reward_calls.setdefault(town, {})[sid] = record
        added += 1

    return added, skipped, original, reward_calls


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--json", type=Path, default=Path("scripts/exile2/town_events.json")
    )
    parser.add_argument("--apply", action="store_true")
    args = parser.parse_args()
    calls = json.loads(CALLS_PATH.read_text(encoding="utf-8"))
    data = json.loads(args.json.read_text(encoding="utf-8"))
    added, skipped, original, reward_calls = apply_rewards(data, calls)
    if args.apply and added:
        data["reward_calls"] = reward_calls
        for section in ("events", "writes", "reward_calls"):
            reorder(data, section, original[section])
        args.json.write_text(
            json.dumps(data, indent=2) + "\n", encoding="utf-8"
        )
    print(
        f"summary: added={added} skipped={skipped} "
        f"applied={str(args.apply).lower()}"
    )


if __name__ == "__main__":
    main()
