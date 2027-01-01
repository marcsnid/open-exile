#!/usr/bin/env python3
"""Add decoded raw-state and terrain special events to the Exile II table.

Most handler state is in the 1138 segment SDF bank (native rows 0..189).
Terrain tiles live in the 1140 segment map buffer at 0x3b78 with a 64-byte
stride, so writes there are converted to terrain guards and change-ter nodes
instead of private SDF cells.
"""

import argparse
import json
from pathlib import Path


def native_sdf(address: str) -> tuple[int, int]:
    """Map a 1138 segment SDF word address to its native row and column."""
    segment, offset_text = address.split(":")
    if segment != "1138":
        raise ValueError(f"not a 1138 state address: {address}")
    offset = int(offset_text, 16)
    if not 0x5C <= offset < 0xF34:
        raise ValueError(f"address is outside the SDF bank: {address}")
    word = (offset - 0x5C) // 2
    return word // 10, word % 10


# Raw 1138 SDF words used by the converted specials.  These keep the
# original row/column so they share state with handler conditions.
STATE_CELLS = {
    "1138:0794": native_sdf("1138:0794"),
    "1138:0274": native_sdf("1138:0274"),
    "1138:0a0c": native_sdf("1138:0a0c"),
    "1138:0e4a": native_sdf("1138:0e4a"),
    "1138:0e4c": native_sdf("1138:0e4c"),
    "1138:0e54": native_sdf("1138:0e54"),
}

FLIPPED = {}

SET_VALUES = {
    ("124", "3"): [("1138:0a0c", 1)],
}

# (town, sid): (gate raw address or None, {require terrain or None}, list of change_ter)
CONDITIONAL_SETS = {}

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

# (town, sid): list of (x, y, a, b) tiles toggled when the event runs.
PORTCULLIS_TOGGLES = {
    ("13", "16"): [(21, 33, 27, 28)],
    ("13", "17"): [(21, 29, 27, 28), (21, 31, 27, 28)],
    ("13", "18"): [(21, 29, 27, 28), (21, 33, 27, 28)],
    ("26", "11"): [(23, 12, 50, 51)],
    ("26", "12"): [(23, 12, 50, 51), (25, 12, 50, 51)],
    ("26", "14"): [(24, 12, 50, 51), (25, 12, 50, 51)],
    ("90", "1"): [(14, 4, 50, 51), (14, 5, 50, 51)],
    ("90", "2"): [(14, 4, 50, 51), (14, 6, 50, 51)],
    ("90", "3"): [(14, 6, 50, 51), (14, 5, 50, 51)],
    ("90", "21"): [(17, 5, 42, 122)],
    ("90", "22"): [(21, 11, 42, 122)],
    ("90", "23"): [(17, 11, 42, 122)],
    ("90", "24"): [(19, 11, 42, 122)],
    ("90", "26"): [(20, 3, 42, 122)],
    ("38", "11"): [(8, 12, 27, 28), (8, 13, 27, 28)],
    ("59", "29"): [(9, 28, 42, 111)],
}

SET_TERRAIN = {
    ("13", "15"): (41, 15, 27),
}

# Guarded one-way terrain changes.  Each rule has a required terrain check
# (optionally negated) and the writes to perform after the action text.
TERRAIN_RULES = {
    ("36", "12"): {
        "require": (1, 28, 27, False),
        "writes": [(1, 28, 28)],
    },
    ("36", "17"): {
        "require": (21, 4, 27, False),
        "writes": [(21, 4, 28)],
    },
    ("59", "14"): {
        "require": (36, 44, 42, False),
        "writes": [(36, 44, 111)],
    },
    ("59", "15"): {
        "require": (38, 44, 42, False),
        "writes": [(38, 44, 111)],
    },
    ("59", "25"): {
        "require": (7, 25, 42, True),
        "writes": [(7, 25, 42)],
        "log": "Click.",
    },
    ("59", "26"): {
        "require": (7, 25, 42, False),
        "writes": [(7, 25, 111)],
        "log": "Click.",
    },
    ("59", "27"): {
        "require": (1, 23, 42, True),
        "writes": [(1, 23, 42)],
        "log": "Click.",
    },
    ("59", "28"): {
        "require": (1, 23, 42, False),
        "writes": [(1, 23, 111)],
        "log": "Click.",
    },
    ("111", "5"): {
        "require": None,
        "writes": [(8, 19, 77)],
        "log": "Click.",
    },
    ("111", "6"): {
        "require": (11, 7, 77, True),
        "writes": [(11, 7, 77)],
        "log": "Click.",
    },
    ("111", "7"): {
        "require": None,
        "writes": [(11, 7, 19)],
    },
    ("111", "20"): {
        "require": (21, 18, 25, False),
        "writes": [(21, 18, 22)],
    },
    ("92", "6"): {
        "gate": "1138:0794",
        "require": (12, 14, 25, False),
        "writes": [(12, 14, 22)],
    },
}

# Events whose behaviour depends on the previous pedestal/lever chosen.
# (town, sid): terrain target and state cell written with the sid value.
PEDESTAL_RULES = {
    ("90", "21"): {"toggle": (17, 5, 42, 122)},
    ("90", "22"): {"toggle": (21, 11, 42, 122)},
    ("90", "23"): {"toggle": (17, 11, 42, 122)},
    ("90", "24"): {"toggle": (19, 11, 42, 122)},
    ("90", "26"): {"toggle": (20, 3, 42, 122)},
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


def replace_terrain_branch(actions, toggles):
    """Apply terrain branch actions in addition to existing event text."""
    for x, y, a, b in toggles:
        action = {
            "action": "branch",
            "condition": {"ter_equals": {"x": x, "y": y, "ter": a}},
            "then": [{"action": "change_ter", "x": x, "y": y, "ter": b}],
            "else": [{"action": "change_ter", "x": x, "y": y, "ter": a}],
        }
        if action not in actions:
            actions.append(action)


def apply(data):
    events = data.setdefault("events", {})
    conditions = data.setdefault("conditions", {})
    writes = data.setdefault("writes", {})
    added = 0

    for town_events in events.values():
        for sid, action_list in town_events.items():
            unique = []
            for action in action_list:
                if action not in unique:
                    unique.append(action)
            if len(unique) != len(action_list):
                town_events[sid] = unique
                added += 1

    # Terrain cells are not persistent SDF state.
    state_map = data.setdefault("state_byte_map", {})
    for key in list(state_map):
        if key.startswith("1140:"):
            offset = int(key.split(":", 1)[1], 16)
            if 0x3B78 <= offset < 0x4B78:
                del state_map[key]
                added += 1

    # Old events created from terrain-address state cells need their stale
    # SDF actions and writes removed before the terrain form is applied.
    for town, sid in [
        ("26", "11"),
        ("26", "12"),
        ("26", "14"),
        ("90", "1"),
        ("90", "2"),
        ("90", "3"),
    ]:
        actions = events.get(town, {}).get(sid, [])
        stale = [
            action for action in actions
            if action.get("action") == "flip_sdf" and action.get("row") == 347
        ]
        for action in stale:
            actions.remove(action)
            added += 1
    for town, sid, row, col in [
        ("26", "8", 347, 8),
        ("26", "8", 347, 9),
        ("26", "8", 347, 10),
        ("26", "8", 347, 11),
        ("39", "14", 347, 6),
        ("111", "20", 347, 12),
    ]:
        write = {"set_sdf": {"row": row, "col": col, "value": None}}
        target = writes.get(town, {}).get(sid, [])
        for entry in list(target):
            fields = entry.get("set_sdf")
            if fields and fields["row"] == row and fields["col"] == col:
                target.remove(entry)
                added += 1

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
        replace_terrain_branch(actions, toggles)

    for (town, sid), (x, y, ter) in SET_TERRAIN.items():
        actions = ensure_event(events, town, sid)
        action = {"action": "change_ter", "x": x, "y": y, "ter": ter}
        if action not in actions:
            actions.append(action)
            added += 1

    for (town, sid), rule in TERRAIN_RULES.items():
        actions = ensure_event(events, town, sid)
        require = rule.get("require")
        if require is not None:
            x, y, ter, negate = require
            cond = {"ter_equals": {"x": x, "y": y, "ter": ter}}
            if negate:
                cond["ter_equals"]["not"] = True
            conds = conditions.setdefault(town, {})
            if "gate" in rule:
                row, col = STATE_CELLS[rule["gate"]]
                add_state_map(data, rule["gate"])
                conds[sid] = {
                    "and": [
                        {"sdf_cmp": {"row": row, "col": col, "op": ">", "value": 0}},
                        cond,
                    ]
                }
            else:
                conds[sid] = cond
        elif town in conditions:
            conditions[town].pop(sid, None)
        if rule.get("log"):
            log = {"action": "log_message", "text": rule["log"]}
            if log not in actions:
                actions.append(log)
                added += 1
        # Keep non-change-ter writes? None are used for these terrain events.
        target = writes.setdefault(town, {}).setdefault(sid, [])
        for x, y, ter in rule["writes"]:
            write = {"change_ter": {"x": x, "y": y, "ter": ter}}
            if write not in target:
                target.append(write)
                added += 1

    for (town, sid), rule in PEDESTAL_RULES.items():
        actions = ensure_event(events, town, sid)
        x, y, a, b = rule["toggle"]
        actions[:] = [{
            "action": "branch",
            "condition": {"ter_equals": {"x": x, "y": y, "ter": a}},
            "then": [{"action": "change_ter", "x": x, "y": y, "ter": b}],
            "else": [{"action": "change_ter", "x": x, "y": y, "ter": a}],
        }]
        row, col = 90, 0
        conds = conditions.setdefault(town, {})
        conds[sid] = {"sdf_eq": {"row": row, "col": col, "value": int(sid), "not": True}}
        target = writes.setdefault(town, {}).setdefault(sid, [])
        write = {"set_sdf": {"row": row, "col": col, "value": int(sid)}}
        if write not in target:
            target.append(write)
            added += 1

    # 1138:0e54 is read by town 111 sid 21.
    data.setdefault("state_byte_map", {})["1138:0e54"] = {
        "row": STATE_CELLS["1138:0e54"][0],
        "col": STATE_CELLS["1138:0e54"][1],
        "width": 1,
        "writer": "converted special state",
    }

    # Town 111 sid 21 selects one of two messages and closes the door.
    actions = ensure_event(events, "111", "21")
    actions[:] = [{
        "action": "branch",
        "condition": {"ter_equals": {"x": 21, "y": 18, "ter": 25}},
        "then": [{
            "action": "branch",
            "condition": {"sdf_eq": {
                "row": STATE_CELLS["1138:0e54"][0],
                "col": STATE_CELLS["1138:0e54"][1],
                "value": 0,
            }},
            "then": [{"action": "message", "string_id": 1797}],
            "else": [
                {"action": "message", "string_id": 1798},
                {"action": "change_ter", "x": 21, "y": 18, "ter": 22},
            ],
        }],
        "else": [],
    }]
    conditions.get("111", {}).pop("21", None)
    writes.get("111", {}).pop("21", None)

    # Town 38 sid 11 shows the lever dialog before toggling its portcullis.
    actions = ensure_event(events, "38", "11")
    actions[:] = [
        {"action": "show", "node": 277},
        {
            "action": "branch",
            "condition": {"dialog_result": {"op": "!=", "value": 1}},
            "then": [
                {"action": "message", "string_id": 1318},
                {
                    "action": "branch",
                    "condition": {"ter_equals": {"x": 8, "y": 12, "ter": 27}},
                    "then": [
                        {"action": "change_ter", "x": 8, "y": 12, "ter": 28},
                        {"action": "change_ter", "x": 8, "y": 13, "ter": 28},
                    ],
                    "else": [
                        {"action": "change_ter", "x": 8, "y": 12, "ter": 27},
                        {"action": "change_ter", "x": 8, "y": 13, "ter": 27},
                    ],
                },
            ],
            "else": [],
        },
    ]
    writes.get("38", {}).pop("11", None)
    conditions.get("38", {}).pop("11", None)

    # Town 39 sid 15 swaps the two terrain tiles only after confirming.
    actions = ensure_event(events, "39", "15")
    actions[:] = [
        {"action": "show", "node": 277},
        {
            "action": "branch",
            "condition": {
                "and": [
                    {"dialog_result": {"op": "==", "value": 2}},
                    {"ter_equals": {"x": 34, "y": 24, "ter": 19}},
                ]
            },
            "then": [
                {"action": "message", "string_id": 1330},
                {"action": "change_ter", "x": 34, "y": 24, "ter": 76},
                {"action": "change_ter", "x": 35, "y": 23, "ter": 19},
            ],
            "else": [
                {"action": "message", "string_id": 1330},
                {"action": "change_ter", "x": 34, "y": 24, "ter": 19},
                {"action": "change_ter", "x": 35, "y": 23, "ter": 76},
            ],
        },
    ]
    writes.get("39", {}).pop("15", None)
    conditions.get("39", {}).pop("15", None)

    return added


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--json", type=Path, default=Path("scripts/exile2/town_events.json")
    )
    parser.add_argument("--apply", action="store_true")
    args = parser.parse_args()
    data = json.loads(args.json.read_text(encoding="utf-8"))
    original = json.dumps(data, sort_keys=True)
    added = apply(data)
    changed = json.dumps(data, sort_keys=True) != original
    if args.apply and changed:
        args.json.write_text(json.dumps(data, indent=2) + "\n", encoding="utf-8")
    print(
        f"summary: added={added} changed={str(changed).lower()} "
        f"applied={str(args.apply).lower()}"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
