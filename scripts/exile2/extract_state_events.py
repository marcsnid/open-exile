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


    # --- Remaining decoded handler cases (2027-01-01 pass) ---
    # These rules are hardcoded in the original EXE handlers or recover helper
    # side effects that the generic extractors could not infer.

    def set_event(town, sid, actions):
        events.setdefault(str(town), {})[str(sid)] = actions

    def drop_condition(town, sid):
        conditions.get(str(town), {}).pop(str(sid), None)

    def drop_writes(town, sid):
        writes.get(str(town), {}).pop(str(sid), None)

    # Town 6 sid 4: a one-shot trap that inflicts dumbfound and disease on
    # every PC while SDF(6,4) is unset and SDF(6,5) is positive.
    set_event(6, 4, [
        {"action": "status", "status": 9, "strength": 7, "harm": True},
        {"action": "status", "status": 7, "strength": 8, "harm": True},
    ])
    conditions.setdefault("6", {})["4"] = {
        "all": [
            {"sdf_eq": {"row": 6, "col": 4, "value": 0}},
            {"sdf_cmp": {"row": 6, "col": 5, "op": ">", "value": 0}},
        ]
    }
    writes.setdefault("6", {})["4"] = [
        {"set_sdf": {"row": 6, "col": 4, "value": 20}}
    ]

    # Town 9 sid 17: message slot is SDF(106,7) + 0x38 under message bank 2007.
    # Lower the dynamic slot as a chain over the populated message slots.
    chain = []
    for value in range(0, 41):
        branch_actions = [{"action": "message", "string_id": 1656 + value}]
        node = {
            "action": "branch",
            "condition": {"sdf_eq": {"row": 106, "col": 7, "value": value}},
            "then": branch_actions,
            "else": chain,
        }
        chain = [node]
    set_event(9, 17, chain)

    # Town 16 default branch: all unlisted special ids share the floor-rune
    # behavior. The event word 21 gate and dialog result select damage and
    # whether the rune is permanently disarmed.
    default_16 = [1, 2, 3, 4, 5, 7, 10, 11, 13, 15] + list(range(30, 43))
    rune_actions = [
        {
            "action": "branch",
            "condition": {"event_word": {"index": 21, "op": "==", "value": 0}},
            "then": [
                {"action": "message", "string_id": 2201},
                {"action": "damage", "amount": 100, "type": 4},
            ],
            "else": [
                {"action": "show", "node": 166},
                {
                    "action": "branch",
                    "condition": {"dialog_result": {"op": "==", "value": 3}},
                    "then": [
                        {"action": "message", "string_id": 2201},
                        {"action": "damage", "amount": 100, "type": 4},
                    ],
                    "else": [
                        {
                            "action": "branch",
                            "condition": {"dialog_result": {"op": "==", "value": 2}},
                            "then": [
                                {"action": "message", "string_id": 2202},
                                {"action": "damage", "amount": 10, "type": 4},
                                {"action": "clear_special"},
                            ],
                            "else": [],
                        }
                    ],
                },
            ],
        }
    ]
    for sid in default_16:
        set_event(16, sid, rune_actions)
        drop_condition(16, sid)

    # Town 16 sid 6: set the state flag after the message.
    set_event(16, 6, [
        {"action": "message", "string_id": 2206},
        {"action": "set_sdf", "row": 16, "col": 6, "value": 1},
    ])

    # Town 16 sid 8: the glowing portal goes to the Tower of Magi (town 3).
    set_event(16, 8, [
        {"action": "show", "node": 35},
        {
            "action": "branch",
            "condition": {"dialog_result": {"op": "==", "value": 2}},
            "then": [
                {"action": "set_sector", "sector_x": 6, "sector_y": 5, "x": 36, "y": 43},
                {"action": "force_town", "town": 3, "x": 36, "y": 35},
            ],
            "else": [],
        },
    ])

    # Town 16 sid 14: lever dialog then message and portcullis terrain toggle.
    set_event(16, 14, [
        {"action": "show", "node": 277},
        {
            "action": "branch",
            "condition": {"dialog_result": {"op": "==", "value": 2}},
            "then": [
                {"action": "message", "string_id": 2205},
                {
                    "action": "branch",
                    "condition": {"ter_equals": {"x": 4, "y": 35, "ter": 50}},
                    "then": [{"action": "change_ter", "x": 4, "y": 35, "ter": 51}],
                    "else": [{"action": "change_ter", "x": 4, "y": 35, "ter": 50}],
                },
            ],
            "else": [],
        },
    ])

    # Town 16 sids 16..20: fixed in-town portal destinations from the
    # handler's location table at 1158:3b80.
    portal_dest_16 = {
        16: (55, 49),
        17: (55, 34),
        18: (35, 26),
        19: (21, 55),
        20: (49, 27),
    }
    for sid, (x, y) in portal_dest_16.items():
        set_event(16, sid, [
            {"action": "show", "node": 35},
            {
                "action": "branch",
                "condition": {"dialog_result": {"op": "==", "value": 2}},
                "then": [{"action": "move_party", "x": x, "y": y}],
                "else": [],
            },
        ])

    # Town 35 sid 11: spawn a Ghast in the room at a random unoccupied tile.
    # The original chooses x in 4..11 and y in 37..43.
    set_event(35, 11, [
        {"action": "spawn_random", "x1": 4, "x2": 11, "y1": 37, "y2": 43,
         "monster": 62},
    ])

    # Town 45 sids 17..19 and town 101 sids 21..26: create a wandering
    # monster and disarm the special tile.
    for town, sids in ((45, (17, 18, 19)), (101, (21, 22, 23, 24, 25, 26))):
        for sid in sids:
            set_event(town, sid, [
                {"action": "create_wandering"},
                {"action": "clear_special"},
            ])

    # Town 93 sids 1 and 8: the Barrier Tunnel sends the party to the other
    # side of the barrier depending on the outdoor sector they entered from.
    set_event(93, 1, [
        {
            "action": "branch",
            "condition": {"sector_x": {"op": "==", "value": 0}},
            "then": [
                {"action": "set_sector", "sector_x": 3, "sector_y": 6, "x": 4, "y": 5},
            ],
            "else": [],
        }
    ])
    set_event(93, 8, [
        {
            "action": "branch",
            "condition": {"sector_x": {"op": "!=", "value": 0}},
            "then": [
                {"action": "set_sector", "sector_x": 0, "sector_y": 1, "x": 31, "y": 12},
            ],
            "else": [],
        }
    ])

    # Town 127 sids 1..4: the credits room log lines and the return portal.
    credits = {
        1: [
            "Those graphics are us, in our",
            "best SCA garb. So we do appear",
            "in the game, in a sense.",
        ],
        2: [
            "The world of Exile II was ",
            "completed 3:51 AM, October 21,",
            "1995. And it took a LONG time.",
        ],
        3: [
            "As a reward for your diligence,",
            "you get to battle the creators",
            "of Exile II!",
        ],
    }
    for sid, lines in credits.items():
        set_event(127, sid, [
            {"action": "log_message", "text": line} for line in lines
        ])
    set_event(127, 4, [
        {"action": "log_message", "text": "Back to reality."},
        {"action": "set_sector", "sector_x": 6, "sector_y": 5, "x": 36, "y": 43},
        {"action": "force_town", "town": 3, "x": 36, "y": 35},
    ])

    # Remaining if/else handler reward dialogs (2027-01-01 pass two).
    # Each of these handlers uses if/else rather than switch(param_2), so the
    # switch-based reward extractor missed them. The state word, dialog
    # resource index, and (for item rewards) the 80-byte item template are
    # read from the decompiled handler and its template source.
    def native_cell(offset):
        word = (offset - 0x5C) // 2
        return word // 10, word % 10

    def reward_event(town, sid, offset, node, on_take, guard_state=True):
        take = list(on_take)
        if guard_state:
            row, col = native_cell(offset)
            conditions.setdefault(str(town), {})[str(sid)] = {
                "sdf_eq": {"row": row, "col": col, "value": 0}
            }
            take.append({"action": "set_sdf", "row": row, "col": col, "value": 20})
        actions = [{"action": "show", "node": node}]
        if take:
            actions.append({
                "action": "branch",
                "condition": {"dialog_result": {"op": "!=", "value": 1}},
                "then": take,
                "else": [],
            })
        set_event(town, sid, actions)

    # Town 4 sid 2: search shelves, take Scroll: Fireball (template 1158:380c).
    reward_event(4, 2, 0xB0, 105, [
        {"action": "give_item", "name": "Scroll: Fireball"},
    ])
    # Town 24 sid 3: dresser reward (shared zero template, counter 307).
    reward_event(24, 3, 0x242, 192, [])
    # Town 33 sids 1/2: tripwire trap, dialog 0x91a, selector 0x14 (level 2).
    for sid, offset in ((1, 0x2F2), (2, 0x2F4)):
        reward_event(33, sid, offset, 255, [
            {"action": "trap", "trap_type": 0, "level": 2},
        ])
    # Town 65 sid 2: scroll tube, Scroll: Charm (template 1158:346a).
    reward_event(65, 2, 0x574, 375, [
        {"action": "give_item", "name": "Scroll: Charm"},
    ])
    # Town 72 sid 3: message 929 then activates monster 200.
    row, col = native_cell(0x5FC)
    conditions.setdefault("72", {})["3"] = {
        "sdf_eq": {"row": row, "col": col, "value": 0}
    }
    set_event(72, 3, [
        {"action": "message", "string_id": 929},
        {"action": "activate", "code": 200},
        {"action": "set_sdf", "row": row, "col": col, "value": 20},
    ])
    # Town 83 sid 2: iron pile, Hexagonal Bar (template 1158:16e4). The
    # handler resets the state word to zero after the reward, so the dialog
    # is repeatable and has no one-shot guard.
    set_event(83, 2, [
        {"action": "show", "node": 411},
        {
            "action": "branch",
            "condition": {"dialog_result": {"op": "!=", "value": 1}},
            "then": [{"action": "give_item", "name": "Hexagonal Bar"}],
            "else": [],
        },
    ])
    # Town 86 sids 1/2: hydra eggs/feeding, food rewards (shared zero template).
    reward_event(86, 1, 0x716, 414, [{"action": "food", "amount": 10}])
    reward_event(86, 2, 0x718, 415, [{"action": "food", "amount": 12}])
    # Town 98 sid 1: desk documents, counter 303 (shared zero template).
    reward_event(98, 1, 0x806, 462, [])
    # Town 98 sid 2: bookshelf, Wand of Nullity (template 1158:1906).
    reward_event(98, 2, 0x808, 463, [
        {"action": "give_item", "name": "Wand of Nullity"},
    ])
    # Town 103 sid 1: altar statue, message 1553 after taking (counter 318).
    reward_event(103, 1, 0x86A, 474, [
        {"action": "message", "string_id": 1553},
    ])
    # Town 103 sid 3: chest, counter none (shared zero template).
    reward_event(103, 3, 0x86E, 475, [])
    # Town 113 sid 2: message only while state 0x942 is positive.
    row, col = native_cell(0x942)
    conditions.setdefault("113", {})["2"] = {
        "sdf_cmp": {"row": row, "col": col, "op": ">", "value": 0}
    }
    set_event(113, 2, [{"action": "message", "string_id": 2023}])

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
