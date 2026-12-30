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

        if rule["writes"]:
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
