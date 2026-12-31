#!/usr/bin/env python3
"""Add the remaining Exile I quest-state mirrors to town_events.json.

The original engine keeps quest flags in 16-bit words at 10b8:1b26..1b4e and a
few higher addresses.  They are written by three sources that the earlier
extractors did not connect to scenario events:

* reward-helper counter codes (300..399) in town handler functions,
* the outdoor special handlers at 1080:2008 and 1080:0b52,
* the unique-monster death handler at 1038:6618 (attached as <onkill>).

Each mirrored word gets an SDF cell in state_word_map.  Town handlers already
wrote some of these words directly; the counter rules below add the missing
ones without duplicating existing entries.
"""
from __future__ import annotations

import argparse
import json
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]


def _load_exile_format():
    import sys

    scripts_dir = str(ROOT / "scripts")
    if scripts_dir not in sys.path:
        sys.path.insert(0, scripts_dir)
    from exile1 import exile1_format

    return exile1_format


# Reward-helper counter codes (code 300..399 increments 10b8:(0x18ce+2*code)).
# Only counters whose words are read by another converted script are listed.
HELPER_COUNTER_RULES = {
    "6/1": 300,    # 1b26; command 0x67 requires it
    "10/2": 301,   # 1b28; command 0x66 requires it
    "12/3": 304,   # 1b2e; Glowstone/brooch check
    "16/6": 305,   # 1b30
    "19/5": 311,   # 1b3c; command 0x77 requires it
    "19/6": 310,   # 1b3a; town 65/6 requires it
    "23/2": 315,   # 1b44; command 0x6a requires it
    "34/9": 306,   # 1b32
    "40/5": 309,   # 1b38; command 0x67 requires it
}

# State words already stored directly by earlier extraction but whose mirror
# was not allocated in town_events.json yet.  The existing entries are kept.
COUNTER_ADDRESSES = {
    "6/1": "1b26",
    "10/2": "1b28",
    "12/3": "1b2e",
    "16/6": "1b30",
    "19/5": "1b3c",
    "19/6": "1b3a",
    "23/2": "1b44",
    "34/9": "1b32",
    "40/5": "1b38",
    "7/1": "1b2c",
    "20/1": "1b3e",
    "28/3": "1b36",
}

# Direct state words written by the unique-monster death handler 1038:6618.
BOSS_STATE_WORDS = (
    "1c00", "1cb6", "1e0a", "1fc0", "20fe", "20fc",
    "1c2a", "1d56", "1b46", "1dba", "1cec", "2562",
)

# Mirror words needed by the outdoor sector 21 special 6 state machine.
OUTDOOR_STATE_WORDS = ("2352",)

BOSS_RESOURCES = {
    "105": 0x91E,   # Anastasia
    "108": 0x92C,   # Pyrog
    "111": 0x907,   # Sss-Thsss
    "114": 0xA7F,   # Grah-Hoth
    "118": 0xA91,   # Chasm drake
}
GENERIC_DRAGON_DIALOG = 0x424
HAWTHORNE_DIALOGS = (0xAB7, 0xAB8, 0xAB9)


def _cell_set(value):
    cells = set()
    if isinstance(value, dict):
        if isinstance(value.get("row"), int) and isinstance(value.get("col"), int):
            cells.add((value["row"], value["col"]))
        for item in value.values():
            cells.update(_cell_set(item))
    elif isinstance(value, list):
        for item in value:
            cells.update(_cell_set(item))
    return cells


def _ensure_state_words(data: dict) -> dict[str, tuple[int, int]]:
    state_map = data.setdefault("state_word_map", {})
    occupied = set()
    for section in (
        "conditions", "events", "writes", "state_byte_map", "state_word_map",
        "outdoor_actions", "outdoor_writes",
    ):
        occupied.update(_cell_set(data.get(section, {})))
    # Keep new cells above the ranges used by existing event tables and by
    # the converter's dialogue-state allocator (which fills rows 182+ first).
    candidates = (
        (row, col) for row in range(196, 200) for col in range(50)
        if (row, col) not in occupied
    )
    wanted = (
        "1b26", "1b2e", "1b30", "1b32", "1b34", "1b38", "1b3c", "1b44",
        "20fc", "20fe", "1c00", "1cb6", "1e0a", "1fc0", "1c2a", "1d56",
        "2352", "208c",
    )
    cells: dict[str, tuple[int, int]] = {}
    for address in wanted:
        key = f"0010b8:{address}"
        entry = state_map.get(key)
        if entry is None:
            cell = next(candidates, None)
            if cell is None:
                raise ValueError("no free SDF cells for Exile I quest writers")
            occupied.add(cell)
            entry = {
                "row": cell[0],
                "col": cell[1],
                "width": 2,
                "writer": "quest-writers",
                "note": f"quest state 0x{address}",
            }
            state_map[key] = entry
        else:
            occupied.add((entry["row"], entry["col"]))
        cells[address] = (entry["row"], entry["col"])
    # Every other counter address must already exist or be in the wanted set.
    for address in COUNTER_ADDRESSES.values():
        key = f"0010b8:{address}"
        if key not in state_map:
            raise ValueError(f"missing state word mapping for {address}")
        cells[address] = (state_map[key]["row"], state_map[key]["col"])
    for address in BOSS_STATE_WORDS:
        key = f"0010b8:{address}"
        if key not in state_map:
            raise ValueError(f"missing boss state word mapping for {address}")
        cells[address] = (state_map[key]["row"], state_map[key]["col"])
    # Expose every existing 10b8 word so branch fixes can address the words
    # extracted earlier (1e22, 1f26, 1efe, 2082, 2578, 1b3a, and so on).
    for key, entry in state_map.items():
        if key.startswith("0010b8:"):
            cells.setdefault(key.split(":", 1)[1], (entry["row"], entry["col"]))
    return cells


def _add_unique(entries: list, entry: dict) -> None:
    if entry not in entries:
        entries.append(entry)


def apply_counter_writers(data: dict, cells: dict[str, tuple[int, int]]) -> None:
    writes = data.setdefault("writes", {})
    for key, code in sorted(HELPER_COUNTER_RULES.items()):
        town, sid = key.split("/")
        address = COUNTER_ADDRESSES[key]
        row, col = cells[address]
        entries = writes.setdefault(town, {}).setdefault(sid, [])
        _add_unique(entries, {"inc_sdf": {"row": row, "col": col, "delta": 1}})


def _set_sdf(address: str, value: int, cells) -> dict:
    row, col = cells[address]
    return {"action": "set_sdf", "row": row, "col": col, "value": value}


def apply_outdoor_writers(data: dict, cells: dict[str, tuple[int, int]]) -> None:
    actions = data.setdefault("outdoor_actions", {})
    repeatable = data.setdefault("outdoor_repeatable", {})

    def ensure(sector: str, sid: str) -> list[dict]:
        return actions.setdefault(sector, {}).setdefault(sid, [])

    # Sector 0: the angelic spirit (sid 1) sets indexed state 0x21a4; the
    # barricade (sids 2 and 5) sets 2082 once town 65/6 has set 2578.
    _add_unique(ensure("0", "1"), _set_sdf("21a4", 1, cells))
    branch = {
        "action": "branch",
        "condition": {
            "and": [
                {"sdf_eq": {"row": cells["2082"][0], "col": cells["2082"][1], "value": 0}},
                {"sdf_cmp": {"row": cells["2578"][0], "col": cells["2578"][1], "op": ">", "value": 0}},
            ]
        },
        "then": [_set_sdf("2082", 1, cells)],
        "else": [],
    }
    for sid in ("2", "5"):
        _add_unique(ensure("0", sid), branch)
    repeatable["0"] = ["2", "5"]

    # Sector 3 special 2 sets 2566; sector 6 special 6 sets 2528; sector 15
    # special 1 sets 2532.
    _add_unique(ensure("3", "2"), _set_sdf("2566", 1, cells))
    _add_unique(ensure("6", "6"), _set_sdf("2528", 1, cells))
    _add_unique(ensure("15", "1"), _set_sdf("2532", 1, cells))

    # Sector 21 special 6 sets 2358 after the counter at 1b4e passes 4.  The
    # first visit sets the 2352 marker; later visits take the counter branch.
    row2352, col2352 = cells["2352"]
    row2358, col2358 = cells["2358"]
    row1b4e, col1b4e = cells["1b4e"]
    first_visit = {
        "action": "branch",
        "condition": {"sdf_eq": {"row": row2352, "col": col2352, "value": 0}},
        "then": [_set_sdf("2352", 1, cells)],
        "else": [
            {
                "action": "branch",
                "condition": {"sdf_cmp": {"row": row1b4e, "col": col1b4e, "op": ">", "value": 4}},
                "then": [
                    _set_sdf("2358", 1, cells),
                    _set_sdf("1b4e", 0, cells),
                ],
                "else": [],
            }
        ],
    }
    gate = {
        "action": "branch",
        "condition": {"sdf_eq": {"row": row2358, "col": col2358, "value": 0}},
        "then": [first_visit],
        "else": [],
    }
    _add_unique(ensure("21", "6"), gate)
    repeatable["21"] = ["6"]


def _show(rid: int, rid_to_node: dict[int, int]) -> dict:
    if rid not in rid_to_node:
        raise ValueError(f"missing dialog resource 0x{rid:x}")
    return {"action": "show", "node": rid_to_node[rid]}


def build_creature_onkill(
    data: dict, cells, rid_to_node: dict[int, int]
) -> None:
    def setw(address: str, value: int = 1) -> dict:
        return _set_sdf(address, value, cells)

    actions_by_monster: dict[str, list[dict]] = {}

    def start(monster: str) -> list[dict]:
        result: list[dict] = []
        actions_by_monster[monster] = result
        if monster in {"106", "107", "108", "109", "110"}:
            result.append({"action": "party_xp", "value": 20})
            result.append(_show(GENERIC_DRAGON_DIALOG, rid_to_node))
        return result

    def party_wipe() -> dict:
        return {"action": "party_wipe"}

    actions_by_monster["104"] = [setw("1d56")]
    actions_by_monster["105"] = [_show(BOSS_RESOURCES["105"], rid_to_node), setw("1c2a")]
    actions_by_monster["106"] = start("106") + [setw("1c00")]
    actions_by_monster["107"] = start("107") + [setw("1cb6")]
    actions_by_monster["108"] = start("108") + [
        setw("1e0a"), setw("252c"), _show(BOSS_RESOURCES["108"], rid_to_node)
    ]
    actions_by_monster["109"] = start("109") + [setw("1fc0")]
    actions_by_monster["110"] = start("110") + [setw("20fe"), setw("20fc", 20)]
    actions_by_monster["111"] = [
        {"action": "party_xp", "value": 30},
        _show(BOSS_RESOURCES["111"], rid_to_node),
        setw("1b46"),
        setw("1dba"),
    ]
    actions_by_monster["112"] = [setw("1cec")]
    actions_by_monster["113"] = [_show(0xA55, rid_to_node), party_wipe()]
    actions_by_monster["114"] = [
        _show(BOSS_RESOURCES["114"], rid_to_node),
        setw("2562", 6),
        {"action": "clear_monsters"},
        {"action": "party_xp", "value": 100},
    ]
    actions_by_monster["116"] = [_show(0xB1A, rid_to_node), party_wipe()]
    actions_by_monster["118"] = [_show(BOSS_RESOURCES["118"], rid_to_node)]

    # Hawthorne's ending checks all five brooch/Glowstone flags.
    glow_cells = [cells[w] for w in ("1b2c", "1b2e", "1b30", "1b32", "1b34")]
    all_glow = {
        "and": [
            {"sdf_cmp": {"row": r, "col": c, "op": ">", "value": 0}}
            for r, c in glow_cells
        ]
    }
    r208c, c208c = cells["208c"]
    r2114, c2114 = cells["2114"]
    r2562, c2562 = cells["2562"]
    congrats_condition = {
        "and": [
            {"sdf_eq": {"row": r2562, "col": c2562, "value": 7}},
            {
                "or": [
                    {"sdf_eq": {"row": r2114, "col": c2114, "value": 1}},
                    {"sdf_eq": {"row": r2114, "col": c2114, "value": 10}},
                ]
            },
            {"sdf_eq": {"row": r208c, "col": c208c, "value": 3}},
        ]
    }
    actions_by_monster["103"] = [
        _show(HAWTHORNE_DIALOGS[0], rid_to_node),
        {
            "action": "branch",
            "condition": all_glow,
            "then": [
                _show(HAWTHORNE_DIALOGS[2], rid_to_node),
                {
                    "action": "branch",
                    "condition": congrats_condition,
                    "then": [_show(0x43D, rid_to_node)],
                    "else": [],
                },
                {"action": "end_scenario"},
            ],
            "else": [
                _show(HAWTHORNE_DIALOGS[1], rid_to_node),
                party_wipe(),
            ],
        },
    ]

    data["creature_onkill"] = {
        monster: actions_by_monster[monster]
        for monster in sorted(actions_by_monster, key=int)
    }


def apply_town_branch_fixes(data: dict, cells) -> None:
    """Keep existing state writes on the paths where the original sets them."""
    events = data.setdefault("events", {})
    writes = data.setdefault("writes", {})

    # Town 48/1: 1e22 is only set when the party has already seen 0x9ad.
    entries = writes.get("48", {}).get("1")
    if entries:
        entries[:] = [w for w in entries if w.get("set_sdf") != {
            "row": cells["1e22"][0], "col": cells["1e22"][1], "value": 1
        }]
    branch = events["48"]["1"][0]
    _add_unique(branch.setdefault("else", []), _set_sdf("1e22", 1, cells))

    # Town 48/2: 1f26 is only set when the class-0x3b item is actually found.
    entries = writes.get("48", {}).get("2")
    if entries:
        entries[:] = [w for w in entries if w.get("set_sdf") != {
            "row": cells["1f26"][0], "col": cells["1f26"][1], "value": 1
        }]
    # Locate the have_item branch in the existing converted event.
    def find_have_item(actions):
        if not isinstance(actions, list):
            return None
        for item in actions:
            if not isinstance(item, dict):
                continue
            if item.get("action") == "branch":
                cond = item.get("condition") or {}
                if "have_item" in cond:
                    return item
                found = find_have_item(item.get("then")) or find_have_item(item.get("else"))
                if found is not None:
                    return found
        return None

    item_branch = find_have_item(events.get("48", {}).get("2", []))
    if item_branch is not None:
        _add_unique(item_branch.setdefault("then", []), _set_sdf("1f26", 1, cells))

    # Town 46/12: 1efe is set only in the fallback dialog branch.
    entries = writes.get("46", {}).get("12")
    if entries:
        entries[:] = [w for w in entries if w.get("set_sdf") != {
            "row": cells["1efe"][0], "col": cells["1efe"][1], "value": 1
        }]
    def find_node_show(actions, node_id):
        if not isinstance(actions, list):
            return None
        for item in actions:
            if not isinstance(item, dict):
                continue
            if item.get("action") == "show" and item.get("node") == node_id:
                return item
            found = find_node_show(item.get("then"), node_id) or find_node_show(item.get("else"), node_id)
            if found is not None:
                return found
        return None
    # The fallback branch shows node 377; append the state write there.
    ev46 = events.get("46", {}).get("12", [])
    def append_after_show(actions, node_id, extra):
        if not isinstance(actions, list):
            return False
        for idx, item in enumerate(actions):
            if isinstance(item, dict) and item.get("action") == "show" and item.get("node") == node_id:
                if extra not in actions:
                    actions.insert(idx + 1, extra)
                return True
            if isinstance(item, dict) and item.get("action") == "branch":
                if append_after_show(item.get("then"), node_id, extra):
                    return True
                if append_after_show(item.get("else"), node_id, extra):
                    return True
        return False
    if not append_after_show(ev46, 377, _set_sdf("1efe", 1, cells)):
        raise ValueError("town 46/12 fallback branch not found")

    # Town 65/6: 2082 resets only when 2578 is zero; 2082 and 2578 are set
    # only after the break-seal dialog path succeeds.
    writes.get("65", {}).pop("6", None)
    events.setdefault("65", {})["6"] = [
        {
            "action": "branch",
            "condition": {"sdf_eq": {"row": cells["2578"][0], "col": cells["2578"][1], "value": 0}},
            "then": [_set_sdf("2082", 0, cells)],
            "else": [],
        },
        {
            "action": "branch",
            "condition": {"sdf_cmp": {"row": cells["2082"][0], "col": cells["2082"][1], "op": ">", "value": 0}},
            "then": [{"action": "show", "node": 503}],
            "else": [
                {"action": "show", "node": 499},
                {
                    "action": "branch",
                    "condition": {"dialog_result": {"op": "==", "value": 2}},
                    "then": [{"action": "show", "node": 500}],
                    "else": [
                        {
                            "action": "branch",
                            "condition": {"dialog_result": {"op": "==", "value": 1}},
                            "then": [],
                            "else": [
                                {
                                    "action": "branch",
                                    "condition": {"sdf_eq": {"row": cells["1b3a"][0], "col": cells["1b3a"][1], "value": 0}},
                                    "then": [{"action": "show", "node": 501}],
                                    "else": [
                                        {"action": "show", "node": 502},
                                        _set_sdf("2082", 1, cells),
                                        _set_sdf("2578", 1, cells),
                                    ],
                                }
                            ],
                        }
                    ],
                },
            ],
        },
    ]


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--json", type=Path, default=Path("scripts/exile1/town_events.json")
    )
    parser.add_argument(
        "--exe", type=Path,
        default=ROOT / "build" / "exile1-game" / "EXILE.EXE",
    )
    parser.add_argument("--apply", action="store_true")
    args = parser.parse_args()

    data = json.loads(args.json.read_text(encoding="utf-8"))
    original = json.dumps(data, indent=2) + "\n"
    cells = _ensure_state_words(data)
    apply_counter_writers(data, cells)
    apply_outdoor_writers(data, cells)
    if args.exe.is_file():
        ex1 = _load_exile_format()
        nodes = ex1.read_exe_special_nodes(args.exe.read_bytes())
        rid_to_node = {node["resource_id"]: i for i, node in enumerate(nodes)}
        build_creature_onkill(data, cells, rid_to_node)
    else:
        print("warning: EXILE.EXE not found; skipping dialog node lookup")
    apply_town_branch_fixes(data, cells)
    text = json.dumps(data, indent=2) + "\n"
    if args.apply and text != original:
        args.json.write_text(text, encoding="utf-8")
    print(
        f"summary: counters={len(HELPER_COUNTER_RULES)} "
        f"onkill={len(data.get('creature_onkill', {}))} "
        f"outdoor_repeatable={sum(len(v) for v in data.get('outdoor_repeatable', {}).values())} "
        f"changed={str(text != original).lower()} apply={str(args.apply).lower()}"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
