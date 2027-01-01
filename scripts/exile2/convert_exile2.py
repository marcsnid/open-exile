#!/usr/bin/env python3
"""Convert extracted Exile II data into a BoE v3 scenario skeleton.

Usage:
    python3 scripts/exile2/convert_exile2.py \
        --game-dir build/exile2-game \
        --out build/exile2-scenario \
        --template rsrc/bases/bladbase

This slice converts the 130 town maps and their placed creatures and items,
56 outdoor maps, terrain names and pictures, town names/signs, area
descriptions, special nodes, basic scenario metadata, and regular dialogue
responses. Remaining dialogue actions and outdoor metadata conversion are
intentionally deferred. The monster table is copied from the BoE base scenario
unchanged.
"""

from __future__ import annotations

import argparse
import copy
import html
import json
import shutil
import sys
from pathlib import Path
from xml.etree import ElementTree as ET

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import convert_common

try:
    from . import exile2_format as ex2
    from . import exile2_graphics as ex2g
except ImportError:
    import exile2_format as ex2
    import exile2_graphics as ex2g


NUM_TOWNS = 130
OUT_WIDTH = 8
OUT_HEIGHT = 7
OUTDOOR_DIM = 48
START_TOWN = 70
# EXILE2.HLP places the start in Fort Ganrick's "Your Quarters".
# Its outdoor entrance is in sector 5 at local tile (27,1).
START_LOC = (5, 5)
START_SECTOR_INDEX = 5
START_SECTOR = (START_SECTOR_INDEX % OUT_WIDTH, START_SECTOR_INDEX // OUT_WIDTH)
START_SECTOR_LOC = (27, 1)
LIGHT_NAMES = ("lit", "dark", "drains", "none")
ATTITUDE_NAMES = ("docile", "hostile-a", "friendly", "hostile-b")
# Bladbase supplies presentation; Exile II behaviour is explicit below.
# Only these edge terrains need frill trim back to the ground terrain.
EDGE_FRILLS = {1, 180, 181, 182, 183, 184, 185, 186, 187, 188}
GROUND_ZERO = {0, 1, 177, 198, 199, 200, 201, 202, 203, 204, 224, 231}
ROAD_UNDERLAY = {204: 0}
ENTRANCE_TERRAINS = {171, 172, 173, 174, 175, 176, 178, 179}
# EXILE2.EXE resources 0..72 are the engine dialog block, not scenario nodes.
def _potion_strength(level: int) -> int:
    if level <= 0:
        return 2
    if level == 1:
        return 5
    return 8


def _exile2_item_ability(code: int, strength: int, level: int) -> dict | None:
    if code == 0:
        return None
    spell_strength = 15
    mappings = {
        3: ("use-hp", strength or _potion_strength(level), 0, "help-one"),
        5: ("use-spell", spell_strength, 11, "help-one"),
        6: ("use-spell", spell_strength, 22, "help-one"),
        8: ("use-poison", strength or max(1, level), 0, "help-one"),
        9: ("save-life", strength, 0, "help-one"),
        12: ("use-light", strength or level + 3, 0, "help-all"),
        14: ("weap-weak", 0, 0, "help-one"),
        16: ("prot-dmg", max(4, level), 1, "help-one"),
        18: ("use-status", strength or _potion_strength(level), 1, "help-one"),
        19: ("use-spell", spell_strength, 30, "help-one"),
        20: ("use-sp", strength or _potion_strength(level), 0, "help-one"),
        21: ("use-spell", spell_strength, 38, "help-one"),
        22: ("use-spell", spell_strength, 40, "help-one"),
        23: ("use-spell", spell_strength, 48, "help-one"),
        24: ("use-hp", 10, 0, "help-one"),
        26: ("speed", max(1, level), 0, "help-one"),
        27: ("use-status", 4, 4, "help-one"),
        31: ("use-skillpt", 2, 0, "help-one"),
        33: ("weap-dmg", strength or max(1, level), 1, "help-one"),
        36: ("prot-dmg", max(4, level), 5, "help-one"),
        37: ("use-spell", spell_strength, 54, "help-one"),
        39: ("use-spell", spell_strength, 12, "help-one"),
        43: ("use-spell", 11, 62, "help-one"),
        44: ("use-spell", spell_strength, 132, "help-one"),
        45: ("use-spell", 1, 155, "help-one"),
        46: ("regen", 0, 0, "help-one"),
        49: ("poison-aug", 3, 0, "help-one"),
        52: ("holly", 0, 0, "help-one"),
        53: ("comfrey", 0, 0, "help-one"),
        54: ("nettle", 0, 0, "help-one"),
        55: ("wormgrass", 0, 0, "help-one"),
        56: ("asptongue", 0, 0, "help-one"),
        57: ("ember", 0, 0, "help-one"),
        58: ("graymold", 0, 0, "help-one"),
        61: ("lockpick", 3, 0, "help-one"),
        66: ("prot-dmg", 4, 5, "help-one"),
        68: ("smoky", 0, 0, "help-one"),
        79: ("use-status", 8, 9, "help-one"),
        80: ("use-spell", spell_strength, 117, "help-one"),
        81: ("use-spell", 11, 51, "help-one"),
        88: ("use-status", 9, 7, "help-one"),
        90: ("use-spell", spell_strength, 44, "help-one"),
        92: ("weap-explode", 0, 0, "help-one"),
    }
    entry = mappings.get(code)
    if entry is None:
        return None
    kind, strength_out, data, use_flag = entry
    return {
        "type": kind,
        "strength": strength_out,
        "data": data,
        "use_flag": use_flag,
    }


ITEM_VARIETY_NAMES = (
    "none", "weapon-1hand", "weapon-2hand", "gold", "bow", "arrow",
    "thrown-missile", "potion", "scroll", "wand", "tool", "food",
    "shield", "armor", "helm", "gloves", "shield2", "boots", "ring",
    "necklace", "poison", "object", "pants", "crossbow", "bolts",
    "missile", "special", "quest",
)

FIRST_SCENARIO_SPECIAL_ID = 73

# Custom dialogue commands with decoded effects, keyed by town and command type.
# The specials, messages, and reward-path writes are in town_events.json.
# Commands with no decoded effects and unresolved helper effects stay deferred.
DYNAMIC_DIALOGUE_COMMANDS = {
    # town, command type: state selector and RT_STRING base/count for the
    # dynamic message chosen by the original handler.
    (8, 130): {"state": ("event_word", 19), "base": 0x5E, "count": 12},
    (10, 134): {"state": ("sdf", 10, 9), "base": 0x67, "count": 29},
    (28, 105): {"state": ("sdf", 28, 7), "base": 0x10, "count": 16},
}

DIALOGUE_SPECIALS = {
    (70, 100): 107,
    (71, 101): 119,
    (3, 114): 174,
    (4, 117): 147,
    (41, 120): 4,
    (46, 124): 122,
    (8, 128): 189,
    (54, 133): 120,
    (11, 139): 157,
    (11, 140): 158,
    (0, 102): 124,
    (21, 103): 138,
    (1, 104): 115,
    (29, 106): 118,
    (29, 107): 119,
    (31, 108): 15,
    (30, 109): 144,
    (33, 110): 151,
    (34, 111): 132,
    (92, 112): 145,
    (3, 113): 175,
    (3, 115): 176,
    (37, 116): 105,
    (4, 118): 148,
    (6, 121): 129,
    (6, 122): 130,
    (44, 123): 187,
    (46, 125): 123,
    (46, 126): 124,
    (8, 127): 190,
    (8, 129): 191,
    (53, 131): 194,
    (53, 132): 195,
    (10, 135): 129,
    (56, 136): 138,
    (56, 137): 139,
    (55, 138): 144,
    (61, 141): 186,
    (13, 142): 113,
    (8, 130): 192,
    (10, 134): 130,
    (28, 105): 165,
}

# Wandering encounters from the town wandering lists are converted.
CONVERT_WANDERING = True

TOWN_EVENT_DATA = json.loads(
    Path(__file__).with_name("town_events.json").read_text(encoding="utf-8")
)
TOWN_EVENTS = TOWN_EVENT_DATA["events"]
TOWN_EVENT_CONDITIONS = TOWN_EVENT_DATA["conditions"]
TOWN_EVENT_WRITES = TOWN_EVENT_DATA["writes"]
OUTDOOR_EVENTS = TOWN_EVENT_DATA.get("outdoor_events", {})
OUTDOOR_EVENT_WRITES = TOWN_EVENT_DATA.get("outdoor_writes", {})

# Match Exile III's encounter markers, which start above party-status rows.
ENCOUNTER_SDF_ROW = 310
ENCOUNTER_SDF_COLUMNS = 50
ENCOUNTER_SDF_SLOT = 0
# Marker SDF cells for Exile II map_b bit-2 specials that clear themselves.
# Rows 330..338 are unused by native state, town flags, and converter
# bookkeeping (which uses 339..347).
CLEARED_SDF_ROW = 330
CLEARED_SDF_COLUMNS = 50
CLEARED_SDF_SLOT = 0


def esc(text: str) -> str:
    return html.escape(convert_common.xml_safe(text), quote=False)


def decode_sign_text(text: str) -> str:
    return ex2.decode_game_text(text).replace("\r", "|")


def decode_special_text(text: str) -> str:
    return (
        text.replace("~", '"')
        .replace("@", "|")
        .replace("^", "@")
        .replace("\t", " ")
    )


def xml_header(root: str, version: str = "2.0.0") -> str:
    return (
        '<?xml version="1.0" encoding="UTF-8" standalone="no" ?>\n'
        f'<{root} boes="{version}">\n'
    )


def find_repo_root() -> Path:
    # scripts/exile2/convert_exile2.py -> repository root
    return Path(__file__).resolve().parents[2]


def default_template() -> Path:
    return find_repo_root() / "rsrc" / "bases" / "bladbase"


def normalize_terrain_name(name: str) -> str:
    """Normalize case and whitespace for template presentation lookup."""
    return " ".join(name.lower().split())


def set_child_text(block: ET.Element, tag: str, text: str) -> None:
    elem = block.find(tag)
    if elem is None:
        elem = ET.SubElement(block, tag)
    elem.text = text


TERRAIN_BLOCKAGE_BY_CLASS = {
    0: "none",
    1: "sight",
    2: "monsters",
    3: "move",
    4: "move-and-shoot",
    5: "move-and-sight",
    9: "none",
}


def build_terrain_xml(
    template_dir: Path,
    out_xml: Path,
    exile_names: list[str],
    terrain_flags: list[int],
) -> dict[int, str]:
    """Build Exile II terrain names, presentation, and behaviour.

    Blockage comes from the decoded EXILE2.EXE terrain class table. The
    remaining special-node fields are still explicit per terrain id.
    """
    if len(exile_names) < 232:
        raise ValueError("Exile II terrain name table is incomplete")

    tree = ET.parse(template_dir / "terrain.xml")
    root = tree.getroot()
    blocks_by_name: dict[str, ET.Element] = {}
    for elem in root.findall("terrain"):
        key = normalize_terrain_name(elem.findtext("name") or "")
        if key:
            blocks_by_name.setdefault(key, elem)
    floor = blocks_by_name.get(normalize_terrain_name("Cave Floor"))
    if floor is None:
        raise ValueError("template terrain.xml has no Cave Floor block")

    behaviour: dict[int, tuple[str, str, tuple[int, int, int]]] = {}

    def add(ids, blockage: str, special: str = "none", flags=(-1, 0, 0)) -> None:
        for terrain_id in ids:
            behaviour[terrain_id] = (blockage, special, flags)

    add(set(range(2, 21)) | {42, 43, 57, 58}, "move-and-sight")
    add({21, 44, 59}, "sight")
    add({29, 30, 31, 32, 67, 68, 69, 70}, "move-and-sight", "sign", (0, 0, 0))
    add(
        {33, 34, 35, 36, 71, 72, 73, 74, 37, 38, 39, 40, 52, 53, 54, 55},
        "move-and-sight",
    )
    add({41, 56, 75}, "move-and-shoot")
    add({162, 163, 207, 208, 223, 191, 194, 197, 157, 158}, "move-and-sight")
    add({189, 190, 192, 193, 195, 196}, "move-and-shoot", "fragile", (148, 0, 0))

    for closed, opened in {
        22: 26, 23: 26, 24: 26, 25: 26,
        45: 49, 46: 49, 47: 49, 48: 49,
        60: 64, 61: 64, 62: 64, 63: 64,
    }.items():
        add({closed}, "move-and-sight", "step-change", (opened, 58, 0))
    for opened, closed in {26: 22, 49: 45, 64: 60}.items():
        add({opened}, "none", "use-change", (closed, 59, 0))
    for closed, opened in {27: 28, 50: 51, 65: 66}.items():
        add({closed}, "move-and-shoot", "unlock", (opened, 10, 0))
    for opened, closed in {28: 27, 51: 50, 66: 65}.items():
        add({opened}, "none", "lock", (closed, 0, 0))

    add({164, 166}, "move-and-shoot", "sign", (0, 0, 0))
    add(ENTRANCE_TERRAINS, "none", "town", (0, 0, 0))
    add({232}, "none", "town", (0, 0, 0))
    add({181, 182, 183, 184}, "none", "bridge", (0, 0, 0))
    add({180, 185, 228}, "move")
    add({186}, "move-and-shoot")
    add({187, 188}, "monsters", "dmg", (6, 10, 1))
    add({1}, "move")
    add({93, 128, 130, 143, 81, 101}, "move-and-shoot", "box", (0, 0, 0))
    add({90}, "move-and-sight", "box", (0, 0, 0))
    add({144}, "none", "box", (0, 0, 0))
    add({98, 125, 147}, "none", "bed", (230, 0, 0))
    add({161}, "none", "danger", (1, 25, 2))
    add(
        {
            155, 156, 159, 160, 205, 206, 167, 168, 169, 170, 88, 89, 124,
            86, 114, 87, 91, 117, 92, 110, 115, 116, 109, 85, 80, 129,
            82, 83, 84, 106, 107, 108, 102, 103, 104, 105, 137, 138, 139,
            140, 141, 227, 229, 142, 146,
        },
        "move-and-shoot",
    )

    overrides: dict[int, dict[str, str]] = {}

    def set_properties(ids, **fields: str) -> None:
        for terrain_id in ids:
            overrides.setdefault(terrain_id, {}).update(fields)

    set_properties({181, 182, 183, 184, 180}, boat="true")
    set_properties({185}, fly="true", boat="false")
    set_properties({228}, fly="true")
    set_properties({187, 188}, light="1", boat="true", fly="false", ride="false")
    set_properties({1}, fly="true", ground="0")
    set_properties({142, 146, 214, 215}, light="6")

    new_root = ET.Element(root.tag, dict(root.attrib))
    blockage_map: dict[int, str] = {}
    for terrain_id in range(256):
        if terrain_id < 232:
            name = exile_names[terrain_id]
            source = blocks_by_name.get(normalize_terrain_name(name), floor)
        elif terrain_id == 232:
            name = "Town entrance"
            source = floor
        else:
            name = "Unused"
            source = floor

        # Only presentation survives from the selected base block.
        block = copy.deepcopy(source)
        block.set("id", str(terrain_id))
        set_child_text(block, "name", name)
        set_child_text(
            block, "pic", str(1000 if terrain_id == 232 else 1000 + terrain_id)
        )
        set_child_text(block, "map", "-1")
        set_child_text(block, "transform", "0")
        for editor in block.findall("editor"):
            for child in list(editor):
                if child.tag == "frill":
                    editor.remove(child)

        edge = terrain_id in EDGE_FRILLS
        set_child_text(block, "trim", "frills" if edge else "none")
        set_child_text(block, "trim-for", "0" if edge else "-1")
        for tag, value in overrides.get(terrain_id, {}).items():
            set_child_text(block, tag, value)
        if terrain_id >= 232 or terrain_id in GROUND_ZERO:
            set_child_text(block, "ground", "0")

        blockage, special_type, flags = behaviour.get(
            terrain_id, ("none", "none", (-1, 0, 0))
        )
        if terrain_id < 232:
            blockage = TERRAIN_BLOCKAGE_BY_CLASS.get(
                terrain_flags[terrain_id], "none"
            )
        elif terrain_id > 232:
            blockage, special_type, flags = "none", "none", (-1, 0, 0)
        else:
            blockage = "none"
        set_child_text(block, "blockage", blockage)
        blockage_map[terrain_id] = blockage
        special = block.find("special")
        if special is None:
            special = ET.SubElement(block, "special")
        special.clear()
        ET.SubElement(special, "type").text = special_type
        for flag in flags:
            ET.SubElement(special, "flag").text = str(flag)
        new_root.append(block)

    ET.indent(new_root, space="    ")
    out_xml.write_bytes(
        b'<?xml version="1.0" encoding="UTF-8" standalone="no" ?>\n'
        + ET.tostring(new_root, encoding="utf-8")
        + b"\n"
    )
    return blockage_map


def write_header(out_dir: Path, num_towns: int) -> None:
    # Same 12-byte scenario_header_flags layout as the Exile III converter.
    data = bytes(
        [
            ord("O"),
            ord("B"),
            ord("O"),
            ord("E"),
            1,
            0,
            0,
            2,
            3,
            0,
            0,
            num_towns & 0xFF,
        ]
    )
    (out_dir / "header.exs").write_bytes(data)


def write_scenario_xml(
    out_dir: Path, data: ex2.Exile2Data,
    shops: convert_common.ShopRegistry | None = None,
) -> None:
    text = xml_header("scenario", "3.0.0")
    text += "  <title>Exile II: Crystal Souls (converted)</title>\n"
    text += "  <icon>0</icon>\n"
    text += "  <id>exile2-converted</id>\n"
    text += "  <version>1.0.0</version>\n"
    text += "  <language>en-US</language>\n"
    text += "  <author>\n"
    text += "    <name>Exile II conversion</name>\n"
    text += "    <email>unknown@example.invalid</email>\n"
    text += "  </author>\n"
    text += "  <text>\n"
    text += "    <teaser>Exile II: Crystal Souls, converted from the original game data.</teaser>\n"
    text += "    <teaser>Maps, towns and outdoor sectors are from the original game.</teaser>\n"
    text += f"    <intro-msg><![CDATA[{data.intro_text}]]></intro-msg>\n"
    text += "  </text>\n"
    text += "  <ratings>\n"
    text += "    <content>PG</content>\n"
    text += "    <difficulty>3</difficulty>\n"
    text += "  </ratings>\n"
    text += "  <flags>\n"
    text += "    <adjust-difficulty>true</adjust-difficulty>\n"
    text += "    <legacy>false</legacy>\n"
    text += "    <custom-graphics>true</custom-graphics>\n"
    text += "  </flags>\n"
    text += "  <creator>\n"
    text += "    <type>oboe</type>\n"
    text += "    <version>3.0.0</version>\n"
    text += "  </creator>\n"
    text += "  <game>\n"
    text += f"    <num-towns>{NUM_TOWNS}</num-towns>\n"
    text += f"    <out-width>{OUT_WIDTH}</out-width>\n"
    text += f"    <out-height>{OUT_HEIGHT}</out-height>\n"
    text += f"    <start-town>{START_TOWN}</start-town>\n"
    text += f'    <town-start x="{START_LOC[0]}" y="{START_LOC[1]}" />\n'
    text += (
        f'    <outdoor-start x="{START_SECTOR[0]}" y="{START_SECTOR[1]}" />\n'
    )
    text += (
        f'    <sector-start x="{START_SECTOR_LOC[0]}" y="{START_SECTOR_LOC[1]}" />\n'
    )
    if shops is not None:
        text += shops.xml()
    text += "  </game>\n"
    text += "  <editor>\n"
    text += "    <default-ground>2</default-ground>\n"
    text += '    <last-out-section x="0" y="0" />\n'
    text += "    <last-town>0</last-town>\n"
    text += "  </editor>\n"
    text += "</scenario>\n"
    (out_dir / "scenario.xml").write_text(text, encoding="utf-8")


def _spec_node(
    opcode: str,
    node_id: int,
    ex1: tuple[int, int, int],
    ex2: tuple[int, int, int],
    msg: tuple[int, int, int] = (-1, -1, -1),
    jump: int = -1,
    sdf: tuple[int, int] = (-1, -1),
) -> str:
    return (
        f"@{opcode} = {node_id}\n"
        f"\tsdf {sdf[0]}, {sdf[1]}\n"
        f"\tmsg {msg[0]}, {msg[1]}, {msg[2]}\n"
        "\tpic 0, 4\n"
        f"\tex1 {ex1[0]}, {ex1[1]}, {ex1[2]}\n"
        f"\tex2 {ex2[0]}, {ex2[1]}, {ex2[2]}\n"
        f"\tgoto {jump}\n"
    )


def _write_specials_xml(path: Path, text_parts: list[str]) -> None:
    nodes: list[str] = []
    for part in text_parts:
        lines = part.splitlines()
        opcode, node_id = lines[0][1:].split(" = ")
        attrs = {"id": node_id, "type": opcode}
        for line in lines[1:]:
            key, value = line.strip().split(" ", 1)
            attrs[key] = value
        nodes.append(
            "    <node "
            + " ".join(f'{key}="{value}"' for key, value in attrs.items())
            + " />\n"
        )
    specials = "  <specials>\n" + "".join(nodes) + "  </specials>\n"
    text = path.read_text(encoding="utf-8")
    # Generated documents end with their root closing tag.
    closing = text.rfind("</")
    path.write_text(
        text[:closing] + specials + text[closing:], encoding="utf-8"
    )


def write_nop_xml(path: Path) -> None:
    _write_specials_xml(
        path, [_spec_node("nop", 0, (-1, -1, -1), (-1, -1, -1))]
    )


def _sdf_row_col(sdf: int) -> tuple[int, int]:
    return sdf // 50, sdf % 50


def _dynamic_dialogue_actions(spec: dict) -> list[dict]:
    state = spec["state"]
    base = spec["base"]
    count = spec["count"]

    def condition(offset: int) -> dict:
        if state[0] == "event_word":
            return {"event_word": {"index": state[1], "op": "==", "value": offset}}
        return {
            "sdf_eq": {
                "row": state[1],
                "col": state[2],
                "value": offset,
            }
        }

    def chain(offset: int) -> list[dict]:
        if offset >= count:
            return []
        return [{
            "action": "branch",
            "condition": condition(offset),
            "then": [{"action": "message", "string_id": base + offset}],
            "else": chain(offset + 1),
        }]

    return chain(0)


def _town_event_table(
    record: ex2.TownRecord | ex2.OutdoorRecord,
) -> dict[str, list[dict]]:
    if not isinstance(record, ex2.TownRecord):
        return dict(OUTDOOR_EVENTS.get(str(record.index), {}))
    events = dict(TOWN_EVENTS.get(str(record.index), {}))
    for (town, command), spec in DYNAMIC_DIALOGUE_COMMANDS.items():
        if town != record.index:
            continue
        sid = DIALOGUE_SPECIALS.get((town, command))
        if sid is None:
            continue
        events[str(sid)] = _dynamic_dialogue_actions(spec)
    return events


def _normalize_event_condition(
    condition: dict, strings: list[str] | None = None
) -> dict:
    # The extracted table spells AND as all and keeps not beside sdf_eq.
    if set(condition) == {"time", "or"}:
        return {
            "or": [
                {"time": condition["time"]},
                *(
                    _normalize_event_condition(part, strings)
                    for part in condition["or"]
                ),
            ]
        }
    if set(condition) == {"all"}:
        return {
            "and": [
                _normalize_event_condition(part, strings)
                for part in condition["all"]
            ]
        }
    if set(condition) == {"or"}:
        return {
            "or": [
                _normalize_event_condition(part, strings)
                for part in condition["or"]
            ]
        }
    if set(condition) == {"sdf_eq", "not"}:
        fields = dict(condition["sdf_eq"])
        fields["not"] = condition["not"]
        return {"sdf_eq": fields}
    if set(condition) == {"text_response"} and strings is not None:
        value = condition["text_response"]["value"]
        convert_common.intern_scenario_string(strings, "")
        convert_common.intern_scenario_string(strings, value)
    return condition


def _supported_event_condition(condition: dict) -> bool:
    if not isinstance(condition, dict):
        return False
    if set(condition) == {"time", "negate"}:
        return True
    if set(condition) == {"time", "or"}:
        return _supported_event_condition(
            {"or": [{"time": condition["time"]}, *condition["or"]]}
        )
    if len(condition) != 1:
        return False
    key = next(iter(condition))
    if key in (
        "sdf_eq", "sdf_cmp", "sdf_compare", "dialog_result", "item_give_result",
        "event_word", "event_word_sum",
        "pc_select", "pc_stat", "flag", "time", "skill", "food", "gold",
        "have_item", "text_response", "ter_type", "ter_equals",
    ):
        return True
    if key in ("and", "or"):
        parts = condition[key]
        return (
            isinstance(parts, list)
            and bool(parts)
            and all(_supported_event_condition(part) for part in parts)
        )
    return False


def _used_special_ids(
    record: ex2.TownRecord | ex2.OutdoorRecord, dim: int
) -> set[int]:
    events = _town_event_table(record)
    if not isinstance(record, ex2.TownRecord):
        return {
            sid
            for (x, y), sid in zip(record.special_locs, record.special_ids)
            if sid and (x, y) != (0, 0) and 0 <= x < dim and 0 <= y < dim
        }
    used = {
        sid
        for (x, y), sid in zip(record.special_locs, record.special_ids)
        if (sid >= FIRST_SCENARIO_SPECIAL_ID or str(sid) in events)
        and (x, y) != (0, 0)
        and 0 <= x < dim
        and 0 <= y < dim
    }
    used.update(
        sid
        for (town, _command), sid in DIALOGUE_SPECIALS.items()
        if town == record.index
    )
    # Exit specials are referenced by town XML even when no map tile uses
    # them, so their nodes must be present in the generated specials element.
    used.update(
        sid for sid in record.exit_specs
        if sid >= FIRST_SCENARIO_SPECIAL_ID or str(sid) in events
    )
    return used



def _event_action_names(event_list) -> set[str]:
    if isinstance(event_list, dict):
        event_list = [event_list]
    names: set[str] = set()
    for event in event_list:
        if not isinstance(event, dict):
            continue
        action = event.get("action")
        if action:
            names.add(action)
        if action == "branch":
            names.update(_event_action_names(event.get("then", [])))
            names.update(_event_action_names(event.get("else", [])))
    return names


def _allocate_cleared_sdf() -> tuple[int, int]:
    global CLEARED_SDF_SLOT
    slot = CLEARED_SDF_SLOT
    CLEARED_SDF_SLOT += 1
    return CLEARED_SDF_ROW + slot // CLEARED_SDF_COLUMNS, slot % CLEARED_SDF_COLUMNS


def build_special_nodes(
    record: ex2.TownRecord | ex2.OutdoorRecord,
    dim: int,
    node_table: list[dict],
    string_resources: dict[int, str],
    terrain_names: list[str],
    item_id_by_name: dict[str, int],
    scenario_strings: list[str] | None = None,
) -> tuple[dict[int, dict], list[str]]:
    global ENCOUNTER_SDF_SLOT

    strings: list[str] = []
    special_nodes: dict[int, dict] = {}
    events = _town_event_table(record)
    if isinstance(record, ex2.TownRecord):
        conditions = TOWN_EVENT_CONDITIONS.get(str(record.index), {})
        writes = TOWN_EVENT_WRITES.get(str(record.index), {})
    else:
        conditions = {}
        writes = OUTDOOR_EVENT_WRITES.get(str(record.index), {})
    keys = ("messages", "buttons", "set_sdfs", "give_items", "text_controls")
    for sid in sorted(_used_special_ids(record, dim)):
        event_actions = events.get(str(sid))
        if event_actions is not None:
            slot = ENCOUNTER_SDF_SLOT
            ENCOUNTER_SDF_SLOT += 1
            sdf = (
                ENCOUNTER_SDF_ROW + slot // ENCOUNTER_SDF_COLUMNS,
                slot % ENCOUNTER_SDF_COLUMNS,
            )
            clear_marker = None
            if "clear_special" in _event_action_names(event_actions):
                clear_marker = _allocate_cleared_sdf()
            # Each one-shot node checks its own SDF, so the whole chain must
            # share one marker to keep the event from running again.
            def convert_event_actions(event_list):
                if isinstance(event_list, dict):
                    event_list = [event_list]
                converted = []
                for event in event_list:
                    if event["action"] == "message":
                        text = string_resources.get(event["string_id"], "")
                        if not text:
                            continue
                        msg = convert_common.intern_scenario_string(
                            strings, decode_special_text(text)
                        )
                        converted.append((
                            "disp-msg", {"msg": (msg, -1, -1), "sdf": sdf}
                        ))
                    elif event["action"] == "log_message":
                        msg = convert_common.intern_scenario_string(
                            strings, decode_special_text(event["text"])
                        )
                        converted.append((
                            "disp-sm-msg", {"msg": (msg, -1, -1)}
                        ))
                    elif event["action"] == "show":
                        node = node_table[event["node"]]
                        texts = [
                            decode_special_text(text)
                            for text in node.get("messages", [])
                        ] or [""]
                        buttons = node.get("buttons", []) or ["OK"]
                        msg_start = len(strings)
                        strings.extend(texts)
                        label_start = len(strings)
                        strings.extend(buttons)
                        converted.append((
                            "choice-msg",
                            {
                                "msg": (msg_start, len(texts), label_start),
                                "ex1": (len(buttons), -1, -1),
                            },
                        ))
                    elif event["action"] == "give_item":
                        if "name" in event:
                            item_id = item_id_by_name.get(event["name"])
                            if item_id is None:
                                continue
                        else:
                            item_id = event["item"]
                        converted.append((
                            "give-item",
                            {"ex1": (item_id, -1, -1), "ex2": (1, 0, 0)},
                        ))
                    elif event["action"] == "activate":
                        converted.append((
                            "once-town-encounter",
                            {"sdf": sdf, "ex1": (event["code"], -1, -1)},
                        ))
                    elif event["action"] == "change_ter":
                        converted.append((
                            "change-ter",
                            {
                                "ex1": (event["x"], event["y"], -1),
                                "ex2": (event["ter"], -1, -1),
                            },
                        ))
                    elif event["action"] == "change_ter_here":
                        for (x, y), placed_sid in zip(
                            record.special_locs, record.special_ids
                        ):
                            if (
                                placed_sid != sid
                                or (x, y) == (0, 0)
                                or not (0 <= x < dim and 0 <= y < dim)
                            ):
                                continue
                            converted.append((
                                "change-ter",
                                {
                                    "ex1": (x, y, -1),
                                    "ex2": (event["ter"], -1, -1),
                                },
                            ))
                    elif event["action"] == "flip_sdf":
                        converted.append((
                            "flip-sdf",
                            {"sdf": (event["row"], event["col"])},
                        ))
                    elif event["action"] == "trap":
                        converted.append((
                            "once-trap",
                            {
                                "ex1": (event["trap_type"], event["level"], -1),
                                "ex2": (0, -1, -1),
                            },
                        ))
                    elif event["action"] == "damage":
                        converted.append((
                            "damage",
                            {
                                "ex1": (event["amount"], 1, -1),
                                "ex2": (0, event.get("type", 4), -1),
                            },
                        ))
                    elif event["action"] == "status":
                        converted.append((
                            "status",
                            {
                                "ex1": (
                                    event["strength"],
                                    1 if event.get("harm", True) else 0,
                                    event["status"],
                                ),
                            },
                        ))
                    elif event["action"] == "heal":
                        converted.append((
                            "hp",
                            {"ex1": (event["amount"], 0, -1)},
                        ))
                    elif event["action"] == "gold":
                        amount = event["amount"]
                        converted.append((
                            "gold",
                            {"ex1": (abs(amount), int(amount < 0), -1)},
                        ))
                    elif event["action"] == "food":
                        amount = event["amount"]
                        converted.append((
                            "food",
                            {"ex1": (abs(amount), int(amount < 0), -1)},
                        ))
                    elif event["action"] == "sp":
                        converted.append((
                            "sp",
                            {"ex1": (event["amount"], 0, -1)},
                        ))
                    elif event["action"] == "select_random_pc":
                        converted.append((
                            "select-pc",
                            {
                                "ex1": (0, -1, -1),
                                "ex2": (1, -1, -1),
                            },
                        ))
                    elif event["action"] == "move_party":
                        converted.append((
                            "move-party",
                            {
                                "ex1": (event["x"], event["y"], -1),
                                "ex2": (0, -1, -1),
                            },
                        ))
                    elif event["action"] == "set_sector":
                        converted.append((
                            "set-sector",
                            {
                                "ex1": (event["sector_x"], event["sector_y"], -1),
                                "ex2": (event["x"], event["y"], -1),
                            },
                        ))
                    elif event["action"] == "force_town":
                        converted.append((
                            "force-town",
                            {
                                "ex1": (event["town"], -1, -1),
                                "ex2": (event["x"], event["y"], -1),
                            },
                        ))
                    elif event["action"] == "create_wandering":
                        converted.append(("make-out-wandering", {}))
                    elif event["action"] == "spawn_random":
                        converted.append((
                            "spawn-random",
                            {
                                "ex1": (
                                    event["x1"],
                                    event["y1"],
                                    event["monster"],
                                ),
                                "ex2": (event["x2"], event["y2"], -1),
                            },
                        ))
                    elif event["action"] == "clear_special":
                        if clear_marker is not None:
                            converted.append((
                                "set-sdf",
                                {
                                    "sdf": clear_marker,
                                    "ex1": (1, -1, -1),
                                },
                            ))
                    elif event["action"] == "set_sdf":
                        converted.append((
                            "set-sdf",
                            {
                                "sdf": (event["row"], event["col"]),
                                "ex1": (event["value"], -1, -1),
                            },
                        ))
                    elif event["action"] == "branch":
                        converted.append((
                            "branch",
                            {
                                "condition": event["condition"],
                                "then": convert_event_actions(event.get("then", [])),
                                "else": convert_event_actions(event.get("else", [])),
                            },
                        ))
                return converted

            actions = convert_event_actions(event_actions)
            condition = conditions.get(str(sid), {})
            normalized = (
                _normalize_event_condition(condition, scenario_strings)
                if condition and set(condition) != {"unverified"}
                else {}
            )
            event_condition = (
                normalized if _supported_event_condition(normalized) else None
            )
            if clear_marker is not None:
                marker_condition = {
                    "sdf_eq": {
                        "row": clear_marker[0],
                        "col": clear_marker[1],
                        "value": 0,
                    }
                }
                if event_condition is None:
                    event_condition = marker_condition
                else:
                    event_condition = {
                        "and": [event_condition, marker_condition]
                    }
            # Complex time expressions retain the existing time-only guard.
            event_time = (
                normalized.get("time")
                if event_condition is None and "time" in normalized
                else None
            )
            special_nodes[sid] = {
                "actions": actions,
                "event_sdf": sdf,
                "event_time": event_time,
                "event_condition": event_condition,
                "event_writes": writes.get(str(sid), []),
            }
            continue

        # Town-local ids >= 100 index RT_STRING, not 0x8005 special nodes.
        if isinstance(record, ex2.TownRecord) and sid >= 100:
            string_id = ex2.special_message_string_id(
                record.special_text_base, sid
            )
            text = string_resources.get(string_id, "")
            if not text:
                continue
            msg = convert_common.intern_scenario_string(
                strings, decode_special_text(text)
            )
            special_nodes[sid] = {key: [] for key in keys}
            special_nodes[sid]["messages"] = [msg]
            wall_writes = []
            for (x, y), placed_sid in zip(
                record.special_locs, record.special_ids
            ):
                if (
                    placed_sid != sid
                    or (x, y) == (0, 0)
                    or not (0 <= x < dim and 0 <= y < dim)
                ):
                    continue
                terrain = record.terrain[x][y]
                if terrain != 21 and "wall" in terrain_names[terrain].lower():
                    wall_writes.append({
                        "change_ter": {"x": x, "y": y, "ter": 21}
                    })
            special_nodes[sid]["event_writes"] = wall_writes
            continue

        if not isinstance(record, ex2.TownRecord):
            # Outdoor ids >= 100 use the sector's 0x3000 string bank; the
            # 0x8005 node table is only valid for town specials. The handler
            # also clears a non-special terrain tile when state 0x1138:0e86
            # is zero.
            if sid >= 100:
                string_id = 3000 + record.index // 10 + (sid - 100)
                text = string_resources.get(string_id, "")
                if not text:
                    continue
                msg = convert_common.intern_scenario_string(
                    strings, decode_special_text(text)
                )
                sdf = (
                    ENCOUNTER_SDF_ROW
                    + ENCOUNTER_SDF_SLOT // ENCOUNTER_SDF_COLUMNS,
                    ENCOUNTER_SDF_SLOT % ENCOUNTER_SDF_COLUMNS,
                )
                ENCOUNTER_SDF_SLOT += 1
                actions = [("disp-msg", {"msg": (msg, -1, -1), "sdf": sdf})]
                clear_actions = []
                for (x, y), placed_sid in zip(
                    record.special_locs, record.special_ids
                ):
                    if placed_sid != sid or (x, y) == (0, 0):
                        continue
                    if not (0 <= x < dim and 0 <= y < dim):
                        continue
                    if record.terrain[x][y] < 0xD1:
                        clear_actions.append((
                            "change-ter",
                            {
                                "ex1": (x, y, -1),
                                "ex2": (0, -1, -1),
                            },
                        ))
                if clear_actions:
                    actions.append((
                        "branch",
                        {
                            "condition": {
                                "sdf_eq": {
                                    "row": 181,
                                    "col": 3,
                                    "value": 0,
                                }
                            },
                            "then": clear_actions,
                            "else": [],
                        },
                    ))
                special_nodes[sid] = {
                    "actions": actions,
                    "event_sdf": sdf,
                    "event_time": None,
                    "event_condition": None,
                    "event_writes": [],
                }
            continue

        node = node_table[sid] if sid < len(node_table) else {}
        indexed = {key: list(node.get(key, [])) for key in keys}
        indexed["messages"] = []
        for text in node.get("messages", []):
            indexed["messages"].append(len(strings))
            strings.append(decode_special_text(text))
        special_nodes[sid] = indexed
    return special_nodes, strings


def write_special_xml(
    path: Path,
    record: ex2.TownRecord | ex2.OutdoorRecord,
    dim: int,
    special_nodes: dict[int, dict],
    scenario_strings: list[str] | None = None,
) -> None:
    used_ids = _used_special_ids(record, dim)
    next_extra = max(
        max(used_ids, default=FIRST_SCENARIO_SPECIAL_ID - 1),
        FIRST_SCENARIO_SPECIAL_ID - 1,
    ) + 1
    text_parts: list[str] = []

    def emit(
        opcode: str,
        node_id: int,
        sdf: tuple[int, int] = (-1, -1),
        msg: tuple[int, int, int] = (-1, -1, -1),
        ex1: tuple[int, int, int] = (-1, -1, -1),
        ex2: tuple[int, int, int] = (-1, -1, -1),
        jump: int = -1,
    ) -> None:
        text_parts.append(_spec_node(opcode, node_id, ex1, ex2, msg, jump, sdf))

    for sid in sorted(used_ids):
        node = special_nodes.get(sid, {})
        set_sdfs = node.get("set_sdfs", [])
        messages = node.get("messages", [])
        actions = node.get("actions")
        event_sdf = node.get("event_sdf", (-1, -1))
        event_time = node.get("event_time")
        event_condition = node.get("event_condition")
        event_writes = node.get("event_writes", [])
        is_event = actions is not None
        if actions is None:
            actions = []
            for sdf in set_sdfs:
                actions.append(
                    ("set-sdf", {"sdf": _sdf_row_col(sdf), "ex1": (1, -1, -1)})
                )
            for msg in messages:
                actions.append(("disp-msg", {"msg": (msg, -1, -1)}))

        if is_event and not actions and event_writes:
            for write in event_writes:
                key, fields = next(iter(write.items()))
                if key == "set_sdf":
                    actions.append((
                        "set-sdf",
                        {
                            "sdf": (fields["row"], fields["col"]),
                            "ex1": (fields["value"], -1, -1),
                        },
                    ))
                elif key == "inc_sdf":
                    delta = fields["delta"]
                    actions.append((
                        "inc-sdf",
                        {
                            "sdf": (fields["row"], fields["col"]),
                            "ex1": (abs(delta), int(delta < 0), -1),
                        },
                    ))
                elif key == "change_ter":
                    actions.append((
                        "change-ter",
                        {
                            "ex1": (fields["x"], fields["y"], -1),
                            "ex2": (fields["ter"], -1, -1),
                        },
                    ))
                elif key in ("gold", "food"):
                    actions.append((
                        key,
                        {"ex1": (abs(fields), int(fields < 0), -1)},
                    ))
            event_writes = []
        if not actions and not event_writes:
            emit("nop", sid, sdf=event_sdf)
            continue

        end_id = next_extra
        next_extra += 1

        def allocate_action_sequence(action_list, first_node_id=None):
            nonlocal next_extra
            planned = []
            for action_index, (opcode, fields) in enumerate(action_list):
                if action_index == 0 and first_node_id is not None:
                    node_id = first_node_id
                else:
                    node_id = next_extra
                    next_extra += 1
                if opcode == "branch":
                    planned.append((
                        opcode,
                        fields,
                        node_id,
                        allocate_action_sequence(fields["then"]),
                        allocate_action_sequence(fields["else"]),
                    ))
                else:
                    planned.append((opcode, fields, node_id, None, None))
            return planned

        first_fixed = None
        if (
            actions
            and event_condition is None
            and event_time is None
            and not set_sdfs
        ):
            first_fixed = sid
        planned = allocate_action_sequence(actions, first_fixed)
        write_start = next_extra if event_writes else None
        next_extra += len(event_writes)
        first_target = (
            planned[0][2]
            if planned
            else (write_start if event_writes else end_id)
        )
        if event_condition is not None:
            first_guard = True

            def alloc_guard() -> int:
                nonlocal first_guard, next_extra
                if first_guard:
                    first_guard = False
                    return sid
                node_id = next_extra
                next_extra += 1
                return node_id

            # The event id is the head; additional guard nodes follow the
            # action and write allocations so existing chain ids stay stable.
            text_parts.extend(
                convert_common.lower_condition(
                    event_condition,
                    first_target,
                    end_id,
                    alloc_guard,
                    strings=scenario_strings,
                    town=record.index if isinstance(record, ex2.TownRecord) else None,
                )
            )
        elif event_time is not None:
            emit(
                "if-time",
                sid,
                ex1=(event_time, first_target, -1),
                jump=end_id,
            )
        elif set_sdfs:
            emit(
                "if-sdf",
                sid,
                sdf=_sdf_row_col(set_sdfs[0]),
                ex1=(1, end_id, -1),
                ex2=(1, first_target, -1),
            )

        def emit_action_sequence(planned_actions, continuation):
            nonlocal next_extra
            for i, (opcode, fields, node_id, then_plan, else_plan) in enumerate(
                planned_actions
            ):
                jump = (
                    planned_actions[i + 1][2]
                    if i + 1 < len(planned_actions)
                    else continuation
                )
                if opcode != "branch":
                    emit(
                        opcode,
                        node_id,
                        sdf=fields.get("sdf", (-1, -1)),
                        msg=fields.get("msg", (-1, -1, -1)),
                        ex1=fields.get("ex1", (-1, -1, -1)),
                        ex2=fields.get("ex2", (-1, -1, -1)),
                        jump=jump,
                    )
                    continue
                then_target = then_plan[0][2] if then_plan else jump
                else_target = else_plan[0][2] if else_plan else jump
                first_branch_guard = True

                def alloc_branch_guard() -> int:
                    nonlocal first_branch_guard, next_extra
                    if first_branch_guard:
                        first_branch_guard = False
                        return node_id
                    guard_id = next_extra
                    next_extra += 1
                    return guard_id

                text_parts.extend(
                    convert_common.lower_condition(
                        fields["condition"],
                        then_target,
                        else_target,
                        alloc_branch_guard,
                        strings=scenario_strings,
                        town=record.index if isinstance(record, ex2.TownRecord) else None,
                    )
                )
                emit_action_sequence(then_plan, jump)
                emit_action_sequence(else_plan, jump)

        emit_action_sequence(planned, write_start if event_writes else end_id)
        emit("nop", end_id, sdf=event_sdf)
        if event_writes:
            text_parts.extend(
                convert_common.emit_writes(event_writes, write_start)
            )

    emit("nop", next_extra)
    _write_specials_xml(path, text_parts)


def valid_rect(rect: tuple[int, int, int, int], dim: int) -> bool:
    top, left, bottom, right = rect
    return 0 <= top < bottom <= dim and 0 <= left < right <= dim


def write_town_map(
    out_dir: Path,
    town: ex2.TownRecord,
    signs: list[str],
    road_cells: set[tuple[int, int]],
    item_id_by_name: dict[str, int],
) -> None:
    features: dict[tuple[int, int], list[str]] = {}

    def add(x: int, y: int, marker: str) -> None:
        if 0 <= x < town.dim and 0 <= y < town.dim:
            features.setdefault((x, y), []).append(marker)

    for i, creature in enumerate(town.creatures):
        if (
            1 <= creature.number <= 168
            and 0 <= creature.x < town.dim
            and 0 <= creature.y < town.dim
        ):
            add(creature.x, creature.y, f"${i}")

    for i, (x, y) in enumerate(town.sign_locs):
        if i < len(signs) and signs[i]:
            add(x, y, f"!{i}")

    for i, item in enumerate(town.items):
        if (
            item.full_name in item_id_by_name
            and 0 <= item.x < town.dim
            and 0 <= item.y < town.dim
        ):
            add(item.x, item.y, f"@{i}")

    used_ids = _used_special_ids(town, town.dim)
    for (x, y), sid in zip(town.special_locs, town.special_ids):
        if sid in used_ids and (x, y) != (0, 0):
            add(x, y, f":{sid}")

    # Exile II and BoE both store the four start markers in N,E,S,W order.
    for marker, (x, y) in zip(("v", "<", "^", ">"), town.start_locs):
        add(x, y, marker)

    if CONVERT_WANDERING:
        for i, loc in enumerate(town.wandering_locs):
            if loc != (0, 0):
                add(loc[0], loc[1], f"*{i}")

    for x, y in road_cells:
        features.setdefault((x, y), []).append("&25")

    text = convert_common.format_map_grid(town.terrain, town.dim, features)
    (out_dir / f"town{town.index}.map").write_text(text, encoding="utf-8")


def write_town_xml(
    out_dir: Path,
    town: ex2.TownRecord,
    name: str,
    signs: list[str],
    item_id_by_name: dict[str, int],
    monster_map: list[int],
    spec_strings: list[str] | None = None,
    outdoor_entrance: tuple[int, int] | None = None,
    outdoor_exit: tuple[int, int] | None = None,
    creature_pids: dict[int, int] | None = None,
) -> None:
    dim = town.dim
    light = (
        LIGHT_NAMES[town.lighting_type]
        if 0 <= town.lighting_type < len(LIGHT_NAMES)
        else "lit"
    )
    # Exile II and BoE both treat each town's in-town rectangle as exit tiles.
    left, top, right, bottom = town.in_town_rect
    bounds = (top, left, bottom, right)
    if bounds == (0, 0, dim - 1, dim - 1):
        # BoE needs an on-map tile outside the rectangle to trigger an exit.
        bounds = (1, 1, dim - 2, dim - 2)
    boe_top, boe_left, boe_bottom, boe_right = bounds
    if not valid_rect(bounds, dim):
        raise ValueError(f"town {town.index} has invalid converted bounds {bounds}")

    text = xml_header("town", "2.0.0")
    text += f"  <size>{dim}</size>\n"
    text += f"  <name>{esc(name)}</name>\n"
    text += f"  <comment>Converted from Exile II town slot {town.index}.</comment>\n"
    text += (
        f'  <bounds top="{boe_top}" left="{boe_left}" '
        f'bottom="{boe_bottom}" right="{boe_right}" />\n'
    )
    text += "  <difficulty>0</difficulty>\n"
    text += f"  <lighting>{light}</lighting>\n"
    # Exile II exit specs are in N,E,S,W order, matching its start markers.
    # Zero is the no-special sentinel; the town record has no exit locations.
    # The final outdoor move uses the emitted tile after the engine's nudge.
    # Retain the old fallback only when no adjacent tile is walkable.
    steps = ((0, -2), (2, 0), (0, 2), (-2, 0))
    exit_events = _town_event_table(town)
    for i, (spec, direction) in enumerate(zip(town.exit_specs, ("n", "e", "s", "w"))):
        if outdoor_exit is not None or outdoor_entrance is not None:
            if outdoor_exit is not None:
                exit_x, exit_y = outdoor_exit
            else:
                dx, dy = steps[i]
                x, y = outdoor_entrance
                exit_x, exit_y = x + dx, y + dy
                if not (0 <= exit_x < OUTDOOR_DIM and 0 <= exit_y < OUTDOOR_DIM):
                    # Use the entrance at an edge so the engine nudges inward.
                    exit_x, exit_y = x, y
            text += f'  <exit dir="{direction}" x="{exit_x}" y="{exit_y}" />\n'
        if spec >= FIRST_SCENARIO_SPECIAL_ID or str(spec) in exit_events:
            text += f'  <onexit dir="{direction}">{spec}</onexit>\n'
    # The engine requires a flags element even when no flags are converted.
    text += "  <flags>\n"
    text += "  </flags>\n"

    if CONVERT_WANDERING:
        for wandering in town.wandering_lists:
            monsters = [m for m in wandering if 0 < m < len(monster_map)]
            if monsters:
                text += "  <wandering>\n"
                for monster in monsters:
                    text += f"    <monster>{monster_map[monster]}</monster>\n"
                text += "  </wandering>\n"

    for i, desc in enumerate(town.area_desc):
        if not desc or i >= len(town.area_rects):
            continue
        rect = town.area_rects[i]
        if not valid_rect(rect, dim):
            continue
        top, left, bottom, right = rect
        text += (
            f'  <area top="{top}" left="{left}" bottom="{bottom}" right="{right}">'
            f"{esc(desc)}</area>\n"
        )

    for i, value in enumerate(spec_strings or []):
        if value:
            text += f'  <string id="{i}">{esc(value)}</string>\n'

    for i, sign_text in enumerate(signs):
        if sign_text:
            text += f'  <sign id="{i}">{esc(sign_text)}</sign>\n'

    for i, item in enumerate(town.items):
        if (
            item.full_name not in item_id_by_name
            or not (0 <= item.x < dim and 0 <= item.y < dim)
        ):
            continue
        item_id = item_id_by_name[item.full_name]
        text += f'  <item id="{i}">\n'
        text += f"    <type>{item_id}</type>\n"
        if item.charges:
            text += f"    <charges>{item.charges}</charges>\n"
        text += "  </item>\n"

    for i, creature in enumerate(town.creatures):
        if not (
            1 <= creature.number <= 168
            and 0 <= creature.x < dim
            and 0 <= creature.y < dim
        ):
            continue
        boe_id = monster_map[creature.number]
        attitude = (
            ATTITUDE_NAMES[creature.attitude]
            if 0 <= creature.attitude < len(ATTITUDE_NAMES)
            else "hostile-a"
        )
        text += f'  <creature id="{i}">\n'
        text += f"    <type>{boe_id}</type>\n"
        text += f"    <attitude>{attitude}</attitude>\n"
        # Exile II also uses 2 for mobile creatures; BoE distinguishes only 0/1.
        text += f"    <mobility>{int(creature.mobile != 0)}</mobility>\n"
        if creature_pids is not None and i in creature_pids:
            text += f"    <personality>{creature_pids[i]}</personality>\n"
        if 200 <= creature.encounter <= 204:
            # Dormant Exile II groups wake through a matching town event.
            text += f"    <encounter>{creature.encounter}</encounter>\n"
        if 1 <= creature.spec1 < 120 and 0 <= creature.spec2 < 10:
            text += f'    <sdf x="{creature.spec1}" y="{creature.spec2}" />\n'
        text += "  </creature>\n"

    text += "</town>\n"
    (out_dir / f"town{town.index}.xml").write_text(text, encoding="utf-8")


TALK_WILDCARD = 25
TALK_STRIDE = 80

TALK_NODE_TYPE_NAMES = {
    0: "reg",
    1: "if-sdf",
    2: "set-sdf",
    3: "inn",
    4: "inn",
    6: "sell-prot",
    8: "sell-weap",
    9: "train",
    10: "buy-info",
    13: "sell-any",
    5: "shop",
    7: "shop",
    11: "shop",
    12: "shop",
    14: "shop",
    15: "shop",
    16: "shop",
    17: "shop",
    18: "shop",
    19: "shop",
    20: "shop",
    22: "buy-ship",
    23: "reg",
    105: "reg",
    130: "reg",
    134: "reg",
    21: "id",
    25: "ench",
    26: "ench",
    27: "ench",
    28: "ench",
    29: "ench",
}


def _make_talk_personality(
    records: list[ex2.TownDialogueRecord],
) -> dict:
    standard = next(
        (record for record in records if record.link2 == "stnd"), None
    )
    return {
        "title": "",
        "look": ex2.decode_game_text(standard.text1) if standard else "",
        "name": ex2.decode_game_text(standard.text2) if standard else "",
        "job": ex2.decode_game_text(standard.text3) if standard else "",
        "unknown": "",
    }


def _item_ids_in_range(
    item_table_names: list[str], item_id_by_name: dict[str, int],
    first: int, last: int,
) -> list[int]:
    if first > last:
        first, last = last, first
    ids: list[int] = []
    for index in range(max(0, first), min(len(item_table_names), last + 1)):
        name = item_table_names[index]
        if name and name in item_id_by_name:
            ids.append(item_id_by_name[name])
    return ids


def _make_talk_nodes(
    records: list[ex2.TownDialogueRecord],
    skipped: dict[str, int],
    town_index: int,
    shops: convert_common.ShopRegistry,
    item_id_by_name: dict[str, int],
    item_table_names: list[str],
) -> list[dict]:
    nodes = []
    for record in records:
        if record.link2 == "stnd":
            skipped["stnd"] += 1
            continue
        special_id = DIALOGUE_SPECIALS.get((town_index, record.type))
        if record.type not in TALK_NODE_TYPE_NAMES and special_id is None:
            skipped["unknown_type"] += 1
            continue
        keywords = (
            record.link2.split("@", 1)
            if "@" in record.link2
            else [record.link2]
        )
        if not all(keywords):
            skipped["empty_keyword"] += 1
            continue
        node = {
            "keywords": keywords,
            "type": TALK_NODE_TYPE_NAMES.get(record.type, "reg"),
            "params": [],
            "text1": ex2.decode_game_text(record.text1),
            "text2": ex2.decode_game_text(record.text2),
        }
        if special_id is not None:
            node["type"] = "call-local"
            node["params"] = [special_id]
        elif record.type == 1:
            node["params"] = [town_index, int(record.text1), 0]
            node["text1"] = ex2.decode_game_text(record.text2)
            node["text2"] = ex2.decode_game_text(record.text3)
        elif record.type == 2:
            node["params"] = [int(record.text2), int(record.text3), 1]
            node["text2"] = ""
        elif record.type in (3, 4):
            node["params"] = [15 if record.type == 3 else 5, 1, 0, 0]
            node["text1"] = ""
            node["text2"] = ex2.decode_game_text(record.text1)
        elif record.type == 10:
            node["params"] = [int(record.text3)]
            node["text1"], node["text2"] = node["text2"], node["text1"]
        elif record.type in (5, 7, 12, 17, 18):
            prompt = {
                5: "shop",
                7: "shop",
                12: "shop",
                17: "shop",
                18: "shop",
            }[record.type]
            first = int(record.text2) if record.text2.strip().isdigit() else 0
            last = int(record.text3) if record.text3.strip().isdigit() else first
            item_ids = _item_ids_in_range(
                item_table_names, item_id_by_name, first, last
            )
            shop_index = shops.item_shop(
                ex2.decode_game_text(record.text1).strip() or "Shop",
                item_ids,
                prompt,
            )
            node["type"] = "shop"
            node["params"] = [0, shop_index]
            node["text1"] = ex2.decode_game_text(record.text1)
            node["text2"] = ""
        elif record.type in (14, 15):
            first = int(record.text2) if record.text2.strip().isdigit() else 0
            last = int(record.text3) if record.text3.strip().isdigit() else first
            if first > last:
                first, last = last, first
            spell_ids = list(range(max(0, first), min(62, last + 1)))
            school = "mage" if record.type == 14 else "priest"
            shop_index = shops.spell_shop(
                ex2.decode_game_text(record.text1).strip() or "Spells",
                school,
                spell_ids,
            )
            node["type"] = "shop"
            node["params"] = [0, shop_index]
            node["text1"] = ex2.decode_game_text(record.text1)
            node["text2"] = ""
        elif record.type == 16:
            first = int(record.text2) if record.text2.strip().isdigit() else 0
            last = int(record.text3) if record.text3.strip().isdigit() else first
            if first > last:
                first, last = last, first
            recipe_ids = list(range(max(0, first), min(21, last + 1)))
            shop_index = shops.recipe_shop(
                ex2.decode_game_text(record.text1).strip() or "Alchemy",
                recipe_ids,
            )
            node["type"] = "shop"
            node["params"] = [0, shop_index]
            node["text1"] = ex2.decode_game_text(record.text1)
            node["text2"] = ""
        elif record.type in (11, 19):
            if record.text2.strip().isdigit() and record.text3.strip().isdigit():
                item_ids = _item_ids_in_range(
                    item_table_names, item_id_by_name,
                    int(record.text2), int(record.text3),
                )
            else:
                item_name = record.text3.strip().rstrip(".")
                item_id = item_id_by_name.get(item_name)
                if item_id is None:
                    for known, known_id in item_id_by_name.items():
                        if known.strip().rstrip(".").lower() == item_name.lower():
                            item_id = known_id
                            break
                item_ids = [item_id] if item_id is not None else []
            shop_index = shops.item_shop(
                ex2.decode_game_text(record.text1).strip() or "Shop",
                item_ids,
            )
            node["type"] = "shop"
            node["params"] = [0, shop_index]
            node["text1"] = ex2.decode_game_text(record.text1)
            node["text2"] = ""
        elif record.type == 22:
            node["type"] = "buy-ship"
            node["params"] = [400, 0, 3]
        elif record.type == 23:
            node["type"] = "reg"
        elif record.type == 20:
            shop_index = shops.heal_shop(
                ex2.decode_game_text(record.text1).strip() or "Healing"
            )
            node["type"] = "shop"
            node["params"] = [0, shop_index]
        elif record.type in (25, 26, 27, 28, 29):
            node["type"] = "ench"
            node["params"] = [0, 0, 0]
            node["text1"] = ex2.decode_game_text(record.text1)
            node["text2"] = ex2.decode_game_text(record.text2)
        nodes.append(node)
    return nodes


def build_talk_personalities(
    dialogues: list[ex2.TownDialogue],
    shops: convert_common.ShopRegistry,
    item_id_by_name: dict[str, int],
    item_table_names: list[str],
) -> tuple[
    dict[int, dict[int, dict]],
    dict[int, dict[int, int]],
    dict[int, list[dict]],
    dict[str, int],
]:
    """Allocate global pids and group regular dialogue by storage town."""
    records_by_pair: dict[
        tuple[int, int], list[ex2.TownDialogueRecord]
    ] = {}
    pairs_by_town: dict[int, set[int]] = {}
    for dialogue in dialogues:
        for record in dialogue.records:
            pair = (dialogue.index, record.link1)
            if record.link1 != TALK_WILDCARD:
                pairs_by_town.setdefault(dialogue.index, set()).add(record.link1)
            records_by_pair.setdefault(pair, []).append(record)

    skipped = {
        key: 0
        for key in (
            "stnd",
            "unknown_type",
            "empty_keyword",
        )
    }
    nodes_by_pair = {
        pair: _make_talk_nodes(
            records, skipped, pair[0], shops, item_id_by_name, item_table_names
        )
        for pair, records in records_by_pair.items()
    }

    # Each talk file declares its personality stride. The engine defaults to
    # 10 for existing scenarios, and Exile II uses the 80 creature slots.
    pid_by_pair: dict[tuple[int, int], int] = {}
    assigned_pairs: set[tuple[int, int]] = set()
    fallback_pid: dict[int, int] = {}
    fallback_used: dict[int, bool] = {}
    for town in range(NUM_TOWNS):
        link_ids = sorted(pairs_by_town.get(town, set()))
        for index, link1 in enumerate(link_ids[:TALK_STRIDE]):
            pid_by_pair[(town, link1)] = town * TALK_STRIDE + index
            assigned_pairs.add((town, link1))
        if len(link_ids) < TALK_STRIDE:
            fallback_pid[town] = town * TALK_STRIDE + len(link_ids)
            fallback_used[town] = False
        else:
            fallback_pid[town] = town * TALK_STRIDE
            fallback_used[town] = True
        for link1 in link_ids[TALK_STRIDE:]:
            pid_by_pair[(town, link1)] = fallback_pid[town]

    personalities_by_town: dict[int, dict[int, dict]] = {}
    for (town, link1), pid in pid_by_pair.items():
        if (town, link1) not in assigned_pairs:
            continue
        records = records_by_pair[(town, link1)]
        person = _make_talk_personality(records)
        person["nodes"] = nodes_by_pair[(town, link1)]
        personalities_by_town.setdefault(pid // TALK_STRIDE, {})[pid] = person

    wildcard_nodes_by_town: dict[int, list[dict]] = {}
    for town in range(NUM_TOWNS):
        records = records_by_pair.get((town, TALK_WILDCARD), [])
        nodes = nodes_by_pair.get((town, TALK_WILDCARD), [])
        if not fallback_used[town]:
            person = _make_talk_personality(records)
            # Wildcard nodes are emitted separately with for=-2. The allocated
            # personality is still needed by creatures using this fallback.
            person["nodes"] = []
            pid = fallback_pid[town]
            personalities_by_town.setdefault(pid // TALK_STRIDE, {})[pid] = person
        if nodes:
            wildcard_nodes_by_town.setdefault(town, []).extend(nodes)

    creature_pids: dict[int, dict[int, int]] = {}
    for town in range(NUM_TOWNS):
        by_slot = {
            slot: fallback_pid[town]
            for slot in range(ex2.TOWN_CREATURE_COUNT)
        }
        for link1 in pairs_by_town.get(town, set()):
            by_slot[link1] = pid_by_pair[(town, link1)]
        creature_pids[town] = by_slot

    return (
        personalities_by_town,
        creature_pids,
        wildcard_nodes_by_town,
        skipped,
    )


def write_talk_xml(
    out_dir: Path,
    town_index: int,
    personalities: dict[int, dict] | None = None,
    wildcard_nodes: list[dict] | None = None,
) -> tuple[int, int]:
    text = xml_header("dialogue", "2.0.0")
    if TALK_STRIDE != 10:
        text = text.replace(
            'boes="2.0.0"', f'boes="2.0.0" stride="{TALK_STRIDE}"'
        )
    personality_count = 0
    node_count = 0

    def emit_node(for_value: int, node: dict) -> None:
        nonlocal text, node_count
        text += f'  <node for="{for_value}">\n'
        for keyword in node["keywords"]:
            keyword = keyword[:4].ljust(4, "x")
            text += f"    <keyword>{esc(keyword)}</keyword>\n"
        text += f"    <type>{node.get('type', 'reg')}</type>\n"
        for value in node.get("params", []):
            text += f"    <param>{value}</param>\n"
        text += f"    <text>{esc(node['text1'])}</text>\n"
        if node["text2"]:
            text += f"    <text>{esc(node['text2'])}</text>\n"
        text += "  </node>\n"
        node_count += 1

    for pid, person in sorted((personalities or {}).items()):
        text += f'  <personality id="{pid}">\n'
        text += f"    <title>{esc(person['title'])}</title>\n"
        text += f"    <look>{esc(person['look'])}</look>\n"
        text += f"    <name>{esc(person['name'])}</name>\n"
        text += f"    <job>{esc(person['job'])}</job>\n"
        text += f"    <unknown>{esc(person['unknown'])}</unknown>\n"
        text += "  </personality>\n"
        personality_count += 1
        for node in person.get("nodes", []):
            emit_node(pid, node)
    for node in wildcard_nodes or []:
        emit_node(-2, node)
    text += "</dialogue>\n"
    (out_dir / f"talk{town_index}.xml").write_text(text, encoding="utf-8")
    return personality_count, node_count


def write_outdoor_map(
    out_dir: Path,
    sector: ex2.OutdoorRecord,
    entrances: list[tuple[int, int, int]],
    road_cells: set[tuple[int, int]],
) -> None:
    features: dict[tuple[int, int], list[str]] = {}
    for x, y, dest in entrances:
        features.setdefault((x, y), []).append(f"@{dest}")
    for i, (x, y) in enumerate(sector.sign_locs):
        if (x, y) == (0, 0):
            continue
        sign_text = sector.sign_texts[i] if i < len(sector.sign_texts) else ""
        if sign_text:
            features.setdefault((x, y), []).append(f"!{i}")
    for (x, y), sid in zip(sector.special_locs, sector.special_ids):
        if (
            sid >= FIRST_SCENARIO_SPECIAL_ID
            and (x, y) != (0, 0)
            and 0 <= x < OUTDOOR_DIM
            and 0 <= y < OUTDOOR_DIM
        ):
            features.setdefault((x, y), []).append(f":{sid}")
    for x, y in road_cells:
        features.setdefault((x, y), []).append("&25")
    text = convert_common.format_map_grid(sector.terrain, OUTDOOR_DIM, features)
    basename = f"out{sector.index % OUT_WIDTH}~{sector.index // OUT_WIDTH}"
    (out_dir / f"{basename}.map").write_text(text, encoding="utf-8")


def write_outdoor_xml(
    out_dir: Path, sector: ex2.OutdoorRecord, strings: list[str] | None = None
) -> None:
    name = sector.name or f"Outdoor sector {sector.index}"
    basename = f"out{sector.index % OUT_WIDTH}~{sector.index // OUT_WIDTH}"
    text = xml_header("sector", "2.0.0")
    text += f"  <name>{esc(name)}</name>\n"
    text += f"  <comment>Converted from Exile II outdoor sector {sector.index}.</comment>\n"
    for i, desc in enumerate(sector.area_desc):
        if not desc or i >= len(sector.area_rects):
            continue
        rect = sector.area_rects[i]
        if not valid_rect(rect, OUTDOOR_DIM):
            continue
        top, left, bottom, right = rect
        text += (
            f'  <area top="{top}" left="{left}" bottom="{bottom}" right="{right}">'
            f"{esc(desc)}</area>\n"
        )
    for i, value in enumerate(strings or []):
        if value:
            text += f'  <string id="{i}">{esc(value)}</string>\n'
    for i, (x, y) in enumerate(sector.sign_locs):
        if (x, y) == (0, 0):
            continue
        sign_text = sector.sign_texts[i] if i < len(sector.sign_texts) else ""
        if sign_text:
            text += f'  <sign id="{i}">{esc(decode_sign_text(sign_text))}</sign>\n'
    text += "</sector>\n"
    (out_dir / f"{basename}.xml").write_text(text, encoding="utf-8")


def convert(game_dir: Path, out_dir: Path, template_dir: Path) -> None:
    global ENCOUNTER_SDF_SLOT, CLEARED_SDF_SLOT

    ENCOUNTER_SDF_SLOT = 0
    CLEARED_SDF_SLOT = 0
    data = ex2.load_exile2(game_dir)
    string_resources = ex2.read_ne_string_resources(data.exe_bytes)
    dialogue_data = ex2.read_town_dialogue(data.exe_bytes)
    item_table_names = ex2.read_exe_item_names(data.exe_bytes)
    shops = convert_common.ShopRegistry()
    talk_files = 0
    talk_personalities = 0
    talk_nodes = 0
    scenario_strings: list[str] = []

    if out_dir.exists():
        shutil.rmtree(out_dir)
    (out_dir / "towns").mkdir(parents=True)
    (out_dir / "out").mkdir()

    monster_root = ET.parse(template_dir / "monsters.xml").getroot()
    boe_names: list[tuple[int, str]] = []
    for block in monster_root.findall("monster"):
        monster_id = int(block.get("id", "-1"))
        boe_names.append((monster_id, block.findtext("name") or ""))
    monster_map, missing = convert_common.build_monster_map(
        data.monster_names, boe_names
    )
    if missing:
        print(
            "warning: monsters with no BoE name match (using Townsperson): "
            + ", ".join(missing),
            file=sys.stderr,
        )
    shutil.copyfile(template_dir / "monsters.xml", out_dir / "monsters.xml")

    item_names = sorted(
        {
            item.full_name
            for town in data.towns
            for item in town.items
            if item.full_name
        }
        | {name for name in item_table_names if name}
        | {
            record.text3.strip().rstrip(".")
            for dialogue in dialogue_data
            for record in dialogue.records
            if record.type == 11 and record.text3.strip()
        }
        | {
            event["name"]
            for town_events in TOWN_EVENTS.values()
            for event_actions in town_events.values()
            for event in event_actions
            if event.get("action") == "give_item" and event.get("name")
        }
    )
    item_overrides: dict[str, dict] = {}
    stat_votes: dict[str, dict[tuple, int]] = {}
    for town in data.towns:
        for item in town.items:
            if not item.full_name:
                continue
            ability = _exile2_item_ability(item.ability, item.ability_strength, item.level)
            key = (
                item.variety, item.level, item.awkward, item.bonus,
                item.protection, item.charges, item.value,
                item.ability, item.ability_strength,
                item.identified, item.magic,
            )
            votes = stat_votes.setdefault(item.full_name, {})
            votes[key] = votes.get(key, 0) + 1
    for name, votes in stat_votes.items():
        best = max(votes.items(), key=lambda pair: pair[1])[0]
        (
            variety, level, awkward, bonus, protection, charges, value,
            ability_code, ability_strength, identified, magic,
        ) = best
        override = {
            "level": level,
            "awkward": awkward,
            "bonus": bonus,
            "protection": protection,
            "charges": charges,
            "value": value,
        }
        if 0 <= variety < len(ITEM_VARIETY_NAMES):
            override["variety"] = ITEM_VARIETY_NAMES[variety]
        ability = _exile2_item_ability(ability_code, ability_strength, level)
        if ability is not None:
            override["ability"] = ability
        if identified:
            override["identified"] = True
        if magic:
            override["magic"] = True
        item_overrides[name] = override
    convert_common.build_item_xml(
        template_dir / "items.xml", out_dir / "items.xml", item_names,
        stat_overrides=item_overrides,
    )
    item_id_by_name = {name: i for i, name in enumerate(item_names)}
    (
        talk_personalities_by_town,
        creature_pids_by_town,
        wildcard_nodes_by_town,
        talk_skipped,
    ) = build_talk_personalities(
        dialogue_data, shops, item_id_by_name, item_table_names
    )

    blockage_map = build_terrain_xml(
        template_dir, out_dir / "terrain.xml", data.terrain_names,
        data.terrain_flags,
    )
    walkable = {
        tid
        for tid, blockage in blockage_map.items()
        if blockage in ("none", "sight", "monsters")
    }
    town_roads: dict[int, set[tuple[int, int]]] = {}
    for town in data.towns:
        convert_common.make_start_locs_walkable(
            town.terrain, town.start_locs, town.dim, walkable
        )
        road_cells = convert_common.apply_road_states(
            town.terrain, town.dim, ROAD_UNDERLAY
        )
        town_roads[town.index] = road_cells
    sector_roads: dict[int, set[tuple[int, int]]] = {}
    sector_entrances: dict[int, list[tuple[int, int, int]]] = {}
    town_entrances: dict[int, tuple[int, int]] = {}
    town_exit_tiles: dict[int, tuple[int, int]] = {}
    for sector in data.outdoors:
        sector_roads[sector.index] = convert_common.apply_road_states(
            sector.terrain, OUTDOOR_DIM, ROAD_UNDERLAY
        )
        entrances = []
        for i, (x, y) in enumerate(sector.exit_locs):
            if (x, y) == (0, 0):
                continue
            dest = sector.exit_dests[i]
            entrances.append((x, y, dest))
            if dest not in town_entrances:
                town_entrances[dest] = (x, y)
                # Match the endless generator: all exits use the first
                # walkable neighbor, preferring south, east, north, then west.
                for dx, dy in ((0, 1), (1, 0), (0, -1), (-1, 0)):
                    exit_x, exit_y = x + dx, y + dy
                    if (
                        0 <= exit_x < OUTDOOR_DIM
                        and 0 <= exit_y < OUTDOOR_DIM
                        and sector.terrain[exit_x][exit_y] in walkable
                    ):
                        town_exit_tiles[dest] = (exit_x, exit_y)
                        break
            if sector.terrain[x][y] not in ENTRANCE_TERRAINS:
                sector.terrain[x][y] = 232
        sector_entrances[sector.index] = entrances

    tile_count = ex2g.build_terrain_sheets(
        game_dir, out_dir, data.terrain_pictures
    )

    write_header(out_dir, NUM_TOWNS)
    write_scenario_xml(out_dir, data, shops)
    write_nop_xml(out_dir / "scenario.xml")

    for town in data.towns:
        town_text = data.town_texts[town.index]
        name = town_text.name or f"Town {town.index}"
        signs = [decode_sign_text(sign) for sign in town_text.signs]
        write_town_map(
            out_dir / "towns",
            town,
            signs,
            town_roads[town.index],
            item_id_by_name,
        )
        special_nodes, spec_strings = build_special_nodes(
            town, town.dim, data.special_nodes, string_resources,
            data.terrain_names, item_id_by_name, scenario_strings
        )
        write_town_xml(
            out_dir / "towns",
            town,
            name,
            signs,
            item_id_by_name,
            monster_map,
            spec_strings,
            town_entrances.get(town.index),
            town_exit_tiles.get(town.index),
            creature_pids=creature_pids_by_town[town.index],
        )
        write_special_xml(
            out_dir / "towns" / f"town{town.index}.xml",
            town,
            town.dim,
            special_nodes,
            scenario_strings,
        )
        personality_count, node_count = write_talk_xml(
            out_dir / "towns",
            town.index,
            talk_personalities_by_town.get(town.index),
            wildcard_nodes_by_town.get(town.index),
        )
        talk_files += 1
        talk_personalities += personality_count
        talk_nodes += node_count

    for sector in data.outdoors:
        write_outdoor_map(
            out_dir / "out",
            sector,
            sector_entrances[sector.index],
            sector_roads[sector.index],
        )
        special_nodes, spec_strings = build_special_nodes(
            sector, OUTDOOR_DIM, data.special_nodes, string_resources,
            data.terrain_names, item_id_by_name, scenario_strings
        )
        write_outdoor_xml(out_dir / "out", sector, spec_strings)
        basename = f"out{sector.index % OUT_WIDTH}~{sector.index // OUT_WIDTH}"
        write_special_xml(
            out_dir / "out" / f"{basename}.xml",
            sector,
            OUTDOOR_DIM,
            special_nodes,
            scenario_strings,
        )

    convert_common.write_scenario_strings(out_dir / "scenario.xml", scenario_strings)
    print(
        f"Wrote {len(data.towns)} towns and {len(data.outdoors)} outdoor sectors "
        f"to {out_dir} ({tile_count} terrain tiles)."
    )
    print(
        f"Talk conversion: {talk_files} talk files, "
        f"{talk_personalities} personalities, {talk_nodes} talk nodes. "
        f"Skipped records: stnd={talk_skipped['stnd']}, "
        f"unknown types={talk_skipped['unknown_type']}, "
        f"empty keywords={talk_skipped['empty_keyword']}."
    )


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--game-dir",
        type=Path,
        default=ex2.DEFAULT_GAME_DIR,
        help="Directory containing TOWN.DAT, OUTDOOR.DAT and EXILE2.EXE",
    )
    parser.add_argument(
        "--out",
        type=Path,
        default=find_repo_root() / "build" / "exile2-scenario",
        help="Output scenario directory",
    )
    parser.add_argument(
        "--template",
        type=Path,
        default=default_template(),
        help="BoE scenario directory to take terrain/items/monsters from",
    )
    args = parser.parse_args(argv)

    if not args.game_dir.is_dir():
        print(f"error: game directory not found: {args.game_dir}", file=sys.stderr)
        return 1
    for name in ("terrain.xml", "items.xml", "monsters.xml"):
        if not (args.template / name).is_file():
            print(
                f"error: template scenario is missing {name}: {args.template}",
                file=sys.stderr,
            )
            return 1

    try:
        convert(args.game_dir, args.out, args.template)
    except (OSError, ValueError, ET.ParseError) as exc:
        print(f"convert_exile2: error: {exc}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
