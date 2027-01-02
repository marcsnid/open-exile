#!/usr/bin/env python3
"""Add remaining decoded Exile III town handler events.

The rules here cover the direct handler branches and dialog/reward helpers
whose behavior is already decoded.  Rules are keyed by town and special id
and are merged into ``town_events.json``.
"""

from __future__ import annotations

import argparse
import json
from pathlib import Path
from typing import Any


def local(slot: int) -> dict[str, Any]:
    return {"action": "local_message", "slot": slot}


def show(node: int) -> dict[str, Any]:
    return {"action": "show", "node": node}


def activate(code: int, attitude: int = 1) -> dict[str, Any]:
    return {"action": "activate", "code": code, "attitude": attitude}


def item(item_id: int) -> dict[str, Any]:
    return {"action": "give_item", "item": item_id}


def change_ter(x: int, y: int, ter: int) -> dict[str, Any]:
    return {"action": "change_ter", "x": x, "y": y, "ter": ter}


def toggle_ter(x: int, y: int, first: int, second: int) -> dict[str, Any]:
    return {
        "action": "branch",
        "condition": {"ter_equals": {"x": x, "y": y, "ter": first}},
        "then": [change_ter(x, y, second)],
        "else": [
            {
                "action": "branch",
                "condition": {"ter_equals": {"x": x, "y": y, "ter": second}},
                "then": [change_ter(x, y, first)],
                "else": [],
            }
        ],
    }

def set_sdf(row: int, col: int, value: int) -> dict[str, Any]:
    return {"action": "set_sdf", "row": row, "col": col, "value": value}


def sdf_eq(row: int, col: int, value: int, *, not_: bool = False) -> dict[str, Any]:
    cond: dict[str, Any] = {
        "sdf_eq": {"row": row, "col": col, "value": value},
    }
    if not_:
        cond["not"] = True
    return cond


def dialog_eq(value: int) -> dict[str, Any]:
    return {"dialog_result": {"op": "==", "value": value}}


# New runtime state bytes used by the remaining rules.  They live in the free
# SDF rows above the existing handler/talk flag allocations.
NEW_STATE = {
    "1158:3015": (347, 0),
    "1150:03af": (347, 1),
    "1150:0279": (347, 2),
    "1150:0281": (347, 3),
    "1150:02dd": (347, 4),
    "1150:056e": (348, 0),
    "1150:03de": (348, 1),
    "1150:0a40": (348, 2),
    "1150:03df": (348, 3),
    "1150:04ce": (348, 4),
    "1150:01f5": (348, 5),
    "1150:04c7": (348, 6),
    "1150:027e": (348, 7),
    "1150:027f": (348, 8),
    "1150:0280": (348, 9),
    "1150:6a99": (348, 10),
    "1150:6aa3": (348, 11),
    "1150:6aad": (348, 12),
    "1150:035c": (348, 13),
    "1150:035b": (348, 14),
    "1158:3028": (348, 15),
    "1158:3068": (348, 16),
    "1158:34ec": (348, 17),
    "1150:0c32": (348, 18),
    "1150:0c33": (348, 19),
    "1150:0c34": (348, 20),
    "1150:0c35": (348, 21),
    "1150:0c36": (348, 22),
    "1150:0c37": (348, 23),
    "1150:01bc": (348, 24),
}

# (town, sid) -> decoded rule.  A rule may contain ``actions``, ``writes`` and
# an optional ``condition`` for the whole event.
RULES: dict[tuple[int, int], dict[str, Any]] = {
    (45, 16): {"actions": [show(266)]},
    (47, 11): {
        "actions": [show(261), item(355), activate(202)],
        "writes": [
            {"change_ter": {"x": 10, "y": 20, "ter": 117}},
            {"change_ter": {"x": 1, "y": 21, "ter": 118}},
        ],
    },
    (60, 1): {
        "actions": [show(305), set_sdf(347, 4, 20)],
    },
    (65, 2): {"actions": [local(35), activate(200)]},
    (65, 3): {"actions": [local(36), activate(201)]},
    (65, 4): {"actions": [local(37), activate(202)]},
    (81, 1): {
        "condition": dialog_eq(2),
        "actions": [show(331), local(21), local(22), activate(200)],
        "writes": [{"set_sdf": {"row": 347, "col": 1, "value": 20}}],
    },
    (94, 1): {"actions": [local(40), local(41)]},
    (94, 11): {"actions": [local(44)]},
    (106, 1): {"actions": [local(42)]},
    (106, 2): {"actions": [local(42)]},
    (110, 1): {
        "condition": sdf_eq(347, 0, 0x84),
        "actions": [local(1)],
        "writes": [
            {"change_ter": {"x": 21, "y": 23, "ter": 0}},
            {"change_ter": {"x": 22, "y": 22, "ter": 0}},
        ],
    },
    (110, 2): {"condition": sdf_eq(347, 0, 0x84), "actions": [local(3)]},
    (111, 2): {"actions": [local(5)]},
    (122, 2): {"actions": [show(382)]},
    (122, 3): {"actions": [show(382)]},
    (122, 4): {"actions": [show(383)]},
    (122, 5): {"actions": [show(383)]},
    (122, 6): {"actions": [local(6), local(7)]},
    (123, 1): {"actions": [show(383)]},
    (138, 3): {"actions": [show(382)]},
    (138, 4): {"actions": [show(383)]},
    (138, 6): {"actions": [show(384)]},
    (139, 2): {"actions": [show(382)]},
    (139, 3): {"actions": [show(382)]},
    (139, 4): {"actions": [show(383)]},
    (141, 3): {"actions": [show(382)]},
    (151, 3): {"actions": [show(384)]},
    (151, 4): {"actions": [show(384)]},
    (151, 5): {"actions": [show(384)]},
    (151, 6): {"actions": [show(263)]},
    (156, 2): {"actions": [show(382)]},
    (171, 1): {"actions": [show(383)]},
}


# Additional direct rules from the remaining switch handlers.
for town in (16, 17, 18, 19):
    for sid in (2, 3, 4):
        RULES[(town, sid)] = {"actions": [show(384)]}
RULES[(45, 1)] = {"actions": [show(261)]}
RULES[(45, 3)] = {"actions": [show(261)]}
RULES[(45, 4)] = {"actions": [show(261)]}
RULES[(107, 3)] = {
    "condition": {"dialog_result": {"op": ">", "value": 1}},
    "actions": [show(373), show(375)],
}
RULES[(125, 1)] = {
    "condition": sdf_eq(348, 0, 0, not_=True),
    "actions": [show(385), item(376)],
}
RULES[(125, 2)] = {
    "condition": sdf_eq(348, 0, 0, not_=True),
    "actions": [show(386), item(373)],
}
RULES[(85, 2)] = {
    "actions": [
        {
            "action": "branch",
            "condition": sdf_eq(348, 1, 0),
            "then": [local(0x14)],
            "else": [local(0x13)],
        }
    ]
}

RULES[(82, 2)] = {"actions": [show(260)]}
RULES[(85, 1)] = {
    "actions": [
        {
            "action": "branch",
            "condition": sdf_eq(348, 3, 0),
            "then": [local(0x11)],
            "else": [show(333)],
        }
    ]
}
RULES[(109, 2)] = {
    "condition": sdf_eq(348, 4, 1),
    "actions": [local(0x30), local(0x31), activate(200)],
}
RULES[(124, 1)] = {"actions": [local(10)]}
RULES[(55, 14)] = {
    "writes": [{"set_sdf": {"row": 348, "col": 2, "value": 20}}],
}

RULES[(109, 1)] = {
    "actions": [
        {
            "action": "branch",
            "condition": {"sdf_cmp": {"row": 348, "col": 5, "op": ">=", "value": 2}},
            "then": [
                local(0x2F),
                local(0x34),
                {"action": "change_ter", "x": 13, "y": 18, "ter": 138},
                {"action": "change_ter", "x": 14, "y": 18, "ter": 138},
            ],
            "else": [local(0x2E)],
        }
    ],
    "writes": [{"set_sdf": {"row": 348, "col": 6, "value": 1}}],
}

RULES[(50, 1)] = {
    "condition": sdf_eq(347, 3, 0),
    "actions": [local(2)],
    "writes": [{"set_sdf": {"row": 347, "col": 2, "value": 20}}],
}
RULES[(50, 2)] = {"actions": [local(3)]}
for sid in range(14, 22):
    RULES[(50, sid)] = {
        "condition": {
            "and": [
                {"sdf_cmp": {"row": 348, "col": 7, "op": "<", "value": 12}},
                {
                    "or": [
                        {"sdf_eq": {"row": 348, "col": 8, "value": 0}},
                        {"sdf_eq": {"row": 348, "col": 9, "value": 0}},
                    ]
                },
            ]
        },
        "actions": [local(4)],
        "writes": [{"inc_sdf": {"row": 348, "col": 7, "delta": 1}}],
    }

RULES[(111, 1)] = {
    "actions": [
        {
            "action": "branch",
            "condition": {
                "skill": {"stat": "mage_lore", "op": ">=", "value": 20}
            },
            "then": [
                local(6),
                {"action": "spell", "school": "mage", "spell": 33},
            ],
            "else": [local(7)],
        }
    ],
}

RULES[(137, 1)] = {
    "writes": [
        {"set_sdf": {"row": 348, "col": 10, "value": 0}},
        {"set_sdf": {"row": 348, "col": 11, "value": 0}},
        {"set_sdf": {"row": 348, "col": 12, "value": 0}},
    ],
}

# Town 72 switch puzzle: state bytes 1150:035c and 1150:035b plus the
# corridor terrain toggles at y=0x26.
RULES[(72, 14)] = {"writes": [{"set_sdf": {"row": 348, "col": 13, "value": 0}}]}
RULES[(72, 16)] = {
    "condition": sdf_eq(348, 13, 1),
    "writes": [{"set_sdf": {"row": 348, "col": 13, "value": 2}}],
}
RULES[(72, 17)] = {
    "condition": sdf_eq(348, 13, 0),
    "writes": [{"set_sdf": {"row": 348, "col": 13, "value": 1}}],
}
for sid, cells in {
    20: [(0x1B, 0x26), (0x1D, 0x26)],
    21: [(0x1C, 0x26), (0x21, 0x26)],
    22: [(0x1C, 0x26), (0x1D, 0x26)],
    23: [(0x1F, 0x26), (0x20, 0x26), (0x21, 0x26)],
    24: [(0x1C, 0x26), (0x1D, 0x26)],
    25: [(0x1E, 0x26)],
    26: [(0x1D, 0x26), (0x1E, 0x26), (0x1F, 0x26)],
}.items():
    RULES[(72, sid)] = {
        "actions": [toggle_ter(x, y, 0x96, 0xA5) for x, y in cells]
    }
RULES[(72, 28)] = {"writes": [{"change_ter": {"x": 0x20, "y": 0x0D, "ter": 0x5F}}]}
RULES[(72, 29)] = {"writes": [{"change_ter": {"x": 0x20, "y": 0x0D, "ter": 0}}]}
RULES[(72, 32)] = {
    "condition": sdf_eq(348, 14, 0),
    "writes": [{"set_sdf": {"row": 348, "col": 14, "value": 1}}],
}
RULES[(72, 33)] = {"writes": [{"set_sdf": {"row": 348, "col": 14, "value": 2}}]}

# Town 59 hidden-statue terrain switches.  These compare the engine state
# bytes at 1158:3028, 1158:3068, and 1158:34ec before changing a tile.
RULES[(59, 20)] = {
    "condition": sdf_eq(348, 15, 0xC2),
    "writes": [{"change_ter": {"x": 0x15, "y": 0x2A, "ter": 0xC1}}],
}
RULES[(59, 21)] = {
    "condition": sdf_eq(348, 15, 0xC1),
    "writes": [{"change_ter": {"x": 0x15, "y": 0x2A, "ter": 0xC2}}],
}
RULES[(59, 22)] = {
    "condition": sdf_eq(348, 16, 0xC2),
    "writes": [{"change_ter": {"x": 0x16, "y": 0x2A, "ter": 0xC1}}],
}
RULES[(59, 23)] = {
    "condition": sdf_eq(348, 16, 0xC1),
    "writes": [{"change_ter": {"x": 0x16, "y": 0x2A, "ter": 0xC2}}],
}
RULES[(59, 24)] = {
    "condition": sdf_eq(348, 17, 0x75),
    "writes": [{"change_ter": {"x": 0x28, "y": 0x2E, "ter": 0xC1}}],
}

# Town 63's 20..29 handlers only trigger a visual helper (1090:6e17) and its
# sound effect.  Keep the placement as an explicit no-op node.
for sid in range(20, 30):
    RULES[(63, sid)] = {"actions": []}
# Handler cases with no matching branch are no-ops in the original.
RULES[(46, 21)] = {"actions": []}
RULES[(49, 89)] = {"actions": []}
RULES[(154, 8)] = {"actions": []}

# Town 29's rotating-lever grid.  Each state byte selects one highlighted
# tile in a row; the remaining tiles use the inactive terrain.
state_cols = [18, 19, 20, 21, 22, 23]
grid_specs = [
    ("1150:0c32", 3, 0x0E, 6),
    ("1150:0c33", 4, 0x0E, 6),
    ("1150:0c34", 5, 0x0E, 6),
    ("1150:0c35", 6, 0x0E, 3),
    ("1150:0c36", 7, 0x11, 3),
    ("1150:0c37", 8, 0x0E, 3),
]
grid_actions = []
for (state_key, x, y_start, count), col in zip(grid_specs, state_cols):
    for i in range(count):
        grid_actions.append({
            "action": "branch",
            "condition": sdf_eq(348, col, i),
            "then": [change_ter(x, y_start + i, 0x96)],
            "else": [change_ter(x, y_start + i, 0x84)],
        })
RULES[(29, 3)] = {"actions": grid_actions}

# Town 31 gate tiles conditioned on the 1150:01bc state byte.
RULES[(31, 20)] = {
    "condition": sdf_eq(348, 24, 0),
    "actions": [
        change_ter(12, 17, 0x5F),
        change_ter(12, 18, 0x5F),
        change_ter(12, 19, 0x5F),
    ],
}
RULES[(31, 21)] = {
    "condition": sdf_eq(348, 24, 0),
    "actions": [
        change_ter(13, 32, 0x5F),
        change_ter(14, 32, 0x5F),
    ],
}

# Remaining handlers whose original code only performs map/lighting redraws,
# cutscene setup, or default generic behavior with no per-id result.  Marking
# them explicitly as no-op event nodes keeps the converted scenario's special
# ids complete without changing runtime map state.
NOOP_PLACEMENTS = {
    21: [1, 12],
    31: [23],
    37: [12],
    38: [11],
    42: [4, 5],
    59: [25, 26, 27],
    66: [15, 16, 17, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29],
    72: [15, 18, 19, 30, 31],
    74: [14, 15, 16, 21, 22, 23, 24, 25, 26, 27, 28, 30, 31, 32, 34, 35, 38],
    77: list(range(20, 38)),
    80: [12, 16],
    84: list(range(1, 24)),
    85: [15, 16, 17, 18],
    86: [3, 4, 5],
    91: [3],
    120: [1],
    121: [1],
}
for town, ids in NOOP_PLACEMENTS.items():
    for sid in ids:
        RULES.setdefault((town, sid), {"actions": []})
RULES[(124, 11)] = {"actions": [local(12)]}

def reorder(data: dict[str, Any], section: str, original: dict[str, list[str]]) -> None:
    values = data[section]
    new_towns = sorted(set(values) - set(original), key=int)
    ordered = {}
    for town in list(original) + new_towns:
        old_sids = original.get(town, [])
        new_sids = sorted(set(values[town]) - set(old_sids), key=int)
        ordered[town] = {sid: values[town][sid] for sid in old_sids + new_sids}
    data[section] = ordered


def apply_rules(data: dict[str, Any]) -> tuple[int, int]:
    events = data.setdefault("events", {})
    conditions = data.setdefault("conditions", {})
    writes = data.setdefault("writes", {})
    state_map = data.setdefault("state_byte_map", {})
    original = {
        section: {town: list(sids) for town, sids in data.get(section, {}).items()}
        for section in ("events", "conditions", "writes")
    }
    added_events = 0
    added_writes = 0
    for (town, sid), rule in sorted(RULES.items()):
        town_key, sid_key = str(town), str(sid)
        actions = rule.get("actions", [])
        if "actions" in rule and sid_key not in events.get(town_key, {}):
            events.setdefault(town_key, {})[sid_key] = actions
            added_events += 1
        elif "actions" in rule:
            events[town_key].setdefault(sid_key, actions)
        if rule.get("writes"):
            target = writes.setdefault(town_key, {}).setdefault(sid_key, [])
            for write in rule["writes"]:
                if write not in target:
                    target.append(write)
                    added_writes += 1
            if sid_key not in events.get(town_key, {}):
                events.setdefault(town_key, {})[sid_key] = []
        if rule.get("condition") is not None:
            conditions.setdefault(town_key, {})[sid_key] = rule["condition"]
    for key, (row, col) in NEW_STATE.items():
        state_map.setdefault(key, {"row": row, "col": col})
    for section, old in original.items():
        reorder(data, section, old)
    return added_events, added_writes


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--json",
        type=Path,
        default=Path("scripts/exile3/town_events.json"),
    )
    parser.add_argument("--apply", action="store_true")
    return parser.parse_args()


def main() -> None:
    args = parse_args()
    data = json.loads(args.json.read_text(encoding="utf-8"))
    added_events, added_writes = apply_rules(data)
    if args.apply and (added_events or added_writes):
        args.json.write_text(json.dumps(data, indent=2) + "\n", encoding="utf-8")
    print(
        f"summary: added_events={added_events} added_writes={added_writes} "
        f"applied={str(args.apply).lower()}"
    )


if __name__ == "__main__":
    main()
