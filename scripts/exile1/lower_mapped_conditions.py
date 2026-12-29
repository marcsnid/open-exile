#!/usr/bin/env python3
"""Lower selected unverified conditions to their source semantics."""
import argparse
import json
import re
from pathlib import Path

RULES = [
    (10, 14, 0x2526, "==", 0),
    (19, 18, 0x2538, "==", 0),
    (20, 14, 0x2536, "==", 0),
    (28, 14, 0x252e, ">", 0),
    (30, 12, 0x252a, ">", 0),
    (30, 14, 0x252a, ">", 0),
    (35, 2, 0x1e22, "==", 0),
    (35, 4, 0x1b2a, "==", 0),
    (35, 5, 0x1e2c, ">", 0),
    (42, 7, 0x2530, "==", 0),
    (66, 12, 0x2534, "==", 0),
    (77, 3, 0x216c, ">", 0),
    (52, 14, 0x1f80, "==", 0),
    (50, 4, 0x1f52, ">", 0),
]

SKILL_RULES = [
    (10, 15, "1030:0c84", 5),
    (18, 12, "1030:13d5", 8),
    (32, 11, "1030:28c7", 10),
    (41, 16, "1030:3ad0", 12),
    (43, 15, "1030:3edc", 14),
    (55, 3, "1030:4bbf", 19),
    (66, 4, "1030:582e", 23),
    (66, 5, "1030:587c", 18),
]


def lower(data):
    conditions = data["conditions"]
    word_map = data["state_word_map"]
    lowered, skipped = 0, []
    for town, special, address, op, value in RULES:
        label = f"{town}/{special} 0x{address:04x}"
        cell = word_map.get(f"0010b8:{address:04x}")
        condition = conditions.get(str(town), {}).get(str(special))
        if cell is None:
            skipped.append(f"{label}: no state_word_map entry")
            continue
        if not isinstance(condition, dict) or "unverified" not in condition:
            skipped.append(f"{label}: condition is not unverified")
            continue
        if re.search(rf"0x{address:04x}(?![0-9a-fA-F])", condition["unverified"]) is None:
            skipped.append(f"{label}: unverified text does not reference address")
            continue
        row, col = cell["row"], cell["col"]
        if op == "==":
            replacement = {"sdf_eq": {"row": row, "col": col, "value": value}}
        else:
            replacement = {"sdf_cmp": {"row": row, "col": col, "op": op, "value": value}}
        conditions[str(town)][str(special)] = replacement
        lowered += 1
    for town, special, citation, value in SKILL_RULES:
        label = f"{town}/{special} {citation}"
        condition = conditions.get(str(town), {}).get(str(special))
        if not isinstance(condition, dict) or "unverified" not in condition:
            skipped.append(f"{label}: condition is not unverified")
            continue
        note = condition["unverified"]
        if not isinstance(note, str) or citation not in note:
            skipped.append(f"{label}: unverified text does not reference citation")
            continue
        conditions[str(town)][str(special)] = {
            "skill": {"stat": "mage_lore", "op": "<", "value": value}
        }
        lowered += 1
    return lowered, skipped


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--json", type=Path, default=Path("scripts/exile1/town_events.json"))
    parser.add_argument("--apply", action="store_true")
    args = parser.parse_args()
    data = json.loads(args.json.read_text(encoding="utf-8"))
    lowered, skipped = lower(data)
    remaining = sum("unverified" in condition
                    for town in data["conditions"].values() for condition in town.values())
    print(f"summary: lowered={lowered} remaining_unverified={remaining} skipped={len(skipped)}")
    for reason in skipped:
        print(f"skip: {reason}")
    if args.apply and lowered:
        args.json.write_text(json.dumps(data, indent=2) + "\n", encoding="utf-8")


if __name__ == "__main__":
    main()
