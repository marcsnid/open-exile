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
        # Sector 66 (0x42) id 4: FUN_10b8443a displays bank 86 slot 11 and
        # triggers outdoor encounter group 2 for marker id 54.
        "66": {
            "4": {"messages": [[86, 0xB]], "encounter": 2},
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
