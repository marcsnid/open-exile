#!/usr/bin/env python3
"""Add decoded raw-state special events to the Exile II event table.

These handlers only toggle or set persistent state bytes (the 0x1140
segment globals and 0x1138 event words).  Each byte gets a dedicated SDF
cell in the free rows 347..349 so the engine can store the same boolean or
small counter value.
"""

import argparse
import json
from pathlib import Path

# Raw state address -> dedicated SDF cell.
STATE_CELLS = {
    "1140:4144": (347, 0),
    "1140:4184": (347, 1),
    "1140:41c4": (347, 2),
    "1140:3efc": (347, 3),
    "1140:3efd": (347, 4),
    "1140:3efe": (347, 5),
    "1140:4301": (347, 6),
    "1138:0794": (347, 7),
    "1138:0274": (347, 8),
    "1140:4655": (347, 9),
    "1140:4657": (347, 10),
    "1140:4598": (347, 11),
    "1140:40ca": (347, 12),
    "1138:0a0c": (347, 13),
    "1138:0e4a": (347, 14),
    "1138:0e4c": (347, 15),
}

# (town, sid): list of operations.  "flip" toggles a state cell between two
# values; the cell starts at zero.  "set" writes a fixed value.
FLIPPED = {
    ("26", "11"): ["1140:4144"],
    ("26", "12"): ["1140:4144", "1140:41c4"],
    ("26", "14"): ["1140:4184", "1140:41c4"],
    ("90", "1"): ["1140:3efc", "1140:3efd"],
    ("90", "2"): ["1140:3efc", "1140:3efe"],
    ("90", "3"): ["1140:3efe", "1140:3efd"],
}

SET_VALUES = {
    ("124", "3"): [("1138:0a0c", 1)],
    ("39", "14"): [("1140:4301", 0xA7)],
    ("26", "8"): [
        ("1138:0274", 0x14),
        ("1140:4655", 0xBB),
        ("1140:4657", 0xBB),
        ("1140:4598", 0xBB),
    ],
}

# 92/6: when 1138:0794 is positive and 1140:3e86 is 25, set 1140:3e86 to 22.
CONDITIONAL_SETS = {
    ("111", "20"): {
        "state": "1140:40ca",
        "state_row": 347,
        "state_col": 12,
        "expected": 0x19,
        "value": 0x16,
    },
    ("92", "6"): {
        "gate": "1138:0794",
        "state": "1140:3e86",
        "state_row": 344,
        "state_col": 23,
        "expected": 0x19,
        "value": 0x16,
    }
}


# A state switch selecting one of two messages; the second message also
# changes the terrain under the special.
CONDITIONAL_MESSAGES = {
    ("59", "11"): {
        "state": "1138:0e4a",
        "zero_message": 1817,
        "nonzero_message": 1818,
        "ter": 0x2D,
    },
    ("59", "12"): {
        "state": "1138:0e4c",
        "zero_message": 1819,
        "nonzero_message": 1820,
        "ter": 0x2D,
    },
}

# Toggling portcullis/wall specials.  Each entry is a list of
# (x, y, closed, opened) tiles flipped by that special.
PORTCULLIS_TOGGLES = {
    ("13", "16"): [(21, 33, 27, 28)],
    ("13", "17"): [(21, 29, 27, 28), (21, 31, 27, 28)],
    ("13", "18"): [(21, 29, 27, 28), (21, 33, 27, 28)],
}

SET_TERRAIN = {
    ("13", "15"): (41, 15, 27),
}


def ensure_event(events, town, sid):
    return events.setdefault(town, {}).setdefault(sid, [])


def add_state_map(data, key):
    row, col = STATE_CELLS[key]
    data.setdefault("state_byte_map", {})[key] = {
        "row": row,
        "col": col,
        "width": 1,
        "writer": "converted special state",
    }


def apply(data):
    events = data.setdefault("events", {})
    conditions = data.setdefault("conditions", {})
    writes = data.setdefault("writes", {})
    added = 0

    for (town, sid), keys in FLIPPED.items():
        actions = ensure_event(events, town, sid)
        for key in keys:
            row, col = STATE_CELLS[key]
            action = {"action": "flip_sdf", "row": row, "col": col}
            if action not in actions:
                actions.append(action)
                added += 1
            add_state_map(data, key)

    for (town, sid), entries in SET_VALUES.items():
        ensure_event(events, town, sid)
        target = writes.setdefault(town, {}).setdefault(sid, [])
        for key, value in entries:
            row, col = STATE_CELLS[key]
            write = {"set_sdf": {"row": row, "col": col, "value": value}}
            if write not in target:
                target.append(write)
                added += 1
            add_state_map(data, key)

    for (town, sid), rule in CONDITIONAL_SETS.items():
        ensure_event(events, town, sid)
        state_condition = {
            "sdf_eq": {
                "row": rule["state_row"],
                "col": rule["state_col"],
                "value": rule["expected"],
            }
        }
        if "gate" in rule:
            gate_row, gate_col = STATE_CELLS[rule["gate"]]
            condition = {
                "and": [
                    {
                        "sdf_cmp": {
                            "row": gate_row,
                            "col": gate_col,
                            "op": ">",
                            "value": 0,
                        }
                    },
                    state_condition,
                ]
            }
            add_state_map(data, rule["gate"])
        else:
            condition = state_condition
        conditions.setdefault(town, {})[sid] = condition
        if rule["state"] in STATE_CELLS:
            add_state_map(data, rule["state"])
        target = writes.setdefault(town, {}).setdefault(sid, [])
        write = {
            "set_sdf": {
                "row": rule["state_row"],
                "col": rule["state_col"],
                "value": rule["value"],
            }
        }
        if write not in target:
            target.append(write)
            added += 1

    for (town, sid), rule in CONDITIONAL_MESSAGES.items():
        row, col = STATE_CELLS[rule["state"]]
        add_state_map(data, rule["state"])
        actions = ensure_event(events, town, sid)
        actions[:] = [
            {
                "action": "branch",
                "condition": {"sdf_eq": {"row": row, "col": col, "value": 0}},
                "then": [{"action": "message", "string_id": rule["zero_message"]}],
                "else": [
                    {"action": "message", "string_id": rule["nonzero_message"]},
                    {"action": "change_ter_here", "ter": rule["ter"]},
                ],
            }
        ]
        added += 1

    for (town, sid), toggles in PORTCULLIS_TOGGLES.items():
        actions = ensure_event(events, town, sid)
        for x, y, closed, opened in toggles:
            action = {
                "action": "branch",
                "condition": {
                    "ter_equals": {"x": x, "y": y, "ter": closed}
                },
                "then": [{"action": "change_ter", "x": x, "y": y, "ter": opened}],
                "else": [{"action": "change_ter", "x": x, "y": y, "ter": closed}],
            }
            if action not in actions:
                actions.append(action)
                added += 1

    for (town, sid), (x, y, ter) in SET_TERRAIN.items():
        actions = ensure_event(events, town, sid)
        action = {"action": "change_ter", "x": x, "y": y, "ter": ter}
        if action not in actions:
            actions.append(action)
            added += 1

    return added


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--json", type=Path, default=Path("scripts/exile2/town_events.json")
    )
    parser.add_argument("--apply", action="store_true")
    args = parser.parse_args()
    data = json.loads(args.json.read_text(encoding="utf-8"))
    added = apply(data)
    if args.apply and added:
        args.json.write_text(json.dumps(data, indent=2) + "\n", encoding="utf-8")
    print(f"summary: added={added} applied={str(args.apply).lower()}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
