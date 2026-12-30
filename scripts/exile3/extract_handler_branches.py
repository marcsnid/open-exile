#!/usr/bin/env python3
"""Record audited condition-selected paths in extracted town events."""

from __future__ import annotations

import argparse
import json
from pathlib import Path
from typing import Any


# Town 22 event 14 checks Mage Lore after the dialog-result guard.  The low
# path displays slot 51 and grants nothing; the high path displays slot 50
# and grants mage spells 25 and 27.  See /tmp/exile3-reward-audit.md.
BRANCH_RULES: dict[str, dict[str, Any]] = {
    "22/14": {
        "condition": {"dialog_result": {"op": ">", "value": 1}},
        "actions": [
            {"action": "show", "node": 140},
            {
                "action": "branch",
                "condition": {
                    "skill": {"stat": "mage_lore", "op": ">=", "value": 8}
                },
                "then": [
                    {"action": "local_message", "slot": 50},
                    {"action": "spell", "school": "mage", "spell": 25},
                    {"action": "spell", "school": "mage", "spell": 27},
                ],
                "else": [{"action": "local_message", "slot": 51}],
            },
        ],
    },
}


def apply_branches(data: dict[str, Any]) -> int:
    """Apply each rule only when its extracted condition or actions differ."""
    changed = 0
    for key, rule in BRANCH_RULES.items():
        town, sid = key.split("/")
        condition = data.setdefault("conditions", {}).setdefault(town, {})
        events = data.setdefault("events", {}).setdefault(town, {})
        if condition.get(sid) != rule["condition"]:
            condition[sid] = rule["condition"]
            changed += 1
        if events.get(sid) != rule["actions"]:
            events[sid] = rule["actions"]
            changed += 1
    return changed


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--json",
        type=Path,
        default=Path("scripts/exile3/town_events.json"),
        help="event JSON path to update with --apply",
    )
    parser.add_argument("--apply", action="store_true")
    return parser.parse_args()


def main() -> None:
    args = parse_args()
    data = json.loads(args.json.read_text(encoding="utf-8"))
    changed = apply_branches(data)
    if args.apply and changed:
        args.json.write_text(
            json.dumps(data, indent=2) + "\n", encoding="utf-8"
        )
    print(f"summary: changed={changed} applied={str(args.apply).lower()}")


if __name__ == "__main__":
    main()
