#!/usr/bin/env python3
"""Add decoded Exile II handler reward calls to extracted town events."""

import argparse
import json
from pathlib import Path
from xml.etree import ElementTree as ET


CALLS_PATH = Path("/tmp/exile2-reward-calls.json")
ITEM_RECORDS_PATH = Path("/tmp/exile2-param2-records.json")
ITEMS_PATH = (
    Path(__file__).resolve().parents[2]
    / "build"
    / "exile2-scenario"
    / "items.xml"
)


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


def load_item_ids(path):
    root = ET.parse(path).getroot()
    ids = {}
    for item in root.findall("item"):
        item_id = int(item.get("id"))
        for tag in ("full-name", "name"):
            name = item.findtext(tag)
            if name:
                ids.setdefault(name, item_id)
    return ids


def decode_item_rewards(records, item_ids):
    actions = {}
    unmatched = []
    for record in records:
        if not record["nested_item_branch"]:
            continue
        full_name, short_name = decode_item_names(record["record_hex"])
        item_id = item_ids.get(full_name)
        if item_id is None:
            item_id = item_ids.get(short_name)
        if item_id is None:
            unmatched.append((record["key"], full_name, short_name))
            continue
        actions[record["key"]] = {"action": "give_item", "item": item_id}
    return actions, unmatched


def apply_item_rewards(data, actions, reward_calls):
    events = data["events"]
    added = 0
    for key, action in sorted(actions.items(), key=lambda pair: call_key(pair[0])):
        town, sid = key.split("/")
        event_actions = events.get(town, {}).get(sid)
        if event_actions is None:
            continue
        if any(event.get("action") == "give_item" for event in event_actions):
            continue
        record = reward_calls.get(town, {}).get(sid, {})
        if record.get("item") == action["item"]:
            continue
        event_actions.insert(0, action)
        if sid in reward_calls.get(town, {}):
            reward_calls[town][sid]["item"] = action["item"]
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
    item_ids = load_item_ids(ITEMS_PATH)
    item_actions, unmatched = decode_item_rewards(item_records, item_ids)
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
        f"give_item_added={item_added} matched={len(item_actions)} "
        f"unmatched={len(unmatched)} applied={str(args.apply).lower()}"
    )
    for key, full_name, short_name in sorted(
        unmatched, key=lambda entry: call_key(entry[0])
    ):
        print(f"unmatched: {key}: {full_name} / {short_name}")


if __name__ == "__main__":
    main()
