#!/usr/bin/env python3
"""Add decoded Exile II handler reward calls to extracted town events."""

import argparse
import json
from pathlib import Path


CALLS_PATH = Path("/tmp/exile2-reward-calls.json")
ITEM_RECORDS_PATH = Path("/tmp/exile2-param2-records.json")

# Audited direct writes omitted by handler extraction. Town 63 case 1 adds
# 100 gold at 1138:0004 (/tmp/exile2-handler-63.c.txt:17-22).
DIRECT_GOLD_REWARDS = {
    "63/1": {"gold": 100},
}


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


def decode_item_names(record_hex):
    if record_hex.startswith("0x"):
        record_hex = record_hex[2:]
    block = bytes.fromhex(record_hex)
    names = []
    for field in block.split(b"\0"):
        if (
            field
            and all(32 <= byte < 127 for byte in field)
            and any(chr(byte).isalpha() for byte in field)
        ):
            names.append(field.decode("ascii"))
    if len(names) < 2:
        raise ValueError("item block does not contain full and short names")
    # Header fields can contain printable bytes; the two name fields are last.
    return names[-2], names[-1]


def decode_item_rewards(records):
    actions = {}
    for record in records:
        if not record["nested_item_branch"]:
            continue
        full_name, _ = decode_item_names(record["record_hex"])
        actions[record["key"]] = {"action": "give_item", "name": full_name}
    return actions


def apply_item_rewards(data, actions, reward_calls):
    events = data["events"]
    added = 0
    for key, action in sorted(actions.items(), key=lambda pair: call_key(pair[0])):
        town, sid = key.split("/")
        event_actions = events.get(town, {}).get(sid)
        if event_actions is None:
            continue
        give_item_index = next(
            (
                i
                for i, event in enumerate(event_actions)
                if event.get("action") == "give_item"
            ),
            None,
        )
        record = reward_calls.get(town, {}).get(sid, {})
        if (
            give_item_index is not None
            and event_actions[give_item_index] == action
            and record.get("name") == action["name"]
            and "item" not in record
        ):
            continue
        if give_item_index is None:
            event_actions.insert(0, action)
        else:
            event_actions[give_item_index] = action
        if sid in reward_calls.get(town, {}):
            record.pop("item", None)
            record["name"] = action["name"]
        added += 1
    return added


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

    for key, delta in sorted(
        DIRECT_GOLD_REWARDS.items(), key=lambda pair: call_key(pair[0])
    ):
        town, sid = key.split("/")
        if sid in reward_calls.get(town, {}):
            continue
        events.setdefault(town, {}).setdefault(sid, [])
        writes.setdefault(town, {}).setdefault(sid, []).append(delta)
        reward_calls.setdefault(town, {})[sid] = dict(delta)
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
    item_records = json.loads(ITEM_RECORDS_PATH.read_text(encoding="utf-8"))
    item_actions = decode_item_rewards(item_records)
    data = json.loads(args.json.read_text(encoding="utf-8"))
    reward_added, skipped, original, reward_calls = apply_rewards(data, calls)
    item_added = apply_item_rewards(data, item_actions, reward_calls)
    added = reward_added + item_added
    if args.apply and added:
        data["reward_calls"] = reward_calls
        for section in ("events", "writes", "reward_calls"):
            reorder(data, section, original[section])
        args.json.write_text(
            json.dumps(data, indent=2) + "\n", encoding="utf-8"
        )
    print(
        f"summary: added={added} skipped={skipped} "
        f"give_item_added={item_added} applied={str(args.apply).lower()}"
    )


if __name__ == "__main__":
    main()
