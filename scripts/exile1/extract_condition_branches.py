#!/usr/bin/env python3
"""Apply decoded Exile I condition branches to town events."""
import argparse
import copy
import json
from pathlib import Path

RULES_PATH = Path("/tmp/exile1-condition-branches.json")


def normalize_condition(condition):
    if set(condition) == {"all"}:
        return {
            "and": [normalize_condition(part) for part in condition["all"]]
        }
    if set(condition) in ({"and"}, {"or"}):
        key = next(iter(condition))
        return {key: [normalize_condition(part) for part in condition[key]]}
    return condition


def normalize_branch_conditions(actions):
    # Extracted tables spell AND as all; branch lowering uses and.
    for action in actions:
        if action.get("action") != "branch":
            continue
        action["condition"] = normalize_condition(action["condition"])
        normalize_branch_conditions(action.get("then", []))
        normalize_branch_conditions(action.get("else", []))
    return actions


def with_helper_mirror_preset(actions):
    """Seed a helper-success mirror before its decoded branch."""
    if not actions or actions[0].get("action") != "branch":
        return actions
    branch = actions[0]
    comparison = branch.get("condition", {}).get("sdf_cmp")
    if comparison is None:
        return actions

    def sets_mirror(action_list):
        for action in action_list:
            if (
                action.get("action") == "set_sdf"
                and action.get("row") == comparison["row"]
                and action.get("col") == comparison["col"]
                and action.get("value") == 20
            ):
                return True
            if action.get("action") == "branch":
                if sets_mirror(action.get("then", [])) or sets_mirror(
                    action.get("else", [])
                ):
                    return True
        return False

    # The helper writes this mirror only in the then branch. Without an
    # unconditional seed, the converted > 0 branch cannot reach its reward.
    if sets_mirror(branch.get("then", [])) or sets_mirror(
        branch.get("else", [])
    ):
        actions.insert(
            0,
            {
                "action": "set_sdf",
                "row": comparison["row"],
                "col": comparison["col"],
                "value": 20,
            },
        )
    return actions


# Raw Exile I state words that the blocked decoded rules read.  Each entry
# maps a raw address to the proposed SDF (row, col) used in the research
# deliverable; the live cells are reallocated below if those cells are taken.
BLOCKED_STATE_WORDS = {
    "21/7": {"1cec": (182, 0)},
    "34/15": {"252c": (182, 5)},
    "38/12": {"2528": (182, 1)},
    "48/1": {"1f2e": (182, 2)},
    "51/2": {"1f66": (182, 6)},
    "66/11": {"2358": (182, 3)},
    "69/2": {"21a4": (182, 4)},
    "72/9": {
        "2564": (182, 11),
        "2566": (182, 12),
        "2568": (182, 13),
        "256a": (182, 14),
    },
    "52/1": {"2532": (182, 8), "1bd6": (182, 9)},
    "46/12": {"1dba": (182, 7)},
    "65/6": {"1b3a": (182, 10)},
}


def occupied_cells(data):
    cells = set()

    def visit(value):
        if isinstance(value, dict):
            if isinstance(value.get("row"), int) and isinstance(value.get("col"), int):
                cells.add((value["row"], value["col"]))
            for item in value.values():
                visit(item)
        elif isinstance(value, list):
            for item in value:
                visit(item)

    for table in (
        data.get("conditions", {}),
        data.get("events", {}),
        data.get("writes", {}),
        data.get("state_byte_map", {}),
        data.get("state_word_map", {}),
    ):
        visit(table)
    return cells


def ensure_blocked_state_words(data):
    state_map = data.setdefault("state_word_map", {})
    occupied = occupied_cells(data)
    cells = {}
    for key, mapping in BLOCKED_STATE_WORDS.items():
        for address, proposed in mapping.items():
            map_key = f"0010b8:{address}"
            entry = state_map.get(map_key)
            if entry is None:
                cell = next(
                    (
                        (row, col)
                        for row in range(183, 200)
                        for col in range(50)
                        if (row, col) not in occupied
                    ),
                    None,
                )
                if cell is None:
                    raise ValueError("no free SDF cells for blocked Exile I states")
                entry = {
                    "row": cell[0],
                    "col": cell[1],
                    "width": 2,
                    "writer": "engine/command",
                    "note": f"blocked condition state 0x{address}",
                }
                state_map[map_key] = entry
                occupied.add(cell)
            cells[(key, proposed)] = (entry["row"], entry["col"])
    return cells


def remap_blocked_actions(value, cells, key):
    if isinstance(value, dict):
        if "row" in value and "col" in value:
            mapped = cells.get((key, (value["row"], value["col"])))
            if mapped is not None:
                value["row"], value["col"] = mapped
        for item in value.values():
            remap_blocked_actions(item, cells, key)
    elif isinstance(value, list):
        for item in value:
            remap_blocked_actions(item, cells, key)


def expand_blocked_rules(rules, data):
    cells = ensure_blocked_state_words(data)
    expanded = {}
    for key, rule in rules.items():
        if "condition" in rule:
            expanded[key] = rule
            continue
        decoded = rule.get("decoded")
        if not decoded or "actions" not in decoded:
            expanded[key] = rule
            continue
        actions = copy.deepcopy(decoded["actions"])
        writes = copy.deepcopy(decoded.get("writes", []))
        remap_blocked_actions(actions, cells, key)
        remap_blocked_actions(writes, cells, key)
        expanded[key] = {
            "condition": decoded.get("condition"),
            "actions": actions,
            "writes": writes,
        }
    return expanded


# Two blocked entries are decoded directly in the converter's event shape
# rather than in the block research file.  Town 35 case 3 is the state
# machine at 1030:2bda-2c95; town 0 case 1 is the startup loop at
# 1080:391f-3997, which has no single guard.
EXTRA_RULES = {
    "35/3": {
        "condition": None,
        "clear_writes": True,
        "actions": [
            {
                "action": "branch",
                "condition": {
                    "sdf_cmp": {"row": 182, "col": 4, "op": ">", "value": 0}
                },
                "then": [
                    {
                        "action": "set_sdf",
                        "row": 181, "col": 1, "value": 2,
                    },
                    {
                        "action": "branch",
                        "condition": {
                            "sdf_eq": {"row": 180, "col": 42, "value": 0}
                        },
                        "then": [
                            {"action": "show", "node": 605},
                            {
                                "action": "set_sdf",
                                "row": 180, "col": 42, "value": 1,
                            },
                        ],
                        "else": [
                            {"action": "show", "node": 602},
                        ],
                    },
                    {
                        "action": "set_sdf",
                        "row": 332, "col": 45, "value": 22,
                    },
                ],
                "else": [
                    {
                        "action": "branch",
                        "condition": {
                            "sdf_eq": {"row": 180, "col": 42, "value": 0}
                        },
                        "then": [
                            {"action": "show", "node": 601},
                        ],
                        "else": [
                            {
                                "action": "set_sdf",
                                "row": 332, "col": 45, "value": 22,
                            },
                            {
                                "action": "branch",
                                "condition": {
                                    "sdf_eq": {
                                        "row": 181, "col": 1, "value": 3
                                    }
                                },
                                "then": [
                                    {"action": "show", "node": 603},
                                    {
                                        "action": "set_sdf",
                                        "row": 181, "col": 1, "value": 4,
                                    },
                                ],
                                "else": [
                                    {
                                        "action": "branch",
                                        "condition": {
                                            "sdf_eq": {
                                                "row": 181,
                                                "col": 1,
                                                "value": 6,
                                            }
                                        },
                                        "then": [
                                            {"action": "show", "node": 606},
                                            {
                                                "action": "set_sdf",
                                                "row": 181,
                                                "col": 1,
                                                "value": 7,
                                            },
                                        ],
                                        "else": [
                                            {"action": "show", "node": 602},
                                        ],
                                    }
                                ],
                            },
                        ],
                    }
                ],
            }
        ],
        "writes": [],
    },
    "0/1": {
        "condition": None,
        "actions": [{"action": "show", "node": 57}],
        "writes": [],
    },
}


def apply_rules(data, rules):
    applied = 0
    presets = 0
    preserved_empty_writes = []
    for key, rule in rules.items():
        # Blocked entries have a decoded subdictionary instead of these fields.
        if "condition" not in rule:
            continue
        town, sid = key.split("/")
        actions = normalize_branch_conditions(copy.deepcopy(rule["actions"]))
        before = len(actions)
        actions = with_helper_mirror_preset(actions)
        presets += len(actions) - before
        data.setdefault("events", {}).setdefault(town, {})[sid] = actions

        conditions = data.setdefault("conditions", {}).setdefault(town, {})
        if rule["condition"] is None:
            conditions.pop(sid, None)
        else:
            conditions[sid] = copy.deepcopy(rule["condition"])

        if rule.get("clear_writes"):
            data.setdefault("writes", {}).get(town, {}).pop(sid, None)
        elif rule["writes"]:
            data.setdefault("writes", {}).setdefault(town, {})[sid] = copy.deepcopy(
                rule["writes"]
            )
        else:
            preserved_empty_writes.append(key)
        applied += 1
    return applied, presets, preserved_empty_writes


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--rules", type=Path, default=RULES_PATH)
    parser.add_argument(
        "--json", type=Path, default=Path("scripts/exile1/town_events.json")
    )
    parser.add_argument("--apply", action="store_true")
    args = parser.parse_args()
    rules = json.loads(args.rules.read_text(encoding="utf-8"))
    data = json.loads(args.json.read_text(encoding="utf-8"))
    original = copy.deepcopy(data)
    rules = expand_blocked_rules(rules, data)
    rules.update(EXTRA_RULES)
    applied, presets, preserved = apply_rules(data, rules)
    remaining = sum(
        isinstance(condition, dict) and "unverified" in condition
        for town in data["conditions"].values()
        for condition in town.values()
    )
    if args.apply and data != original:
        args.json.write_text(json.dumps(data, indent=2) + "\n", encoding="utf-8")
    print(
        f"summary: rules={applied} mirror_presets={presets} "
        f"preserved_empty_writes={len(preserved)} "
        f"remaining_unverified={remaining} apply={str(args.apply).lower()}"
    )
    for key in preserved:
        print(f"preserved writes: {key}")


if __name__ == "__main__":
    main()
