#!/usr/bin/env python3
"""
Convert an Exile III: Ruined World installation into a Blades of Exile
scenario (the "v3" scenario format, i.e. XML scenario with a binary
header.exs).

Usage:
    python3 scripts/exile3/convert_exile3.py \
        --game-dir "$HOME/Downloads/Exile Anthology/Exile 3" \
        --out build/exile3-scenario

The conversion is intentionally asset-free: it reads the user's own game
files and writes a scenario.  Nothing from the Exile III data files is
checked into this repository.

What is converted today
-----------------------
* All 200 town slots: 120 map-bearing slots (64x64, 48x48, 32x32) plus the
  80 "outdoor towns" (120..199), which reuse the outdoor sector terrain.
* Town names, difficulties and sign texts from EXILE3.EXE.
* Town headers: area descriptions, placed specials, sign locations,
  start/exit locations, preset items, preset fields, wandering groups,
  town entry specials, chop time.
* Town creature starts (14-byte Exile III records).
* All 90 outdoor sectors with terrain, sector names and area descriptions.
* The original outdoor town-entrance table (exit_locs / exit_dests).

What is *not* converted yet (see README.md for the plan)
-------------------------------------------------------
* Exile III dialogue (talkN.xml contains no nodes).
* Exile III item and terrain tables (the scenario uses BoE's item table as a
  placeholder and remaps terrain by name).  Terrain *pictures* are decoded:
  EXILE3.EXE has a 256-entry terrain-id -> picture table at file offset
  0x00B6A0, and the converter writes the correct tile into custom-graphics
  slot `terrain_id`.  Monster names and MONST art are converted; combat stats
  are cloned from the matching BoE monster.
* Outdoor town entrance locations for towns other than town 0.
* Outdoor wandering/encounter metadata, outdoor special nodes.
* Exile III graphics and sounds.

The output is a valid BoE scenario directory; it can be opened in the
engine's scenario editor and played.  It is a faithful *map* conversion,
not yet a faithful *game* conversion.
"""

from __future__ import annotations

import argparse
import copy
from collections import Counter
import dataclasses
import html
import json
import shutil
import sys
from pathlib import Path
from xml.etree import ElementTree as ET

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import convert_common
from convert_common import (
    ITEM_MATERIAL_PREFIXES,
    MONSTER_NAME_ALIASES,
    _item_match_key,
    build_item_xml,
    build_monster_map,
    normalize_name,
)

import exile3_format as ex3
import exile3_graphics as ex3g

# Exile III world layout: 90 outdoor sectors in a 9-wide, 10-tall grid.
OUT_WIDTH = 9
OUT_HEIGHT = 10

# The original game starts in Fort Emergence.  The EXE town-name table is not
# indexed by TOWN.DAT slot: slots 20, 39, 67, 68, 69, 83 and 112-119 are
# unnamed template/placeholder maps, so every later name is shifted.  The
# actual Fort Emergence map is TOWN.DAT slot 21 (the manual's landmarks match
# it: bookshelf at (10,4), Anaximander's chair at (1,5), guest quarters at
# x=57..63, y=3..18).  The outdoor "Fort Emergence Area" entrance at (20,25)
# also points at slot 21.
START_TOWN = 21
# Fort Emergence's ordinary south exit leads to Upper Exile (outdoor sector
# 89, "Near Fort Emergence"); its north gate is the special portal up to the
# surface (sector 73, "Fort Emergence Area").
START_SECTOR_INDEX = 89
START_SECTOR = (START_SECTOR_INDEX % OUT_WIDTH, START_SECTOR_INDEX // OUT_WIDTH)

# The new game begins in the guest bedroom in Fort Emergence.  The room has
# the intro scroll on the table at (59,4), dressers at (58,4)/(58,7), and beds
# at x=60..62.  The bedroom's special encounter is at (61,6); that is the
# data-backed start trigger, not a guessed centre tile.
START_LOC = (61, 6)

# Upper Exile's town entrance for the demo start, used as the initial
# outdoor return position.  This is the outdoor town entrance at (36,36) in
# sector 89; it is not a gate-arrival formula and is not used by the
# town->outdoor gate links.
START_OUTDOOR_LOC = (36, 36)

# Exile III stores a town's four start markers in N,E,S,W order.  A gate
# special sitting next to one of those markers leaves through that side of the
# town.  The outdoor end of the gate is the town's `city_locs` entrance tile;
# the party emerges on the tile immediately outside it, exactly as BoE's own
# end_town_mode() offsets the party when it walks off a town edge.  This is a
# direction table, not a per-town destination table.
TOWN_START_OUTDOOR_STEP = (
    (0, -1),  # north start -> arrive north of the outdoor entrance
    (1, 0),   # east start  -> arrive east of the outdoor entrance
    (0, 1),   # south start -> arrive south of the outdoor entrance
    (-1, 0),  # west start  -> arrive west of the outdoor entrance
)

# The opposite direction: from a start marker toward the town interior.
TOWN_START_INWARD_STEP = (
    (0, 1),   # north start -> inward is south
    (-1, 0),  # east start  -> inward is west
    (0, -1),  # south start -> inward is north
    (1, 0),   # west start  -> inward is east
)

# Event destinations are only populated from decoded event data.  Do not put
# individual Fort Emergence gates in here: the Exile event table has not been
# decoded yet, and hard-coded destination guesses caused wrong transitions.
TOWN_RELOCATE_NODES: dict[int, dict[int, tuple[tuple[int, int], tuple[int, int]]]] = {}
TOWN_RELOCATE_MESSAGES: dict[int, dict[int, str]] = {}

# BoE Stuff Done Flags are 350 rows x 50 columns.  Rows 304 and 305 are used
# by the engine for party status/return location, so encounter one-shot
# markers start at row 310 and are allocated sequentially in conversion order.
ENCOUNTER_SDF_ROW = 310
ENCOUNTER_SDF_COLUMNS = 50
ENCOUNTER_SDF_SLOT = 0

# Outdoor (sector index, special id) events whose text is already delivered by
# the matching town gate node.  The converter would otherwise emit the same
# "You emerge..." text twice: once from the town gate and once from the
# outdoor event tile, which is exactly what the player sees when leaving.
CONSUMED_OUTDOOR_EVENTS: set[tuple[int, int]] = set()

# Cross-town level links that are genuine stairs/level changes.  These use
# the silent ``stair`` opcode (TOWN_STAIR with ex2b == 1), not the visible
# "stairway up/down" dialog.  Do not put Fort Emergence in this table.
TOWN_STAIR_NODES: dict[int, dict[int, tuple[tuple[int, int], int, tuple[int, int]]]] = {
    # The manual places the working Portal Fortress portal at (5,42) and the
    # Tower of Magi portal chamber at (10,37); these two are the same link.
    24: {
        11: ((10, 37), 40, (5, 42)),
    },
    40: {
        2: ((5, 42), 24, (10, 37)),
    },
}

# Exile monster ids are not BoE monster ids.  They are mapped by name in
# convert(); never write a raw Exile monster id into the scenario.
CONVERT_CREATURES = True
# Wandering encounters are converted but disabled while the converted scenarios
# are being play-tested; flipping this switch re-enables them.
CONVERT_WANDERING = True
# The Exile item table is decoded and written as a custom items.xml, so
# preset item ids can be used directly.
CONVERT_ITEMS = True

# Exile monster id -> BoE monster id, populated by build_monster_map().
MONSTER_ID_MAP: list[int] = []

# The extracted Exile III event table is kept next to this converter.  It
# contains handler-derived ids as well as ids in the town placement array, so
# references from town code are not lost when only white spots are converted.
TOWN_EVENT_DATA = json.loads(
    Path(__file__).with_name("town_events.json").read_text(encoding="utf-8")
)
TOWN_EVENTS = TOWN_EVENT_DATA["events"]
TOWN_EVENT_CONDITIONS = TOWN_EVENT_DATA["conditions"]
TOWN_EVENT_WRITES = TOWN_EVENT_DATA["writes"]

OUTDOOR_EVENT_DATA = json.loads(
    Path(__file__).with_name("outdoor_events.json").read_text(encoding="utf-8")
)
OUTDOOR_SCRIPT_EVENTS = OUTDOOR_EVENT_DATA.get("events", {})


def mapped_monster_id(exile_id: int) -> int:
    # Exile III monster ids are 1-based: id 0 is the empty creature slot.
    # The name table is a flat 0-based list, so id N uses name N-1.  Using
    # the id directly shifted every monster by one (and, before the resource
    # 17 fix, by seven more), which is why NPCs had the wrong names/graphics.
    if 1 <= exile_id <= len(MONSTER_ID_MAP):
        return MONSTER_ID_MAP[exile_id - 1]
    return 1  # Townsperson fallback

# Exile III preset field types use BoE's legacy numbering; translate to the
# current eFieldType values written in map features.
EXILE_PRESET_FIELD_TYPES = {
    3: 10,   # web
    4: 11,   # crate
    5: 12,   # barrel
    6: 13,   # barrier fire
    7: 14,   # barrier force
    8: 15,   # quickfire
    14: 16,  # small blood
    15: 17,  # medium blood
    16: 18,  # large blood
    17: 19,  # small slime
    18: 20,  # large slime
    19: 21,  # ash
    20: 22,  # bones
    21: 23,  # rubble
}

# Attitudes use the same numeric order as BoE's eAttitude enum.
ATTITUDE_NAMES = ("docile", "hostile-a", "friendly", "hostile-b")
LIGHT_NAMES = ("lit", "dark", "drains", "none")

# eEnchant values as written by the XML stream operators.
ENCHANT_NAMES = {
    0: "+1",
    1: "+2",
    2: "+3",
    3: "shoot-flame",
    4: "flaming",
    5: "+5",
    6: "blessed",
    7: "+4",
}

# eMonstTime values as written by the XML stream operators.
TIME_NAMES = {
    1: "after-day",
    2: "until-day",
    3: "travel-c",
    4: "travel-a",
    5: "travel-b",
    6: "after-event",
    7: "until-event",
    8: "after-chop",
}

# Exile talk-node type -> BoE talk-node type.  Types whose records carry shop
# stock are converted separately in _convert_talk_node.
TALK_NODE_TYPE_NAMES = {
    0: "reg",
    1: "if-sdf",
    2: "set-sdf",
    3: "inn",
    4: "if-time",
    6: "sell-prot",
    8: "sell-weap",
    9: "train",
    10: "buy-info",
    13: "sell-any",
    18: "shop",
    19: "id",
    20: "ench",
    21: "buy-town",
    22: "buy-town",
    23: "reg",
    24: "buy-town",
    25: "reg",
    26: "end-fight",
    27: "end-alarm",
    28: "end-die",
    29: "call-local",
    30: "call-global",
}

WEAPON_ITEM_NAMES = (
    "knife", "sword", "club", "mace", "axe", "spear", "hammer", "rapier",
    "flail", "bardiche", "halberd", "blade", "razor", "dart", "bow",
    "crossbow", "bolt", "arrow", "javelin",
)


def _weapon_stock(item_names: list[str], level: int) -> list[int]:
    ids = []
    tiers = ("Stone", "Bronze", "Iron", "Steel", "Magic")
    max_tier = max(0, min(len(tiers) - 1, level - 1))
    for item_id in range(35, 124):
        name = item_names[item_id] if item_id < len(item_names) else ""
        low = name.lower()
        if not any(word in low for word in WEAPON_ITEM_NAMES):
            continue
        tier = 0
        for index, prefix in enumerate(tiers):
            if low.startswith(prefix.lower()):
                tier = index
                break
        if tier <= max_tier:
            ids.append(item_id)
    return ids


ARMOR_ITEM_NAMES = (
    "armor", "shield", "helm", "gloves", "gauntlets", "boots",
)


def _armor_stock(item_names: list[str], level: int) -> list[int]:
    ids = []
    tiers = ("Leather", "Bronze", "Iron", "Steel", "Magic")
    max_tier = max(0, min(len(tiers) - 1, level - 1))
    for item_id in range(124, 175):
        name = item_names[item_id] if item_id < len(item_names) else ""
        low = name.lower()
        if not any(word in low for word in ARMOR_ITEM_NAMES):
            continue
        tier = 0
        for index, prefix in enumerate(tiers):
            if low.startswith(prefix.lower()):
                tier = index
                break
        if tier <= max_tier:
            ids.append(item_id)
    return ids


def _general_stock(
    item_names: list[str], level: int, item_values: list[int] | None = None
) -> list[int]:
    ids = []
    max_price = max(1, level) * 100
    for item_id in range(len(item_names)):
        name = item_names[item_id]
        if not name:
            continue
        low = name.lower()
        if any(word in low for word in WEAPON_ITEM_NAMES):
            continue
        if any(word in low for word in ARMOR_ITEM_NAMES):
            continue
        if low in ("gold", "food") and item_id > 3:
            continue
        if not (
            item_id <= 34
            or 175 <= item_id <= 255
            or 256 <= item_id <= 279
        ):
            continue
        if item_values is not None and item_id < len(item_values):
            if item_values[item_id] > max_price:
                continue
        ids.append(item_id)
    return ids


TALK_FLAG_SDF_ROW = 346
TALK_FLAG_SDF_COLUMNS = 50


def _talk_flag_index(node: dict) -> int:
    """Return an Exile III talk flag as its flat state-byte index.

    Talk node flags are stored as two coordinates on the game's 10-column
    state-byte bank (the same bank the map handlers address as
    ``es:[0x84 + 10 * town + special_id]``).  ``extras[0] * 10 + extras[1]``
    is the byte offset used by the map handlers.
    """
    extras = list(node.get("extras", [])) + [0, 0, 0, 0]
    return extras[0] * 10 + extras[1]


def build_talk_flag_map(data: ex3.Exile3Data) -> dict[int, tuple[int, int]]:
    """Map Exile III talk flags to BoE SDF coordinates.

    Reuse the handler state-byte mapping so a talk condition and a map event
    refer to the same BoE SDF.  Flags only referenced by dialogue are placed
    in the free rows above the state-byte and encounter allocations.
    """
    existing: dict[int, tuple[int, int]] = {}
    for address, value in TOWN_EVENT_DATA.get("state_byte_map", {}).items():
        if not address.startswith("1150:"):
            continue
        try:
            offset = int(address[5:], 16)
        except ValueError:
            continue
        existing[offset] = (int(value["row"]), int(value["col"]))
    used = {
        _talk_flag_index(node)
        for nodes in data.talk_nodes.values()
        for node in nodes
        if node.get("type") in (1, 2)
    }
    mapping: dict[int, tuple[int, int]] = {}
    for flag in sorted(used):
        if flag in existing:
            mapping[flag] = existing[flag]
    slot = 0
    for flag in sorted(used):
        if flag in mapping:
            continue
        row = TALK_FLAG_SDF_ROW + slot // TALK_FLAG_SDF_COLUMNS
        if row >= 350:
            raise ValueError("ran out of SDF rows for talk flags")
        mapping[flag] = (row, slot % TALK_FLAG_SDF_COLUMNS)
        slot += 1
    return mapping


def _convert_talk_node(
    node: dict,
    shops: convert_common.ShopRegistry,
    item_names: list[str],
    talk_flag_map: dict[int, tuple[int, int]],
    unknown_text: str = "",
    item_values: list[int] | None = None,
) -> dict | None:
    node_type = node.get("type")
    extras = list(node.get("extras", [0, 0, 0, 0]))
    while len(extras) < 4:
        extras.append(0)
    text = node.get("text", "")
    keywords = [keyword for keyword in (node.get("link1"), node.get("link2")) if keyword]
    if not keywords:
        return None
    text1 = text
    text2 = ""
    params: list[int] = []
    name = (text or "").strip() or "Shop"
    level = extras[0] if extras and extras[0] > 0 else 1

    if node_type in (5, 7, 11, 12, 17):
        if node_type == 11:
            item_ids = [1, 2, 3]
        elif node_type == 5:
            item_ids = _armor_stock(item_names, level)
        elif node_type == 7:
            item_ids = _weapon_stock(item_names, level)
        else:
            if node_type == 17:
                level = max(extras[0], extras[1], 1)
            item_ids = _general_stock(item_names, level, item_values)
        shop_index = shops.item_shop(name, item_ids)
        type_name = "shop"
        params = [0, shop_index]
        text1 = text
        text2 = ""
    elif node_type in (14, 15):
        school = "mage" if node_type == 14 else "priest"
        spell_ids = list(range(0, min(62, max(1, level * 10))))
        shop_index = shops.spell_shop(name, school, spell_ids)
        type_name = "shop"
        params = [0, shop_index]
    elif node_type == 16:
        recipe_ids = list(range(0, min(21, max(1, level * 3 + 2))))
        shop_index = shops.recipe_shop(name, recipe_ids)
        type_name = "shop"
        params = [0, shop_index]
    elif node_type == 18:
        shop_index = shops.heal_shop(name)
        type_name = "shop"
        params = [0, shop_index]
    elif node_type == 2:
        flag = _talk_flag_index(node)
        row, col = talk_flag_map[flag]
        type_name = "set-sdf"
        params = [row, col, 1]
    elif node_type == 10:
        type_name = "buy-info"
        params = [extras[0]]
        text1 = text
        text2 = ""
    elif node_type == 19:
        type_name = "id"
        params = [extras[0]]
    elif node_type == 20:
        type_name = "ench"
        params = [extras[0], extras[1], extras[2]]
    elif node_type == 21:
        type_name = "buy-spec-item"
        params = [extras[1], extras[0]]
    elif node_type in (22, 24):
        type_name = "buy-town"
        params = [extras[0], extras[1]]
    elif node_type == 1:
        flag = _talk_flag_index(node)
        row, col = talk_flag_map[flag]
        type_name = "if-sdf"
        params = [row, col, extras[2]]
        # The Exile node text is the answer shown when the flag is set; BoE
        # selects the second string when the if-sdf condition passes.
        text1 = unknown_text
        text2 = text
    elif node_type in (3, 4, 6, 26, 27, 28, 29, 30):
        type_name = TALK_NODE_TYPE_NAMES[node_type]
        params = [value for value in extras if value != 0] or []
        if node_type == 3:
            params = extras[:4]
        elif node_type == 4:
            params = [extras[0]]
    elif node_type in (0, 23, 25):
        type_name = "reg"
        params = []
    else:
        type_name = TALK_NODE_TYPE_NAMES.get(node_type)
        if type_name is None:
            return None
        params = [value for value in extras if value != 0]
    return {
        "keywords": keywords,
        "type": type_name,
        "params": params,
        "text1": text1,
        "text2": text2,
    }


def esc(text: str) -> str:
    return html.escape(convert_common.xml_safe(text), quote=False)


def xml_header(root: str, version: str = "2.0.0") -> str:
    return (
        '<?xml version="1.0" encoding="UTF-8" standalone="no" ?>\n'
        f'<{root} boes="{version}">\n'
    )


# ---------------------------------------------------------------------------
# BoE template handling
# ---------------------------------------------------------------------------


def find_repo_root() -> Path:
    here = Path(__file__).resolve()
    # scripts/exile3/convert_exile3.py -> repository root
    return here.parents[2]


def default_template() -> Path:
    return find_repo_root() / "rsrc" / "scenarios" / "busywork"


def parse_boe_item_ids(items_xml: Path) -> set[int]:
    tree = ET.parse(items_xml)
    root = tree.getroot()
    return {int(elem.get("id", "-1")) for elem in root.findall("item")}


def parse_boe_terrain_blockage(terrain_xml: Path) -> dict[int, str]:
    tree = ET.parse(terrain_xml)
    root = tree.getroot()
    result = {}
    for elem in root.findall("terrain"):
        tid = int(elem.get("id", "-1"))
        block_elem = elem.find("blockage")
        result[tid] = (block_elem.text or "none").strip() if block_elem is not None else "none"
    return result


def _norm_terrain_name(name: str) -> str:
    out = []
    for ch in name.lower():
        out.append(ch if ch.isalnum() else " ")
    return " ".join("".join(out).split())


# Special types whose first flag is a terrain id.  (BED's flag is a graphic
# number, not a terrain id; town/belt/etc. flags are not terrain ids either.)
_SPECIAL_TERRAIN_FLAG_TYPES = {
    "step-change",
    "use-change",
    "unlock",
    "lock",
    "fragile",
}


def _remap_special_terrain_flags(
    block: ET.Element, boe_to_exile: dict[int, int]
) -> None:
    """Translate BoE terrain ids inside a copied terrain special to Exile ids.

    The behaviour blocks are copied from BoE, so a door's
    ``step-change``/``unlock`` flag still says e.g. BoE 129 (Open Door).  In
    the converted table id 129 is *Moldy Basalt Wall*, which is why opening
    or stepping on a door replaced it with the wrong wall.  Translate those
    targets back to the Exile terrain that carries the same name.
    """
    special = block.find("special")
    if special is None:
        return
    kind = special.findtext("type") or "none"
    if kind not in _SPECIAL_TERRAIN_FLAG_TYPES:
        return
    flag = special.find("flag")
    if flag is None or flag.text is None:
        return
    try:
        value = int(flag.text)
    except ValueError:
        return
    if value in boe_to_exile:
        flag.text = str(boe_to_exile[value])


def _set_terrain_special(
    block: ET.Element, kind: str, flag: int, flag2: int = 0, flag3: int = 0
) -> None:
    special = block.find("special")
    if special is None:
        special = ET.SubElement(block, "special")
    for child in list(special):
        special.remove(child)
    ET.SubElement(special, "type").text = kind
    for value in (flag, flag2, flag3):
        ET.SubElement(special, "flag").text = str(value)


def build_terrain_xml(
    template_xml: Path,
    out_xml: Path,
    exile_names: list[str],
    behavior_map: dict[int, int],
    boe_names: list[tuple[int, str]],
    terrain_flags: list[int],
) -> None:
    """Create a 256-entry terrain table using Exile III pictures and names.

    Exile III's own terrain movement/obstacle class table drives blockage;
    door, portcullis, secret-door and cracked-wall behavior is derived from
    the terrain names.  The BoE block is only a template for presentation
    fields (sound, light, editor metadata); its blockage and special are
    replaced with the Exile III values.
    """
    tree = ET.parse(template_xml)
    root = tree.getroot()
    boe_blocks: dict[int, ET.Element] = {}
    for elem in root.findall("terrain"):
        boe_blocks[int(elem.get("id", "-1"))] = elem

    ids_by_name: dict[str, int] = {}
    for terrain_id, name in enumerate(exile_names):
        ids_by_name.setdefault(name, terrain_id)

    def paired_id(name: str, suffix: str, replacement: str) -> int | None:
        if not name.endswith(suffix):
            return None
        prefix = name[: -len(suffix)]
        target = prefix + replacement
        if target in ids_by_name:
            return ids_by_name[target]
        if suffix == "w. Door" and prefix.strip() == "Wall":
            return ids_by_name.get("Open Door")
        return None

    def closed_portcullis_for(name: str) -> int | None:
        if not name.endswith("Open Portcullis"):
            return None
        return ids_by_name.get(name[: -len("Open Portcullis")] + "Closed Portcullis")

    new_root = ET.Element("terrains", dict(root.attrib))
    for exile_id in range(256):
        source = boe_blocks.get(behavior_map.get(exile_id, exile_id))
        if source is None:
            continue
        block = copy.deepcopy(source)
        block.set("id", str(exile_id))
        name = exile_names[exile_id]
        name_elem = block.find("name")
        if name_elem is None:
            name_elem = ET.SubElement(block, "name")
        name_elem.text = name
        pic_elem = block.find("pic")
        if pic_elem is None:
            pic_elem = ET.SubElement(block, "pic")
        # The engine's terrain renderer treats picture >= 1000 as a custom
        # scenario graphic and passes picture - 1000 to find_graphic().
        # Terrain id N is stored in custom slot N, so the picture must be
        # 1000 + N.
        pic_elem.text = str(1000 + exile_id)
        # The full-screen map uses <map>.  Leaving the BoE base map icon
        # here makes the map show unrelated BoE symbols.  -1 (NO_PIC) makes
        # the engine fall back to the custom <pic> tile instead.  The XML
        # reader requires the element to exist.
        map_elem = block.find("map")
        if map_elem is None:
            map_elem = ET.SubElement(block, "map")
        map_elem.text = "-1"

        # Exile III's tiles are complete 28x36 pieces with their own edges.
        # In particular, water ids 50..62 are distinct baked shore/corner
        # tiles, so adding BoE fluid frills would draw a second shore mask on
        # top of the baked art (edges appearing on the neighboring grass).
        # Exile never auto-trims, so force trim off and remove editor frills.
        trim_type = "none"
        trim_for = -1
        if name == "Walkway":
            # Exile has two walkway terrains with different ground under the
            # path.  The corner art confirms it: 245's corner tiles have the
            # cyan Cave Floor edges, 246's have the green Grass edges.  BoE's
            # trim-for is a ground class, so use the real ground instead of
            # forcing every path to draw Cave Floor edges.
            trim_type = "walkway"
            trim_for = 0 if exile_id == 245 else 1
        for tag, text in (("trim", trim_type), ("trim-for", str(trim_for)), ("transform", "0")):
            elem = block.find(tag)
            if elem is None:
                elem = ET.SubElement(block, tag)
            elem.text = text
        for editor in block.findall("editor"):
            for child in list(editor):
                if child.tag == "frill":
                    editor.remove(child)

        movement_class = terrain_flags[exile_id]
        blockage = {0: "none", 1: "none", 2: "none", 3: "move", 4: "move-and-shoot"}.get(
            movement_class, "move-and-sight"
        )
        if "Secret Door" in name:
            blockage = "sight"
        blockage_elem = block.find("blockage")
        if blockage_elem is None:
            blockage_elem = ET.SubElement(block, "blockage")
        blockage_elem.text = blockage

        boat_elem = block.find("boat")
        if boat_elem is None:
            boat_elem = ET.SubElement(block, "boat")
        boat_elem.text = (
            "true"
            if movement_class == 3 and ("Water" in name or "Pool" in name)
            else "false"
        )

        # Keep the BoE template's ground class.  Forcing every walkable
        # terrain to ground class 0 made Grass paths draw Cave Floor edges.
        # The source block is chosen by exact Exile name, so its ground class
        # is the matching BoE ground (Cave Floor=0, Grass=1, Hills=4, ...).

        source_special = source.find("special")
        source_type = source_special.findtext("type") if source_special is not None else "none"
        source_flags = [-1, 0, 0]
        if source_special is not None:
            for i, flag_elem in enumerate(source_special.findall("flag")[:3]):
                try:
                    source_flags[i] = int(flag_elem.text)
                except (TypeError, ValueError):
                    pass

        def set_special(kind: str, flag: int, flag2: int | None = None, flag3: int | None = None) -> None:
            if flag2 is None:
                flag2 = source_flags[1] if source_type == kind else 0
            if flag3 is None:
                flag3 = source_flags[2] if source_type == kind else 0
            _set_terrain_special(block, kind, flag, flag2, flag3)

        open_door = paired_id(name, "w. Door", "w. Open Door")
        open_portcullis = paired_id(name, "Closed Portcullis", "Open Portcullis")
        closed_portcullis = closed_portcullis_for(name)
        if open_door is not None:
            # Closed door -> open door.  Keep the BoE door-opening sound
            # (flag2 = 58) instead of falling back to the generic step noise.
            set_special("step-change", open_door, 58, 0)
        elif name == "Open Door":
            closed_door = ids_by_name.get("Wall w. Door")
            if closed_door is not None:
                set_special("use-change", closed_door, 59, 0)
            else:
                set_special("none", -1)
        elif name.endswith("w. Open Door"):
            closed_door = ids_by_name.get(name.replace("w. Open Door", "w. Door"))
            if closed_door is not None:
                set_special("use-change", closed_door, 59, 0)
            else:
                set_special("none", -1)
        elif open_portcullis is not None:
            set_special("unlock", open_portcullis)
        elif closed_portcullis is not None:
            set_special("lock", closed_portcullis)
        elif name.startswith("Cracked ") and "Rubble" in ids_by_name:
            set_special("fragile", ids_by_name["Rubble"])
        elif name in {
            "Town", "Tower", "City", "Small Building", "Cavern", "Cave", "Pit"
        }:
            # These are Exile III's outdoor town-entrance terrains.  BoE only
            # starts a town when the terrain special is "town"; the @town map
            # feature alone is not enough.
            set_special("town", 0, 0, 0)
        elif (
            "Sign" in name
            or "Painting" in name
            or "Crossed Weapons" in name
            or "Runes" in name
            or "Obelisk" in name
        ):
            # BoE reads sign text only from terrain whose special is sign.
            # The text itself comes from the town/outdoor sign_locs that the
            # converter writes into the map/sign nodes.
            set_special("sign", 0, 0, 0)
        elif "Bed" in name or "Sleeping Pad" in name:
            # Beds must use BoE's bed special so the party graphic changes
            # when standing on them.  If the source block already has it
            # (BoE "Bed"), leave it alone.
            if source_type != "bed":
                set_special("bed", -1, 0, 0)
        elif name == "Lever (set to the right)":
            # Exile's two lever states are separate terrains.  BoE's
            # use-change special flips one into the other when the party uses
            # it; without this the lever is inert scenery.
            target = ids_by_name.get("Lever (set to the left)")
            if target is not None:
                set_special("use-change", target, 0, 0)
        elif name == "Lever (set to the left)":
            target = ids_by_name.get("Lever (set to the right)")
            if target is not None:
                set_special("use-change", target, 0, 0)
        # Otherwise keep the source BoE special.  Exact-name matching gives
        # us the right box (chest/bookshelf/dresser), bridge, belt, falls,
        # damaging/dangerous terrain, wilderness and monster-block flags.

        new_root.append(block)


    ET.indent(new_root, space="    ")
    out_xml.write_bytes(
        b'<?xml version="1.0" encoding="UTF-8" standalone="no" ?>\n'
        + ET.tostring(new_root, encoding="utf-8")
        + b"\n"
    )


def parse_boe_terrain_names(terrain_xml: Path) -> list[tuple[int, str]]:
    tree = ET.parse(terrain_xml)
    root = tree.getroot()
    names = []
    for elem in root.findall("terrain"):
        tid = int(elem.get("id", "-1"))
        name_elem = elem.find("name")
        names.append((tid, (name_elem.text or "") if name_elem is not None else ""))
    return names


def parse_boe_monster_names(monsters_xml: Path) -> list[tuple[int, str]]:
    tree = ET.parse(monsters_xml)
    root = tree.getroot()
    names = []
    for elem in root.findall("monster"):
        tid = int(elem.get("id", "-1"))
        names.append((tid, elem.findtext("name") or ""))
    return names


def build_monster_xml(
    template_path: Path,
    out_path: Path,
    data: ex3.Exile3Data,
    monster_map: list[int],
) -> None:
    """Write a monsters.xml with Exile-derived default attitudes.

    BoE's template gives some monsters a default attitude that is wrong for
    Exile III (Vahnatai, for example, are friendly in BoE but hostile in
    Exile).  Town creature records carry the real start attitude, so use the
    most common attitude observed for every Exile monster id and apply it to
    the BoE monster that id maps to.  Monsters that never appear in a town
    keep the template attitude.
    """
    observed: dict[int, Counter[int]] = {}
    for town in data.towns:
        if town is None:
            continue
        for creature in town.creatures:
            if creature.number in (0, 255):
                continue
            if not (1 <= creature.number <= len(monster_map)):
                continue
            boe_id = monster_map[creature.number - 1]
            observed.setdefault(boe_id, Counter())[creature.attitude] += 1

    tree = ET.parse(template_path)
    root = tree.getroot()
    changed = 0
    for block in root.findall("monster"):
        try:
            boe_id = int(block.get("id", ""))
        except ValueError:
            continue
        counts = observed.get(boe_id)
        if not counts:
            continue
        attitude, _ = counts.most_common(1)[0]
        if attitude < 0 or attitude >= len(ATTITUDE_NAMES):
            continue
        attitude_elem = block.find("attitude")
        if attitude_elem is None:
            attitude_elem = ET.SubElement(block, "attitude")
        new_attitude = ATTITUDE_NAMES[attitude]
        if attitude_elem.text != new_attitude:
            attitude_elem.text = new_attitude
            changed += 1

    ET.indent(root, space="    ")
    out_path.write_bytes(
        b'<?xml version="1.0" encoding="UTF-8" standalone="no" ?>\n'
        + ET.tostring(root, encoding="utf-8")
        + b"\n"
    )
    print(f"Updated default attitude for {changed} monster ids from Exile data.")


def build_town_meta(data: ex3.Exile3Data) -> list[ex3.ExeTownStrings | None]:
    """Map EXILE3.EXE town-name records onto TOWN.DAT slots.

    The empty template maps have no name records.  The two Fort Emergence
    maps (TOWN.DAT slot 20, the chunk library, and slot 21, the starting map)
    share the same record.  The remaining map records are consumed in slot
    order, and the final records belong to the surface towns in the real
    outdoor entrance-destination order.
    """
    meta: list[ex3.ExeTownStrings | None] = [None] * 200

    template_slots = set()
    for slot, town in enumerate(data.towns[:120]):
        if town is None:
            continue
        if not any(town.area_desc) and not any(
            loc != (0, 0) for loc in town.special_locs
        ):
            template_slots.add(slot)

    # Destinations >= 120 are the surface/outdoor towns.  Use the actual
    # entrance destinations, not a contiguous range, because the destination
    # table skips gaps (for example slot 136).
    surface_slots = sorted({
        dest
        for out in data.outdoors
        for _, _, dest in out.city_locs
        if 120 <= dest < 200
    })
    surface_record_count = min(len(surface_slots), len(data.exe_towns))
    map_record_count = max(0, len(data.exe_towns) - surface_record_count)
    map_records = data.exe_towns[:map_record_count]

    record_index = 0
    for slot in range(120):
        if slot in template_slots:
            continue
        if slot == 21 and meta[20] is not None:
            meta[slot] = meta[20]
            continue
        if record_index >= len(map_records):
            break
        meta[slot] = map_records[record_index]
        record_index += 1

    surface_records = data.exe_towns[map_record_count:]
    for slot, record in zip(surface_slots, surface_records):
        meta[slot] = record
    return meta


def town_meta_name(meta: ex3.ExeTownStrings | None, slot: int) -> str:
    return meta.name if meta is not None else f"Town {slot}"


def build_town_exit_links(
    data: ex3.Exile3Data,
    town_meta: list[ex3.ExeTownStrings | None],
    outdoor_texts: list[list[str]],
) -> dict[int, dict[int, tuple[tuple[int, int], tuple[int, int], str]]]:
    """Derive town-special -> outdoor-event links from real data.

    A town->outdoor gate event is identified by three data facts:
    * the town has an outdoor entrance (`city_locs` destination),
    * that outdoor sector has exactly one event whose text mentions the town
      name and contains "emerge",
    * the town has exactly one placed special within one tile of a start
      marker.

    The start marker the gate sits beside is the side of the town it leaves
    through.  The party arrives on the outdoor tile one step beyond the
    `city_locs` entrance in that direction -- never on the entrance tile
    itself.  That entrance tile is the cave/building mouth; landing on it is
    what previously put Fort Emergence's north gate at (20,25) instead of the
    data-verified (20,24).

    The matching outdoor emerge event is recorded in
    ``CONSUMED_OUTDOOR_EVENTS`` so ``write_outdoor_spec()`` does not emit a
    second copy of the same text; the town gate is the single delivery point.

    This is deliberately conservative: ambiguous or inconsistent towns are
    skipped instead of guessing a destination.
    """
    CONSUMED_OUTDOOR_EVENTS.clear()
    result: dict[int, dict[int, tuple[tuple[int, int], tuple[int, int], str]]] = {}
    for town in data.towns:
        if town is None or town.layout.dim == 0:
            continue
        meta = town_meta[town.index] if town.index < len(town_meta) else None
        name = meta.name if meta is not None else ""
        if not name:
            continue
        for out in data.outdoors:
            if not any(dest == town.index for _, _, dest in out.city_locs):
                continue
            strings = outdoor_texts[out.index]
            candidates = []
            for i, (loc, sid) in enumerate(zip(out.special_locs, out.special_ids)):
                if loc == (0, 0) or sid <= 0 or sid > len(strings):
                    continue
                text = strings[sid - 1]
                if not text:
                    continue
                low = text.lower()
                if name.lower() in low and "emerge" in low:
                    candidates.append((sid, loc, text))
            if len(candidates) != 1:
                continue
            out_sid, out_event_loc, out_text = candidates[0]
            entrance = next(
                ((x, y) for x, y, dest in out.city_locs if dest == town.index),
                None,
            )
            if entrance is None:
                continue
            # The town-side end of the gate is the single placed special
            # adjacent to a start marker.  Record which start marker (and
            # therefore which side of town) that is.
            near: list[tuple[int, tuple[int, int], int]] = []
            for loc, sid in zip(town.special_locs, town.spec_id):
                if loc == (0, 0) or sid < 0:
                    continue
                best_dist = None
                best_side = None
                for side, (sx, sy) in enumerate(town.start_locs):
                    dist = max(abs(loc[0] - sx), abs(loc[1] - sy))
                    if best_dist is None or dist < best_dist:
                        best_dist, best_side = dist, side
                if best_dist is not None and best_dist <= 1:
                    near.append((sid, loc, best_side))
            if len(near) != 1:
                # No gate special, or more than one gate side: do not guess.
                continue
            town_sid, gate_loc, gate_side = near[0]
            step = TOWN_START_OUTDOOR_STEP[gate_side]

            # If the gate event sits on the entry ray from its start marker,
            # entering at the marker puts the party in front of the event and
            # the first inward step re-triggers it.  Move the start marker to
            # the first walkable tile *past* the gate, so the gate is only
            # crossed when deliberately leaving.  Fort Emergence's north
            # start (30,4) and gate (30,5) become an entry at (30,6).
            inward = TOWN_START_INWARD_STEP[gate_side]
            start_x, start_y = town.start_locs[gate_side]
            if inward[0] == 0:
                on_entry_ray = gate_loc[0] == start_x and (gate_loc[1] - start_y) * inward[1] > 0
            else:
                on_entry_ray = gate_loc[1] == start_y and (gate_loc[0] - start_x) * inward[0] > 0
            if on_entry_ray:
                entry = (gate_loc[0] + inward[0], gate_loc[1] + inward[1])
                dim = town.layout.dim
                if (
                    0 <= entry[0] < dim
                    and 0 <= entry[1] < dim
                    and data.terrain_flags[town.terrain[entry[0]][entry[1]]] <= 2
                ):
                    town.start_locs[gate_side] = entry

            # The outdoor `city_locs` tile is the entrance itself (the cave
            # or building mouth).  The party must step out of it, not stand
            # inside it.
            arrival = (entrance[0] + step[0], entrance[1] + step[1])
            if not (
                0 <= arrival[0] < ex3.OUTDOOR_DIM
                and 0 <= arrival[1] < ex3.OUTDOOR_DIM
            ):
                print(
                    f"warning: town {town.index} gate {town_sid} exits out of "
                    f"sector {out.index} bounds at {arrival}",
                    file=sys.stderr,
                )
                continue

            # Cross-check with the emerge event tile when its offset from the
            # entrance is axis-aligned.  The event is authored just outside
            # the gate, so it must lie on the same side as the town gate.
            event_dx = out_event_loc[0] - entrance[0]
            event_dy = out_event_loc[1] - entrance[1]
            if (event_dx == 0) != (event_dy == 0):
                event_step = (
                    (0, -1 if event_dy < 0 else 1)
                    if event_dx == 0
                    else (-1 if event_dx < 0 else 1, 0)
                )
                if event_step != step:
                    print(
                        f"warning: town {town.index} gate {town_sid} side does "
                        f"not match its emerge event in sector {out.index}",
                        file=sys.stderr,
                    )
                    continue

            # Do not emit a teleport onto terrain the original movement table
            # calls blocked.  Fort Emergence's (20,24) is walkable Hills.
            arrival_ter = out.terrain[arrival[0]][arrival[1]]
            if data.terrain_flags[arrival_ter] > 2:
                print(
                    f"warning: town {town.index} gate {town_sid} arrival "
                    f"{arrival} in sector {out.index} is blocked terrain "
                    f"{arrival_ter}",
                    file=sys.stderr,
                )
                continue

            result.setdefault(town.index, {})[town_sid] = (
                (out.index % OUT_WIDTH, out.index // OUT_WIDTH),
                arrival,
                out_text,
            )
            # The town gate shows this text on departure.  Do not also emit
            # the outdoor event node for the same emerge message.
            CONSUMED_OUTDOOR_EVENTS.add((out.index, out_sid))
    return result


def make_start_locs_walkable(
    town: ex3.TownRecord, terrain_flags: list[int]
) -> None:
    """Move start markers off blocked terrain using Exile's own flag table.

    Exile's start locations come from the map header.  A few maps store an
    entry point on the town-entrance terrain or on a decorative blocked tile;
    using it verbatim drops the party into a wall after conversion.  Only
    blocked markers are adjusted, and only to the nearest walkable tile.
    """
    dim = town.layout.dim
    if dim == 0:
        return
    walkable = {i for i, flag in enumerate(terrain_flags) if flag <= 2}
    convert_common.make_start_locs_walkable(
        town.terrain, town.start_locs, town.layout.dim, walkable
    )

ROAD_TERRAINS = {232, 233, 234}

# Exile's road terrain ids encode the ground under the road:
#   232 = road on Cave Floor, 233 = road on Grass, 234 = road on Hills.
ROAD_UNDERLAY = {232: 0, 233: 2, 234: 36}

def apply_road_states(
    terrain: list[list[int]], dim: int
) -> set[tuple[int, int]]:
    """Replace Exile road terrain with its real ground plus a BoE road field."""
    return convert_common.apply_road_states(terrain, dim, ROAD_UNDERLAY)


def prepare_mapless_town(
    town: ex3.TownRecord,
    outdoors: list[ex3.OutdoorRecord],
    chunk_library: list[list[int]] | None,
) -> ex3.TownRecord:
    """Assemble terrain for an Exile III "outdoor town" (slots 120..199).

    Those slots have no terrain in TOWN.DAT.  The original game assembles a
    48x48 map from 8x8 chunks of the town-20 template map (FUN_1038_1600).
    The 640-byte town block contains 15 chunk placements; we reproduce that
    assembler here.  The outdoor-sector fallback is only used if the template
    map is unavailable.
    """
    if not town.mapless:
        return town

    if chunk_library and town.chunks:
        terrain = ex3.assemble_mapless_terrain(
            chunk_library, town.chunks, town.mapless_areas
        )
    else:
        # Fallback: use the outdoor sector that contains the town entrance.
        sector = None
        for out in outdoors:
            for _, _, spec in out.city_locs:
                if spec == town.index:
                    sector = out
                    break
            if sector is not None:
                break
        terrain = (
            [list(column) for column in sector.terrain]
            if sector is not None
            else [[2] * 48 for _ in range(48)]
        )

    layout = ex3.TownLayout(120, 80, 1698, 48, 0, 0, 30, 0)
    return dataclasses.replace(
        town,
        layout=layout,
        terrain=terrain,
        lighting=[],
        area_rects=[],
        area_desc=[],
        preset_items=[],
        preset_fields=[],
        wandering=[[0, 0, 0, 0] for _ in range(4)],
        wandering_locs=[(0, 0) for _ in range(4)],
    )


def build_terrain_map(
    exile_names: list[str], boe_names: list[tuple[int, str]]
) -> tuple[dict[int, int], dict[int, str]]:
    """Map Exile III terrain ids onto BoE terrain ids by name.

    The first 79 terrain types are identical in Exile III and BoE, so this
    mostly resolves to the identity; later entries are matched by name where
    possible (Exile III's Rubble/Cave Tree/etc. versus BoE's Road/Walkway).

    Duplicate Exile names (there are many "Wall", "Chair", "Grass", etc.)
    all map to the *first* BoE terrain with that name.  The old code consumed
    successive BoE candidates, which silently gave later duplicates different
    behaviour: for example, the second Exile "Wall" picked BoE's secret-door
    wall and inherited its step-change special.  The custom Exile art already
    provides the visual variety, so behaviour must stay with the name.
    """
    by_name: dict[str, list[int]] = {}
    for tid, name in boe_names:
        by_name.setdefault(normalize_name(name), []).append(tid)

    first_for_name: dict[str, int] = {}
    mapping: dict[int, int] = {}
    for exile_id, name in enumerate(exile_names):
        key = normalize_name(name)
        candidates = by_name.get(key, [])
        if key not in first_for_name:
            if candidates:
                first_for_name[key] = candidates[0]
            else:
                # No name match.  The first ~79 ids line up one-to-one; after
                # that prefer a safe walkable floor over a same-numbered
                # unrelated BoE terrain (which can be a conveyor or a wall).
                first_for_name[key] = exile_id if exile_id < 79 else 0
        mapping[exile_id] = first_for_name[key]
    metadata = {i: exile_names[i] for i in range(len(exile_names))}
    return mapping, metadata


# ---------------------------------------------------------------------------
# Scenario header / XML
# ---------------------------------------------------------------------------


def write_header(out_dir: Path, num_towns: int) -> None:
    # struct scenario_header_flags:
    #   u8 flag1..4, u8 ver[3], u8 min_run_ver, u8 prog_make_ver[3], u8 num_towns
    data = bytes(
        [
            ord("O"),
            ord("B"),
            ord("O"),
            ord("E"),
            1,
            0,
            0,  # scenario version 1.0.0
            2,  # minimum engine version
            3,
            0,
            0,  # created by editor 3.0.0 (v3 scenario format)
            num_towns & 0xFF,
        ]
    )
    (out_dir / "header.exs").write_bytes(data)


def write_scenario_xml(
    out_dir: Path,
    num_towns: int,
    start_town: int,
    start_loc: tuple[int, int],
    start_sector: tuple[int, int],
    start_sector_loc: tuple[int, int],
    shops: convert_common.ShopRegistry | None = None,
    intro_text: str = "",
) -> None:
    text = xml_header("scenario", "3.0.0")
    text += "  <title>Exile III: Ruined World (converted)</title>\n"
    text += "  <icon>0</icon>\n"
    text += "  <id>exile3-converted</id>\n"
    text += "  <version>1.0.0</version>\n"
    text += "  <language>en-US</language>\n"
    text += "  <author>\n"
    text += "    <name>Exile III conversion</name>\n"
    text += "    <email>unknown@example.invalid</email>\n"
    text += "  </author>\n"
    text += "  <text>\n"
    text += "    <teaser>Exile III: Ruined World, converted from the original game data.</teaser>\n"
    text += "    <teaser>Maps, towns and outdoor sectors are from the original game.</teaser>\n"
    text += (
        f"    <intro-msg><![CDATA[{intro_text.replace(']]>', ']]]]><![CDATA[>')}"
        "]]></intro-msg>\n"
    )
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
    text += f"    <num-towns>{num_towns}</num-towns>\n"
    text += f"    <out-width>{OUT_WIDTH}</out-width>\n"
    text += f"    <out-height>{OUT_HEIGHT}</out-height>\n"
    text += f"    <start-town>{start_town}</start-town>\n"
    text += f'    <town-start x="{start_loc[0]}" y="{start_loc[1]}" />\n'
    text += f'    <outdoor-start x="{start_sector[0]}" y="{start_sector[1]}" />\n'
    text += f'    <sector-start x="{start_sector_loc[0]}" y="{start_sector_loc[1]}" />\n'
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


# ---------------------------------------------------------------------------
# Town conversion
# ---------------------------------------------------------------------------


def rect_or_default(rect: tuple[int, int, int, int], dim: int) -> tuple[int, int, int, int]:
    top, left, bottom, right = rect
    if not (0 <= top < bottom <= dim and 0 <= left < right <= dim):
        return (3, 3, dim - 4, dim - 4)
    return rect


def map_feature_map(
    town: ex3.TownRecord, valid_item_ids: set[int], signs: list[str],
    road_cells: set[tuple[int, int]] | None = None,
) -> dict[tuple[int, int], list[str]]:
    features: dict[tuple[int, int], list[str]] = {}
    dim = town.layout.dim

    def add(x: int, y: int, marker: str) -> None:
        if 0 <= x < dim and 0 <= y < dim:
            features.setdefault((x, y), []).append(marker)

    if CONVERT_CREATURES:
        for i, creature in enumerate(town.creatures):
            # 0 is the empty creature slot in Exile III; 255 is also unused.
            if 0 < creature.number < 255 and 0 <= creature.x < dim and 0 <= creature.y < dim:
                add(creature.x, creature.y, f"${i}")

    for i, loc in enumerate(town.sign_locs):
        if loc != (0, 0) and i < len(signs) and signs[i]:
            add(loc[0], loc[1], f"!{i}")

    for i, loc in enumerate(town.special_locs):
        if loc != (0, 0) and town.spec_id[i] >= 0:
            add(loc[0], loc[1], f":{town.spec_id[i]}")

    # Exile III's 50 preset fields use the legacy BoE field-type numbers.
    # They describe map objects (webs, crates, barrels, barriers), not the
    # current eFieldType values, so translate them before emitting `&type`.
    for field in town.preset_fields:
        field_type = EXILE_PRESET_FIELD_TYPES.get(field.field_type)
        if field_type is not None:
            add(field.x, field.y, f"&{field_type}")

    if CONVERT_ITEMS:
        for i, item in enumerate(town.preset_items):
            if item.code in valid_item_ids and 0 < item.x < dim and 0 < item.y < dim:
                add(item.x, item.y, f"@{i}")

    # Exile III stores start_locs in N,E,S,W order (the side of the map the
    # party appears on).  BoE's engine selects start_locs[0] when the party
    # steps into town moving south, i.e. when it enters from the north side;
    # start_locs[2] is selected moving north, etc.  The editor's marker names
    # ("ENTRANCE_SOUTH", ...) describe the direction of travel, not the map
    # side, so the engine index order is the same N,E,S,W order as Exile's.
    # The old shifted mapping put north-entry parties on the south start.
    for marker, exile_index in (("v", 0), ("<", 1), ("^", 2), (">", 3)):
        x, y = town.start_locs[exile_index]
        if 0 <= x < dim and 0 <= y < dim:
            add(x, y, marker)

    if CONVERT_WANDERING:
        for i, loc in enumerate(town.wandering_locs):
            if loc != (0, 0):
                add(loc[0], loc[1], f"*{i}")

    if road_cells:
        for x, y in road_cells:
            add(x, y, "&25")

    return features


def write_town_map(
    out_dir: Path,
    town: ex3.TownRecord,
    terrain_map: dict[int, int],
    valid_item_ids: set[int],
    signs: list[str],
    road_cells: set[tuple[int, int]] | None = None,
) -> None:
    features = map_feature_map(town, valid_item_ids, signs, road_cells)
    text = convert_common.format_map_grid(town.terrain, town.layout.dim, features)
    (out_dir / f"town{town.index}.map").write_text(text, encoding="utf-8")


def write_town_xml(
    out_dir: Path,
    town: ex3.TownRecord,
    name: str,
    difficulty: int,
    signs: list[str],
    valid_item_ids: set[int],
    spec_strings: list[str] | None = None,
    talk_id_to_pid: dict[int, int] | None = None,
    amount_item_ids: set[int] | None = None,
) -> None:
    dim = town.layout.dim
    top, left, bottom, right = rect_or_default(town.in_town_rect, dim)
    light = LIGHT_NAMES[town.lighting_type] if 0 <= town.lighting_type < len(LIGHT_NAMES) else "lit"

    text = xml_header("town", "2.0.0")
    text += f"  <size>{dim}</size>\n"
    text += f"  <name>{esc(name)}</name>\n"
    text += f"  <comment>Converted from Exile III town slot {town.index}.</comment>\n"
    text += (
        f'  <bounds top="{top}" left="{left}" bottom="{bottom}" right="{right}" />\n'
    )
    text += f"  <difficulty>{int(difficulty)}</difficulty>\n"
    text += f"  <lighting>{light}</lighting>\n"

    # Town-entry text is a separate message bank/slot pair, not a node id.
    # write_town_spec appends the converted <onenter> nodes.

    # Exile III stores exit_locs in N,S,E,W order; BoE's XML names those
    # same sides n,s,e,w (the engine stores them as n,w,s,e internally).
    # The coordinates are the outdoor tile just outside the town.
    # Exile's (0,0) is the "no explicit outdoor exit" sentinel.  A real exit
    # may legitimately sit on x=0 or y=0 (the edge of an outdoor sector), so
    # test the sentinel instead of requiring both coordinates to be nonzero.
    for exile_index, direction in ((0, "n"), (1, "s"), (2, "e"), (3, "w")):
        x, y = town.exit_locs[exile_index]
        if (x, y) != (0, 0):
            text += f'  <exit dir="{direction}" x="{x}" y="{y}" />\n'
        # 0 is the "no exit special" sentinel in Exile III.
        if town.exit_specs[exile_index] > 0:
            text += f'  <onexit dir="{direction}">{town.exit_specs[exile_index]}</onexit>\n'

    text += "  <flags>\n"
    if town.chop_time >= 0:
        text += (
            f'    <chop day="{town.chop_time}" event="{town.chop_key}" kills="30000" />\n'
        )
    text += "  </flags>\n"

    if CONVERT_WANDERING:
        for wandering in town.wandering:
            monsters = [m for m in wandering if m != 0 and m < 255]
            if monsters:
                text += "  <wandering>\n"
                for monster in monsters:
                    # These are Exile monster ids; BoE will read them from its
                    # own monster table.  Emitting the raw id spawned the
                    # wrong (often non-hostile) creature.
                    text += f"    <monster>{mapped_monster_id(monster)}</monster>\n"
                text += "  </wandering>\n"

    for i, loc in enumerate(town.sign_locs):
        if loc == (0, 0):
            continue
        sign_text = signs[i] if i < len(signs) else ""
        if sign_text:
            text += f'  <sign id="{i}">{esc(sign_text)}</sign>\n'

    for i, item in enumerate(town.preset_items if CONVERT_ITEMS else []):
        if item.code not in valid_item_ids:
            continue
        if not (0 < item.x < dim and 0 < item.y < dim):
            continue
        text += f'  <item id="{i}">\n'
        text += f"    <type>{item.code}</type>\n"
        if item.ability in ENCHANT_NAMES:
            text += f"    <mod>{ENCHANT_NAMES[item.ability]}</mod>\n"
        if item.charges:
            text += f"    <charges>{item.charges}</charges>\n"
        elif amount_item_ids and item.code in amount_item_ids and item.ability > 0:
            # Exile stores the amount of gold/food in the preset item's
            # ability word.  BoE reads that amount from <charges>.
            text += f"    <charges>{item.ability}</charges>\n"
        if item.always_there:
            text += "    <always>true</always>\n"
        if item.property:
            text += "    <property>true</property>\n"
        if item.contained:
            text += "    <contained>true</contained>\n"
        text += "  </item>\n"

    for i, creature in enumerate(town.creatures if CONVERT_CREATURES else []):
        if creature.number == 0 or creature.number >= 255:
            continue
        if not (0 <= creature.x < dim and 0 <= creature.y < dim):
            continue
        attitude = ATTITUDE_NAMES[creature.attitude] if 0 <= creature.attitude < 4 else "hostile-a"
        text += f'  <creature id="{i}">\n'
        text += f"    <type>{mapped_monster_id(creature.number)}</type>\n"
        text += f"    <attitude>{attitude}</attitude>\n"
        text += f"    <mobility>{creature.mobile}</mobility>\n"
        if talk_id_to_pid and creature.spec2 in talk_id_to_pid:
            text += f"    <personality>{talk_id_to_pid[creature.spec2]}</personality>\n"
        # Exile's creature spec1/spec2 are Exile event words, not BoE SDFs.
        # The values are far outside BoE's 350x50 SDF grid, so writing them
        # would fail scenario loading.  Only emit a valid BoE SDF pair.
        if 0 <= creature.spec1 < 350 and 0 <= creature.spec2 < 50:
            text += f'    <sdf x="{creature.spec1}" y="{creature.spec2}" />\n'
        if creature.spec_enc_code >= 0:
            text += f"    <encounter>{creature.spec_enc_code}</encounter>\n"
        if creature.time_flag in TIME_NAMES:
            time_name = TIME_NAMES[creature.time_flag]
            text += f'    <time type="{time_name}">\n'
            if creature.time_flag in (6, 7):
                text += f"      <event>{creature.time_code}</event>\n"
            elif creature.time_flag in (1, 2):
                text += f"      <day>{creature.time_code}</day>\n"
            text += "    </time>\n"
        text += "  </creature>\n"

    for i, rect in enumerate(town.area_rects):
        desc = town.area_desc[i] if i < len(town.area_desc) else ""
        if not desc:
            continue
        top, left, bottom, right = rect
        if not (0 <= top < bottom <= dim and 0 <= left < right <= dim):
            continue
        text += (
            f'  <area top="{top}" left="{left}" bottom="{bottom}" right="{right}">'
            f"{esc(desc)}</area>\n"
        )

    for i, value in enumerate(spec_strings or []):
        if value:
            text += f'  <string id="{i}">{esc(value)}</string>\n'

    text += "</town>\n"
    (out_dir / f"town{town.index}.xml").write_text(text, encoding="utf-8")


def _npc_title(text: str, fallback: str) -> str:
    for verb in (
        " looks", " says", " greets", " nods", " smiles", " frowns",
        " shakes", " checks", " grins", " replies", " mutters", " whispers",
        " stands", " sits", " turns", " waves", " laughs", " sighs",
    ):
        idx = text.find(verb)
        if 0 < idx < 40:
            return text[:idx].strip(" _")
    return fallback


def talk_resource_index(talk_id: int, data: ex3.Exile3Data) -> int | None:
    """Return the 0x8006 resource for an Exile talk id, if it has one."""
    if ex3.TALK_TABLE_BASE_ID <= talk_id < ex3.TALK_TABLE_BASE_ID + len(data.talk_table):
        return data.talk_table[talk_id - ex3.TALK_TABLE_BASE_ID]
    if talk_id >= 89:
        return talk_id
    return None


def build_talk_personalities(
    towns: list[ex3.TownRecord],
    data: ex3.Exile3Data,
    shops: convert_common.ShopRegistry,
) -> tuple[dict[int, dict[int, dict]], dict[int, int]]:
    """Build a global personality pool grouped by BoE storage town."""
    talk_ids: dict[int, None] = {}
    first_creatures: dict[int, ex3.CreatureStart] = {}
    for town in sorted(towns, key=lambda town: town.index):
        for creature in town.creatures:
            if creature.number in (0, 255):
                continue
            talk_id = creature.spec2
            if talk_resource_index(talk_id, data) is None or talk_id in talk_ids:
                continue
            talk_ids[talk_id] = None
            first_creatures[talk_id] = creature

    assert len(talk_ids) <= 2000, "Not enough BoE personality slots"
    talk_id_to_pid = {
        talk_id: slot_index for slot_index, talk_id in enumerate(talk_ids)
    }
    talk_flag_map = build_talk_flag_map(data)
    item_values = ex3.read_exe_item_values(data.exe_bytes)
    personalities_by_town: dict[int, dict[int, dict]] = {}
    for talk_id, pid in talk_id_to_pid.items():
        resource = talk_resource_index(talk_id, data)
        assert resource is not None
        strings = ex3.read_exe_dialogue_strings(data.exe_bytes, resource)
        if not strings:
            continue
        creature = first_creatures[talk_id]
        fallback = (
            data.monster_names[creature.number - 1]
            if 1 <= creature.number <= len(data.monster_names)
            else "NPC"
        )
        title = _npc_title(strings[0], fallback)
        look = strings[0]
        name = strings[1] if len(strings) > 1 else strings[0]
        job = strings[2] if len(strings) > 2 else name
        unknown = strings[3] if len(strings) > 3 else "I don't know about that."
        nodes = []
        for raw_node in data.talk_nodes.get(talk_id, []):
            converted = _convert_talk_node(
                raw_node, shops, data.item_names, talk_flag_map, unknown,
                item_values,
            )
            if converted is not None:
                nodes.append(converted)
        person = {
            "title": title,
            "look": look,
            "name": name,
            "job": job,
            "unknown": unknown,
            "nodes": nodes,
        }
        personalities_by_town.setdefault(pid // 10, {})[pid] = person
    return personalities_by_town, talk_id_to_pid


def write_talk_xml(
    out_dir: Path, town_index: int, personalities: dict[int, dict] | None = None
) -> None:
    text = xml_header("dialogue", "2.0.0")
    for pid, person in sorted((personalities or {}).items()):
        text += f'  <personality id="{pid}">\n'
        text += f"    <title>{esc(person['title'])}</title>\n"
        text += f"    <look>{esc(person['look'])}</look>\n"
        text += f"    <name>{esc(person['name'])}</name>\n"
        text += f"    <job>{esc(person['job'])}</job>\n"
        text += f"    <unknown>{esc(person['unknown'])}</unknown>\n"
        text += "  </personality>\n"
        local_slot = pid % 10
        for node in person.get("nodes", []):
            type_name = node.get("type")
            if type_name is None:
                continue
            keywords = node.get("keywords", [])
            if not keywords:
                continue
            text += f'  <node for="{local_slot}">\n'
            for keyword in keywords:
                text += f"    <keyword>{esc(keyword)}</keyword>\n"
            text += f"    <type>{type_name}</type>\n"
            for value in node.get("params", []):
                text += f"    <param>{value}</param>\n"
            text += f"    <text>{esc(node.get('text1', ''))}</text>\n"
            if node.get("text2"):
                text += f"    <text>{esc(node['text2'])}</text>\n"
            text += "  </node>\n"
    text += "</dialogue>\n"
    (out_dir / f"talk{town_index}.xml").write_text(text, encoding="utf-8")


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


def _rt_string_text(
    blocks: dict[int, list[str]], bank: int, slot: int
) -> str:
    if bank <= 0 or slot < 0:
        return ""
    string_id = bank * 300 + slot
    block = blocks.get(string_id // 16 + 1)
    if block is None:
        return ""
    index = string_id % 16
    return block[index] if index < len(block) else ""


def _write_specials_xml(
    path: Path, text_parts: list[str], extra_xml: str = ""
) -> None:
    """Insert serialized special nodes into a town XML document."""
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
    specials = extra_xml + "  <specials>\n" + "".join(nodes) + "  </specials>\n"
    text = path.read_text(encoding="utf-8")
    # Generated documents end with their root closing tag.
    closing = text.rfind("</")
    path.write_text(
        text[:closing] + specials + text[closing:], encoding="utf-8"
    )


def _max_spec_id(locs, ids) -> int:
    used = [sid for loc, sid in zip(locs, ids) if loc != (0, 0) and sid >= 0]
    return max(used) if used else 0


# Terrain ids that act as stairs/portals in Exile III.  The original game
# triggers these through special nodes; we turn them into working BoE nodes.
PORTAL_TERRAINS = {78, 245, 246}  # Portal, Walkway variants

# Exile's walkway renderer uses the base walkway picture for straight runs and
# switches to one of four corner pictures when two perpendicular neighbours are
# also walkway.  FUN_1048_3B36 (terrain 245/246 handlers) selects these picture
# indices explicitly.  BoE has no equivalent state selection, so the converter
# emits these as extra terrain ids and remaps map cells by neighbour shape.
WALKWAY_BASE_IDS = (245, 246)
WALKWAY_CORNER_IDS: dict[int, dict[tuple[str, str], int]] = {
    245: {
        ("left", "up"): 257,    # picture 219
        ("right", "up"): 258,   # picture 220
        ("right", "down"): 259, # picture 221
        ("left", "down"): 256,  # picture 218
    },
    246: {
        ("left", "up"): 261,    # picture 223
        ("right", "up"): 262,   # picture 224
        ("right", "down"): 263, # picture 225
        ("left", "down"): 260,  # picture 222
    },
}
WALKWAY_VARIANT_PICTURES = {
    256: 218,
    257: 219,
    258: 220,
    259: 221,
    260: 222,
    261: 223,
    262: 224,
    263: 225,
}


def apply_walkway_states(terrain: list[list[int]], dim: int) -> None:
    """Replace walkway cells with the Exile corner-picture variants."""
    original = [column[:] for column in terrain]
    walkway = set(WALKWAY_BASE_IDS)
    for x in range(dim):
        for y in range(dim):
            base = original[x][y]
            if base not in WALKWAY_BASE_IDS:
                continue
            left = x > 0 and original[x - 1][y] in walkway
            right = x + 1 < dim and original[x + 1][y] in walkway
            up = y > 0 and original[x][y - 1] in walkway
            down = y + 1 < dim and original[x][y + 1] in walkway
            chosen = None
            # Match the original handler's check order: the last matching
            # perpendicular pair wins.
            if left and up:
                chosen = WALKWAY_CORNER_IDS[base][("left", "up")]
            if right and up:
                chosen = WALKWAY_CORNER_IDS[base][("right", "up")]
            if right and down:
                chosen = WALKWAY_CORNER_IDS[base][("right", "down")]
            if left and down:
                chosen = WALKWAY_CORNER_IDS[base][("left", "down")]
            if chosen is not None:
                terrain[x][y] = chosen


def build_town_encounter_texts(
    town: ex3.TownRecord, special_texts: list[str]
) -> dict[int, str]:
    """Return a text message for every white-spot special in the town.

    The 0x8005 resources are Exile's global special-node text scripts; their
    index is the node id.  Use the resource's first prose string when it has
    one.  UI-template ids (0..24) are not meaningful map events, so those and
    resources with no prose get a neutral placeholder.  This guarantees every
    white spot triggers something even though the full node action table is
    still undecoded.
    """
    dim = town.layout.dim
    if dim == 0:
        return {}
    result: dict[int, str] = {}
    for loc, sid in zip(town.special_locs, town.spec_id):
        if loc == (0, 0) or sid < 0:
            continue
        x, y = loc
        if not (0 <= x < dim and 0 <= y < dim):
            continue
        if not (237 <= town.terrain[x][y] <= 242):
            continue
        if sid < len(special_texts):
            text = special_texts[sid].strip()
            if text:
                result[sid] = text
    return result


def build_town_encounter_codes(town: ex3.TownRecord) -> dict[int, int]:
    """Derive placed-special -> creature encounter code for white-spot events.

    Exile marks many special encounters with the "Special Encounter" terrain
    (ids 237..242).  The encounter monsters are ordinary town creature
    records whose ``spec_enc_code`` groups them.  BoE's ``once-town-encounter``
    node activates exactly that group.

    The Exile node-script table is not decoded, so the node id itself cannot be
    read directly.  We only wire tiles where the data is unambiguous: a white
    spot with a nearby non-zero ``spec_enc_code`` group.  Choose the group with
    the nearest creature and require it to be reasonably close.  Tiles without
    such a group are left alone (they are usually text/item/trap encounters
    whose action lives in the undecoded node script).
    """
    dim = town.layout.dim
    if dim == 0:
        return {}

    groups: dict[int, list[tuple[int, int]]] = {}
    for creature in town.creatures:
        if creature.number in (0, 255) or creature.spec_enc_code == 0:
            continue
        if not (0 <= creature.x < dim and 0 <= creature.y < dim):
            continue
        groups.setdefault(creature.spec_enc_code, []).append((creature.x, creature.y))
    if not groups:
        return {}

    result: dict[int, int] = {}
    for loc, sid in zip(town.special_locs, town.spec_id):
        if loc == (0, 0) or sid < 0:
            continue
        x, y = loc
        if not (0 <= x < dim and 0 <= y < dim):
            continue
        if not (237 <= town.terrain[x][y] <= 242):
            continue
        best_code = None
        best_dist = None
        for code, positions in groups.items():
            nearest = min(abs(cx - x) + abs(cy - y) for cx, cy in positions)
            if best_dist is None or nearest < best_dist:
                best_dist, best_code = nearest, code
        # The encounter group can be placed anywhere in the town; the node
        # script activates it by code, not by proximity.  Prefer the nearest
        # group when there is more than one, but do not reject a distant one:
        # many towns put the whole special-encounter group in a separate room.
        if best_code is not None:
            result[sid] = best_code
    return result


def build_town_special_nodes(
    town: ex3.TownRecord, node_table: list[dict], terrain_names: list[str]
) -> dict[int, dict]:
    """Return decoded 0x8005 actions for confirmed global event tiles.

    Only white-spot encounter terrain (237..242) is confirmed to use a global
    0x8005 node id.  Every other terrain's ``spec_id`` is a local value: the
    same small ids appear on doors, walls, floors and bodies in many unrelated
    towns, so treating them as global node ids showed Shayder's city-entry
    text in Fort Emergence and Tower of Magi.  Those tiles are left to the
    terrain logic until the real per-town node table is decoded.
    """
    dim = town.layout.dim
    result: dict[int, dict] = {}
    for loc, sid in zip(town.special_locs, town.spec_id):
        if loc == (0, 0) or sid < 100 or sid >= len(node_table):
            continue
        x, y = loc
        if not (0 <= x < dim and 0 <= y < dim):
            continue
        if not (237 <= town.terrain[x][y] <= 242):
            continue
        node = node_table[sid]
        if not (node["set_sdfs"] or node["give_items"] or node["messages"]):
            continue
        result[sid] = {
            "set_sdfs": list(node["set_sdfs"]),
            "give_items": list(node["give_items"]),
            "messages": list(node["messages"]),
        }
    return result


def build_town_local_special_nodes(
    town: ex3.TownRecord,
    exe_data: bytes,
    blocks: dict[int, list[str]],
    terrain_names: list[str],
) -> dict[int, dict]:
    """Build town-local messages and hidden-passage writes for map specials."""
    secret_door_targets: dict[str, int] = {}
    for target_id, name in enumerate(terrain_names):
        if "Secret Door" not in name:
            continue
        for suffix in (" w. Secret Door", " (w. Secret Door)"):
            if name.endswith(suffix):
                base_name = name[: -len(suffix)]
                if base_name in ("Wall", "Basalt Wall", "Adobe Wall"):
                    secret_door_targets[base_name] = target_id
                break

    dim = town.layout.dim
    result: dict[int, dict] = {}
    for loc, sid in zip(town.special_locs, town.spec_id):
        if loc == (0, 0) or sid < 100:
            continue
        x, y = loc
        if not (0 <= x < dim and 0 <= y < dim):
            continue
        terrain_id = town.terrain[x][y]
        if 237 <= terrain_id <= 242:
            continue

        messages = ex3.town_special_messages(
            exe_data, town.index, sid, blocks
        )
        target_id = secret_door_targets.get(terrain_names[terrain_id])
        write = None
        if target_id is not None:
            write = {
                "change_ter": {"x": x, "y": y, "ter": target_id}
            }
        if not messages and write is None:
            continue

        # A spec id has one local message list; retain its first result while
        # collecting writes from every placement sharing that id.
        node = result.setdefault(sid, {"messages": [], "writes": []})
        if not node["messages"]:
            node["messages"] = messages
        if write is not None:
            node["writes"].append(write)
    return result


def build_outdoor_special_nodes(
    sector: ex3.OutdoorRecord, node_table: list[dict]
) -> dict[int, dict]:
    """Return decoded 0x8005 action scripts for used outdoor special ids.

    Only ids >= 100 are map-node scripts.  Outdoor ids 1..57 are the legacy
    text/encounter ids handled by the outdoor text block.
    """
    result: dict[int, dict] = {}
    for loc, sid in zip(sector.special_locs, sector.special_ids):
        if loc == (0, 0) or sid < 100 or sid >= len(node_table):
            continue
        node = node_table[sid]
        if not (node["set_sdfs"] or node["give_items"] or node["messages"]):
            continue
        result[sid] = {
            "set_sdfs": list(node["set_sdfs"]),
            "give_items": list(node["give_items"]),
            "messages": list(node["messages"]),
        }
    return result


def _sdf_row_col(sdf: int) -> tuple[int, int]:
    # Exile uses a flat SDF index.  BoE uses a 350x50 grid.  Rows 304/305 are
    # engine-reserved, but Exile's flags are small (well under 500), so the
    # natural row/column split is safe.
    return sdf // 50, sdf % 50


def _allocate_encounter_sdf() -> tuple[int, int]:
    global ENCOUNTER_SDF_SLOT
    slot = ENCOUNTER_SDF_SLOT
    ENCOUNTER_SDF_SLOT += 1
    return (
        ENCOUNTER_SDF_ROW + slot // ENCOUNTER_SDF_COLUMNS,
        slot % ENCOUNTER_SDF_COLUMNS,
    )


def _normalize_event_condition(
    condition: dict, strings: list[str] | None = None
) -> dict:
    # The extracted table spells AND as all and keeps not beside sdf_eq.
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
    if len(condition) != 1:
        return False
    key = next(iter(condition))
    if key in (
        "sdf_eq", "sdf_cmp", "dialog_result", "item_give_result", "event_word", "time",
        "skill", "food", "gold", "have_item", "text_response", "ter_type",
        "ter_equals",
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


def _event_condition(
    condition: dict, strings: list[str] | None = None
) -> dict | None:
    # Do not invent a BoE guard for state bytes or unrecognized conditions.
    # The event is still emitted, but without that unknown guard for now.
    if not condition or set(condition) in ({"unverified"}, {"state_byte"}):
        return None
    normalized = _normalize_event_condition(condition, strings)
    return normalized if _supported_event_condition(normalized) else None


def _condition_has_dialog_result(value) -> bool:
    if isinstance(value, dict):
        return "dialog_result" in value or any(
            _condition_has_dialog_result(item) for item in value.values()
        )
    if isinstance(value, list):
        return any(_condition_has_dialog_result(item) for item in value)
    return False


def build_town_event_nodes(
    town: ex3.TownRecord,
    node_table: list[dict],
    strings: list[str],
    rt_string_blocks: dict[int, list[str]],
    scenario_strings: list[str] | None = None,
) -> dict[int, dict]:
    """Build action chains for the extracted Exile III town event table."""
    events = TOWN_EVENTS.get(str(town.index), {})
    conditions = TOWN_EVENT_CONDITIONS.get(str(town.index), {})
    writes = TOWN_EVENT_WRITES.get(str(town.index), {})
    result: dict[int, dict] = {}
    for sid_text in sorted(events, key=int):
        sid = int(sid_text)
        event_sdf = _allocate_encounter_sdf()
        event_condition = conditions.get(sid_text, {})
        dialog_prompt = None
        dialog_show_index = None
        if _condition_has_dialog_result(event_condition):
            for event_index, event in enumerate(events[sid_text]):
                if event["action"] != "show":
                    continue
                node_id = event["node"]
                if not 0 <= node_id < len(node_table):
                    continue
                messages = node_table[node_id].get("messages", [])
                if not messages:
                    continue
                dialog_prompt = len(strings)
                strings.append(messages[0])
                strings.extend([""] * 5)
                dialog_show_index = event_index
                break

        def convert_actions(
            action_list: list[dict], top_level: bool = False
        ) -> list[tuple[str, dict]]:
            converted = []
            for event_index, event in enumerate(action_list):
                if event["action"] == "show":
                    node_id = event["node"]
                    if not 0 <= node_id < len(node_table):
                        continue
                    # Show actions share the chain's one-shot marker.  The final
                    # marker node completes a show-only chain without preventing
                    # later messages or writes from running.
                    node = node_table[node_id]
                    if sid >= 100:
                        for item in node.get("give_items", []):
                            converted.append(("give-item", {"ex1": (item, -1, -1), "ex2": (1, 0, 0)}))
                        for sdf in node.get("set_sdfs", []):
                            converted.append(("set-sdf", {"sdf": _sdf_row_col(sdf), "ex1": (1, -1, -1)}))
                    messages = node.get("messages", [])
                    if top_level and event_index == dialog_show_index:
                        messages = messages[1:]
                    for text in messages:
                        msg = len(strings)
                        strings.append(text)
                        converted.append((
                            "disp-msg",
                            {"msg": (msg, -1, -1), "sdf": event_sdf},
                        ))
                elif event["action"] == "local_message":
                    uid = ex3.town_text_bank(town.index) * 300 + event["slot"]
                    block = uid // 16 + 1
                    slot_in_block = uid % 16
                    block_strings = rt_string_blocks.get(block, [])
                    if slot_in_block >= len(block_strings):
                        continue
                    text = block_strings[slot_in_block]
                    if not text:
                        continue
                    msg = len(strings)
                    strings.append(text)
                    converted.append((
                        "disp-msg",
                        {"msg": (msg, -1, -1), "sdf": event_sdf},
                    ))
                elif event["action"] == "spell":
                    school = event["school"]
                    if school not in ("mage", "priest"):
                        continue
                    converted.append((
                        f"spell-{school}",
                        {
                            "ex1": (event["spell"], 0, -1),
                            "ex2": (-1, -1, -1),
                        },
                    ))
                elif event["action"] == "damage":
                    converted.append((
                        "damage",
                        {
                            "ex1": (event["dice"], event["sides"], -1),
                            "ex2": (event["bonus"], event["type"], -1),
                        },
                    ))
                elif event["action"] == "change_ter":
                    converted.append((
                        "change-ter",
                        {
                            "ex1": (event["x"], event["y"], -1),
                            "ex2": (event["ter"], -1, -1),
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
                elif event["action"] in ("hp", "sp", "xp", "gold", "food"):
                    converted.append((
                        event["action"],
                        {
                            "ex1": (event["value"], 0, -1),
                            "ex2": (-1, -1, -1),
                        },
                    ))
                elif event["action"] == "give_item":
                    converted.append((
                        "give-item",
                        {"ex1": (event["item"], -1, -1), "ex2": (1, 0, 0)},
                    ))
                elif event["action"] == "activate":
                    converted.append((
                        "once-town-encounter",
                        {"sdf": event_sdf, "ex1": (event["code"], -1, -1)},
                    ))
                elif event["action"] == "branch":
                    converted.append((
                        "branch",
                        {
                            "condition": event["condition"],
                            "then": convert_actions(event.get("then", [])),
                            "else": convert_actions(event.get("else", [])),
                        },
                    ))
            return converted

        actions = convert_actions(events[sid_text], top_level=True)
        result[sid] = {
            "actions": actions,
            "event_sdf": event_sdf,
            "event_condition": _event_condition(
                event_condition, scenario_strings
            ),
            "event_writes": list(writes.get(sid_text, [])),
        }
        if dialog_prompt is not None:
            result[sid]["dialog_prompt"] = dialog_prompt
    return result


def write_town_spec(
    path: Path,
    town: ex3.TownRecord,
    sibling: ex3.TownRecord | None,
    node_messages: dict[int, int] | None = None,
    encounter_codes: dict[int, int] | None = None,
    special_nodes: dict[int, dict] | None = None,
    scenario_strings: list[str] | None = None,
    entry_messages: dict[str, int] | None = None,
) -> None:
    """Write town special nodes into the town XML document.

    BoE does NOT clamp out-of-range town special ids; get_node() shows an
    error.  Defining a node at max_id+1 makes the vector cover every used id,
    and unspecified ids default to NONE.
    """
    dim = town.layout.dim
    node_messages = node_messages or {}
    special_nodes = special_nodes or {}
    referenced_ids = {sid for sid in town.exit_specs if sid > 0}
    max_id = max(
        _max_spec_id(town.special_locs, town.spec_id),
        max(special_nodes, default=0),
        max(node_messages, default=0),
        max(referenced_ids, default=0),
    )
    nodes: dict[int, tuple[str, tuple[int, int, int], tuple[int, int, int]]] = {}

    # Exact, data-backed special-node destinations.
    for sid, (sector, out_loc) in TOWN_RELOCATE_NODES.get(town.index, {}).items():
        # Enum 191 is TOWN_RELOCATE; its textual opcode is "set-sector".
        # (The opcode named "relocate" is TOWN_RELOCATE_CREATURE.)
        nodes[sid] = (
            "set-sector",
            (sector[0], sector[1], -1),
            (out_loc[0], out_loc[1], -1),
        )
    for sid, (here, dest_town, dest_loc) in TOWN_STAIR_NODES.get(town.index, {}).items():
        # ``stair`` (TOWN_STAIR), not ``button-generic``/TOWN_GENERIC_STAIR:
        # ex2b == 1 suppresses the "stairway up/down" dialog.  These are
        # data-proven level links, not necessarily visible staircases.
        nodes[sid] = (
            "stair",
            (dest_loc[0], dest_loc[1], -1),
            (dest_town, 1, 0),
        )

    for loc, sid in zip(town.special_locs, town.spec_id):
        if loc == (0, 0) or sid < 0 or sid in nodes:
            continue
        x, y = loc
        if not (0 <= x < dim and 0 <= y < dim):
            continue
        if town.terrain[x][y] not in PORTAL_TERRAINS:
            continue
        if sibling is not None:
            # Stair to the sibling level (e.g. Slime Pit L2 -> Slime Pit).
            # @button-generic is the opcode for TOWN_GENERIC_STAIR.
            dx, dy = sibling.start_locs[0]
            nodes[sid] = (
                "button-generic",
                (dx, dy, -1),
                (sibling.index, 0, 0),
            )
        else:
            # No verified destination.  Leave the node unspecified (NONE)
            # rather than guessing a same-town teleport.
            continue

    # Exile's white-spot encounters activate the town creatures whose
    # spec_enc_code matches the encounter.  BoE has the same mechanism:
    # "once-town-encounter" calls activate_monsters(code).  The node's SDF is
    # what makes it one-shot; use the town index as the SDF row so encounters
    # in different towns do not share the same "already done" marker.
    node_sdf: dict[int, tuple[int, int]] = {}
    for sid, code in sorted((encounter_codes or {}).items()):
        if (
            sid in nodes
            or "actions" in special_nodes.get(sid, {})
            or not (0 <= code <= 255)
        ):
            continue
        nodes[sid] = ("once-town-encounter", (code, -1, -1), (-1, -1, -1))
        node_sdf[sid] = _allocate_encounter_sdf()

    max_id = max(
        max_id,
        max(nodes, default=0),
        max(encounter_codes or {}, default=0),
    )
    text_parts = []
    next_extra = max_id + 1

    def emit(opcode, node_id, sdf=(-1, -1), msg=(-1, -1, -1), ex1=(-1, -1, -1), ex2=(-1, -1, -1), jump=-1):
        text_parts.append(_spec_node(opcode, node_id, ex1, ex2, msg, jump, sdf))

    entry_xml_parts: list[str] = []
    for condition in ("alive", "dead"):
        text_index = (entry_messages or {}).get(condition)
        if text_index is None:
            continue
        node_id = next_extra
        next_extra += 1
        emit("disp-msg", node_id, msg=(text_index, -1, -1))
        entry_xml_parts.append(
            f'  <onenter condition="{condition}">{node_id}</onenter>\n'
        )

    # Decoded 0x8005 node scripts.  These are the real Exile special-node
    # actions: 0_N sets SDF N, 1_N gives item N, and the prose is the message.
    for sid in sorted(special_nodes):
        node = special_nodes[sid]
        if "actions" in node:
            # Extracted event chains use one marker for the whole chain.  A
            # conditional head skips an already completed chain; the final
            # marker node supplies the marker for show-only chains.  Messages
            # remain ordinary nodes so several shows and writes can run in
            # one activation, while activate nodes use BoE's native once
            # encounter operation.  Existing portal/stair transitions run at
            # the end instead of being discarded when an id is in the table.
            event_sdf = node["event_sdf"]
            event_condition = node.get("event_condition")
            event_writes = node.get("event_writes", [])
            dialog_prompt = node.get("dialog_prompt")
            derived = nodes.get(sid)
            has_transition = derived is not None and derived[0] in (
                "set-sector",
                "stair",
                "button-generic",
            )
            actions = list(node["actions"])
            if has_transition and sid in node_messages:
                # Preserve a gate's existing departure text before the
                # extracted event actions and its transition.
                actions.insert(0, (
                    "disp-msg",
                    {"msg": (node_messages[sid], -1, -1), "sdf": event_sdf},
                ))
            end_id = next_extra
            next_extra += 1
            marker_id = next_extra
            next_extra += 1
            guard_id = sid
            condition_head_id = sid
            if event_condition is not None or dialog_prompt is not None:
                guard_id = next_extra
                next_extra += 1
            if dialog_prompt is not None and event_condition is None:
                condition_head_id = guard_id
            def allocate_action_sequence(action_list):
                nonlocal next_extra
                planned = []
                for opcode, fields in action_list:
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

            action_plan = allocate_action_sequence(actions)
            write_start = next_extra if event_writes else None
            next_extra += len(event_writes)
            first_target = (
                action_plan[0][2]
                if action_plan
                else write_start if event_writes else marker_id
            )
            if dialog_prompt is not None and event_condition is not None:
                condition_head_id = next_extra
                next_extra += 1

            if dialog_prompt is not None:
                emit(
                    "once-dlog",
                    sid,
                    msg=(dialog_prompt, -1, -1),
                    ex1=(2, condition_head_id, -1),
                    ex2=(3, end_id, -1),
                    jump=end_id,
                )

            if event_condition is not None:
                first_guard = True

                def alloc_guard() -> int:
                    nonlocal first_guard, next_extra
                    if first_guard:
                        first_guard = False
                        return condition_head_id
                    node_id = next_extra
                    next_extra += 1
                    return node_id

                text_parts.extend(
                    convert_common.lower_condition(
                        event_condition,
                        guard_id,
                        end_id,
                        alloc_guard,
                        strings=scenario_strings,
                    )
                )

            # IF_SDF_EQ uses jumpto when the comparison is false and ex1b
            # when it is true.  Thus 250 goes to the end, all other values
            # enter the action/write chain.
            emit(
                "if-sdf-eq",
                guard_id,
                sdf=event_sdf,
                ex1=(250, end_id, -1),
                jump=first_target,
            )

            def emit_action_sequence(planned, continuation):
                nonlocal next_extra
                for i, (opcode, fields, node_id, then_plan, else_plan) in enumerate(planned):
                    jump = (
                        planned[i + 1][2]
                        if i + 1 < len(planned)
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

                    # The branch entry is the first condition node.  Any
                    # additional condition nodes come from fresh allocations;
                    # both paths continue at the following action or writes.
                    first_branch_guard = True

                    def alloc_branch_guard() -> int:
                        nonlocal first_branch_guard, next_extra
                        if first_branch_guard:
                            first_branch_guard = False
                            return node_id
                        branch_guard_id = next_extra
                        next_extra += 1
                        return branch_guard_id

                    then_target = then_plan[0][2] if then_plan else jump
                    else_target = else_plan[0][2] if else_plan else jump
                    text_parts.extend(
                        convert_common.lower_condition(
                            fields["condition"],
                            then_target,
                            else_target,
                            alloc_branch_guard,
                            strings=scenario_strings,
                        )
                    )
                    emit_action_sequence(then_plan, jump)
                    emit_action_sequence(else_plan, jump)

            emit_action_sequence(
                action_plan, write_start if event_writes else marker_id
            )
            if event_writes:
                write_parts = convert_common.emit_writes(event_writes, write_start)
                # emit_writes terminates its last node with goto -1.  Continue
                # to the shared marker so a writes-only event is one-shot too.
                lines = write_parts[-1].splitlines()
                for line_index, line in enumerate(lines):
                    if line.strip().startswith("goto "):
                        lines[line_index] = f"\tgoto {marker_id}"
                write_parts[-1] = "\n".join(lines) + "\n"
                text_parts.extend(write_parts)
            if has_transition:
                # A plain write still continues when an activate action has
                # already set the shared marker, so the transition is not
                # skipped.  The transition itself remains at the end node.
                emit(
                    "set-sdf",
                    marker_id,
                    sdf=event_sdf,
                    ex1=(250, -1, -1),
                    jump=end_id,
                )
                opcode, ex1, ex2 = derived
                emit(opcode, end_id, ex1=ex1, ex2=ex2)
            else:
                emit("once", marker_id, sdf=event_sdf, jump=end_id)
                emit("nop", end_id)
            continue

        set_sdfs = node.get("set_sdfs", [])
        give_items = node.get("give_items", [])
        messages = node.get("messages", [])
        writes = node.get("writes", [])
        encounter = encounter_codes.get(sid) if encounter_codes else None
        if not (set_sdfs or give_items or messages or writes or encounter is not None):
            continue
        derived = nodes.get(sid)
        has_transition = derived is not None and derived[0] in (
            "set-sector",
            "stair",
            "button-generic",
        )

        end_id = next_extra
        next_extra += 1

        # Build the action list first so the if-sdf guard can jump to the
        # first action when the flag is still 0.
        actions: list[tuple[str, dict]] = []
        for item in give_items:
            actions.append(("give-item", {"ex1": (item, -1, -1), "ex2": (1, 0, 0)}))
        for sdf in set_sdfs:
            actions.append(("set-sdf", {"sdf": _sdf_row_col(sdf), "ex1": (1, -1, -1)}))
        if encounter is not None and 0 <= encounter <= 255:
            actions.append(("once-town-encounter", {
                "sdf": node_sdf.get(sid, (-1, -1)),
                "ex1": (encounter, -1, -1),
            }))
        for msg in messages:
            actions.append(("disp-msg", {"msg": (msg, -1, -1)}))
        if node.get("encounter") is not None:
            actions.append(("once-out-encounter", {"ex1": (node["encounter"], -1, -1)}))

        if not actions and not writes:
            emit("nop", end_id)
            continue

        action_ids = [next_extra + i for i in range(len(actions))]
        write_start = next_extra + len(actions) if writes else None
        next_extra += len(actions) + len(writes)

        if set_sdfs:
            # One-shot guard: if the marker is already set, skip to the end;
            # otherwise jump to the first action.
            emit(
                "if-sdf",
                sid,
                sdf=_sdf_row_col(set_sdfs[0]),
                ex1=(1, end_id, -1),
                ex2=(1, action_ids[0], -1),
            )
        elif action_ids:
            # No guard: the first action is the entry point.
            action_ids[0] = sid
        else:
            # A writes-only local node still needs an entry point.
            emit("nop", sid, jump=write_start)

        for i, (opcode, fields) in enumerate(actions):
            jump = (
                action_ids[i + 1]
                if i + 1 < len(action_ids)
                else write_start if writes else end_id
            )
            emit(
                opcode,
                action_ids[i],
                sdf=fields.get("sdf", (-1, -1)),
                msg=fields.get("msg", (-1, -1, -1)),
                ex1=fields.get("ex1", (-1, -1, -1)),
                ex2=fields.get("ex2", (-1, -1, -1)),
                jump=jump,
            )

        if writes:
            write_parts = convert_common.emit_writes(writes, write_start)
            lines = write_parts[-1].splitlines()
            for line_index, line in enumerate(lines):
                if line.strip().startswith("goto "):
                    lines[line_index] = f"\tgoto {end_id}"
            write_parts[-1] = "\n".join(lines) + "\n"
            text_parts.extend(write_parts)

        if has_transition:
            # Local messages and writes must not discard an existing portal or
            # stair transition for the same special id.
            opcode, ex1, ex2 = derived
            emit(opcode, end_id, ex1=ex1, ex2=ex2)
        else:
            emit("nop", end_id)

    # Derived gates/stairs/encounters that are not in the 0x8005 table.
    for sid in sorted(set(nodes) | set(node_messages)):
        if sid in special_nodes:
            continue
        msg = node_messages.get(sid)
        if sid in nodes:
            opcode, ex1, ex2 = nodes[sid]
            if msg is not None:
                transition_id = next_extra
                next_extra += 1
                emit("disp-msg", sid, msg=(msg, -1, -1), jump=transition_id)
                emit(opcode, transition_id, sdf=node_sdf.get(sid, (-1, -1)), ex1=ex1, ex2=ex2)
            else:
                emit(opcode, sid, sdf=node_sdf.get(sid, (-1, -1)), ex1=ex1, ex2=ex2)
        elif msg is not None:
            emit("disp-msg", sid, msg=(msg, -1, -1))

    # Entry and exit references can name a special even when no map tile uses
    # it.  Give those references a safe fallback when the event table has no
    # action for them.
    for sid in sorted(referenced_ids):
        if sid not in nodes and sid not in special_nodes and sid not in node_messages:
            emit("nop", sid)

    defined_ids = set()
    for part in text_parts:
        first_line = part.splitlines()[0]
        if " = " in first_line:
            try:
                defined_ids.add(int(first_line.split(" = ", 1)[1]))
            except ValueError:
                pass
    used_ids = {
        sid for loc, sid in zip(town.special_locs, town.spec_id)
        if loc != (0, 0) and sid >= 0
    }
    for sid in sorted(used_ids - defined_ids):
        end_id = next_extra
        next_extra += 1
        emit("disp-msg", sid, msg=(-1, -1, -1), jump=end_id)
        emit("nop", end_id)
    emit("nop", next_extra)
    _write_specials_xml(path, text_parts, "".join(entry_xml_parts))


def write_outdoor_spec(
    path: Path,
    sector: ex3.OutdoorRecord,
    strings: list[str] | None = None,
    special_nodes: dict[int, dict] | None = None,
) -> None:
    max_id = _max_spec_id(sector.special_locs, sector.special_ids)
    used_ids = {
        sid
        for loc, sid in zip(sector.special_locs, sector.special_ids)
        if loc != (0, 0) and sid >= 0
    }
    consumed_ids = {
        sid for sector_index, sid in CONSUMED_OUTDOOR_EVENTS
        if sector_index == sector.index
    }
    strings = strings or []
    special_nodes = special_nodes or {}
    text_parts = []
    next_extra = max_id + 1

    def emit(opcode, node_id, sdf=(-1, -1), msg=(-1, -1, -1), ex1=(-1, -1, -1), ex2=(-1, -1, -1), jump=-1):
        text_parts.append(_spec_node(opcode, node_id, ex1, ex2, msg, jump, sdf))

    for sid in sorted(special_nodes):
        node = special_nodes[sid]
        rule_actions = node.get("rule_actions") or []
        set_sdfs = node.get("set_sdfs", [])
        give_items = node.get("give_items", [])
        messages = node.get("messages", [])
        encounter = node.get("encounter")
        if rule_actions:
            end_id = next_extra
            next_extra += 1
            marker_id = next_extra
            next_extra += 1
            condition = node.get("rule_condition")
            dialog_prompt = node.get("dialog_prompt")

            def allocate_plan(action_list):
                nonlocal next_extra
                planned = []
                for opcode, value in action_list:
                    node_id = next_extra
                    next_extra += 1
                    if opcode == "branch":
                        planned.append((
                            opcode,
                            value,
                            node_id,
                            allocate_plan(value.get("then", [])),
                            allocate_plan(value.get("else", [])),
                        ))
                    else:
                        planned.append((opcode, value, node_id, None, None))
                return planned

            action_plan = allocate_plan(rule_actions)
            first_target = action_plan[0][2] if action_plan else marker_id
            event_sdf = _sdf_row_col(node["set_sdfs"][0])
            condition_head = first_target
            if dialog_prompt is not None:
                if condition is not None:
                    condition_head = next_extra
                    next_extra += 1
                emit(
                    "once-dlog",
                    sid,
                    msg=(dialog_prompt, -1, -1),
                    ex1=(2, condition_head, -1),
                    ex2=(3, end_id, -1),
                    jump=end_id,
                )
                if condition is not None:
                    first_guard = True
                    def alloc_outdoor_guard():
                        nonlocal first_guard, next_extra
                        if first_guard:
                            first_guard = False
                            return condition_head
                        node_id = next_extra
                        next_extra += 1
                        return node_id
                    text_parts.extend(
                        convert_common.lower_condition(
                            condition,
                            first_target,
                            end_id,
                            alloc_outdoor_guard,
                            strings=strings,
                        )
                    )
            elif condition is not None:
                condition_head = next_extra
                next_extra += 1
                first_guard = True
                def alloc_outdoor_guard():
                    nonlocal first_guard, next_extra
                    if first_guard:
                        first_guard = False
                        return condition_head
                    node_id = next_extra
                    next_extra += 1
                    return node_id
                text_parts.extend(
                    convert_common.lower_condition(
                        condition,
                        first_target,
                        end_id,
                        alloc_outdoor_guard,
                        strings=strings,
                    )
                )
                emit(
                    "if-sdf-eq",
                    sid,
                    sdf=event_sdf,
                    ex1=(250, end_id, -1),
                    jump=condition_head,
                )
            else:
                emit(
                    "if-sdf-eq",
                    sid,
                    sdf=event_sdf,
                    ex1=(250, end_id, -1),
                    jump=first_target,
                )

            def emit_plan(planned, continuation):
                for index, (opcode, value, node_id, then_plan, else_plan) in enumerate(planned):
                    jump = planned[index + 1][2] if index + 1 < len(planned) else continuation
                    if opcode == "branch":
                        then_target = then_plan[0][2] if then_plan else jump
                        else_target = else_plan[0][2] if else_plan else jump
                        first_branch_guard = True
                        def alloc_branch_guard():
                            nonlocal first_branch_guard, next_extra
                            if first_branch_guard:
                                first_branch_guard = False
                                return node_id
                            extra = next_extra
                            next_extra += 1
                            return extra
                        text_parts.extend(
                            convert_common.lower_condition(
                                value["condition"],
                                then_target,
                                else_target,
                                alloc_branch_guard,
                                strings=strings,
                            )
                        )
                        emit_plan(then_plan, jump)
                        emit_plan(else_plan, jump)
                        continue
                    if opcode == "disp-msg":
                        emit("disp-msg", node_id, msg=(value, -1, -1), jump=jump)
                    elif opcode == "give-item":
                        emit("give-item", node_id, ex1=(value, -1, -1), ex2=(1, 0, 0), jump=jump)
                    elif opcode in ("gold", "food", "hp"):
                        emit(opcode, node_id, ex1=(value, 0, -1), ex2=(-1, -1, -1), jump=jump)
                    elif opcode == "damage":
                        dice, sides, bonus, dtype = value
                        emit("damage", node_id, ex1=(dice, sides, -1), ex2=(bonus, dtype, -1), jump=jump)
                    elif opcode == "once-out-encounter":
                        emit("once-out-encounter", node_id, ex1=(value, -1, -1), jump=jump)
                    elif opcode == "change-ter":
                        x, y, terrain = value
                        emit(
                            "change-ter",
                            node_id,
                            ex1=(x, y, -1),
                            ex2=(terrain, -1, -1),
                            jump=jump,
                        )
            emit_plan(action_plan, marker_id)
            emit("set-sdf", marker_id, sdf=event_sdf, ex1=(250, -1, -1), jump=end_id)
            emit("nop", end_id)
            continue
        if not (set_sdfs or give_items or messages or encounter is not None):
            continue
        end_id = next_extra
        next_extra += 1
        actions: list[tuple[str, dict]] = []
        for item in give_items:
            actions.append(("give-item", {"ex1": (item, -1, -1), "ex2": (1, 0, 0)}))
        for sdf in set_sdfs:
            actions.append(("set-sdf", {"sdf": _sdf_row_col(sdf), "ex1": (1, -1, -1)}))
        for msg in messages:
            actions.append(("disp-msg", {"msg": (msg, -1, -1)}))
        if encounter is not None:
            actions.append(("once-out-encounter", {"ex1": (encounter, -1, -1)}))
        if not actions:
            emit("nop", end_id)
            continue
        action_ids = [next_extra + i for i in range(len(actions))]
        next_extra += len(actions)
        if set_sdfs:
            emit(
                "if-sdf",
                sid,
                sdf=_sdf_row_col(set_sdfs[0]),
                ex1=(1, end_id, -1),
                ex2=(1, action_ids[0], -1),
            )
        else:
            action_ids[0] = sid
        for i, (opcode, fields) in enumerate(actions):
            jump = action_ids[i + 1] if i + 1 < len(action_ids) else end_id
            emit(
                opcode,
                action_ids[i],
                sdf=fields.get("sdf", (-1, -1)),
                msg=fields.get("msg", (-1, -1, -1)),
                ex1=fields.get("ex1", (-1, -1, -1)),
                ex2=fields.get("ex2", (-1, -1, -1)),
                jump=jump,
            )
        emit("nop", end_id)

    for sid in sorted(used_ids):
        if sid in special_nodes:
            continue
        if sid <= 0 or sid > len(strings):
            continue
        if sid in consumed_ids:
            continue
        text = strings[sid - 1]
        if not text:
            continue
        emit("disp-msg", sid, msg=(sid - 1, -1, -1))

    defined_ids = set()
    for part in text_parts:
        first_line = part.splitlines()[0]
        if " = " in first_line:
            try:
                defined_ids.add(int(first_line.split(" = ", 1)[1]))
            except ValueError:
                pass
    for sid in sorted(used_ids - defined_ids):
        end_id = next_extra
        next_extra += 1
        emit("disp-msg", sid, msg=(-1, -1, -1), jump=end_id)
        emit("nop", end_id)
    emit("nop", next_extra)
    path.write_text("".join(text_parts), encoding="utf-8")


def write_nop_spec(path: Path) -> None:
    # Scenario-level nodes are not generated yet; one nop at 0 is fine.
    path.write_text(_spec_node("nop", 0, (-1, -1, -1), (-1, -1, -1)), encoding="utf-8")


# ---------------------------------------------------------------------------
# Outdoor conversion
# ---------------------------------------------------------------------------


def write_outdoor_map(
    out_dir: Path,
    sector: ex3.OutdoorRecord,
    terrain_map: dict[int, int],
    extra_portals: dict[tuple[int, int], int] | None = None,
    road_cells: set[tuple[int, int]] | None = None,
) -> None:
    entrances: dict[tuple[int, int], int] = {}
    for x, y, town in sector.city_locs:
        entrances[(x, y)] = town
    if extra_portals:
        for (x, y), town in extra_portals.items():
            entrances.setdefault((x, y), town)
    specials: dict[tuple[int, int], int] = {}
    for i, (x, y) in enumerate(sector.special_locs):
        if (x, y) != (0, 0) and sector.special_ids[i] >= 0:
            specials[(x, y)] = sector.special_ids[i]
    signs: dict[tuple[int, int], int] = {}
    for i, (x, y) in enumerate(sector.sign_locs):
        if (x, y) == (0, 0):
            continue
        text = sector.sign_texts[i] if i < len(sector.sign_texts) else ""
        if text.strip():
            signs[(x, y)] = i
    features: dict[tuple[int, int], list[str]] = {}
    for (x, y), town in entrances.items():
        features.setdefault((x, y), []).append(f"@{town}")
    for (x, y), special in specials.items():
        features.setdefault((x, y), []).append(f":{special}")
    for (x, y), sign in signs.items():
        features.setdefault((x, y), []).append(f"!{sign}")
    if CONVERT_WANDERING:
        for i, (x, y) in enumerate(sector.wandering_locs):
            if (x, y) != (0, 0):
                features.setdefault((x, y), []).append(f"*{i}")
    if road_cells:
        for x, y in road_cells:
            features.setdefault((x, y), []).append("&25")
    text = convert_common.format_map_grid(sector.terrain, ex3.OUTDOOR_DIM, features)
    (out_dir / f"out{sector.index % OUT_WIDTH}~{sector.index // OUT_WIDTH}.map").write_text(
        text, encoding="utf-8"
    )


def write_outdoor_xml(
    out_dir: Path, sector: ex3.OutdoorRecord, strings: list[str] | None = None
) -> None:
    name = sector.name or f"Outdoor sector {sector.index}"
    text = xml_header("sector", "2.0.0")
    text += f"  <name>{esc(name)}</name>\n"
    text += f"  <comment>Converted from Exile III outdoor sector {sector.index}.</comment>\n"
    for i, desc in enumerate(sector.area_desc):
        if not desc:
            continue
        top, left, bottom, right = sector.area_rects[i]
        if not (0 <= top < bottom <= ex3.OUTDOOR_DIM and 0 <= left < right <= ex3.OUTDOOR_DIM):
            continue
        text += (
            f'  <area top="{top}" left="{left}" bottom="{bottom}" right="{right}">'
            f"{esc(desc)}</area>\n"
        )
    if CONVERT_WANDERING:
        for monsters, friendly in sector.encounters:
            if not monsters and not friendly:
                continue
            for tag in ("wandering", "encounter"):
                text += f"  <{tag}>\n"
                for monster in monsters:
                    text += f"    <monster>{mapped_monster_id(monster)}</monster>\n"
                for monster in friendly:
                    text += (
                        f'    <monster friendly="true">{mapped_monster_id(monster)}'
                        "</monster>\n"
                    )
                text += f"  </{tag}>\n"
    for i, value in enumerate(strings or []):
        if value:
            text += f'  <string id="{i}">{esc(value)}</string>\n'
    for i, (x, y) in enumerate(sector.sign_locs):
        if (x, y) == (0, 0):
            continue
        sign_text = sector.sign_texts[i] if i < len(sector.sign_texts) else ""
        if sign_text.strip():
            text += f'  <sign id="{i}">{esc(sign_text)}</sign>\n'
    text += "</sector>\n"
    (out_dir / f"out{sector.index % OUT_WIDTH}~{sector.index // OUT_WIDTH}.xml").write_text(
        text, encoding="utf-8"
    )


# ---------------------------------------------------------------------------
# Main
# ---------------------------------------------------------------------------


def convert(game_dir: Path, out_dir: Path, template_dir: Path, max_towns: int) -> None:
    global ENCOUNTER_SDF_SLOT
    ENCOUNTER_SDF_SLOT = 0
    data = ex3.load_exile3(game_dir)
    rt_string_blocks = ex3.read_rt_string_blocks(data.exe_bytes)
    scenario_strings: list[str] = []
    outdoor_texts = ex3.read_exe_outdoor_text_blocks(data.exe_bytes)
    town_meta = build_town_meta(data)
    town_exit_links = build_town_exit_links(data, town_meta, outdoor_texts)
    TOWN_RELOCATE_NODES.clear()
    TOWN_RELOCATE_MESSAGES.clear()
    for town_idx, links in town_exit_links.items():
        TOWN_RELOCATE_NODES[town_idx] = {
            sid: (sector, loc) for sid, (sector, loc, _text) in links.items()
        }
        TOWN_RELOCATE_MESSAGES[town_idx] = {
            sid: text for sid, (_sector, _loc, text) in links.items()
        }

    if out_dir.exists():
        shutil.rmtree(out_dir)
    (out_dir / "towns").mkdir(parents=True)
    (out_dir / "out").mkdir(parents=True)

    # Template scenario data.  The monster and item tables are rebuilt below
    # with Exile names/ids; terrain is rebuilt from the template.
    for name in ("items.xml", "monsters.xml"):
        src = template_dir / name
        if src.exists():
            shutil.copyfile(src, out_dir / name)

    build_item_xml(
        template_dir / "items.xml",
        out_dir / "items.xml",
        data.item_names,
    )
    valid_item_ids = set(range(len(data.item_names)))
    amount_item_ids = {
        item_id
        for item_id, name in enumerate(data.item_names)
        if normalize_name(name) in {"gold", "food"}
    }

    global MONSTER_ID_MAP
    boe_monster_names = parse_boe_monster_names(template_dir / "monsters.xml")
    source_monster_ids, missing_monsters = build_monster_map(
        data.monster_names, boe_monster_names
    )
    if missing_monsters:
        print(
            "warning: monsters with no BoE name match (using Townsperson): "
            + ", ".join(missing_monsters),
            file=sys.stderr,
        )
    # Map Exile monster ids to BoE monster ids by name.  The 1-based fix in
    # mapped_monster_id() keeps the name lookup aligned with the Exile ids.
    MONSTER_ID_MAP = source_monster_ids
    build_monster_xml(
        template_dir / "monsters.xml",
        out_dir / "monsters.xml",
        data,
        MONSTER_ID_MAP,
    )

    boe_names = parse_boe_terrain_names(template_dir / "terrain.xml")
    terrain_map, terrain_meta = build_terrain_map(data.terrain_names, boe_names)
    blockage = parse_boe_terrain_blockage(template_dir / "terrain.xml")
    walkable = {
        exile_id
        for exile_id in range(256)
        if blockage.get(terrain_map.get(exile_id, exile_id), "none")
        not in ("move", "move-and-sight")
    }
    build_terrain_xml(
        template_dir / "terrain.xml",
        out_dir / "terrain.xml",
        data.terrain_names,
        terrain_map,
        boe_names,
        data.terrain_flags,
    )

    # The terrain picture table is the authoritative terrain-id -> art map.
    # Put each selected tile in custom-graphics slot `terrain_id` so the
    # generated terrain.xml uses `picture = 1000 + terrain_id`, with the art
    # stored in custom-graphics slot `terrain_id` (sheets 0..2).
    terrain_pictures = list(data.terrain_pictures)
    terrain_picture_sources = [
        ex3.terrain_picture_source(picture) for picture in terrain_pictures
    ]
    # Monster art is intentionally left on BoE's preset sheets.  The Exile
    # MONST*.BMP import needs a proper 1x1/alpha implementation; the earlier
    # 2x2 import drew four frames at once and kept the white background.
    ex3g.build_terrain_sheets(game_dir, out_dir, terrain_picture_sources)
    (out_dir / "terrain-map.json").write_text(
        json.dumps(
            {
                "exile_names": terrain_meta,
                "mapping": {str(k): v for k, v in sorted(terrain_map.items())},
                "boe_names": {str(tid): name for tid, name in boe_names},
                "terrain_pictures": {
                    str(i): picture for i, picture in enumerate(terrain_pictures)
                },
                "terrain_picture_sources": {
                    str(i): f"{sheet}:{tile}"
                    for i, (sheet, tile) in enumerate(terrain_picture_sources)
                },
            },
            indent=2,
        ),
        encoding="utf-8",
    )

    chunk_library = None
    if ex3.CHUNK_LIBRARY_TOWN < len(data.towns):
        template = data.towns[ex3.CHUNK_LIBRARY_TOWN]
        if template is not None:
            chunk_library = template.terrain
    real_towns = [
        prepare_mapless_town(t, data.outdoors, chunk_library)
        for t in data.towns
        if t is not None
    ][:max_towns]
    for town in real_towns:
        make_start_locs_walkable(town, data.terrain_flags)
    town_road_locs: dict[int, set[tuple[int, int]]] = {}
    for town in real_towns:
        town_road_locs[town.index] = apply_road_states(town.terrain, town.layout.dim)
    road_locs = {
        sector.index: apply_road_states(sector.terrain, ex3.OUTDOOR_DIM)
        for sector in data.outdoors
    }
    write_header(out_dir, len(real_towns))

    start_town = START_TOWN if START_TOWN < len(real_towns) else 0
    start_sector = START_SECTOR if start_town == START_TOWN else (0, 0)
    start_sector_record = data.outdoors[START_SECTOR_INDEX] if start_town == START_TOWN else data.outdoors[0]

    # Start-town outdoor placement.  Prefer the outdoor area rectangle whose
    # description contains the town name ("Near Fort Emergence"), but the
    # start town has an explicit surface/Upper Exile location below.
    start_name = town_meta_name(
        town_meta[start_town] if start_town < len(town_meta) else None,
        start_town,
    )

    def area_start_loc(record: ex3.OutdoorRecord, town_name: str) -> tuple[int, int] | None:
        if not town_name:
            return None
        needle = town_name.lower()
        for i, desc in enumerate(record.area_desc):
            if not desc or needle not in desc.lower():
                continue
            top, left, bottom, right = record.area_rects[i]
            if not (
                0 <= top < bottom <= ex3.OUTDOOR_DIM
                and 0 <= left < right <= ex3.OUTDOOR_DIM
            ):
                continue
            cx, cy = (left + right) // 2, (top + bottom) // 2
            tiles = [
                (x, y)
                for x in range(left, right + 1)
                for y in range(top, bottom + 1)
                if record.terrain[x][y] in walkable
            ]
            if tiles:
                return min(tiles, key=lambda p: (p[0] - cx) ** 2 + (p[1] - cy) ** 2)
            return (cx, cy)
        return None

    # Some towns have no outdoor `city_locs` entry at all; the original game
    # enters them through a special-node location.  We can still place a
    # working portal: find the outdoor area named after the town and use the
    # nearby special location as its entrance.  Only towns that have no portal
    # anywhere (and no sibling level with one) get one.
    def town_name(town_idx: int) -> str:
        meta = town_meta[town_idx] if town_idx < len(town_meta) else None
        return meta.name if meta is not None else ""

    by_dest: dict[int, list[tuple[int, int, int]]] = {}
    for out in data.outdoors:
        for x, y, dest in out.city_locs:
            by_dest.setdefault(dest, []).append((out.index, x, y))
    names_with_portal = {town_name(i) for i in by_dest if town_name(i)}

    def build_extra_portals() -> dict[int, dict[tuple[int, int], int]]:
        result: dict[int, dict[tuple[int, int], int]] = {}
        for town_idx in range(min(len(real_towns), 120)):
            name = town_name(town_idx)
            if not name or town_idx in by_dest or name in names_with_portal:
                continue
            found = False
            for out in data.outdoors:
                for area_i, desc in enumerate(out.area_desc):
                    if not desc or name.lower() not in desc.lower():
                        continue
                    top, left, bottom, right = out.area_rects[area_i]
                    if not (
                        0 <= top < bottom <= ex3.OUTDOOR_DIM
                        and 0 <= left < right <= ex3.OUTDOOR_DIM
                    ):
                        continue
                    cx, cy = (left + right) // 2, (top + bottom) // 2
                    specials = [
                        (sx, sy)
                        for (sx, sy) in out.special_locs
                        if (sx, sy) != (0, 0)
                        and abs(sx - cx) <= 6
                        and abs(sy - cy) <= 6
                    ]
                    if not specials:
                        continue
                    existing = [(x, y) for x, y, _ in out.city_locs]
                    if existing:
                        pick = min(
                            specials,
                            key=lambda s: min(
                                abs(s[0] - ex) + abs(s[1] - ey) for ex, ey in existing
                            ),
                        )
                    else:
                        pick = min(
                            specials,
                            key=lambda s: abs(s[0] - cx) + abs(s[1] - cy),
                        )
                    if pick in existing:
                        continue
                    result.setdefault(out.index, {})[pick] = town_idx
                    found = True
                    break
                if found:
                    break
        return result

    extra_portals = build_extra_portals()

    start_extra = extra_portals.get(START_SECTOR_INDEX, {})
    start_sector_loc = None
    if start_town == START_TOWN:
        # Upper Exile's entrance for the demo start.  The party begins in
        # town, so this is the saved outdoor return position used by normal
        # town-edge exits, not the north-gate arrival (which is derived by
        # build_town_exit_links()).
        start_sector_loc = START_OUTDOOR_LOC
    if start_sector_loc is None:
        start_sector_loc = next(
            ((x, y) for (x, y), town_idx in start_extra.items() if town_idx == start_town),
            None,
        )
    if start_sector_loc is None:
        start_sector_loc = area_start_loc(start_sector_record, start_name)
    if start_sector_loc is None:
        start_sector_loc = next(
            ((x, y) for x, y, dest in start_sector_record.city_locs if dest == start_town),
            start_sector_record.city_locs[0][:2]
            if start_sector_record.city_locs
            else (24, 24),
        )

    # The new game starts at the guest-bedroom special encounter in Fort
    # Emergence.  For any other start town, use the first walkable start loc
    # from TOWN.DAT; do not invent a "best" region.
    start_loc = START_LOC if start_town == START_TOWN else (24, 24)
    if real_towns and start_town != START_TOWN:
        town = real_towns[start_town]
        for sx, sy in town.start_locs:
            if (
                0 <= sx < town.layout.dim
                and 0 <= sy < town.layout.dim
                and town.terrain[sx][sy] in walkable
            ):
                start_loc = (sx, sy)
                break

    shops = convert_common.ShopRegistry()
    write_scenario_xml(
        out_dir, len(real_towns), start_town, start_loc, start_sector,
        start_sector_loc, shops, data.intro_text
    )

    # Town level pairing: "Slime Pit (L2)" pairs with "Slime Pit"; the
    # duplicate "Tower of Magi" names pair with each other.  Walkway/Portal
    # specials in a paired town become real stair nodes; unpaired towns use a
    # same-town portal to their north start (surface).
    def display_name(town_idx: int) -> str:
        meta = town_meta[town_idx] if town_idx < len(town_meta) else None
        return meta.name if meta is not None else f"Town {town_idx}"

    def base_town_name(name: str) -> str:
        cut = name.find(" (")
        return name[:cut].strip() if cut >= 0 else name.strip()

    towns_by_index = {town.index: town for town in real_towns}
    base_groups: dict[str, list[int]] = {}
    for town in real_towns:
        base_groups.setdefault(base_town_name(display_name(town.index)), []).append(town.index)
    sibling_by_index: dict[int, int] = {}
    for town in real_towns:
        base = base_town_name(display_name(town.index))
        candidates = [idx for idx in base_groups[base] if idx != town.index]
        if candidates:
            sibling_by_index[town.index] = min(
                candidates, key=lambda idx: abs(idx - town.index)
            )

    talk_personalities_by_town, talk_id_to_pid = build_talk_personalities(
        real_towns, data, shops
    )
    convert_common.write_scenario_shops(out_dir / "scenario.xml", shops)

    for town in real_towns:
        exe_town = town_meta[town.index] if town.index < len(town_meta) else None
        name = exe_town.name if exe_town else f"Town {town.index}"
        difficulty = exe_town.difficulty if exe_town else 0
        signs = list(exe_town.signs) if exe_town else []
        # Some town slots are alternate story-state maps of the same town and
        # carry only placeholder/empty sign strings.  Prefer the fullest sign
        # set from another record with the same town name instead of leaving
        # the later variants blank.
        needed_signs = sum(1 for loc in town.sign_locs if loc != (0, 0))
        if exe_town and sum(1 for text in signs if text) < needed_signs:
            same_name = [r for r in data.exe_towns if r.name == exe_town.name]
            if same_name:
                best = max(same_name, key=lambda r: sum(1 for text in r.signs if text))
                if sum(1 for text in best.signs if text) > sum(1 for text in signs if text):
                    signs = list(best.signs)
        town_strings: list[str] = []
        town_node_messages: dict[int, int] = {}
        for sid, text in sorted(TOWN_RELOCATE_MESSAGES.get(town.index, {}).items()):
            town_node_messages[sid] = len(town_strings)
            town_strings.append(text)
        for sid, text in sorted(
            build_town_encounter_texts(town, data.special_texts).items()
        ):
            if sid in town_node_messages:
                continue
            town_node_messages[sid] = len(town_strings)
            town_strings.append(text)

        # Decoded 0x8005 node scripts.  Convert each prose message to a
        # <string> index so the town XML can reference it.
        town_special_nodes = build_town_special_nodes(
            town, data.special_nodes, data.terrain_names
        )
        local_special_nodes = build_town_local_special_nodes(
            town, data.exe_bytes, rt_string_blocks, data.terrain_names
        )
        for sid, local_node in local_special_nodes.items():
            node = town_special_nodes.get(sid)
            if node is None:
                town_special_nodes[sid] = local_node
                continue
            # White-spot nodes keep their decoded actions; local placements
            # only add their messages and any hidden-passage writes.
            existing_messages = node.setdefault("messages", [])
            existing_messages.extend(
                text for text in local_node["messages"]
                if text not in existing_messages
            )
            node.setdefault("writes", []).extend(local_node["writes"])
        for sid, node in town_special_nodes.items():
            indexed = []
            for text in node.get("messages", []):
                indexed.append(len(town_strings))
                town_strings.append(text)
            node["messages"] = indexed
        town_special_nodes.update(
            build_town_event_nodes(
                town, data.special_nodes, town_strings, rt_string_blocks,
                scenario_strings
            )
        )
        entry_messages: dict[str, int] = {}
        for condition, bank, slot in (
            ("alive", town.entry_bank, town.spec_on_entry),
            ("dead", town.spec_on_entry_if_dead, town.entry_dead_slot),
        ):
            text = _rt_string_text(rt_string_blocks, bank, slot)
            if not text:
                continue
            entry_messages[condition] = len(town_strings)
            town_strings.append(text)
        write_town_xml(
            out_dir / "towns",
            town,
            name,
            difficulty,
            signs,
            valid_item_ids,
            town_strings,
            talk_id_to_pid,
            amount_item_ids,
        )
        write_town_map(
            out_dir / "towns", town, terrain_map, valid_item_ids, signs,
            town_road_locs.get(town.index),
        )
        sibling = towns_by_index.get(sibling_by_index.get(town.index))
        write_town_spec(
            out_dir / "towns" / f"town{town.index}.xml",
            town,
            sibling,
            town_node_messages,
            build_town_encounter_codes(town),
            town_special_nodes,
            scenario_strings,
            entry_messages,
        )
        write_talk_xml(
            out_dir / "towns",
            town.index,
            talk_personalities_by_town.get(town.index),
        )

    for sector in data.outdoors:
        sector_strings = list(outdoor_texts[sector.index])
        sector_special_nodes = build_outdoor_special_nodes(sector, data.special_nodes)
        for sid_text, rule in OUTDOOR_SCRIPT_EVENTS.get(str(sector.index), {}).items():
            sid = int(sid_text)
            node = sector_special_nodes.setdefault(sid, {})
            messages = []
            for bank, slot in rule.get("messages", []):
                text = _rt_string_text(rt_string_blocks, bank, slot)
                if text:
                    messages.append(text)
            if messages:
                node.setdefault("messages", []).extend(messages)
            if rule.get("encounter") is not None:
                node["encounter"] = int(rule["encounter"])
                if not node.get("set_sdfs"):
                    row, col = _allocate_encounter_sdf()
                    node["set_sdfs"] = [row * 50 + col]
            if rule.get("dialog_node") is not None:
                node_id = int(rule["dialog_node"])
                if 0 <= node_id < len(data.special_nodes):
                    prompt_messages = data.special_nodes[node_id].get("messages", [])
                    if prompt_messages:
                        node["dialog_prompt"] = len(sector_strings)
                        sector_strings.append(prompt_messages[0])
                        sector_strings.extend([""] * 5)
            if rule.get("actions"):
                def compile_actions(action_list):
                    ops = []
                    for action in action_list:
                        kind = action.get("action")
                        if kind == "message":
                            text = _rt_string_text(
                                rt_string_blocks, action["bank"], action["slot"]
                            )
                            if text:
                                index = len(sector_strings)
                                sector_strings.append(text)
                                ops.append(("disp-msg", index))
                        elif kind == "show":
                            node_id = int(action["node"])
                            if 0 <= node_id < len(data.special_nodes):
                                for text in data.special_nodes[node_id].get("messages", []):
                                    index = len(sector_strings)
                                    sector_strings.append(text)
                                    ops.append(("disp-msg", index))
                        elif kind == "item":
                            ops.append(("give-item", int(action["item"])))
                        elif kind == "gold":
                            ops.append(("gold", int(action["gold"])))
                        elif kind == "food":
                            ops.append(("food", int(action["food"])))
                        elif kind == "hp":
                            ops.append(("hp", int(action["hp"])))
                        elif kind == "damage":
                            ops.append(("damage", (int(action["dice"]), int(action["sides"]), int(action["bonus"]), int(action["type"]))))
                        elif kind == "encounter":
                            ops.append(("once-out-encounter", int(action["encounter"])))
                        elif kind == "change_ter":
                            ops.append((
                                "change-ter",
                                (int(action["x"]), int(action["y"]), int(action["ter"])),
                            ))
                        elif kind == "branch":
                            ops.append((
                                "branch",
                                {
                                    "condition": action["condition"],
                                    "then": compile_actions(action.get("then", [])),
                                    "else": compile_actions(action.get("else", [])),
                                },
                            ))
                    return ops

                node["rule_actions"] = compile_actions(rule["actions"])
                if rule.get("condition") is not None:
                    node["rule_condition"] = rule["condition"]
                if not node.get("set_sdfs"):
                    row, col = _allocate_encounter_sdf()
                    node["set_sdfs"] = [row * 50 + col]
        for sid, node in sector_special_nodes.items():
            indexed = []
            for text in node.get("messages", []):
                indexed.append(len(sector_strings))
                sector_strings.append(text)
            node["messages"] = indexed
        write_outdoor_xml(
            out_dir / "out", sector, sector_strings
        )
        write_outdoor_map(
            out_dir / "out", sector, terrain_map,
            extra_portals.get(sector.index), road_locs.get(sector.index),
        )
        write_outdoor_spec(
            out_dir / "out" / f"out{sector.index % OUT_WIDTH}~{sector.index // OUT_WIDTH}.spec",
            sector,
            sector_strings,
            sector_special_nodes,
        )

    write_nop_spec(out_dir / "scenario.spec")
    convert_common.write_scenario_strings(out_dir / "scenario.xml", scenario_strings)

    # A short machine-readable conversion report.
    report = {
        "towns": len(real_towns),
        "outdoors": len(data.outdoors),
        "terrain_names": len(data.terrain_names),
        "exe_town_strings": len(data.exe_towns),
        "note": (
            "Map/town/outdoor data, Exile monster names/art, the 0x8005 "
            "special-node action table, and the Exile item table are converted. "
            "NPC dialogue, shop wares beyond preset items, and sounds are not "
            "converted yet."
        ),
    }
    (out_dir / "conversion-report.json").write_text(json.dumps(report, indent=2), encoding="utf-8")
    print(f"Wrote {len(real_towns)} towns and {len(data.outdoors)} outdoor sectors to {out_dir}")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--game-dir",
        type=Path,
        default=Path.home() / "Downloads" / "Exile Anthology" / "Exile 3",
        help="Directory containing TOWN.DAT, OUTDOOR.DAT and EXILE3.EXE",
    )
    parser.add_argument(
        "--out",
        type=Path,
        default=find_repo_root() / "build" / "exile3-scenario",
        help="Output scenario directory",
    )
    parser.add_argument(
        "--template",
        type=Path,
        default=default_template(),
        help="BoE scenario directory to take terrain/items/monsters from",
    )
    parser.add_argument(
        "--max-towns",
        type=int,
        default=200,
        help="Number of town slots to convert (default: 200; 120..199 are outdoor towns)",
    )
    args = parser.parse_args()

    if not args.game_dir.is_dir():
        print(f"error: game directory not found: {args.game_dir}", file=sys.stderr)
        return 1
    if not (args.template / "terrain.xml").exists():
        print(f"error: template scenario not found: {args.template}", file=sys.stderr)
        return 1

    convert(args.game_dir, args.out, args.template, args.max_towns)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
