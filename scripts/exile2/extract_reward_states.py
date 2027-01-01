#!/usr/bin/env python3
"""Guard Exile II reward events with their original one-shot state word.

FUN_1010_0efa only runs the reward dialog when the state word is zero, aborts
when the player leaves the dialog (result 1), and writes 0x14 to the state
word after a successful take. The reward extractor records the state address
but the converter has no generic way to know the guard and the success branch,
so this pass rewrites those events around the native SDF cell.
"""
import argparse
import json
from pathlib import Path


def native_cell(offset: int) -> tuple[int, int]:
    if not 0x5C <= offset < 0xF34:
        raise ValueError(f"offset 0x{offset:x} is outside the SDF bank")
    word = (offset - 0x5C) // 2
    return word // 10, word % 10


def convert_write(write: dict) -> dict | None:
    if set(write) == {"gold"}:
        amount = write["gold"]
        return {"action": "gold", "amount": amount}
    if set(write) == {"food"}:
        amount = write["food"]
        return {"action": "food", "amount": amount}
    if set(write) == {"set_sdf"}:
        fields = write["set_sdf"]
        return {
            "action": "set_sdf",
            "row": fields["row"],
            "col": fields["col"],
            "value": fields["value"],
        }
    return None


def apply(data, calls):
    events = data["events"]
    conditions = data.setdefault("conditions", {})
    writes = data.setdefault("writes", {})
    reward_calls = data.get("reward_calls", {})
    changed = 0

    for town, sids in sorted(reward_calls.items(), key=lambda item: int(item[0])):
        for sid in sorted(sids, key=int):
            key = f"{town}/{sid}"
            call = calls.get(key)
            if call is None or not call.get("state_address"):
                continue
            offset = int(call["state_address"], 0)
            row, col = native_cell(offset)
            actions = events.get(town, {}).get(sid)
            if not actions:
                continue
            guard = {"sdf_eq": {"row": row, "col": col, "value": 0}}
            if conditions.get(town, {}).get(sid) == guard and any(
                action.get("action") == "branch"
                for action in actions
            ):
                continue

            pre, give, show = [], [], None
            for action in actions:
                kind = action.get("action")
                if kind == "show" and show is None:
                    show = action
                elif kind == "give_item":
                    give.append(action)
                elif kind == "branch":
                    pre.append(action)
                else:
                    pre.append(action)
            if show is None:
                continue

            take = list(give)
            for write in writes.get(town, {}).get(sid, []):
                converted = convert_write(write)
                if converted is not None:
                    take.append(converted)
            take.append({
                "action": "set_sdf",
                "row": row,
                "col": col,
                "value": 20,
            })
            new_actions = pre + [show, {
                "action": "branch",
                "condition": {"dialog_result": {"op": "!=", "value": 1}},
                "then": take,
                "else": [],
            }]
            events.setdefault(town, {})[sid] = new_actions
            conditions.setdefault(town, {})[sid] = guard
            if town in writes and sid in writes[town]:
                del writes[town][sid]
                if not writes[town]:
                    del writes[town]
            changed += 1

    return changed


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--calls", type=Path, default=Path("/tmp/exile2-reward-calls.json")
    )
    parser.add_argument(
        "--json", type=Path, default=Path("scripts/exile2/town_events.json")
    )
    parser.add_argument("--apply", action="store_true")
    args = parser.parse_args()
    calls = json.loads(args.calls.read_text(encoding="utf-8"))
    data = json.loads(args.json.read_text(encoding="utf-8"))
    original = json.dumps(data, sort_keys=True)
    changed = apply(data, calls)
    dirty = json.dumps(data, sort_keys=True) != original
    if args.apply and dirty:
        args.json.write_text(json.dumps(data, indent=2) + "\n", encoding="utf-8")
    print(
        f"summary: changed={changed} dirty={str(dirty).lower()} "
        f"applied={str(args.apply).lower()}"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
