#!/usr/bin/env python3
"""Write the decoded Exile III outdoor scripted-event table.

The source for these entries is the four outdoor special handlers in
EXILE3.EXE (1098:0062, 1098:1595, 10a0:0100, 10a0:2acc).  Each entry lists
the RT_STRING bank/slot messages the handler displays and, when present, the
outdoor encounter group it spawns.

Only handlers with an unconditional path are included here.  Conditional
dialog and map-flag events stay out until their state tests are modelled.
"""

from __future__ import annotations

import json
from pathlib import Path

OUT = Path(__file__).with_name("outdoor_events.json")

EVENTS = {
    "events": {
        # Sector 1 id 4: party-size branch selects bank 80 slot 40 or 39.
        "1": {
            "4": {
                "condition": {
                    "sdf_eq": {"row": 349, "col": 0, "value": 0},
                },
                "actions": [
                    {
                        "action": "branch",
                        "condition": {
                            "sdf_cmp": {"row": 349, "col": 1, "op": "<", "value": 4},
                        },
                        "then": [{"action": "message", "bank": 80, "slot": 40}],
                        "else": [{"action": "message", "bank": 80, "slot": 39}],
                    }
                ],
            },
        },
        # Sector 66 (0x42) id 4: FUN_10b8443a displays bank 86 slot 11 and
        # triggers outdoor encounter group 2 for marker id 54.
        "66": {
            "4": {"messages": [[86, 0xB]], "encounter": 2},
        },
        # Sector 10 id 2: dialog node 436 then bank 80 slot 42 and group 3.
        "10": {
            "2": {
                "dialog_node": 436,
                "condition": {"dialog_result": {"op": ">", "value": 1}},
                "actions": [
                    {"action": "message", "bank": 80, "slot": 42},
                    {"action": "encounter", "encounter": 3},
                ],
            },
        },
        # Sector 32 ids 4-7 all follow dialog node 491 and show different text.
        "32": {
            "4": {
                "dialog_node": 491,
                "condition": {"dialog_result": {"op": ">", "value": 1}},
                "actions": [{"action": "message", "bank": 83, "slot": 36}],
            },
            "5": {
                "dialog_node": 491,
                "condition": {"dialog_result": {"op": ">", "value": 1}},
                "actions": [{"action": "message", "bank": 83, "slot": 37}],
            },
            "6": {
                "dialog_node": 491,
                "condition": {"dialog_result": {"op": ">", "value": 1}},
                "actions": [
                    {"action": "message", "bank": 83, "slot": 38},
                    {"action": "encounter", "encounter": 2},
                ],
            },
            "7": {
                "dialog_node": 491,
                "condition": {"dialog_result": {"op": ">", "value": 1}},
                "actions": [
                    {"action": "message", "bank": 83, "slot": 38},
                    {"action": "encounter", "encounter": 2},
                ],
            },
        },
        # Sector 54 ids 11/12: dialog node 532, result 1 shows bank 85
        # slot 4 (the time-independent branch).
        "54": {
            "11": {
                "dialog_node": 532,
                "condition": {"dialog_result": {"op": ">", "value": 1}},
                "actions": [{"action": "message", "bank": 85, "slot": 4}],
            },
            "12": {
                "dialog_node": 532,
                "condition": {"dialog_result": {"op": ">", "value": 1}},
                "actions": [{"action": "message", "bank": 85, "slot": 4}],
            },
        },
        # Sector 50 (0x32) id 6: 10d8:00ec selector 395 with dialog node 531.
        "50": {
            "6": {
                "actions": [
                    {"action": "show", "node": 531},
                    {"action": "item", "item": 395},
                ],
            },
            "14": {"actions": [{"action": "change_ter", "x": 39, "y": 21, "ter": 91}]},
            "15": {"actions": [{"action": "change_ter", "x": 39, "y": 19, "ter": 91}]},
            "16": {"actions": [{"action": "change_ter", "x": 41, "y": 19, "ter": 91}]},
        },
        # Sector 84 (0x54) id 5: func_0x10d80044(slot1=0x3e, slot2=0, bank 84)
        # Sector 84 id 11: when 1150:849b is clear, display bank 88 slots 60/65.
        "84": {
            "2": {
                "dialog_node": 607,
                "condition": {"dialog_result": {"op": ">", "value": 1}},
                "actions": [{"action": "message", "bank": 88, "slot": 0x3A}],
            },
            "3": {
                "dialog_node": 610,
                "condition": {"dialog_result": {"op": ">", "value": 1}},
                "actions": [
                    {"action": "message", "bank": 88, "slot": 0x3D},
                    {"action": "encounter", "encounter": 2},
                ],
            },
            "4": {
                "dialog_node": 609,
                "condition": {"dialog_result": {"op": ">", "value": 1}},
                "actions": [
                    {"action": "message", "bank": 88, "slot": 0x3D},
                    {"action": "encounter", "encounter": 1},
                ],
            },
            "5": {"messages": [[88, 0x3E]]},
            "11": {
                "condition": {
                    "sdf_eq": {"row": 347, "col": 5, "value": 0},
                },
                "actions": [
                    {"action": "message", "bank": 88, "slot": 0x3C},
                    {"action": "message", "bank": 88, "slot": 0x41},
                ],
            },
        },
        # Sector 70 id 11: dialog node 568, result 2 gives bank 87 slot 15
        # and 50 HP.
        "70": {
            "11": {
                "dialog_node": 568,
                "condition": {"dialog_result": {"op": "==", "value": 2}},
                "actions": [
                    {"action": "message", "bank": 87, "slot": 15},
                    {"action": "hp", "hp": 50},
                ],
            },
        },
        # Sector 83 id 11: dialog node 602, result 2 gives bank 88 slot 49.
        # Sector 83 id 14: dialog node 603, result 2 gives bank 88 slot 52.
        "83": {
            "11": {
                "dialog_node": 602,
                "condition": {"dialog_result": {"op": "==", "value": 2}},
                "actions": [{"action": "message", "bank": 88, "slot": 0x31}],
            },
            "14": {
                "dialog_node": 603,
                "condition": {"dialog_result": {"op": "==", "value": 2}},
                "actions": [{"action": "message", "bank": 88, "slot": 0x34}],
            },
        },
        # Sector 85 ids 11/12: dialog node 611, result 1 gives bank 88 slot 71.
        "85": {
            "11": {
                "dialog_node": 611,
                "condition": {"dialog_result": {"op": ">", "value": 1}},
                "actions": [{"action": "message", "bank": 88, "slot": 0x47}],
            },
            "12": {
                "dialog_node": 611,
                "condition": {"dialog_result": {"op": ">", "value": 1}},
                "actions": [{"action": "message", "bank": 88, "slot": 0x47}],
            },
        },
        # Sector 89 (0x59) id 2: dialog node 622 plus 400 gold reward.
        # Sector 89 id 3: dialog node 576.
        # Sector 89 id 4: func_0x10d80044(slot1=5, slot2=6, bank 88)
        # Sector 89 id 5: func_0x10b8443a(bank 88, 7, 8, group 0, marker 51)
        "89": {
            "2": {
                "actions": [
                    {"action": "show", "node": 622},
                    {"action": "gold", "gold": 400},
                ],
            },
            "3": {"actions": [{"action": "show", "node": 576}]},
            "4": {"messages": [[88, 5], [88, 6]]},
            "5": {"messages": [[88, 7], [88, 8]], "encounter": 0},
        },
    }
}


if __name__ == "__main__":
    OUT.write_text(json.dumps(EVENTS, indent=2) + "\n", encoding="utf-8")
    print(f"wrote {OUT}")
