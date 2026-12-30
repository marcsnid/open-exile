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
# Branch audit rules; evidence and handler case instruction addresses are in
# /tmp/exile3-branch-rules.md. Decoded rules: /tmp/exile3-branch-rules.json.
BRANCH_RULES: dict[str, dict[str, Any]] = {
    "22/2": {
        "condition": {"dialog_result": {"op": ">", "value": 1}},
        "actions": [
            {"action": "show", "node": 134},
            {
                "action": "branch",
                "condition": {
                    "sdf_eq": {"row": 342, "col": 2, "value": 0},
                },
                "then": [
                    {"action": "local_message", "slot": 31},
                    {"action": "hp", "value": 20},
                ],
                "else": [
                    {
                        "action": "branch",
                        "condition": {
                            "sdf_cmp": {
                                "row": 342, "col": 2, "op": "<", "value": 10,
                            },
                        },
                        "then": [
                            {
                                "action": "branch",
                                "condition": {"random": {"percent": 50}},
                                "then": [
                                    {"action": "local_message", "slot": 32},
                                    {
                                        "action": "damage",
                                        "dice": 1,
                                        "sides": 1,
                                        "bonus": 19,
                                        "type": 4,
                                    },
                                ],
                                "else": [
                                    {"action": "local_message", "slot": 31},
                                    {"action": "hp", "value": 20},
                                ],
                            },
                        ],
                        "else": [
                            {"action": "local_message", "slot": 33},
                        ],
                    },
                ],
            },
        ],
    },
    "23/9": {
        "condition": {"dialog_result": {"op": ">", "value": 1}},
        "actions": [
            {"action": "show", "node": 147},
            {
                "action": "branch",
                "condition": {
                    "sdf_eq": {"row": 342, "col": 3, "value": 0},
                },
                "then": [
                    {"action": "local_message", "slot": 61},
                    {"action": "sp", "value": 20},
                ],
                "else": [
                    {
                        "action": "branch",
                        "condition": {
                            "sdf_cmp": {
                                "row": 342, "col": 3, "op": "<", "value": 10,
                            },
                        },
                        "then": [
                            {
                                "action": "branch",
                                "condition": {"random": {"percent": 50}},
                                "then": [
                                    {"action": "local_message", "slot": 62},
                                    {
                                        "action": "damage",
                                        "dice": 1,
                                        "sides": 1,
                                        "bonus": 19,
                                        "type": 4,
                                    },
                                ],
                                "else": [
                                    {"action": "local_message", "slot": 61},
                                    {"action": "sp", "value": 20},
                                ],
                            },
                        ],
                        "else": [
                            {"action": "local_message", "slot": 63},
                        ],
                    },
                ],
            },
        ],
    },
    "25/3": {
        "condition": None,
        "actions": [
            {
                "action": "branch",
                "condition": {
                    "sdf_eq": {"row": 342, "col": 5, "value": 0},
                },
                "then": [
                    {"action": "show", "node": 162},
                    {"action": "give_item", "item": 335},
                    {"action": "local_message", "slot": 22},
                    {"action": "activate", "code": 201},
                ],
                "else": [
                    {"action": "show", "node": 163},
                    {
                        "action": "branch",
                        "condition": {"dialog_result": {"op": ">", "value": 1}},
                        "then": [
                            {
                                "action": "branch",
                                "condition": {
                                    "sdf_eq": {
                                        "row": 342, "col": 19, "value": 0,
                                    },
                                },
                                "then": [
                                    {"action": "local_message", "slot": 17},
                                    {
                                        "action": "set_sdf",
                                        "row": 342, "col": 19, "value": 1,
                                    },
                                    {"action": "sp", "value": 40},
                                    {"action": "hp", "value": 60},
                                ],
                                "else": [
                                    {"action": "local_message", "slot": 18},
                                ],
                            },
                        ],
                        "else": [],
                    },
                ],
            },
        ],
    },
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
    "4/21": {
        "condition": {
            "dialog_result": {"op": ">", "value": 1},
        },
        "actions": [
            {"action": "show", "node": 102},
            {
                "action": "branch",
                "condition": {
                    "sdf_eq": {"row": 342, "col": 0, "value": 3},
                },
                "then": [
                    {"action": "local_message", "slot": 27},
                    {"action": "hp", "value": 200},
                ],
                "else": [
                    {"action": "local_message", "slot": 22},
                ],
            },
        ],
    },
    "5/21": {
        "condition": {
            "dialog_result": {"op": ">", "value": 1},
        },
        "actions": [
            {"action": "show", "node": 102},
            {
                "action": "branch",
                "condition": {
                    "sdf_eq": {"row": 342, "col": 0, "value": 3},
                },
                "then": [
                    {"action": "local_message", "slot": 27},
                    {"action": "hp", "value": 200},
                ],
                "else": [
                    {"action": "local_message", "slot": 22},
                ],
            },
        ],
    },
    "6/21": {
        "condition": {
            "dialog_result": {"op": ">", "value": 1},
        },
        "actions": [
            {"action": "show", "node": 102},
            {
                "action": "branch",
                "condition": {
                    "sdf_eq": {"row": 342, "col": 0, "value": 3},
                },
                "then": [
                    {"action": "local_message", "slot": 27},
                    {"action": "hp", "value": 200},
                ],
                "else": [
                    {"action": "local_message", "slot": 22},
                ],
            },
        ],
    },
    "7/21": {
        "condition": {
            "dialog_result": {"op": ">", "value": 1},
        },
        "actions": [
            {"action": "show", "node": 102},
            {
                "action": "branch",
                "condition": {
                    "sdf_eq": {"row": 342, "col": 0, "value": 3},
                },
                "then": [
                    {"action": "local_message", "slot": 27},
                    {"action": "hp", "value": 200},
                ],
                "else": [
                    {"action": "local_message", "slot": 22},
                ],
            },
        ],
    },
    "16/21": {
        "condition": None,
        "actions": [
            {
                "action": "branch",
                "condition": {
                    "skill": {"stat": "mage_lore", "op": ">=", "value": 12},
                },
                "then": [
                    {"action": "local_message", "slot": 10},
                    {"action": "spell", "school": "mage", "spell": 51},
                ],
                "else": [
                    {"action": "local_message", "slot": 28},
                ],
            },
        ],
    },
    "17/21": {
        "condition": None,
        "actions": [
            {
                "action": "branch",
                "condition": {
                    "skill": {"stat": "mage_lore", "op": ">=", "value": 12},
                },
                "then": [
                    {"action": "local_message", "slot": 10},
                    {"action": "spell", "school": "mage", "spell": 51},
                ],
                "else": [
                    {"action": "local_message", "slot": 28},
                ],
            },
        ],
    },
    "18/21": {
        "condition": None,
        "actions": [
            {
                "action": "branch",
                "condition": {
                    "skill": {"stat": "mage_lore", "op": ">=", "value": 12},
                },
                "then": [
                    {"action": "local_message", "slot": 10},
                    {"action": "spell", "school": "mage", "spell": 51},
                ],
                "else": [
                    {"action": "local_message", "slot": 28},
                ],
            },
        ],
    },
    "19/21": {
        "condition": None,
        "actions": [
            {
                "action": "branch",
                "condition": {
                    "skill": {"stat": "mage_lore", "op": ">=", "value": 12},
                },
                "then": [
                    {"action": "local_message", "slot": 10},
                    {"action": "spell", "school": "mage", "spell": 51},
                ],
                "else": [
                    {"action": "local_message", "slot": 28},
                ],
            },
        ],
    },
    "16/22": {
        "condition": None,
        "actions": [
            {
                "action": "branch",
                "condition": {
                    "skill": {"stat": "mage_lore", "op": ">=", "value": 17},
                },
                "then": [
                    {"action": "local_message", "slot": 12},
                    {"action": "spell", "school": "mage", "spell": 56},
                ],
                "else": [
                    {"action": "local_message", "slot": 28},
                ],
            },
        ],
    },
    "17/22": {
        "condition": None,
        "actions": [
            {
                "action": "branch",
                "condition": {
                    "skill": {"stat": "mage_lore", "op": ">=", "value": 17},
                },
                "then": [
                    {"action": "local_message", "slot": 12},
                    {"action": "spell", "school": "mage", "spell": 56},
                ],
                "else": [
                    {"action": "local_message", "slot": 28},
                ],
            },
        ],
    },
    "18/22": {
        "condition": None,
        "actions": [
            {
                "action": "branch",
                "condition": {
                    "skill": {"stat": "mage_lore", "op": ">=", "value": 17},
                },
                "then": [
                    {"action": "local_message", "slot": 12},
                    {"action": "spell", "school": "mage", "spell": 56},
                ],
                "else": [
                    {"action": "local_message", "slot": 28},
                ],
            },
        ],
    },
    "19/22": {
        "condition": None,
        "actions": [
            {
                "action": "branch",
                "condition": {
                    "skill": {"stat": "mage_lore", "op": ">=", "value": 17},
                },
                "then": [
                    {"action": "local_message", "slot": 12},
                    {"action": "spell", "school": "mage", "spell": 56},
                ],
                "else": [
                    {"action": "local_message", "slot": 28},
                ],
            },
        ],
    },
    "21/14": {
        "condition": {
            "dialog_result": {"op": "!=", "value": 1},
        },
        "actions": [
            {"action": "show", "node": 90},
            {
                "action": "branch",
                "condition": {
                    "skill": {"stat": "mage_lore", "op": ">=", "value": 7},
                },
                "then": [
                    {"action": "local_message", "slot": 11},
                    {"action": "spell", "school": "mage", "spell": 9},
                ],
                "else": [
                    {"action": "local_message", "slot": 10},
                ],
            },
        ],
    },
    "21/15": {
        "condition": {
            "dialog_result": {"op": "!=", "value": 1},
        },
        "actions": [
            {"action": "show", "node": 90},
            {
                "action": "branch",
                "condition": {
                    "skill": {"stat": "mage_lore", "op": ">=", "value": 7},
                },
                "then": [
                    {"action": "local_message", "slot": 12},
                    {"action": "spell", "school": "priest", "spell": 6},
                ],
                "else": [
                    {"action": "local_message", "slot": 10},
                ],
            },
        ],
    },
    "24/15": {
        "condition": {
            "dialog_result": {"op": ">", "value": 1},
        },
        "actions": [
            {"action": "show", "node": 156},
            {
                "action": "branch",
                "condition": {
                    "skill": {"stat": "mage_lore", "op": ">=", "value": 14},
                },
                "then": [
                    {"action": "local_message", "slot": 81},
                    {"action": "spell", "school": "mage", "spell": 58},
                ],
                "else": [
                    {"action": "local_message", "slot": 82},
                ],
            },
        ],
    },
    "25/15": {
        "condition": {
            "dialog_result": {"op": ">", "value": 1},
        },
        "actions": [
            {"action": "show", "node": 156},
            {
                "action": "branch",
                "condition": {
                    "skill": {"stat": "mage_lore", "op": ">=", "value": 14},
                },
                "then": [
                    {"action": "local_message", "slot": 81},
                    {"action": "spell", "school": "mage", "spell": 58},
                ],
                "else": [
                    {"action": "local_message", "slot": 82},
                ],
            },
        ],
    },
    "29/11": {
        "condition": {
            "dialog_result": {"op": ">", "value": 1},
        },
        "actions": [
            {"action": "show", "node": 192},
            {
                "action": "branch",
                "condition": {
                    "skill": {"stat": "mage_lore", "op": ">=", "value": 10},
                },
                "then": [
                    {"action": "local_message", "slot": 77},
                    {"action": "spell", "school": "priest", "spell": 59},
                    {"action": "spell", "school": "priest", "spell": 61},
                ],
                "else": [
                    {"action": "local_message", "slot": 76},
                ],
            },
        ],
    },
    "33/23": {
        "condition": None,
        "actions": [
            {
                "action": "branch",
                "condition": {
                    "skill": {"stat": "mage_lore", "op": ">=", "value": 12},
                },
                "then": [
                    {"action": "local_message", "slot": 23},
                    {"action": "spell", "school": "priest", "spell": 57},
                ],
                "else": [
                    {"action": "local_message", "slot": 25},
                ],
            },
        ],
    },
    "33/24": {
        "condition": None,
        "actions": [
            {
                "action": "branch",
                "condition": {
                    "skill": {"stat": "mage_lore", "op": ">=", "value": 20},
                },
                "then": [
                    {"action": "local_message", "slot": 24},
                    {"action": "spell", "school": "mage", "spell": 52},
                ],
                "else": [
                    {"action": "local_message", "slot": 25},
                ],
            },
        ],
    },
    "41/11": {
        "condition": {
            "dialog_result": {"op": "==", "value": 2},
        },
        "actions": [
            {"action": "show", "node": 251},
            {
                "action": "branch",
                "condition": {
                    "skill": {"stat": "mage_lore", "op": ">=", "value": 15},
                },
                "then": [
                    {"action": "local_message", "slot": 36},
                    {"action": "spell", "school": "mage", "spell": 55},
                ],
                "else": [
                    {"action": "local_message", "slot": 35},
                ],
            },
        ],
    },
    "46/20": {
        "condition": {
            "dialog_result": {"op": ">", "value": 1},
        },
        "actions": [
            {"action": "show", "node": 271},
            {
                "action": "branch",
                "condition": {
                    "skill": {"stat": "mage_lore", "op": ">=", "value": 8},
                },
                "then": [
                    {"action": "local_message", "slot": 107},
                    {"action": "spell", "school": "mage", "spell": 26},
                ],
                "else": [
                    {"action": "local_message", "slot": 106},
                ],
            },
        ],
    },
    "52/18": {
        "condition": {
            "dialog_result": {"op": ">", "value": 1},
        },
        "actions": [
            {"action": "show", "node": 290},
            {
                "action": "branch",
                "condition": {
                    "skill": {"stat": "mage_lore", "op": ">=", "value": 10},
                },
                "then": [
                    {"action": "local_message", "slot": 20},
                    {"action": "spell", "school": "mage", "spell": 51},
                ],
                "else": [
                    {"action": "local_message", "slot": 19},
                ],
            },
        ],
    },
    "52/19": {
        "condition": {
            "dialog_result": {"op": ">", "value": 1},
        },
        "actions": [
            {"action": "show", "node": 290},
            {
                "action": "branch",
                "condition": {
                    "skill": {"stat": "mage_lore", "op": ">=", "value": 10},
                },
                "then": [
                    {"action": "local_message", "slot": 21},
                    {"action": "spell", "school": "mage", "spell": 59},
                ],
                "else": [
                    {"action": "local_message", "slot": 19},
                ],
            },
        ],
    },
    "73/16": {
        "condition": None,
        "actions": [
            {
                "action": "branch",
                "condition": {
                    "skill": {"stat": "mage_lore", "op": ">=", "value": 13},
                },
                "then": [
                    {"action": "local_message", "slot": 61},
                    {"action": "spell", "school": "priest", "spell": 60},
                ],
                "else": [
                    {"action": "local_message", "slot": 62},
                ],
            },
        ],
    },
    "73/17": {
        "condition": None,
        "actions": [
            {
                "action": "branch",
                "condition": {
                    "skill": {"stat": "mage_lore", "op": ">=", "value": 17},
                },
                "then": [
                    {"action": "local_message", "slot": 63},
                    {"action": "spell", "school": "mage", "spell": 61},
                ],
                "else": [
                    {"action": "local_message", "slot": 62},
                ],
            },
        ],
    },
    "91/14": {
        "condition": {
            "dialog_result": {"op": ">", "value": 1},
        },
        "actions": [
            {"action": "show", "node": 346},
            {
                "action": "branch",
                "condition": {
                    "sdf_eq": {"row": 342, "col": 0, "value": 3},
                },
                "then": [
                    {
                        "action": "branch",
                        "condition": {
                            "skill": {"stat": "mage_lore", "op": ">=", "value": 0},
                        },
                        "then": [
                            {"action": "local_message", "slot": 14},
                            {"action": "spell", "school": "priest", "spell": 30},
                            {"action": "spell", "school": "priest", "spell": 31},
                            {"action": "spell", "school": "priest", "spell": 32},
                            {"action": "spell", "school": "priest", "spell": 33},
                            {"action": "spell", "school": "priest", "spell": 34},
                        ],
                        "else": [
                            {"action": "local_message", "slot": 13},
                        ],
                    },
                ],
                "else": [
                    {"action": "local_message", "slot": 12},
                ],
            },
        ],
    },
    "91/15": {
        "condition": {
            "dialog_result": {"op": ">", "value": 1},
        },
        "actions": [
            {"action": "show", "node": 346},
            {
                "action": "branch",
                "condition": {
                    "sdf_eq": {"row": 342, "col": 0, "value": 3},
                },
                "then": [
                    {
                        "action": "branch",
                        "condition": {
                            "skill": {"stat": "mage_lore", "op": ">=", "value": 7},
                        },
                        "then": [
                            {"action": "local_message", "slot": 14},
                            {"action": "spell", "school": "priest", "spell": 38},
                            {"action": "spell", "school": "priest", "spell": 39},
                            {"action": "spell", "school": "priest", "spell": 40},
                            {"action": "spell", "school": "priest", "spell": 41},
                            {"action": "spell", "school": "priest", "spell": 42},
                        ],
                        "else": [
                            {"action": "local_message", "slot": 13},
                        ],
                    },
                ],
                "else": [
                    {"action": "local_message", "slot": 12},
                ],
            },
        ],
    },
    "91/16": {
        "condition": {
            "dialog_result": {"op": ">", "value": 1},
        },
        "actions": [
            {"action": "show", "node": 346},
            {
                "action": "branch",
                "condition": {
                    "sdf_eq": {"row": 342, "col": 0, "value": 3},
                },
                "then": [
                    {
                        "action": "branch",
                        "condition": {
                            "skill": {"stat": "mage_lore", "op": ">=", "value": 14},
                        },
                        "then": [
                            {"action": "local_message", "slot": 14},
                            {"action": "spell", "school": "priest", "spell": 46},
                            {"action": "spell", "school": "priest", "spell": 47},
                            {"action": "spell", "school": "priest", "spell": 48},
                            {"action": "spell", "school": "priest", "spell": 49},
                            {"action": "spell", "school": "priest", "spell": 50},
                        ],
                        "else": [
                            {"action": "local_message", "slot": 13},
                        ],
                    },
                ],
                "else": [
                    {"action": "local_message", "slot": 12},
                ],
            },
        ],
    },
    "91/17": {
        "condition": {
            "dialog_result": {"op": ">", "value": 1},
        },
        "actions": [
            {"action": "show", "node": 346},
            {
                "action": "branch",
                "condition": {
                    "sdf_eq": {"row": 342, "col": 0, "value": 3},
                },
                "then": [
                    {
                        "action": "branch",
                        "condition": {
                            "skill": {"stat": "mage_lore", "op": ">=", "value": 21},
                        },
                        "then": [
                            {"action": "local_message", "slot": 14},
                            {"action": "spell", "school": "priest", "spell": 54},
                            {"action": "spell", "school": "priest", "spell": 55},
                            {"action": "spell", "school": "priest", "spell": 56},
                            {"action": "spell", "school": "priest", "spell": 57},
                            {"action": "spell", "school": "priest", "spell": 58},
                        ],
                        "else": [
                            {"action": "local_message", "slot": 13},
                        ],
                    },
                ],
                "else": [
                    {"action": "local_message", "slot": 12},
                ],
            },
        ],
    },
    "105/21": {
        "condition": None,
        "actions": [
            {
                "action": "branch",
                "condition": {
                    "skill": {"stat": "mage_lore", "op": ">=", "value": 15},
                },
                "then": [
                    {"action": "local_message", "slot": 29},
                    {"action": "spell", "school": "priest", "spell": 58},
                ],
                "else": [
                    {"action": "local_message", "slot": 40},
                ],
            },
        ],
    },
    "105/24": {
        "condition": None,
        "actions": [
            {
                "action": "branch",
                "condition": {
                    "skill": {"stat": "mage_lore", "op": ">=", "value": 12},
                },
                "then": [
                    {"action": "local_message", "slot": 33},
                    {"action": "spell", "school": "priest", "spell": 55},
                ],
                "else": [
                    {"action": "local_message", "slot": 40},
                ],
            },
        ],
    },
    "163/14": {
        "condition": None,
        "actions": [
            {
                "action": "branch",
                "condition": {
                    "skill": {"stat": "mage_lore", "op": ">=", "value": 14},
                },
                "then": [
                    {"action": "local_message", "slot": 3},
                    {"action": "spell", "school": "mage", "spell": 53},
                ],
                "else": [
                    {"action": "local_message", "slot": 2},
                ],
            },
        ],
    },
    "171/14": {
        "condition": None,
        "actions": [
            {
                "action": "branch",
                "condition": {
                    "skill": {"stat": "mage_lore", "op": ">=", "value": 14},
                },
                "then": [
                    {"action": "local_message", "slot": 3},
                    {"action": "spell", "school": "mage", "spell": 53},
                ],
                "else": [
                    {"action": "local_message", "slot": 2},
                ],
            },
        ],
    },
    "163/15": {
        "condition": None,
        "actions": [
            {
                "action": "branch",
                "condition": {
                    "skill": {"stat": "mage_lore", "op": ">=", "value": 16},
                },
                "then": [
                    {"action": "local_message", "slot": 4},
                    {"action": "spell", "school": "priest", "spell": 40},
                ],
                "else": [
                    {"action": "local_message", "slot": 2},
                ],
            },
        ],
    },
    "171/15": {
        "condition": None,
        "actions": [
            {
                "action": "branch",
                "condition": {
                    "skill": {"stat": "mage_lore", "op": ">=", "value": 16},
                },
                "then": [
                    {"action": "local_message", "slot": 4},
                    {"action": "spell", "school": "priest", "spell": 40},
                ],
                "else": [
                    {"action": "local_message", "slot": 2},
                ],
            },
        ],
    },
    "163/16": {
        "condition": None,
        "actions": [
            {
                "action": "branch",
                "condition": {
                    "skill": {"stat": "mage_lore", "op": ">=", "value": 9},
                },
                "then": [
                    {"action": "local_message", "slot": 5},
                    {"action": "spell", "school": "mage", "spell": 6},
                ],
                "else": [
                    {"action": "local_message", "slot": 2},
                ],
            },
        ],
    },
    "171/16": {
        "condition": None,
        "actions": [
            {
                "action": "branch",
                "condition": {
                    "skill": {"stat": "mage_lore", "op": ">=", "value": 9},
                },
                "then": [
                    {"action": "local_message", "slot": 5},
                    {"action": "spell", "school": "mage", "spell": 6},
                ],
                "else": [
                    {"action": "local_message", "slot": 2},
                ],
            },
        ],
    },
    "163/18": {
        "condition": None,
        "actions": [
            {
                "action": "branch",
                "condition": {
                    "skill": {"stat": "mage_lore", "op": ">=", "value": 20},
                },
                "then": [
                    {"action": "local_message", "slot": 7},
                    {"action": "spell", "school": "priest", "spell": 54},
                ],
                "else": [
                    {"action": "local_message", "slot": 2},
                ],
            },
        ],
    },
    "171/18": {
        "condition": None,
        "actions": [
            {
                "action": "branch",
                "condition": {
                    "skill": {"stat": "mage_lore", "op": ">=", "value": 20},
                },
                "then": [
                    {"action": "local_message", "slot": 7},
                    {"action": "spell", "school": "priest", "spell": 54},
                ],
                "else": [
                    {"action": "local_message", "slot": 2},
                ],
            },
        ],
    },
    "164/2": {
        "condition": None,
        "actions": [
            {"action": "local_message", "slot": 13},
            {
                "action": "branch",
                "condition": {
                    "skill": {"stat": "mage_lore", "op": ">=", "value": 15},
                },
                "then": [
                    {"action": "local_message", "slot": 14},
                    {"action": "spell", "school": "priest", "spell": 56},
                ],
                "else": [
                    {"action": "local_message", "slot": 15},
                ],
            },
        ],
    },
    "165/2": {
        "condition": None,
        "actions": [
            {"action": "local_message", "slot": 13},
            {
                "action": "branch",
                "condition": {
                    "skill": {"stat": "mage_lore", "op": ">=", "value": 15},
                },
                "then": [
                    {"action": "local_message", "slot": 14},
                    {"action": "spell", "school": "priest", "spell": 56},
                ],
                "else": [
                    {"action": "local_message", "slot": 15},
                ],
            },
        ],
    },
    "166/2": {
        "condition": None,
        "actions": [
            {"action": "local_message", "slot": 13},
            {
                "action": "branch",
                "condition": {
                    "skill": {"stat": "mage_lore", "op": ">=", "value": 15},
                },
                "then": [
                    {"action": "local_message", "slot": 14},
                    {"action": "spell", "school": "priest", "spell": 56},
                ],
                "else": [
                    {"action": "local_message", "slot": 15},
                ],
            },
        ],
    },
    "173/3": {
        "condition": {
            "dialog_result": {"op": ">", "value": 1},
        },
        "actions": [
            {"action": "show", "node": 432},
            {
                "action": "branch",
                "condition": {
                    "sdf_eq": {"row": 341, "col": 7, "value": 0},
                },
                "then": [
                    {"action": "local_message", "slot": 22},
                ],
                "else": [
                    {"action": "local_message", "slot": 23},
                    {"action": "hp", "value": 80},
                    {"action": "sp", "value": 40},
                    {"action": "gold", "value": 500},
                ],
            },
        ],
    },
    "174/11": {
        "condition": None,
        "actions": [
            {
                "action": "branch",
                "condition": {
                    "skill": {"stat": "mage_lore", "op": ">=", "value": 20},
                },
                "then": [
                    {"action": "local_message", "slot": 13},
                    {"action": "spell", "school": "priest", "spell": 36},
                    {"action": "spell", "school": "priest", "spell": 37},
                ],
                "else": [
                    {"action": "local_message", "slot": 14},
                ],
            },
        ],
    },
    "175/11": {
        "condition": None,
        "actions": [
            {
                "action": "branch",
                "condition": {
                    "skill": {"stat": "mage_lore", "op": ">=", "value": 20},
                },
                "then": [
                    {"action": "local_message", "slot": 13},
                    {"action": "spell", "school": "priest", "spell": 36},
                    {"action": "spell", "school": "priest", "spell": 37},
                ],
                "else": [
                    {"action": "local_message", "slot": 14},
                ],
            },
        ],
    },
    "176/11": {
        "condition": None,
        "actions": [
            {
                "action": "branch",
                "condition": {
                    "skill": {"stat": "mage_lore", "op": ">=", "value": 20},
                },
                "then": [
                    {"action": "local_message", "slot": 13},
                    {"action": "spell", "school": "priest", "spell": 36},
                    {"action": "spell", "school": "priest", "spell": 37},
                ],
                "else": [
                    {"action": "local_message", "slot": 14},
                ],
            },
        ],
    },
    "177/11": {
        "condition": None,
        "actions": [
            {
                "action": "branch",
                "condition": {
                    "skill": {"stat": "mage_lore", "op": ">=", "value": 20},
                },
                "then": [
                    {"action": "local_message", "slot": 13},
                    {"action": "spell", "school": "priest", "spell": 36},
                    {"action": "spell", "school": "priest", "spell": 37},
                ],
                "else": [
                    {"action": "local_message", "slot": 14},
                ],
            },
        ],
    },
}


def apply_branches(data: dict[str, Any]) -> int:
    """Apply each rule only when its extracted data differs."""
    changed = 0
    state_byte_map = data.setdefault("state_byte_map", {})
    state_mapping = {"row": 342, "col": 19}
    if state_byte_map.get("1150:0182") != state_mapping:
        state_byte_map["1150:0182"] = state_mapping
        changed += 1
    for key, rule in BRANCH_RULES.items():
        town, sid = key.split("/")
        condition = data.setdefault("conditions", {}).setdefault(town, {})
        events = data.setdefault("events", {}).setdefault(town, {})
        if rule["condition"] is None:
            if sid in condition:
                del condition[sid]
                changed += 1
        elif condition.get(sid) != rule["condition"]:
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
