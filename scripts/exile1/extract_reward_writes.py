#!/usr/bin/env python3
"""Add Exile I reward-helper gold and food writes to extracted events."""
import argparse
import json
from pathlib import Path

CALLS_PATH = Path("/tmp/exile1-reward-calls.json")


def extract_deltas(calls):
    deltas = {}
    for key, call in calls.items():
        code = call.get("reward_code")
        if code is None:
            continue
        if 200 <= code <= 299:
            kind, delta = "gold", code - 200
        elif 100 <= code <= 199:
            kind, delta = "food", code - 100
        else:
            continue
        if delta == 0:
            continue
        town, sid = key.split("/")
        deltas.setdefault(town, {})[sid] = {kind: delta}
    return deltas


def reconcile_kind(entries, kind, old_delta, new_delta, direct_delta):
    matches = [index for index, entry in enumerate(entries)
               if isinstance(entry, dict) and kind in entry]
    if matches:
        direct = sum(entries[index][kind] for index in matches) - old_delta
    else:
        # Custom handlers can lack a direct write; use the research caller amount.
        direct = direct_delta
    total = direct + new_delta
    if matches:
        entries[matches[0]][kind] = total
        for index in reversed(matches[1:]):
            del entries[index]
    elif new_delta or direct_delta:
        entries.append({kind: total})


def apply_deltas(data, deltas, calls):
    previous = data.get("reward_writes", {})
    writes = data.setdefault("writes", {})
    keys = [(town, sid) for town, town_deltas in previous.items()
            for sid in town_deltas]
    known = set(keys)
    keys.extend((town, sid) for town, town_deltas in deltas.items()
                for sid in town_deltas if (town, sid) not in known)
    for town, sid in keys:
        old = previous.get(town, {}).get(sid, {})
        new = deltas.get(town, {}).get(sid, {})
        entries = writes.setdefault(town, {}).setdefault(sid, [])
        for kind in ("gold", "food"):
            old_delta = old.get(kind, 0)
            new_delta = new.get(kind, 0)
            if old_delta or new_delta:
                call = calls.get(f"{town}/{sid}", {})
                direct_delta = call.get(f"caller_{kind}_delta", 0)
                reconcile_kind(entries, kind, old_delta, new_delta, direct_delta)
    data["reward_writes"] = deltas


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--json", type=Path,
                        default=Path("scripts/exile1/town_events.json"))
    parser.add_argument("--apply", action="store_true")
    args = parser.parse_args()
    calls = json.loads(CALLS_PATH.read_text(encoding="utf-8"))
    deltas = extract_deltas(calls)
    if args.apply:
        data = json.loads(args.json.read_text(encoding="utf-8"))
        apply_deltas(data, deltas, calls)
        args.json.write_text(json.dumps(data, indent=2) + "\n", encoding="utf-8")
    gold = sum("gold" in reward for town in deltas.values()
               for reward in town.values())
    food = sum("food" in reward for town in deltas.values()
               for reward in town.values())
    events = sum(len(town) for town in deltas.values())
    print(f"summary: gold_deltas={gold} food_deltas={food} events={events} "
          f"applied={str(args.apply).lower()}")


if __name__ == "__main__":
    main()
