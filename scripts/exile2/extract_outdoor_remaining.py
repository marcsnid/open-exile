#!/usr/bin/env python3
"""Add the remaining decoded Exile II outdoor special events.

Each rule comes from the original handler bodies in FUN_1048_0044
(sectors 0..24) and FUN_1050_00f9 (sectors 26..55).  The handler switch
uses param_3 as the special id; conditions and state writes that the
generic extractor could not infer are lowered as XML branch actions here.
"""
from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import exile2_format as ex2


def native_sdf(offset: int) -> tuple[int, int]:
    if not 0x5C <= offset < 0xF34:
        raise ValueError(f"offset 0x{offset:x} is outside the SDF bank")
    word = (offset - 0x5C) // 2
    return word // 10, word % 10


def sdf(offset: int, value: int) -> dict:
    row, col = native_sdf(offset)
    return {"action": "set_sdf", "row": row, "col": col, "value": value}


def cond_sdf(offset: int, value: int, not_equal: bool = False) -> dict:
    row, col = native_sdf(offset)
    fields = {"row": row, "col": col, "value": value}
    if not_equal:
        fields["not"] = True
    return {"sdf_eq": fields}


def cond_sdf_cmp(offset: int, op: str, value: int) -> dict:
    row, col = native_sdf(offset)
    return {"sdf_cmp": {"row": row, "col": col, "op": op, "value": value}}


def branch(condition: dict, then: list, otherwise: list | None = None) -> dict:
    return {
        "action": "branch",
        "condition": condition,
        "then": then,
        "else": otherwise or [],
    }


def resource_nodes(game_dir: Path) -> dict[int, int]:
    exe = (game_dir / "EXILE2.EXE").read_bytes()
    resources = ex2.read_ne_resources(exe).get(0x8005, [])
    return {rid & 0x7FFF: index for index, (_o, _l, rid) in enumerate(resources)}


def build_rules(nodes: dict[int, int]) -> dict[tuple[int, int], list[dict]]:
    def show(rid: int) -> dict:
        return {"action": "show", "node": nodes[rid]}

    def message(sid: int) -> dict:
        return {"action": "message", "string_id": sid}

    rules: dict[tuple[int, int], list[dict]] = {}

    # Sector 7 sids 1 and 3: a one-shot ambush dialog, keyed by the SDF
    # word at 1138:0b10 + sid*2.
    for sid, dialog_rid in ((1, 0xFE7), (3, 0xFE6)):
        offset = 0xB10 + sid * 2
        rules[(7, sid)] = [
            branch(cond_sdf(offset, 0), [
                sdf(offset, 20),
                show(dialog_rid),
            ])
        ]

    # Sector 8 sid 1: message depends on SDF 1138:079e.
    rules[(8, 1)] = [
        branch(cond_sdf_cmp(0x79E, "<", 1),
               [message(3042)], [message(3041)])
    ]

    # Sector 15 sids 3..6: living-PC-count dialog choice.  Accepting the
    # harvest adds food and sets the per-sid cooldown/picked marker.
    for sid in (3, 4, 5, 6):
        if sid == 3:
            first = show(0x1038)
            second = show(0x1036)
            taken = [
                sdf(0xBB6, 20),
                {"action": "food", "amount": 50},
            ]
        else:
            first = show(0x1037)
            second = show(0x1036)
            taken = [
                sdf(0xBB0 + sid * 2, 20),
                sdf(0xBAE, 100),
                {"action": "food", "amount": 10},
            ]
        rules[(15, sid)] = [
            branch({"party_size": {"op": "==", "value": 1}}, [first], [second]),
            branch({"dialog_result": {"op": "==", "value": 2}}, taken),
        ]

    # Sector 20 sid 3: claim the altar and trigger the next event.
    rules[(20, 3)] = [sdf(0xC14 + 3 * 2, 20), message(3034)]

    # Sector 21 sid 1: reward 100 gold for the NPC quest, then advance state.
    rules[(21, 1)] = [
        show(0x1072),
        branch({"dialog_result": {"op": "!=", "value": 1}}, [
            sdf(0xC2A, 20),
            {"action": "gold", "amount": 100},
        ]),
    ]

    # Sector 24 sid 5: the easter egg log line.
    rules[(24, 5)] = [{"action": "log_message", "text": "EasTer Egg"}]

    # Sector 34 sid 1: dialogue reward only while the party is alive.
    rules[(34, 1)] = [
        branch({"party_size": {"op": ">=", "value": 1}}, [
            show(0x10F4),
            branch({"dialog_result": {"op": "!=", "value": 1}}, [
                sdf(0xD2E, 20),
            ]),
        ])
    ]

    # Sector 37 sid 2: the ivory charm reward dialogue.
    rules[(37, 2)] = [
        show(0x1112),
        branch({"dialog_result": {"op": "!=", "value": 1}}, [
            sdf(0xD6C, 20),
        ]),
    ]

    # Sector 39 sid 1: a 50% chance to disease a random PC.
    rules[(39, 1)] = [
        branch({"random": {"percent": 50}}, [
            {"action": "select_random_pc"},
            {"action": "status", "status": 7, "strength": 2, "harm": True},
        ])
    ]

    # Sector 39 sid 2: necklace reward dialogue.
    rules[(39, 2)] = [
        show(0x1126),
        branch({"dialog_result": {"op": "==", "value": 2}}, [
            show(0x1127),
            sdf(0xD90 + 2 * 2, 20),
        ]),
    ]

    # Sector 40 sid 7: first-time cave-mouth message.
    rules[(40, 7)] = [
        branch(cond_sdf(0xDA4 + 7 * 2, 0), [
            message(3056),
            sdf(0xDA4 + 7 * 2, 20),
        ])
    ]

    # Sector 44 sid 4: Silverlocke's hut.
    rules[(44, 4)] = [show(0x115C)]

    # Sector 45 sids 8, 11 and 14.
    rules[(45, 8)] = [show(0x1165)]
    rules[(45, 11)] = [show(0x1162)]
    rules[(45, 14)] = [
        show(0x1165),
        branch({"dialog_result": {"op": "==", "value": 2}}, [
            {"action": "heal", "amount": 20},
            {"action": "sp", "amount": 10},
        ]),
    ]

    # Sector 47: the chain platform puzzle.
    rules[(47, 1)] = [
        show(0x1176),
        branch({"dialog_result": {"op": "==", "value": 2}}, [
            show(0x1177),
            sdf(0xE32, 20),
        ]),
    ]
    for sid in (2, 3, 4):
        rules[(47, sid)] = [
            show(0x117B),
            branch({"dialog_result": {"op": "!=", "value": 1}}, [
                sdf(0xE30 + sid * 2, 20),
            ]),
        ]
    for sid, dest_y in ((11, 8), (12, 1)):
        rules[(47, sid)] = [
            branch(cond_sdf(0xE32, 0), [show(0x1178)], [show(0x1179)]),
            branch({"dialog_result": {"op": "==", "value": 2}}, [
                show(0x117A),
                {"action": "set_sector", "sector_x": 7, "sector_y": 5,
                 "x": 16, "y": dest_y},
            ]),
        ]

    # Sector 52: the hidden flower/item dialogs.
    rules[(52, 1)] = [show(0x11A8)]
    rules[(52, 8)] = [show(0x11AA)]

    # Sector 53: the ruined village and crypt dialogs.
    rules[(53, 1)] = [
        show(0x11B2),
        branch({"dialog_result": {"op": "==", "value": 2}}, [show(0x11B3)]),
    ]
    rules[(53, 2)] = [
        show(0x11B2),
        branch({"dialog_result": {"op": "==", "value": 2}}, [
            show(0x11B4),
            sdf(0xEAC, 20),
        ]),
    ]
    rules[(53, 3)] = [
        show(0x11B6),
        branch({"dialog_result": {"op": "!=", "value": 1}}, [
            sdf(0xEAE, 20),
        ]),
    ]

    return rules


def apply(data: dict, rules: dict[tuple[int, int], list[dict]]) -> int:
    outdoor = data.setdefault("outdoor_events", {})
    added = 0
    for (sector, sid), actions in sorted(rules.items()):
        sector_events = outdoor.setdefault(str(sector), {})
        if sector_events.get(str(sid)) != actions:
            sector_events[str(sid)] = actions
            added += 1
    return added


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--game-dir", type=Path, default=Path("build/exile2-game"))
    parser.add_argument(
        "--json", type=Path, default=Path("scripts/exile2/town_events.json")
    )
    parser.add_argument("--apply", action="store_true")
    args = parser.parse_args()
    data = json.loads(args.json.read_text(encoding="utf-8"))
    nodes = resource_nodes(args.game_dir)
    rules = build_rules(nodes)
    added = apply(data, rules)
    if args.apply and added:
        args.json.write_text(json.dumps(data, indent=2) + "\n", encoding="utf-8")
    print(f"summary: rules={len(rules)} added={added} applied={str(args.apply).lower()}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
