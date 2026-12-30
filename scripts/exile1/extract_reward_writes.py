#!/usr/bin/env python3
"""Add Exile I reward-helper writes and item grants to events."""
import argparse
import copy
import json
from pathlib import Path

CALLS_PATH = Path("/tmp/exile1-reward-calls.json")

# Audited FUN_1030_697e calls outside the supplied 24 entries. Gold uses
# code - 200 at 1030:6a0a-6a21; food uses code - 100 at 1030:69ef-6a04.
# Comments record the audited call site and reward code for each path.
ADDITIONAL_REWARD_WRITES = {
    "17/8": {"gold": 50},   # 1030:17ef, code 250
    "22/4": {"gold": 50},   # 1030:1d2a, code 250
    "31/2": {"gold": 80},   # 1030:2595, code 280
    "28/1": {"gold": 90},   # 1030:2fa5, code 290
    "75/1": {"gold": 80},   # 1030:6641, code 280
    "29/1": {"food": 1},    # 1030:21a7, code 101
    "22/5": {"food": 50},   # 1030:1d46, code 150
    "30/2": {"food": 50},   # 1030:2327, code 150
    "43/5": {"food": 50},   # 1030:3e3a, code 150
    "27/4": {"food": 75},   # 1030:2e7e, code 275
    "53/8": {"food": 15},   # 1030:48bd, code 271
}

# Audited FUN_1030_697e counter calls. Codes 300..399 increment the word at
# 10b8:(0x18ce + 2*code) by 1 (1030:6a27-6a41). Each rule mirrors that raw
# word into the SDF cell used by the converter.
COUNTER_RULES = {
    "7/1": {"code": 303, "row": 181, "col": 30},   # 1030:0696, 10b8:0x1b2c
    "28/3": {"code": 308, "row": 181, "col": 31},  # 1030:2ff5, 10b8:0x1b36
    "20/1": {"code": 312, "row": 181, "col": 32},  # 1030:1b05, 10b8:0x1b3e
}

TOWN_EVENT_REPEATABLE = {"52": ["14"]}

# Town 52/special 14 selects gold from [10, 20, 50, 500] using the raw
# word 10b8:1f72. The guard word 10b8:1f80 is mirrored at SDF 180,48;
# the index word is mirrored at SDF 181,35. Keep the branch in the event
# actions so the zero guard skips both dialogs and all reward writes.
TOWN_EVENT_BRANCH_RULES = {
    "52/14": {
        "word": "0010b8:1f72",
        "state": {
            "row": 181,
            "col": 35,
            "width": 2,
            "writer": "1030:4790",
            "note": "reward index word",
        },
        "events": [
            {
                "action": "branch",
                "condition": {
                    "sdf_eq": {"row": 180, "col": 48, "value": 0}
                },
                "then": [{"action": "show", "node": 411}],
                "else": [
                    {"action": "show", "node": 410},
                    {
                        "action": "branch",
                        "condition": {
                            "sdf_eq": {
                                "row": 181, "col": 35, "value": 0
                            }
                        },
                        "then": [{"action": "gold", "value": 10}],
                        "else": {
                            "action": "branch",
                            "condition": {
                                "sdf_eq": {
                                    "row": 181, "col": 35, "value": 1
                                }
                            },
                            "then": [{"action": "gold", "value": 20}],
                            "else": {
                                "action": "branch",
                                "condition": {
                                    "sdf_eq": {
                                        "row": 181,
                                        "col": 35,
                                        "value": 2,
                                    }
                                },
                                "then": [{"action": "gold", "value": 50}],
                                "else": {
                                    "action": "branch",
                                    "condition": {
                                        "sdf_eq": {
                                            "row": 181,
                                            "col": 35,
                                            "value": 3,
                                        }
                                    },
                                    "then": [
                                        {"action": "gold", "value": 500}
                                    ],
                                    "else": [],
                                },
                            },
                        },
                    },
                    {"action": "set_sdf", "row": 361, "col": 7, "value": 22},
                    {"action": "set_sdf", "row": 180, "col": 48, "value": 0},
                    {"action": "inc_sdf", "row": 181, "col": 35, "delta": 1},
                ],
            }
        ],
    }
}

# Audited FUN_1030_697e item grants. Names are the decoded full names from
# /tmp/exile1-item-grants.json; comments record the grant call sites.
ITEM_GRANT_RULES = {
    "6/5": "Jeweled goblet",    # 1030:03f4
    "8/8": "Lifesaver amulet",  # 1030:05bb
    "59/5": "Heartfinder",      # 1030:5073
    "71/1": "Airy chain mail",  # 1030:5fb1
    "71/2": "Holy mace",        # 1030:5fb1
    "75/2": "Silver gauntlets", # 1030:6689
}

# Audited FUN_1030_697e calls in /tmp/exile1-far-rewards.json.
# Item grants attempted by these callers are intentionally excluded here.
# Shared calls are expanded to their audited per-sid paths below.
OUTDOOR_WRITE_RULES = {
    "20/5": [{"food": 50}],  # 11:0cd8, code 150
    "18/6": [{"gold": 200}, {"food": 50}],  # 11:3638-3647
    "22/3": [{"food": 50}, {"gold": 100}],  # 11:0e0e, 11:0e28
    "25/1": [{"gold": 50}],  # 11:1040
    "12/3": [{"gold": 90}],  # 11:2fd1, code 290
    "29/1": [{"gold": 60}],  # 11:1411, code 260
    "37/2": [{"gold": 90}],  # 11:1b5f, code 290
    "38/4": [{"gold": 30}],  # 11:1c10, code 230
    "26/3": [{  # 11:11d3, code 313, raw word 10b8:0x23b0
        "inc_sdf": {"row": 181, "col": 33, "delta": 1}
    }],
    "21/1": [{  # 11:0db6, code 320, raw word 10b8:0x1b4e
        "inc_sdf": {"row": 181, "col": 34, "delta": 1}
    }],
    "21/2": [{"inc_sdf": {"row": 181, "col": 34, "delta": 1}}],
    "21/3": [{"inc_sdf": {"row": 181, "col": 34, "delta": 1}}],
    "21/4": [{"inc_sdf": {"row": 181, "col": 34, "delta": 1}}],
    "21/5": [{"inc_sdf": {"row": 181, "col": 34, "delta": 1}}],
    "21/168": [{"inc_sdf": {"row": 181, "col": 34, "delta": 1}}],
    "21/188": [{"inc_sdf": {"row": 181, "col": 34, "delta": 1}}],
    "21/140": [{"inc_sdf": {"row": 181, "col": 34, "delta": 1}}],
    "21/44": [{"inc_sdf": {"row": 181, "col": 34, "delta": 1}}],
}

# Audited FUN_1030_697e item grants in /tmp/exile1-far-rewards.json.
# Shared calls are expanded to their audited per-sid paths below. For
# short/full name pairs, only the full name after "/" is recorded.
OUTDOOR_ITEM_GRANT_RULES = {
    "0/6": "Mace of Augvah",       # 11:226e
    "0/7": "Wand of Ravaging",     # 11:226e
    "1/7": "Gem Eyes",             # 11:234a
    "3/4": "Circlet of giants",    # 11:26e8
    "4/1": "Ember flowers",        # 11:273e
    "5/2": "Wand: Fireball",       # 11:2874
    "6/1": "Sapphire",             # 11:2923
    "6/2": "Sapphire",             # 11:295f
    "6/3": "Sapphire",             # 11:299b
    "7/3": "Alien blade",          # 11:2a5a
    "8/1": "Crystal wand",         # 11:2ada
    "9/4": "Asptongue mold",       # 11:2c85
    "9/6": "Grim greatsword",      # 11:2d18
    "10/1": "Uncut rubies",        # 11:2d5f
    "10/2": "Graymold",            # 11:2dc1
    "11/3": "Scroll: Stealth",     # 11:2eae
    "12/6": "Healing periapt",     # 11:308f
    "14/2": "Crude sapphires",     # 11:31e2
    "14/3": "Glowing nettle",      # 11:3231
    "14/7": "Glowing nettle",      # 11:3231
    "14/8": "Glowing nettle",      # 11:3231
    "16/1": "Blessed t. knives",   # 11:3456
    "17/1": "Gold ring of prot.",  # 11:34af
    "17/2": "Orb of Sight",        # 11:34f9
    "19/5": "Toadstools",          # 11:379e
    "20/5": "Bronze arrows",       # 11:0cd8
    "22/3": "Str. curing p.",      # 11:0e0e
    "23/2": "Blessing blade",      # 11:0ed2
    "23/3": "Cryos armor",         # 11:0ed2
    "24/1": "Steel slith spear",   # 11:0f7e
    "24/2": "Blessed circlet",     # 11:0f7e
    "27/1": "Bronze axe",          # 11:1227
    "27/3": "Glowing nettle",      # 11:12ef
    "29/1": "Helm of Spite",       # 11:1411
    "34/1": "Comfrey root",        # 11:17be
    "34/2": "Weak curing p.",      # 11:1866
    "35/2": "Shielding crystal",   # 11:18d5
    "35/3": "Med. healing p.",     # 11:1944
    "37/2": "Runed halberd",       # 11:1b5f
    "38/4": "Medium energy p.",    # 11:1c10
    "40/1": "Crypt shrooms",       # 11:1cee
    "40/5": "Ruby helm",           # 11:1df4
}


def extract_deltas(calls):
    deltas = {}
    for key, call in calls.items():
        code = call.get("reward_code")
        if code is None:
            continue
        if 200 <= code <= 299:
            kind, delta = "gold", code - 200
        elif 100 <= code <= 199:
            kind, delta = "food", code - 100
        else:
            continue
        if delta == 0:
            continue
        town, sid = key.split("/")
        deltas.setdefault(town, {})[sid] = {kind: delta}
    for key, rewards in ADDITIONAL_REWARD_WRITES.items():
        town, sid = key.split("/")
        deltas.setdefault(town, {}).setdefault(sid, {}).update(rewards)
    for key, rule in COUNTER_RULES.items():
        call = calls.get(key, {})
        if call.get("reward_code") != rule["code"]:
            continue
        town, sid = key.split("/")
        rewards = deltas.setdefault(town, {}).setdefault(sid, {})
        rewards["inc_sdf"] = {
            "row": rule["row"], "col": rule["col"], "delta": 1
        }
    for key, name in ITEM_GRANT_RULES.items():
        town, sid = key.split("/")
        rewards = deltas.setdefault(town, {}).setdefault(sid, {})
        rewards["give_item"] = name
    return deltas


def reconcile_kind(entries, kind, old_delta, new_delta, direct_delta):
    matches = [index for index, entry in enumerate(entries)
               if isinstance(entry, dict) and kind in entry]
    if matches:
        direct = sum(entries[index][kind] for index in matches) - old_delta
    else:
        # Custom handlers can lack a direct write; use the research caller amount.
        direct = direct_delta
    total = direct + new_delta
    if matches:
        entries[matches[0]][kind] = total
        for index in reversed(matches[1:]):
            del entries[index]
    elif new_delta or direct_delta:
        entries.append({kind: total})


def reconcile_counter(entries, old_write, new_write):
    if old_write == new_write:
        return
    matches = [index for index, entry in enumerate(entries)
               if isinstance(entry, dict) and "inc_sdf" in entry]
    if new_write is None:
        for index in reversed(matches):
            del entries[index]
    elif matches:
        entries[matches[0]] = {"inc_sdf": new_write}
        for index in reversed(matches[1:]):
            del entries[index]
    else:
        entries.append({"inc_sdf": new_write})


def reconcile_item(event_actions, old_name, new_name):
    if old_name == new_name:
        return
    matches = [index for index, event in enumerate(event_actions)
               if event.get("action") == "give_item"]
    if new_name is None:
        for index in reversed(matches):
            del event_actions[index]
    elif matches:
        event_actions[matches[0]] = {"action": "give_item", "name": new_name}
        for index in reversed(matches[1:]):
            del event_actions[index]
    else:
        event_actions.append({"action": "give_item", "name": new_name})


def apply_deltas(data, deltas, calls):
    previous = data.get("reward_writes", {})
    writes = data.setdefault("writes", {})
    events = data.setdefault("events", {})
    keys = [(town, sid) for town, town_deltas in previous.items()
            for sid in town_deltas]
    known = set(keys)
    keys.extend((town, sid) for town, town_deltas in deltas.items()
                for sid in town_deltas if (town, sid) not in known)
    for town, sid in keys:
        # Reward-only paths need an event entry for conversion to emit them.
        events.setdefault(town, {}).setdefault(sid, [])
        old = previous.get(town, {}).get(sid, {})
        new = deltas.get(town, {}).get(sid, {})
        entries = writes.get(town, {}).get(sid)
        if entries is None:
            if any(
                kind in old or kind in new
                for kind in ("gold", "food", "inc_sdf")
            ):
                entries = writes.setdefault(town, {}).setdefault(sid, [])
            else:
                # Item grants are event actions, not direct writes.
                entries = []
        for kind in ("gold", "food"):
            old_delta = old.get(kind, 0)
            new_delta = new.get(kind, 0)
            if old_delta or new_delta:
                call = calls.get(f"{town}/{sid}", {})
                direct_delta = call.get(f"caller_{kind}_delta", 0)
                reconcile_kind(entries, kind, old_delta, new_delta, direct_delta)
        reconcile_counter(entries, old.get("inc_sdf"), new.get("inc_sdf"))
        reconcile_item(
            events[town][sid], old.get("give_item"), new.get("give_item")
        )
    data["reward_writes"] = deltas


def apply_town_event_repeatable(data):
    repeatable = data.setdefault("repeatable", {})
    for town, sids in TOWN_EVENT_REPEATABLE.items():
        town_sids = repeatable.setdefault(town, [])
        for sid in sids:
            if sid not in town_sids:
                town_sids.append(sid)


def apply_town_event_branch_rules(data):
    for key, rule in TOWN_EVENT_BRANCH_RULES.items():
        town, sid = key.split("/")
        data.setdefault("events", {}).setdefault(town, {})[sid] = copy.deepcopy(
            rule["events"]
        )
        data.setdefault("conditions", {}).setdefault(town, {}).pop(sid, None)
        data.setdefault("writes", {}).setdefault(town, {})[sid] = []
        data.setdefault("state_word_map", {})[rule["word"]] = copy.deepcopy(
            rule["state"]
        )


def apply_outdoor_writes(data):
    previous = data.get("outdoor_reward_writes", {})
    writes = data.setdefault("outdoor_writes", {})
    keys = list(OUTDOOR_WRITE_RULES)
    keys.extend(key for key in previous if key not in OUTDOOR_WRITE_RULES)
    for key in keys:
        sector, sid = key.split("/")
        old_writes = previous.get(key, [])
        new_writes = OUTDOOR_WRITE_RULES.get(key)
        if new_writes is not None and old_writes == new_writes:
            continue
        sector_writes = writes.setdefault(sector, {})
        if new_writes is None:
            sector_writes.pop(sid, None)
            if not sector_writes:
                writes.pop(sector, None)
        else:
            sector_writes[sid] = copy.deepcopy(new_writes)
    data["outdoor_reward_writes"] = copy.deepcopy(OUTDOOR_WRITE_RULES)
    data.setdefault("state_word_map", {})["0010b8:23b0"] = {
        "row": 181,
        "col": 33,
        "width": 2,
        "writer": "1030:697e",
        "note": "outdoor reward helper counter code 313",
    }
    data.setdefault("state_word_map", {})["0010b8:1b4e"] = {
        "row": 181,
        "col": 34,
        "width": 2,
        "writer": "1030:697e",
        "note": "outdoor reward helper counter code 320",
    }


def apply_outdoor_actions(data):
    actions = data.setdefault("outdoor_actions", {})
    keys = list(OUTDOOR_ITEM_GRANT_RULES)
    keys.extend(
        f"{sector}/{sid}"
        for sector, sector_actions in actions.items()
        for sid in sector_actions
        if f"{sector}/{sid}" not in OUTDOOR_ITEM_GRANT_RULES
    )
    for key in keys:
        sector, sid = key.split("/")
        old_actions = actions.get(sector, {}).get(sid)
        name = OUTDOOR_ITEM_GRANT_RULES.get(key)
        new_actions = (
            [{"action": "give_item", "name": name}] if name is not None else None
        )
        if old_actions == new_actions:
            continue
        sector_actions = actions.setdefault(sector, {})
        if new_actions is None:
            sector_actions.pop(sid, None)
            if not sector_actions:
                actions.pop(sector, None)
        else:
            sector_actions[sid] = new_actions


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--json", type=Path,
                        default=Path("scripts/exile1/town_events.json"))
    parser.add_argument("--apply", action="store_true")
    args = parser.parse_args()
    calls = json.loads(CALLS_PATH.read_text(encoding="utf-8"))
    deltas = extract_deltas(calls)
    if args.apply:
        data = json.loads(args.json.read_text(encoding="utf-8"))
        apply_deltas(data, deltas, calls)
        apply_town_event_repeatable(data)
        apply_town_event_branch_rules(data)
        apply_outdoor_writes(data)
        apply_outdoor_actions(data)
        args.json.write_text(json.dumps(data, indent=2) + "\n", encoding="utf-8")
    gold = sum("gold" in reward for town in deltas.values()
               for reward in town.values())
    food = sum("food" in reward for town in deltas.values()
               for reward in town.values())
    events = sum(len(town) for town in deltas.values())
    print(f"summary: gold_deltas={gold} food_deltas={food} events={events} "
          f"applied={str(args.apply).lower()}")


if __name__ == "__main__":
    main()
