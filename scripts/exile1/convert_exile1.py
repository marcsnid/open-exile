#!/usr/bin/env python3
"""Convert extracted Exile I data into a BoE v3 scenario.

The converter writes the original town and outdoor maps, creatures, signs,
terrain graphics, dialogue, shops, special-event scripts, and item rewards.
"""

from __future__ import annotations

import argparse
import copy
import html
import json
import shutil
import sys
from dataclasses import dataclass
from pathlib import Path
from xml.etree import ElementTree as ET

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import convert_common

try:
    from . import exile1_format as ex1
    from . import exile1_graphics as ex1g
except ImportError:
    import exile1_format as ex1
    import exile1_graphics as ex1g


NUM_TOWNS = 80
# OUTDOOR.DAT uses the flat index (a * 7 + b), as Exile II uses y * 8 + x.
OUT_WIDTH = 7
OUT_HEIGHT = 6
OUTDOOR_DIM = 48

# EXILE.HLP says that Fort Exile is where the party starts and that the
# portal there is the return point for character creation.  Town 0 is Fort
# Exile; its portal special is at (31,17), so use the ground tile below it.
START_TOWN = 0
START_LOC = (31, 18)
# The Fort Exile entrance is in outdoor record 27 at (43,33).  Record 27 is
# grid (6,3) in the y * 7 + x layout.  Start just west of that entrance.
START_SECTOR_INDEX = 27
START_SECTOR = (START_SECTOR_INDEX % OUT_WIDTH, START_SECTOR_INDEX // OUT_WIDTH)
START_SECTOR_LOC = (42, 33)

CONVERT_CREATURES = True
CONVERT_ITEMS = True
# Town and outdoor wandering groups and locations are decoded from the
# record blocks used by the original spawn routine at 1070:0259.
CONVERT_WANDERING = True

TOWN_EVENT_DATA = json.loads(
    Path(__file__).with_name("town_events.json").read_text(encoding="utf-8")
)
STATE_WORD_MAP = TOWN_EVENT_DATA["state_word_map"]
TOWN_EVENTS = TOWN_EVENT_DATA["events"]
TOWN_EVENT_CONDITIONS = TOWN_EVENT_DATA["conditions"]
TOWN_EVENT_WRITES = TOWN_EVENT_DATA["writes"]
TOWN_EVENT_REPEATABLE = TOWN_EVENT_DATA.get("repeatable", {})
OUTDOOR_EVENT_WRITES = TOWN_EVENT_DATA.get("outdoor_writes", {})
OUTDOOR_EVENT_ACTIONS = TOWN_EVENT_DATA.get("outdoor_actions", {})
OUTDOOR_REPEATABLE = TOWN_EVENT_DATA.get("outdoor_repeatable", {})
CREATURE_ONKILL = TOWN_EVENT_DATA.get("creature_onkill", {})

OUTDOOR_DIALOG_DATA = json.loads(
    Path(__file__).with_name("outdoor_dialogs.json").read_text(encoding="utf-8")
)
OUTDOOR_DIALOGS = {
    int(sector): {int(sid): resource_id for sid, resource_id in sids.items()}
    for sector, sids in OUTDOOR_DIALOG_DATA["dialogs"].items()
}

# Exile I's extracted state and write rows start at 324.  Keep the one-shot
# markers below that range, using the same sequential allocator as Exile II.
ENCOUNTER_SDF_ROW = 310
ENCOUNTER_SDF_COLUMNS = 50
ENCOUNTER_SDF_SLOT = 0

# Dialogue A=2 writes raw row B, column C, with ten columns per raw row.
# Remap the linear cell B * 10 + C across BoE's 50-column SDF space. Rows
# 150..179 stay below the event rows beginning at 180 and encounter markers.
DIALOGUE_SDF_ROW = 150
DIALOGUE_SDF_END_ROW = 180
DIALOGUE_SDF_COLUMNS = 50
DIALOGUE_SDF_RAW_COLUMNS = 10

MAPPED_TALK_ACTION_TYPES = {
    2: "set-sdf",
    3: "inn",
    4: "inn",
    6: "sell-prot",
    8: "sell-weap",
    9: "train",
    10: "buy-info",
    13: "sell-any",
    19: "id",
    21: "buy-ship",
    22: "buy-ship",
    24: "buy-ship",
}

# Custom dialogue commands (A >= 100) are converted to call-local specials.
DIALOGUE_CUSTOM_COMMANDS = set(range(0x64, 0x79))

# Raw Exile I state words referenced by decoded dialogue custom commands that
# are not otherwise mirrored by the town event extractor.
DIALOGUE_STATE_WORDS = (
    "1b26", "1b2e", "1b30", "1b32", "1b34", "1b36", "1b38", "1b3c",
    "1b44", "1c8e", "1d42", "1f2e", "1f66", "1f9a", "1f9c", "1fae",
    "208c", "20fc", "2100", "256a",
)
DIALOGUE_BYTE_WORDS = (
    ("d8", "9a28"), ("d8", "9a27"), ("d8", "9901"), ("d8", "99c4"),
)


def _event_table_sdf_rows() -> set[int]:
    rows: set[int] = set()

    def visit(value) -> None:
        if isinstance(value, dict):
            for key, item in value.items():
                if key == "row" and isinstance(item, int):
                    rows.add(item)
                visit(item)
        elif isinstance(value, list):
            for item in value:
                visit(item)

    for table in (
        TOWN_EVENT_CONDITIONS,
        TOWN_EVENT_WRITES,
        OUTDOOR_EVENT_WRITES,
        TOWN_EVENT_DATA.get("state_byte_map", {}),
    ):
        visit(table)
    return rows


EVENT_TABLE_SDF_ROWS = _event_table_sdf_rows()
RESERVED_SDF_ROWS = {304, 305, 339, 341, 342, 343}

LIGHT_NAMES = ("lit", "dark", "drains", "none")
ATTITUDE_NAMES = ("docile", "hostile-a", "friendly", "hostile-b")


@dataclass
class Exile1Data:
    towns: list
    outdoors: list
    special_nodes: list[dict]
    town_texts: list
    town_dialogue: list
    outdoor_texts: list
    terrain_names: list[str]
    terrain_pictures: list[int]
    monster_names: list[str]
    item_names: list
    shop_item_names: dict[str, list[str]]
    magic_shop_names: list[str]
    item_stats: dict[str, dict]
    string_resources: dict[int, str]
    intro_text: str


def esc(text: str) -> str:
    return html.escape(convert_common.xml_safe(text), quote=False)


def xml_header(root: str, version: str = "2.0.0") -> str:
    return (
        '<?xml version="1.0" encoding="UTF-8" standalone="no" ?>\n'
        f'<{root} boes="{version}">\n'
    )


def find_repo_root() -> Path:
    return Path(__file__).resolve().parents[2]


def default_template() -> Path:
    return find_repo_root() / "rsrc" / "bases" / "bladbase"


def normalize_terrain_name(name: str) -> str:
    return " ".join(name.lower().split())


def set_child_text(block: ET.Element, tag: str, text: str) -> None:
    elem = block.find(tag)
    if elem is None:
        elem = ET.SubElement(block, tag)
    elem.text = text


def decode_sign_text(text: str) -> str:
    return (
        text.replace("~", '"')
        .replace("#", "\r")
        .replace("^", "@")
        .replace("\t", " ")
        .replace("\r", "|")
    )


def decode_special_text(text: str) -> str:
    return (
        text.replace("~", '"')
        .replace("@", "|")
        .replace("^", "@")
        .replace("\t", " ")
        .replace("\r", "|")
    )


def intern_string_block(strings: list[str], values: list[str]) -> int:
    start = len(strings)
    strings.extend(values)
    return start


def choice_dialog_fields(
    strings: list[str],
    texts: list[str],
    labels: list[str],
    event_sdf: tuple[int, int] = (-1, -1),
) -> dict | None:
    texts = [decode_special_text(text) for text in texts if text]
    if not texts:
        return None
    labels = [decode_special_text(label) for label in labels if label]
    msg_start = intern_string_block(strings, texts)
    button_start = (
        intern_string_block(strings, labels) if labels else -1
    )
    return {
        "msg": (msg_start, len(texts), button_start),
        "ex1": (len(labels), -1, -1),
        "sdf": event_sdf,
        "pic": (-1, 4),
    }


def choice_dialog_xml(
    node_id: int,
    msg_ids: list[int],
    button_ids: list[int],
    jump: int,
    sdf: tuple[int, int] = (-1, -1),
) -> str:
    return special_node_xml(
        node_id,
        "choice-msg",
        msg=(
            msg_ids[0] if msg_ids else -1,
            len(msg_ids),
            button_ids[0] if button_ids else -1,
        ),
        jump=jump,
        sdf=sdf,
        ex1=(len(button_ids), -1, -1),
        pic=(-1, 4),
    )


def clean_name(text: str, fallback: str) -> str:
    value = " ".join(text.split())
    return value or fallback


def load_exile1(game_dir: Path) -> Exile1Data:
    exe_data = (game_dir / "EXILE.EXE").read_bytes()
    return Exile1Data(
        towns=ex1.read_all_towns((game_dir / "TOWN.DAT").read_bytes()),
        outdoors=ex1.read_all_outdoors((game_dir / "OUTDOOR.DAT").read_bytes()),
        special_nodes=ex1.read_exe_special_nodes(exe_data),
        town_texts=ex1.read_town_texts(exe_data),
        town_dialogue=ex1.read_town_dialogue(exe_data),
        outdoor_texts=ex1.read_outdoor_texts(exe_data),
        terrain_names=ex1.read_terrain_names(exe_data),
        terrain_pictures=ex1.read_terrain_pictures(exe_data),
        monster_names=ex1.read_monster_names(exe_data),
        item_names=ex1.read_item_name_table(exe_data),
        shop_item_names=ex1.read_shop_item_names(exe_data),
        magic_shop_names=ex1.read_magic_shop_names(exe_data),
        item_stats=ex1.read_shop_item_stats(exe_data),
        string_resources=ex1.read_ne_string_resources(exe_data),
        intro_text=ex1.read_intro_text(exe_data),
    )


def normalize_terrain(record, terrain_names: list[str]) -> int:
    """Replace bytes outside the decoded terrain table with Ground (0)."""
    dim = record.dim
    replaced = 0
    for x in range(dim):
        for y in range(dim):
            value = record.terrain[x][y]
            if not 0 <= value < len(terrain_names) or value >= 256:
                record.terrain[x][y] = 0
                replaced += 1
    return replaced


# Closed doors step into one of the two open-door terrain slots.
DOOR_OPEN_TARGET = {
    22: 129,
    23: 129,
    24: 129,
    111: 129,
    80: 130,
    109: 130,
    110: 130,
    112: 130,
}
DOOR_OPEN_TERRAIN = {129: 22, 130: 80}


def build_terrain_xml(
    template_dir: Path, out_xml: Path, exile_names: list[str],
    terrain_pictures: list[int] | None = None,
) -> tuple[dict[int, str], int]:
    """Use Exile I names with bladbase behaviour and decoded picture slots."""
    tree = ET.parse(template_dir / "terrain.xml")
    root = tree.getroot()
    blocks_by_name: dict[str, ET.Element] = {}
    blocks_by_id: dict[int, ET.Element] = {}
    for elem in root.findall("terrain"):
        try:
            blocks_by_id[int(elem.get("id", "-1"))] = elem
        except ValueError:
            pass
        key = normalize_terrain_name(elem.findtext("name") or "")
        if key:
            blocks_by_name.setdefault(key, elem)
    floor = blocks_by_id.get(0)
    if floor is None:
        floor = blocks_by_name.get(normalize_terrain_name("Cave Floor"))
    if floor is None:
        raise ValueError("template terrain.xml has no Cave Floor block")
    new_root = ET.Element(root.tag, dict(root.attrib))
    blockage_map: dict[int, str] = {}
    unknown_names = 0
    for terrain_id in range(256):
        original_pic = None
        if terrain_pictures is not None and terrain_id < len(terrain_pictures):
            original_pic = terrain_pictures[terrain_id]
        if terrain_id in (129, 130):
            name = "Open Door"
            source = blocks_by_name.get("open door", floor)
        elif terrain_id < len(exile_names) and exile_names[terrain_id].strip():
            name = exile_names[terrain_id].strip()
            source = blocks_by_name.get(normalize_terrain_name(name), floor)
        else:
            name = f"Unused {terrain_id}"
            source = floor
            unknown_names += 1
        block = copy.deepcopy(source)
        block.set("id", str(terrain_id))
        set_child_text(block, "name", name)
        set_child_text(block, "transform", "0")
        if terrain_pictures is not None:
            if terrain_id < len(terrain_pictures):
                set_child_text(block, "pic", str(ex1g.terrain_picture_value(terrain_id)))
            elif terrain_id in (129, 130):
                set_child_text(block, "pic", str(1000 + terrain_id))
            else:
                set_child_text(block, "pic", "1000")
            set_child_text(block, "map", "-1")
        for editor in block.findall("editor"):
            for child in list(editor):
                if child.tag == "frill":
                    editor.remove(child)

        key = normalize_terrain_name(name)
        special = block.find("special")
        if special is None:
            special = ET.SubElement(block, "special")
        if key in {"town", "fort", "dungeon", "tower"}:
            special.clear()
            ET.SubElement(special, "type").text = "town"
            for flag in (0, 0, 0):
                ET.SubElement(special, "flag").text = str(flag)
        elif key in {"sign", "sign on wall"}:
            special.clear()
            ET.SubElement(special, "type").text = "sign"
            for flag in (0, 0, 0):
                ET.SubElement(special, "flag").text = str(flag)
        elif special.find("type") is None:
            special.clear()
            ET.SubElement(special, "type").text = "none"
            for flag in (-1, 0, 0):
                ET.SubElement(special, "flag").text = str(flag)

        if terrain_id in DOOR_OPEN_TARGET:
            open_id = DOOR_OPEN_TARGET[terrain_id]
            special.clear()
            ET.SubElement(special, "type").text = "step-change"
            for flag in (open_id, 58, 0):
                ET.SubElement(special, "flag").text = str(flag)
        elif terrain_id in DOOR_OPEN_TERRAIN:
            closed_id = DOOR_OPEN_TERRAIN[terrain_id]
            set_child_text(block, "blockage", "none")
            special.clear()
            ET.SubElement(special, "type").text = "use-change"
            for flag in (closed_id, 59, 0):
                ET.SubElement(special, "flag").text = str(flag)

        blockage = block.findtext("blockage") or "none"
        blockage_map[terrain_id] = blockage.strip()
        new_root.append(block)

    ET.indent(new_root, space="    ")
    out_xml.write_bytes(
        b'<?xml version="1.0" encoding="UTF-8" standalone="no" ?>\n'
        + ET.tostring(new_root, encoding="utf-8")
        + b"\n"
    )
    return blockage_map, unknown_names


def write_header(out_dir: Path, num_towns: int) -> None:
    data = bytes(
        [
            ord("O"), ord("B"), ord("O"), ord("E"),
            1, 0, 0, 2, 3, 0, 0, num_towns & 0xFF,
        ]
    )
    (out_dir / "header.exs").write_bytes(data)


def special_node_xml(
    node_id: int,
    opcode: str,
    msg: tuple[int, int, int] = (-1, -1, -1),
    jump: int = -1,
    sdf: tuple[int, int] = (-1, -1),
    ex1: tuple[int, int, int] = (-1, -1, -1),
    ex2: tuple[int, int, int] = (-1, -1, -1),
    pic: tuple[int, int] = (0, 4),
) -> str:
    attrs = {
        "id": str(node_id),
        "type": opcode,
        "sdf": f"{sdf[0]},{sdf[1]}",
        "msg": f"{msg[0]},{msg[1]},{msg[2]}",
        "pic": f"{pic[0]},{pic[1]}",
        "ex1": f"{ex1[0]},{ex1[1]},{ex1[2]}",
        "ex2": f"{ex2[0]},{ex2[1]},{ex2[2]}",
        "goto": str(jump),
    }
    return "    <node " + " ".join(
        f'{key}="{html.escape(value, quote=True)}"'
        for key, value in attrs.items()
    ) + " />\n"


def common_node_xml(text: str) -> str:
    """Convert a node serialized by convert_common to scenario XML."""
    lines = text.splitlines()
    opcode, node_id = lines[0][1:].split(" = ")
    attrs = {"id": node_id, "type": opcode}
    for line in lines[1:]:
        key, value = line.strip().split(" ", 1)
        attrs[key] = value
    return "    <node " + " ".join(
        f'{key}="{html.escape(value, quote=True)}"'
        for key, value in attrs.items()
    ) + " />\n"


def common_nodes_xml(parts: list[str], last_jump: int | None = None) -> list[str]:
    if last_jump is not None and parts:
        lines = parts[-1].splitlines()
        for i, line in enumerate(lines):
            if line.strip().startswith("goto "):
                lines[i] = f"\tgoto {last_jump}"
        parts[-1] = "\n".join(lines) + "\n"
    return [common_node_xml(part) for part in parts]


def insert_specials(path: Path, nodes: list[str]) -> None:
    text = path.read_text(encoding="utf-8")
    closing = text.rfind("</")
    if closing < 0:
        raise ValueError(f"no closing root tag in {path}")
    specials = "  <specials>\n" + "".join(nodes) + "  </specials>\n"
    path.write_text(text[:closing] + specials + text[closing:], encoding="utf-8")


def write_scenario_xml(
    out_dir: Path,
    shops: convert_common.ShopRegistry | None = None,
    intro_text: str = "",
) -> None:
    text = xml_header("scenario", "3.0.0")
    text += "  <title>Exile I: Escape From the Pit (converted)</title>\n"
    text += "  <icon>0</icon>\n"
    text += "  <id>exile1-converted</id>\n"
    text += "  <version>1.0.0</version>\n"
    text += "  <language>en-US</language>\n"
    text += "  <author>\n"
    text += "    <name>Exile I conversion</name>\n"
    text += "    <email>unknown@example.invalid</email>\n"
    text += "  </author>\n"
    text += "  <text>\n"
    text += "    <teaser>Exile I: Escape From the Pit, converted from the original game data.</teaser>\n"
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
    text += "    <default-ground>0</default-ground>\n"
    text += (
        f'    <last-out-section x="{START_SECTOR[0]}" y="{START_SECTOR[1]}" />\n'
    )
    text += f"    <last-town>{START_TOWN}</last-town>\n"
    text += "  </editor>\n"
    text += "</scenario>\n"
    (out_dir / "scenario.xml").write_text(text, encoding="utf-8")
    insert_specials(out_dir / "scenario.xml", [special_node_xml(0, "nop")])


def valid_loc(loc: tuple[int, int], dim: int) -> bool:
    return 0 <= loc[0] < dim and 0 <= loc[1] < dim


def placed_special_ids(record, dim: int) -> set[int]:
    return {
        sid
        for loc, sid in zip(record.special_locs, record.special_ids)
        if sid > 0 and loc != (0, 0) and valid_loc(loc, dim)
    }


def used_special_ids(record, dim: int) -> set[int]:
    used = placed_special_ids(record, dim)
    for sid in getattr(record, "exit_specs", None) or []:
        if sid > 0:
            used.add(sid)
    return used


def _allocate_encounter_sdf() -> tuple[int, int]:
    global ENCOUNTER_SDF_SLOT
    while True:
        slot = ENCOUNTER_SDF_SLOT
        ENCOUNTER_SDF_SLOT += 1
        row = ENCOUNTER_SDF_ROW + slot // ENCOUNTER_SDF_COLUMNS
        if row >= 350:
            raise ValueError("no free SDF rows for Exile I encounter markers")
        if row not in EVENT_TABLE_SDF_ROWS | RESERVED_SDF_ROWS:
            return row, slot % ENCOUNTER_SDF_COLUMNS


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
    if set(condition) in ({"and"}, {"or"}):
        key = next(iter(condition))
        return {
            key: [
                _normalize_event_condition(part, strings)
                for part in condition[key]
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
    if not isinstance(condition, dict) or not condition:
        return False
    if set(condition) == {"time", "negate"}:
        return True
    if len(condition) != 1:
        return False
    key = next(iter(condition))
    if key in (
        "sdf_eq", "sdf_cmp", "sdf_compare", "dialog_result",
        "item_give_result", "event_word", "time", "skill", "food", "gold",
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


def _event_condition(
    condition: dict, strings: list[str] | None = None
) -> dict | None:
    if not isinstance(condition, dict) or not condition:
        return None
    if set(condition) in ({"unverified"}, {"state_byte"}):
        return None
    normalized = _normalize_event_condition(condition, strings)
    return normalized if _supported_event_condition(normalized) else None


def build_town_event_nodes(
    town,
    node_table: list[dict],
    strings: list[str],
    item_id_by_name: dict[str, int],
    dialogue_events: dict[str, list[dict]] | None = None,
    onkill_events: dict[str, list[dict]] | None = None,
) -> dict[int, dict]:
    dialogue_events = dialogue_events or {}
    onkill_events = onkill_events or {}
    events = TOWN_EVENTS.get(str(town.index), {})
    conditions = TOWN_EVENT_CONDITIONS.get(str(town.index), {})
    writes = TOWN_EVENT_WRITES.get(str(town.index), {})
    repeatable_sids = {
        int(sid)
        for sid in TOWN_EVENT_REPEATABLE.get(str(town.index), [])
    }
    placed = placed_special_ids(town, town.dim)
    result: dict[int, dict] = {}
    for sid_text in sorted(set(events) | set(dialogue_events) | set(onkill_events), key=int):
        sid = int(sid_text)
        is_dialogue_event = sid_text in dialogue_events
        is_onkill_event = sid_text in onkill_events
        if sid not in placed and not is_dialogue_event and not is_onkill_event:
            continue
        event_sdf = (-1, -1) if is_dialogue_event else _allocate_encounter_sdf()

        def convert_actions(action_list):
            # A nested else may contain one action instead of a list.
            if isinstance(action_list, dict):
                action_list = [action_list]
            converted = []
            for event in action_list:
                if event["action"] == "show":
                    node_id = event["node"]
                    if not 0 <= node_id < len(node_table):
                        continue
                    node = node_table[node_id]
                    fields = choice_dialog_fields(
                        strings,
                        list(node.get("messages", [])),
                        list(node.get("buttons", [])),
                        event_sdf=event_sdf,
                    )
                    if fields is not None:
                        converted.append(("choice-msg", fields))
                elif event["action"] == "give_item":
                    item_id = item_id_by_name.get(event["name"])
                    if item_id is None:
                        continue
                    converted.append((
                        "give-item",
                        {"ex1": (item_id, -1, -1), "ex2": (1, 0, 0)},
                    ))
                elif event["action"] == "activate":
                    converted.append((
                        "once-town-encounter",
                        {"sdf": event_sdf, "ex1": (event["code"], -1, -1)},
                    ))
                elif event["action"] in ("gold", "food"):
                    converted.append((
                        event["action"],
                        {
                            "sdf": (-1, -1),
                            "ex1": (event["value"], 0, -1),
                            "ex2": (-1, -1, -1),
                        },
                    ))
                elif event["action"] == "set_sdf":
                    converted.append((
                        "set-sdf",
                        {
                            "sdf": (event["row"], event["col"]),
                            "ex1": (event["value"], -1, -1),
                            "ex2": (-1, -1, -1),
                        },
                    ))
                elif event["action"] == "inc_sdf":
                    delta = event["delta"]
                    converted.append((
                        "inc-sdf",
                        {
                            "sdf": (event["row"], event["col"]),
                            "ex1": (abs(delta), int(delta < 0), -1),
                            "ex2": (-1, -1, -1),
                        },
                    ))
                elif event["action"] == "make_hostile":
                    converted.append((
                        "town-attitude",
                        {
                            "ex1": (0, -1, -1),
                            "ex2": (1, -1, -1),
                        },
                    ))
                elif event["action"] == "town_attitude":
                    converted.append((
                        "town-attitude",
                        {
                            "ex1": (event["lo"], event["hi"], -1),
                            "ex2": (event["attitude"], -1, -1),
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
                elif event["action"] == "party_xp":
                    converted.append((
                        "xp",
                        {
                            "ex1": (event["value"], 0, -1),
                            "ex2": (0, 0, 1),
                        },
                    ))
                elif event["action"] == "party_wipe":
                    converted.append((
                        "death",
                        {
                            "ex1": (1, 1, 1),
                            "ex2": (0, 0, 1),
                        },
                    ))
                elif event["action"] == "clear_monsters":
                    converted.append((
                        "nuke-monsts",
                        {"ex1": (0, -1, -1)},
                    ))
                elif event["action"] == "end_scenario":
                    converted.append(("end-scen", {}))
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

        if is_dialogue_event:
            action_source = dialogue_events[sid_text]
        elif is_onkill_event:
            action_source = onkill_events[sid_text]
        else:
            action_source = events[sid_text]
        actions = convert_actions(action_source)
        result[sid] = {
            "actions": actions,
            "event_sdf": event_sdf,
            "event_condition": None if (is_dialogue_event or is_onkill_event) else _event_condition(
                conditions.get(sid_text, {}), strings
            ),
            "event_writes": (
                [] if (is_dialogue_event or is_onkill_event) else list(writes.get(sid_text, []))
            ),
            "repeatable": is_dialogue_event or sid in repeatable_sids,
        }
    return result


def dialog_for(
    record_index: int,
    sid: int,
    dialogs_by_id: dict[int, dict],
    outdoor: bool,
) -> dict | None:
    if outdoor:
        resource_id = OUTDOOR_DIALOGS.get(record_index, {}).get(sid)
        return None if resource_id is None else dialogs_by_id.get(resource_id)
    # Each town owns ten dialog resource ids.  Specials above 10 do not have
    # a safe direct pairing in this converter; leaving them as nop is
    # preferable to attaching the next town's dialog.
    if not 1 <= sid <= 10:
        return None
    resource_id = 2000 + record_index * 10 + sid - 1
    return dialogs_by_id.get(resource_id)


def prepare_specials(
    record,
    dim: int,
    dialogs_by_id: dict[int, dict],
    outdoor: bool,
    strings: list[str] | None = None,
) -> tuple[set[int], dict[int, tuple[list[int], list[int]]], list[str]]:
    used = used_special_ids(record, dim)
    dialogs: dict[int, tuple[list[int], list[int]]] = {}
    if strings is None:
        strings = []
    for sid in sorted(used):
        node = dialog_for(record.index, sid, dialogs_by_id, outdoor)
        msg_ids: list[int] = []
        button_ids: list[int] = []
        if node is not None:
            texts = [
                decode_special_text(text)
                for text in node.get("messages", []) if text
            ]
            labels = [
                decode_special_text(label)
                for label in node.get("buttons", []) if label
            ]
            if texts:
                start = intern_string_block(strings, texts)
                msg_ids = list(range(start, start + len(texts)))
            if labels:
                start = intern_string_block(strings, labels)
                button_ids = list(range(start, start + len(labels)))
        dialogs[sid] = (msg_ids, button_ids)
    return used, dialogs, strings


def write_special_xml(
    path: Path,
    used: set[int],
    dialogs: dict[int, tuple[list[int], list[int]]],
    outdoor_writes: dict[str, list[dict]] | None = None,
    outdoor_actions: dict[str, list[dict]] | None = None,
    item_id_by_name: dict[str, int] | None = None,
    strings: list[str] | None = None,
    repeatable_sids: set[int] | None = None,
) -> int:
    nodes: list[str] = []
    next_id = max(used | {0}) + 1
    node_count = 0
    outdoor_writes = outdoor_writes or {}
    outdoor_actions = outdoor_actions or {}
    item_id_by_name = item_id_by_name or {}
    strings = strings or []
    repeatable_sids = repeatable_sids or set()

    def emit(node_id, opcode, msg=(-1, -1, -1), jump=-1, sdf=(-1, -1),
             ex1=(-1, -1, -1), ex2=(-1, -1, -1)):
        nonlocal node_count
        nodes.append(
            special_node_xml(
                node_id, opcode, msg=msg, jump=jump, sdf=sdf, ex1=ex1, ex2=ex2
            )
        )
        node_count += 1

    def convert_actions(action_list):
        if isinstance(action_list, dict):
            action_list = [action_list]
        converted = []
        for event in action_list:
            action = event.get("action")
            if action == "give_item":
                item_id = item_id_by_name.get(event["name"])
                if item_id is None:
                    continue
                converted.append((
                    "give-item",
                    {"ex1": (item_id, -1, -1), "ex2": (1, 0, 0)},
                ))
            elif action == "set_sdf":
                converted.append((
                    "set-sdf",
                    {
                        "sdf": (event["row"], event["col"]),
                        "ex1": (event["value"], -1, -1),
                        "ex2": (-1, -1, -1),
                    },
                ))
            elif action == "inc_sdf":
                delta = event["delta"]
                converted.append((
                    "inc-sdf",
                    {
                        "sdf": (event["row"], event["col"]),
                        "ex1": (abs(delta), int(delta < 0), -1),
                        "ex2": (-1, -1, -1),
                    },
                ))
            elif action in ("gold", "food"):
                converted.append((
                    action,
                    {
                        "sdf": (-1, -1),
                        "ex1": (event["value"], 0, -1),
                        "ex2": (-1, -1, -1),
                    },
                ))
            elif action == "make_hostile":
                converted.append((
                    "town-attitude",
                    {
                        "ex1": (0, -1, -1),
                        "ex2": (1, -1, -1),
                    },
                ))
            elif action == "town_attitude":
                converted.append((
                    "town-attitude",
                    {
                        "ex1": (event["lo"], event["hi"], -1),
                        "ex2": (event["attitude"], -1, -1),
                    },
                ))
            elif action == "move_party":
                converted.append((
                    "move-party",
                    {
                        "ex1": (event["x"], event["y"], -1),
                        "ex2": (0, -1, -1),
                    },
                ))
            elif action == "party_xp":
                converted.append((
                    "xp",
                    {
                        "ex1": (event["value"], 0, -1),
                        "ex2": (0, 0, 1),
                    },
                ))
            elif action == "party_wipe":
                converted.append((
                    "death",
                    {
                        "ex1": (1, 1, 1),
                        "ex2": (0, 0, 1),
                    },
                ))
            elif action == "clear_monsters":
                converted.append((
                    "nuke-monsts",
                    {"ex1": (0, -1, -1)},
                ))
            elif action == "end_scenario":
                converted.append(("end-scen", {}))
            elif action == "branch":
                converted.append((
                    "branch",
                    {
                        "condition": event["condition"],
                        "then": convert_actions(event.get("then", [])),
                        "else": convert_actions(event.get("else", [])),
                    },
                ))
        return converted

    for sid in sorted(used):
        msg_ids, button_ids = dialogs.get(sid, ([], []))
        has_dialog = bool(msg_ids)
        event_writes = outdoor_writes.get(str(sid), [])
        actions = convert_actions(outdoor_actions.get(str(sid), []))
        repeatable = sid in repeatable_sids
        if not actions and not event_writes:
            if not has_dialog:
                emit(sid, "nop")
                continue
            end_id = next_id
            next_id += 1
            nodes.append(choice_dialog_xml(sid, msg_ids, button_ids, jump=end_id))
            node_count += 1
            emit(end_id, "nop")
            continue

        event_sdf = (-1, -1) if repeatable else _allocate_encounter_sdf()
        guard_id = None
        if has_dialog:
            if not repeatable:
                guard_id = next_id
                next_id += 1
        elif not repeatable:
            guard_id = sid

        marker_id = None
        if not repeatable:
            marker_id = next_id
            next_id += 1
        end_id = next_id
        next_id += 1

        def allocate_action_sequence(action_list, first_node_id=None):
            nonlocal next_id
            planned = []
            for action_index, (opcode, fields) in enumerate(action_list):
                if action_index == 0 and first_node_id is not None:
                    node_id = first_node_id
                else:
                    node_id = next_id
                    next_id += 1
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

        first_fixed = sid if repeatable and not has_dialog and actions else None
        action_plan = allocate_action_sequence(actions, first_fixed)
        write_start = next_id if event_writes else None
        if event_writes:
            next_id += len(event_writes)
        chain_end = end_id if repeatable else marker_id
        first_target = (
            action_plan[0][2]
            if action_plan
            else write_start if event_writes else chain_end
        )
        if repeatable and not has_dialog and not action_plan and event_writes:
            emit(sid, "nop", jump=write_start)
        if has_dialog:
            dialog_target = guard_id if guard_id is not None else first_target
            nodes.append(
                choice_dialog_xml(sid, msg_ids, button_ids, jump=dialog_target)
            )
            node_count += 1
        if not repeatable:
            emit(
                guard_id,
                "if-sdf-eq",
                jump=first_target,
                sdf=event_sdf,
                ex1=(250, end_id, -1),
            )

        def emit_action_sequence(planned, continuation):
            nonlocal next_id
            for i, (opcode, fields, node_id, then_plan, else_plan) in enumerate(planned):
                jump = planned[i + 1][2] if i + 1 < len(planned) else continuation
                if opcode != "branch":
                    part = convert_common.serialize_special_node(
                        opcode,
                        node_id,
                        sdf=fields.get("sdf", event_sdf),
                        msg=fields.get("msg", (-1, -1, -1)),
                        ex1=fields.get("ex1", (-1, -1, -1)),
                        ex2=fields.get("ex2", (-1, -1, -1)),
                        jump=jump,
                        pic=fields.get("pic", (0, 4)),
                    )
                    nodes.append(common_node_xml(part))
                    continue
                first_branch_guard = True

                def alloc_branch_guard():
                    nonlocal first_branch_guard, next_id
                    if first_branch_guard:
                        first_branch_guard = False
                        return node_id
                    branch_guard_id = next_id
                    next_id += 1
                    return branch_guard_id

                then_target = then_plan[0][2] if then_plan else jump
                else_target = else_plan[0][2] if else_plan else jump
                parts = common_nodes_xml(
                    convert_common.lower_condition(
                        fields["condition"],
                        then_target,
                        else_target,
                        alloc_branch_guard,
                        strings=strings,
                    )
                )
                nodes.extend(parts)
                emit_action_sequence(then_plan, jump)
                emit_action_sequence(else_plan, jump)

        emit_action_sequence(action_plan, write_start if event_writes else chain_end)
        if event_writes:
            parts = convert_common.emit_writes(event_writes, write_start)
            nodes.extend(common_nodes_xml(parts, last_jump=chain_end))
        if not repeatable:
            emit(marker_id, "once", sdf=event_sdf, jump=end_id)
        emit(end_id, "nop")
    if not nodes:
        emit(0, "nop")
    insert_specials(path, nodes)
    return len(nodes)


def write_town_special_xml(
    path: Path,
    town,
    event_nodes: dict[int, dict],
    dialogs: dict[int, tuple[list[int], list[int]]],
    strings: list[str],
    dialogue_special_ids: set[int] | None = None,
    onkill_special_ids: set[int] | None = None,
) -> int:
    used = used_special_ids(town, town.dim)
    dialogue_special_ids = dialogue_special_ids or set()
    onkill_special_ids = onkill_special_ids or set()
    extra_ids = dialogue_special_ids | onkill_special_ids
    next_id = max(used | extra_ids | {0}) + 1
    nodes: list[str] = []
    node_count = 0

    def emit(
        node_id: int,
        opcode: str,
        msg: tuple[int, int, int] = (-1, -1, -1),
        jump: int = -1,
        sdf: tuple[int, int] = (-1, -1),
        ex1: tuple[int, int, int] = (-1, -1, -1),
        ex2: tuple[int, int, int] = (-1, -1, -1),
    ) -> None:
        nonlocal node_count
        nodes.append(
            special_node_xml(
                node_id, opcode, msg=msg, jump=jump, sdf=sdf, ex1=ex1, ex2=ex2
            )
        )
        node_count += 1

    def extend(parts: list[str]) -> None:
        nonlocal node_count
        nodes.extend(parts)
        node_count += len(parts)

    for sid in sorted(used | extra_ids):
        event = event_nodes.get(sid)
        if event is None:
            msg_ids, button_ids = dialogs.get(sid, ([], []))
            if not msg_ids:
                emit(sid, "nop")
                continue
            end_id = next_id
            next_id += 1
            nodes.append(
                choice_dialog_xml(sid, msg_ids, button_ids, jump=end_id)
            )
            node_count += 1
            emit(end_id, "nop")
            continue

        actions = event["actions"]
        event_sdf = event["event_sdf"]
        event_condition = event["event_condition"]
        event_writes = event["event_writes"]
        repeatable = event.get("repeatable", False)
        end_id = next_id
        next_id += 1
        marker_id = next_id
        next_id += 1
        if event_condition is None:
            one_shot_guard_id = sid
        else:
            one_shot_guard_id = next_id
            next_id += 1

        def allocate_action_sequence(action_list, first_node_id=None):
            nonlocal next_id
            planned = []
            for action_index, (opcode, fields) in enumerate(action_list):
                if action_index == 0 and first_node_id is not None:
                    node_id = first_node_id
                else:
                    node_id = next_id
                    next_id += 1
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

        action_plan = allocate_action_sequence(
            actions,
            sid if repeatable and event_condition is None else None,
        )
        write_start = next_id if event_writes else None
        if event_writes:
            next_id += len(event_writes)
        chain_end = end_id if repeatable else marker_id
        first_target = (
            action_plan[0][2]
            if action_plan
            else write_start if event_writes else chain_end
        )

        if repeatable and event_condition is None and not action_plan:
            emit(
                sid,
                "nop",
                jump=write_start if event_writes else chain_end,
            )

        if event_condition is not None:
            first_guard = True

            def alloc_guard() -> int:
                nonlocal first_guard, next_id
                if first_guard:
                    first_guard = False
                    return sid
                node_id = next_id
                next_id += 1
                return node_id

            extend(
                common_nodes_xml(
                    convert_common.lower_condition(
                        event_condition,
                        first_target if repeatable else one_shot_guard_id,
                        end_id,
                        alloc_guard,
                        strings=strings,
                        town=town.index,
                    )
                )
            )

        # IF_SDF_EQ sends an already completed one-shot chain to the end.
        # Repeatable events enter the action/write chain directly.
        if not repeatable:
            emit(
                one_shot_guard_id,
                "if-sdf-eq",
                jump=first_target,
                sdf=event_sdf,
                ex1=(250, end_id, -1),
            )

        def emit_action_sequence(planned, continuation):
            nonlocal next_id
            for i, (opcode, fields, node_id, then_plan, else_plan) in enumerate(planned):
                jump = (
                    planned[i + 1][2]
                    if i + 1 < len(planned)
                    else continuation
                )
                if opcode != "branch":
                    part = convert_common.serialize_special_node(
                        opcode,
                        node_id,
                        sdf=fields.get("sdf", event_sdf),
                        msg=fields.get("msg", (-1, -1, -1)),
                        ex1=fields.get("ex1", (-1, -1, -1)),
                        ex2=fields.get("ex2", (-1, -1, -1)),
                        jump=jump,
                        pic=fields.get("pic", (0, 4)),
                    )
                    extend([common_node_xml(part)])
                    continue

                # Both paths continue at the following action or writes.
                first_branch_guard = True

                def alloc_branch_guard() -> int:
                    nonlocal first_branch_guard, next_id
                    if first_branch_guard:
                        first_branch_guard = False
                        return node_id
                    branch_guard_id = next_id
                    next_id += 1
                    return branch_guard_id

                then_target = then_plan[0][2] if then_plan else jump
                else_target = else_plan[0][2] if else_plan else jump
                extend(
                    common_nodes_xml(
                        convert_common.lower_condition(
                            fields["condition"],
                            then_target,
                            else_target,
                            alloc_branch_guard,
                            strings=strings,
                            town=town.index,
                        )
                    )
                )
                emit_action_sequence(then_plan, jump)
                emit_action_sequence(else_plan, jump)

        emit_action_sequence(
            action_plan, write_start if event_writes else chain_end
        )
        if event_writes:
            write_parts = convert_common.emit_writes(event_writes, write_start)
            # Continue through the shared marker or directly to the end.
            extend(common_nodes_xml(write_parts, last_jump=chain_end))

        # A show-only one-shot chain has no once-* action to set its marker.
        # The marker node also completes chains containing writes.
        if not repeatable:
            emit(marker_id, "once", sdf=event_sdf, jump=end_id)
        emit(end_id, "nop")

    if not nodes:
        emit(0, "nop")
    insert_specials(path, nodes)
    return node_count


def _dialogue_sdf_cell(raw_row: int, raw_col: int) -> tuple[int, int]:
    if raw_row < 0 or not 0 <= raw_col < DIALOGUE_SDF_RAW_COLUMNS:
        raise ValueError(f"invalid dialogue SDF coordinate ({raw_row}, {raw_col})")
    cell = raw_row * DIALOGUE_SDF_RAW_COLUMNS + raw_col
    row = DIALOGUE_SDF_ROW + cell // DIALOGUE_SDF_COLUMNS
    if row >= DIALOGUE_SDF_END_ROW:
        raise ValueError(
            f"dialogue SDF cell is outside rows {DIALOGUE_SDF_ROW}.."
            f"{DIALOGUE_SDF_END_ROW - 1}"
        )
    return row, cell % DIALOGUE_SDF_COLUMNS


def _state_word_cell(address: str) -> tuple[int, int]:
    entry = STATE_WORD_MAP[f"0010b8:{address}"]
    return entry["row"], entry["col"]


def _state_word_eq(address: str, value: int, negate: bool = False) -> dict:
    row, col = _state_word_cell(address)
    fields = {"row": row, "col": col, "value": value}
    if negate:
        fields["not"] = True
    return {"sdf_eq": fields}


def _state_word_cmp(address: str, op: str, value: int) -> dict:
    row, col = _state_word_cell(address)
    return {
        "sdf_cmp": {"row": row, "col": col, "op": op, "value": value}
    }


def _state_word_set(address: str, value: int) -> dict:
    row, col = _state_word_cell(address)
    return {"action": "set_sdf", "row": row, "col": col, "value": value}


def _state_word_inc(address: str, delta: int) -> dict:
    row, col = _state_word_cell(address)
    return {"action": "inc_sdf", "row": row, "col": col, "delta": delta}


def _byte_state_cell(segment: str, address: str) -> tuple[int, int]:
    entry = STATE_WORD_MAP[f"0010{segment}:{address}"]
    return entry["row"], entry["col"]


def _byte_state_eq(segment: str, address: str, value: int) -> dict:
    row, col = _byte_state_cell(segment, address)
    return {"sdf_eq": {"row": row, "col": col, "value": value}}


def _byte_state_set(segment: str, address: str, value: int) -> dict:
    row, col = _byte_state_cell(segment, address)
    return {"action": "set_sdf", "row": row, "col": col, "value": value}


def _occupied_sdf_cells() -> set[tuple[int, int]]:
    cells: set[tuple[int, int]] = set()

    def visit(value) -> None:
        if isinstance(value, dict):
            if isinstance(value.get("row"), int) and isinstance(value.get("col"), int):
                cells.add((value["row"], value["col"]))
            for item in value.values():
                visit(item)
        elif isinstance(value, list):
            for item in value:
                visit(item)

    for table in (
        STATE_WORD_MAP,
        TOWN_EVENT_CONDITIONS,
        TOWN_EVENT_WRITES,
        OUTDOOR_EVENT_WRITES,
        TOWN_EVENT_DATA.get("state_byte_map", {}),
    ):
        visit(table)
    return cells


def _ensure_dialogue_state_words() -> None:
    occupied = _occupied_sdf_cells()
    for address in DIALOGUE_STATE_WORDS:
        key = f"0010b8:{address}"
        if key in STATE_WORD_MAP:
            continue
        cell = next(
            (
                (row, col)
                for row in range(182, 200)
                for col in range(50)
                if (row, col) not in occupied
            ),
            None,
        )
        if cell is None:
            raise ValueError("no free SDF cells for dialogue state words")
        STATE_WORD_MAP[key] = {
            "row": cell[0], "col": cell[1], "width": 2,
            "writer": "dialogue", "note": "dialogue custom command state",
        }
        occupied.add(cell)
    for segment, address in DIALOGUE_BYTE_WORDS:
        key = f"0010{segment}:{address}"
        if key in STATE_WORD_MAP:
            continue
        cell = next(
            (
                (row, col)
                for row in range(182, 200)
                for col in range(50)
                if (row, col) not in occupied
            ),
            None,
        )
        if cell is None:
            raise ValueError("no free SDF cells for dialogue byte states")
        STATE_WORD_MAP[key] = {
            "row": cell[0], "col": cell[1], "width": 1,
            "writer": "dialogue", "note": "dialogue custom command byte",
        }
        occupied.add(cell)


def _dialogue_custom_actions(command: int, town=None) -> list[dict]:
    if command == 0x6b:
        if town is None:
            return [{"action": "make_hostile"}]
        # 1050:0d72 turns every live monster hostile except type 113 (Erika).
        return [
            {
                "action": "town_attitude",
                "lo": index,
                "hi": index,
                "attitude": 1,
            }
            for index, creature in enumerate(town.creatures)
            if creature.number > 0 and creature.number != 113
        ]
    if command == 0x67:
        return [{
            "action": "branch",
            "condition": {
                "and": [
                    _state_word_eq("1b26", 0, negate=True),
                    _state_word_eq("1b36", 0, negate=True),
                    _state_word_eq("1b38", 0, negate=True),
                ]
            },
            "then": [
                _state_word_set("1b26", 0),
                _state_word_set("1b36", 0),
                _state_word_set("1b38", 0),
            ],
            "else": [],
        }]
    if command == 0x68:
        return [{
            "action": "branch",
            "condition": {
                "and": [
                    _state_word_cmp("1c8e", "<", 1),
                    {"gold": {"op": ">=", "value": 100}},
                ]
            },
            "then": [
                {"action": "gold", "value": -100},
                _state_word_set("1c8e", 1),
                _state_word_set("1b34", 1),
            ],
            "else": [],
        }]
    if command == 0x6a:
        return [{
            "action": "branch",
            "condition": {
                "or": [
                    _state_word_eq("1b44", 0, negate=True),
                    _state_word_eq("1d42", 0, negate=True),
                ]
            },
            "then": [
                _state_word_set("1b44", 0),
                _state_word_set("1d42", 1),
            ],
            "else": [],
        }]
    if command == 0x6e:
        return [{
            "action": "branch",
            "condition": _state_word_cmp("1f26", ">", 0),
            "then": [_state_word_set("1f2e", 1)],
            "else": [],
        }]
    if command == 0x6f:
        return [{
            "action": "branch",
            "condition": _state_word_cmp("1f26", ">", 0),
            "then": [_state_word_set("256a", 1)],
            "else": [],
        }]
    if command == 0x70:
        return [{
            "action": "branch",
            "condition": _state_word_eq("1f66", 0),
            "then": [_state_word_set("1f66", 1)],
            "else": [],
        }]
    if command == 0x73:
        return [{
            "action": "branch",
            "condition": _byte_state_eq("d8", "9a28", 0x6C),
            "then": [],
            "else": [
                _byte_state_set("d8", "9a28", 0x6C),
                _byte_state_set("d8", "9a27", 0x6C),
            ],
        }]
    if command == 0x74:
        return [{
            "action": "branch",
            "condition": _state_word_cmp("1e48", "<", 1),
            "then": [{
                "action": "branch",
                "condition": _state_word_cmp("1f9a", "<", 1),
                "then": [_state_word_set("1f9a", 1)],
                "else": [],
            }],
            "else": [
                _state_word_set("1f9c", 0x14),
                _byte_state_set("d8", "9901", 0x20),
            ],
        }]
    if command == 0x75:
        return [{
            "action": "branch",
            "condition": _state_word_cmp("1fb0", ">", 0),
            "then": [_state_word_set("1fae", 1)],
            "else": [],
        }]
    if command == 0x77:
        return [{
            "action": "branch",
            "condition": _state_word_cmp("20fc", "<", 1),
            "then": [{
                "action": "branch",
                "condition": _state_word_eq("2100", 0),
                "then": [_state_word_set("2100", 1)],
                "else": [{
                    "action": "branch",
                    "condition": {
                        "and": [
                            _state_word_cmp("1b3c", ">", 0),
                            _state_word_cmp("1b48", ">", 0),
                        ]
                    },
                    "then": [
                        _state_word_set("1b3c", 0),
                        _state_word_set("1b48", 0),
                        _state_word_set("20fc", 0x14),
                    ],
                    "else": [],
                }],
            }],
            "else": [],
        }]
    if command == 0x76:
        words = ("1b2c", "1b2e", "1b30", "1b32", "1b34")
        positive = [_state_word_cmp(word, ">", 0) for word in words]
        at_least_four = {
            "or": [
                {"and": [positive[j] for j in range(5) if j != skip]}
                for skip in range(5)
            ]
        }
        return [{
            "action": "branch",
            "condition": _state_word_eq("208c", 0),
            "then": [_state_word_inc("208c", 1)],
            "else": [{
                "action": "branch",
                "condition": _state_word_eq("208c", 1),
                "then": [{
                    "action": "branch",
                    "condition": at_least_four,
                    "then": [_state_word_inc("208c", 1)],
                    "else": [],
                }],
                "else": [],
            }],
        }]
    if command == 0x78:
        return [_byte_state_set("d8", "99c4", 0x16)]
    return []


def _dialogue_food_actions(cost: int, amount: int) -> list[dict]:
    if cost <= 0 or amount <= 0:
        return []
    return [{
        "action": "branch",
        "condition": {"gold": {"op": ">=", "value": cost}},
        "then": [
            {"action": "gold", "value": -cost},
            {"action": "food", "value": amount},
        ],
        "else": [],
    }]


def _dialogue_reward_actions(command: int) -> list[dict]:
    if command == 0x64:
        return [{
            "action": "branch",
            "condition": _state_word_eq("1b62", 1, negate=True),
            "then": [
                {"action": "gold", "value": 100},
                {"action": "food", "value": 60},
                _state_word_set("1b62", 1),
            ],
            "else": [],
        }]
    if command == 0x65:
        return [{
            "action": "branch",
            "condition": _state_word_eq("1bc6", 2),
            "then": [
                {"action": "gold", "value": 700},
                _state_word_set("1bc6", 3),
            ],
            "else": [],
        }]
    if command == 0x66:
        return [{
            "action": "branch",
            "condition": {
                "and": [
                    _state_word_cmp("1c02", "<", 1),
                    _state_word_cmp("1b28", ">", 0),
                ]
            },
            "then": [
                {"action": "gold", "value": 2000},
                _state_word_set("1b28", 0),
                _state_word_set("1b2a", 1),
                _state_word_set("1c02", 1),
            ],
            "else": [],
        }]
    if command == 0x69:
        return [{
            "action": "branch",
            "condition": _state_word_eq("1b42", 0, negate=True),
            "then": [
                _state_word_set("1b42", 0),
                {"action": "gold", "value": 500},
            ],
            "else": [],
        }]
    if command == 0x6c:
        return [{
            "action": "branch",
            "condition": _state_word_eq("2562", 2),
            "then": [
                _state_word_set("1b46", 0),
                _state_word_inc("2562", 1),
                {"action": "gold", "value": 2500},
            ],
            "else": [{
                "action": "branch",
                "condition": _state_word_eq("2562", 8),
                "then": [
                    {"action": "gold", "value": 500},
                    _state_word_set("2562", 5),
                ],
                "else": [],
            }],
        }]
    raise ValueError(f"unknown dialogue reward command: {command:#x}")


def build_dialogue_reward_events(
    data: Exile1Data,
) -> tuple[
    dict[int, dict[str, list[dict]]], dict[tuple[int, int], int]
]:
    """Allocate a repeatable town special for each custom command record."""
    _ensure_dialogue_state_words()
    dialogues = {dialogue.index: dialogue for dialogue in data.town_dialogue}
    events_by_town: dict[int, dict[str, list[dict]]] = {}
    special_ids: dict[tuple[int, int], int] = {}
    for town in data.towns:
        next_id = max(used_special_ids(town, town.dim) | {0}) + 1
        for record in dialogues[town.index].records:
            command = record.a
            if command not in DIALOGUE_CUSTOM_COMMANDS and command != 11:
                continue
            if command == 0x6d:
                continue
            if town.index == 52 and command in (0x71, 0x72):
                special_ids[(town.index, id(record))] = 14
                continue
            sid = next_id
            next_id += 1
            special_ids[(town.index, id(record))] = sid
            if command == 11:
                actions = _dialogue_food_actions(record.b, record.c)
            elif command in {0x64, 0x65, 0x66, 0x69, 0x6c}:
                actions = _dialogue_reward_actions(command)
            else:
                actions = _dialogue_custom_actions(command, town)
            events_by_town.setdefault(town.index, {})[str(sid)] = actions
    return events_by_town, special_ids


def _make_talk_node(
    record,
    special_id: int | None = None,
    shops: convert_common.ShopRegistry | None = None,
    item_names: list[str] | None = None,
    item_id_by_name: dict[str, int] | None = None,
    shop_item_names: dict[str, list[str]] | None = None,
    string_resources: dict[int, str] | None = None,
) -> dict:
    if record.a == 0x6D:
        row, col = _state_word_cell("1f26")
        strings = string_resources or {}
        return {
            "keyword": record.keyword[:4].ljust(4, "x"),
            "type": "if-sdf",
            "params": [row, col, 0],
            "text1": decode_special_text(strings.get(533, "")),
            "text2": decode_special_text(strings.get(534, "")),
        }
    node = {
        "keyword": record.keyword[:4].ljust(4, "x"),
        "type": MAPPED_TALK_ACTION_TYPES.get(record.a, "reg"),
        "params": [],
        "text1": decode_special_text(record.text1),
        "text2": decode_special_text(record.text2),
    }
    if special_id is not None:
        node["type"] = "call-local"
        node["params"] = [special_id]
    if record.a in (3, 4, 10):
        node["text1"], node["text2"] = node["text2"], node["text1"]
    if record.a == 2:
        row, col = _dialogue_sdf_cell(record.b, record.c)
        node["params"] = [row, col, 1]
    elif record.a in (3, 4):
        cost = 15 if record.a == 3 else 5
        node["params"] = [cost, 1, record.b, record.c]
    elif record.a == 10:
        node["params"] = [record.b]
    elif record.a == 19:
        node["params"] = [10]
    elif record.a in (21, 22, 24):
        cost, boat_count = {
            21: (350, 5),
            22: (250, 3),
            24: (300, 1),
        }[record.a]
        node["params"] = [cost, 0, boat_count]
    elif special_id is None and record.a in (5, 7, 12, 17) and shops is not None:
        category = {5: "armor", 7: "weapon", 12: "items", 17: "magic"}[record.a]
        first, last = record.b, record.c
        if record.a == 17:
            first, last = 0, 1
        elif first > last:
            first, last = last, first
        source_names = (shop_item_names or {}).get(category, [])
        item_ids = []
        for index in range(max(0, first), min(len(source_names), last + 1)):
            item_id = (item_id_by_name or {}).get(source_names[index])
            if item_id is not None:
                item_ids.append(item_id)
        name = decode_special_text(record.text1).strip() or "Shop"
        shop_index = shops.item_shop(name, item_ids)
        node["type"] = "shop"
        node["params"] = [0, shop_index]
        node["text1"] = decode_special_text(record.text1)
        node["text2"] = ""
    elif special_id is None and record.a in (14, 15) and shops is not None:
        first, last = record.b, record.c
        if first > last:
            first, last = last, first
        spell_ids = list(range(max(0, first), min(62, last + 1)))
        shop_index = shops.spell_shop(
            decode_special_text(record.text1).strip() or "Spells",
            "mage" if record.a == 14 else "priest",
            spell_ids,
        )
        node["type"] = "shop"
        node["params"] = [0, shop_index]
        node["text1"] = decode_special_text(record.text1)
        node["text2"] = ""
    elif special_id is None and record.a == 16 and shops is not None:
        first, last = record.b, record.c
        if first > last:
            first, last = last, first
        recipe_ids = list(range(max(0, first), min(21, last + 1)))
        shop_index = shops.recipe_shop(
            decode_special_text(record.text1).strip() or "Alchemy",
            recipe_ids,
        )
        node["type"] = "shop"
        node["params"] = [0, shop_index]
        node["text1"] = decode_special_text(record.text1)
        node["text2"] = ""
    elif special_id is None and record.a == 20 and shops is not None:
        shop_index = shops.heal_shop(
            decode_special_text(record.text1).strip() or "Healing"
        )
        node["type"] = "shop"
        node["params"] = [0, shop_index]
    return node


def _make_talk_personality(
    dialogue,
    records: list,
    name: str,
    dialogue_special_ids: dict[tuple[int, int], int] | None = None,
    shops: convert_common.ShopRegistry | None = None,
    item_names: list[str] | None = None,
    item_id_by_name: dict[str, int] | None = None,
    shop_item_names: dict[str, list[str]] | None = None,
    string_resources: dict[int, str] | None = None,
) -> dict:
    dialogue_special_ids = dialogue_special_ids or {}
    standard = next(
        (record for record in records if record.keyword == "stnd"), None
    )
    return {
        "title": name,
        "look": decode_special_text(standard.text1) if standard else "",
        "name": decode_special_text(standard.text2) if standard else "",
        "job": decode_special_text(standard.text3) if standard else "",
        "unknown": decode_special_text(dialogue.fallback),
        "nodes": [
            _make_talk_node(
                record,
                dialogue_special_ids.get((dialogue.index, id(record))),
                shops,
                item_names,
                item_id_by_name,
                shop_item_names,
                string_resources,
            )
            for record in records
            if record.keyword and record.keyword != "stnd"
        ],
    }


def build_talk_personalities(
    data: Exile1Data,
    dialogue_special_ids: dict[tuple[int, int], int] | None = None,
    shops: convert_common.ShopRegistry | None = None,
    item_names: list[str] | None = None,
    item_id_by_name: dict[str, int] | None = None,
) -> tuple[
    dict[int, dict[int, dict]],
    dict[int, dict[int, int]],
    dict[int, list[dict]],
    int,
]:
    """Allocate global pids and group talk data by BoE storage town."""
    dialogue_special_ids = dialogue_special_ids or {}
    dialogues = {dialogue.index: dialogue for dialogue in data.town_dialogue}
    records_by_pair: dict[tuple[int, int], list] = {}
    wildcard_records: dict[int, list] = {}
    pairs_by_town: dict[int, list[int]] = {}
    for dialogue in data.town_dialogue:
        for record in dialogue.records:
            if record.p == ex1.TOWN_DIALOGUE_WILDCARD_SLOT:
                wildcard_records.setdefault(dialogue.index, []).append(record)
            elif 0 <= record.p < 24:
                pair = (dialogue.index, record.p)
                if pair not in records_by_pair:
                    pairs_by_town.setdefault(dialogue.index, []).append(record.p)
                records_by_pair.setdefault(pair, []).append(record)

    next_pid = 0

    def allocate_pid() -> int:
        nonlocal next_pid
        if next_pid >= NUM_TOWNS * 10:
            raise ValueError("Not enough BoE personality slots")
        pid = next_pid
        next_pid += 1
        return pid

    pid_by_pair: dict[tuple[int, int], int] = {}
    fallback_pid: dict[int, int] = {}
    for town in range(NUM_TOWNS):
        for p in sorted(pairs_by_town.get(town, [])):
            pid_by_pair[(town, p)] = allocate_pid()
        # Every town gets a fallback so every converted creature has a valid
        # personality, including towns without any dialogue records.
        fallback_pid[town] = allocate_pid()

    personalities_by_town: dict[int, dict[int, dict]] = {}
    for (town, p), pid in pid_by_pair.items():
        dialogue = dialogues[town]
        name = clean_name(dialogue.name, f"Town {town}")
        person = _make_talk_personality(
            dialogue,
            records_by_pair[(town, p)],
            name,
            dialogue_special_ids,
            shops,
            item_names,
            item_id_by_name,
            data.shop_item_names,
            data.string_resources,
        )
        personalities_by_town.setdefault(pid // 10, {})[pid] = person

    wildcard_nodes_by_town: dict[int, list[dict]] = {}
    for town in range(NUM_TOWNS):
        dialogue = dialogues[town]
        name = clean_name(dialogue.name, f"Town {town}")
        records = wildcard_records.get(town, [])
        pid = fallback_pid[town]
        person = _make_talk_personality(
            dialogue, records, name, dialogue_special_ids, shops, item_names,
            item_id_by_name, data.shop_item_names, data.string_resources
        )
        # Wildcard nodes are written separately with for=-2.  The fallback
        # personality itself has no specific node list.
        person["nodes"] = []
        personalities_by_town.setdefault(pid // 10, {})[pid] = person

        storage_towns = {pid // 10}
        storage_towns.update(
            pid_by_pair[(town, p)] // 10
            for p in pairs_by_town.get(town, [])
        )
        nodes = [
            _make_talk_node(
                record,
                dialogue_special_ids.get((dialogue.index, id(record))),
                shops,
                item_names,
                item_id_by_name,
                data.shop_item_names,
                data.string_resources,
            )
            for record in records
            if record.keyword and record.keyword != "stnd"
        ]
        for storage_town in sorted(storage_towns):
            if nodes:
                wildcard_nodes_by_town.setdefault(storage_town, []).extend(nodes)

    creature_pids: dict[int, dict[int, int]] = {}
    for town in range(NUM_TOWNS):
        creature_pids[town] = {
            slot: fallback_pid[town] for slot in range(24)
        }
        for p in pairs_by_town.get(town, []):
            creature_pids[town][p] = pid_by_pair[(town, p)]

    deferred = sum(
        record.a != 0
        and record.a not in MAPPED_TALK_ACTION_TYPES
        and record.a not in DIALOGUE_CUSTOM_COMMANDS
        and record.a not in (5, 7, 11, 12, 14, 15, 16, 17, 20)
        for dialogue in data.town_dialogue
        for record in dialogue.records
    )
    return personalities_by_town, creature_pids, wildcard_nodes_by_town, deferred


def write_talk_xml(
    out_dir: Path,
    town_index: int,
    personalities: dict[int, dict] | None = None,
    wildcard_nodes: list[dict] | None = None,
) -> tuple[int, int, dict[str, int]]:
    text = xml_header("dialogue", "2.0.0")
    personality_count = 0
    node_count = 0
    type_counts: dict[str, int] = {}

    def emit_node(for_value: int, node: dict) -> None:
        nonlocal text, node_count
        keyword = node["keyword"][:4].ljust(4, "x")
        type_name = node.get("type", "reg")
        text += f'  <node for="{for_value}">\n'
        text += f"    <keyword>{esc(keyword)}</keyword>\n"
        text += f"    <type>{type_name}</type>\n"
        for value in node.get("params", []):
            text += f"    <param>{value}</param>\n"
        text += f"    <text>{esc(node['text1'])}</text>\n"
        text += f"    <text>{esc(node['text2'])}</text>\n"
        text += "  </node>\n"
        node_count += 1
        type_counts[type_name] = type_counts.get(type_name, 0) + 1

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
            emit_node(pid % 10, node)
    for node in wildcard_nodes or []:
        emit_node(-2, node)
    text += "</dialogue>\n"
    (out_dir / f"talk{town_index}.xml").write_text(text, encoding="utf-8")
    return personality_count, node_count, type_counts


ITEM_NAME_ALIASES = {
    "Toadstools": "Holly",
    "Crypt shrooms": "Wormgrass",
    "Weak curing p.": "Weak Curing Potion",
    "Med. curing p.": "Med. Curing Potion",
    "Str. curing p.": "Str. Curing Potion",
    "Weak healing p.": "Weak Healing Potion",
    "Med. healing p.": "Med. Healing Potion",
    "Weak strength p.": "Weak Strength Potion",
    "Medium str. p.": "Med. Strength Potion",
    "Weak energy p.": "Weak Energy Potion",
    "Medium energy p.": "Med. Energy Potion",
    "Wand: Flame": "Wand of Flame",
    "Wand: Fireball": "Wand of Fireballs",
    "Knowledge Brew": "Brew of Knowledge",
    "Resurrection balm": "Resurrection Balm",
    "Graymold salve": "Graymold Salve",
    "Glowstone": "Torches",
    "Bottle of Wine": "Bottle",
    "Blessed circlet": "Iron Helm",
    "Blessing blade": "Short Sword",
    "Cryos armor": "Bronze Chain Mail",
    "Runed halberd": "Bronze Halberd",
    "Helm of Spite": "Steel Helm",
    "Gauntlets of Skill": "Steel Gauntlets",
    "Cloak of prot.": "Leather Armor",
    "Protection brew": "Weak Curing Potion",
    "Stone dagger": "Stone Knife",
    "Bronze dagger": "Bronze Knife",
    "Iron dagger": "Iron Knife",
    "Steel dagger": "Steel Knife",
    "Steel saber": "Steel Short Sword",
    "Bronze plate mail": "Bronze Chain Mail",
    "Blessed t. knives": "Throwing Knives",
    "Circlet of giants": "Iron Helm",
    "Crude sapphires": "Sapphire",
    "Gem Eyes": "Ruby",
    "Healing periapt": "Amber Periapt",
    "Mace of Augvah": "Iron Mace",
    "Uncut rubies": "Ruby",
    "Wand of Ravaging": "Wand of Flame",
}


def _potion_strength(level: int) -> int:
    if level <= 0:
        return 2
    if level == 1:
        return 5
    return 8


def _exile_item_ability(stats: dict) -> dict | None:
    code = stats.get("ability_code", 0)
    level = stats.get("level", 0)
    use_code = stats.get("use_code", 0)
    spell_strength = 15 if use_code == 2 else 11 if use_code == 3 else 15
    if code == 0:
        return None
    mappings = {
        1: ("prot-status", max(1, level), 2, "help-one"),
        2: ("prot-dmg", max(4, level), 5, "help-one"),
        3: ("use-hp", _potion_strength(level), 0, "help-one"),
        4: ("use-status", _potion_strength(level), 2, "help-one"),
        5: ("use-spell", spell_strength, 11, "help-one"),
        6: ("use-spell", spell_strength, 22, "help-one"),
        7: ("prot-dmg", max(1, level), 0, "help-one"),
        8: ("use-poison", max(1, level), 0, "help-one"),
        9: ("save-life", 0, 0, "help-one"),
        10: ("use-spell", spell_strength, 33, "help-one"),
        11: ("lockpick", level + 3, 0, "help-one"),
        12: ("use-light", level + 3, 0, "help-all"),
        13: ("balm", 0, 0, "help-one"),
        14: None,
        15: ("prot-dmg", max(4, level), 5, "help-one"),
        16: ("prot-dmg", max(4, level), 1, "help-one"),
        17: ("sapphire", 0, 0, "help-one"),
        18: ("use-status", _potion_strength(level), 1, "help-one"),
        19: ("use-spell", spell_strength, 30, "help-one"),
        20: ("use-sp", _potion_strength(level), 0, "help-one"),
        21: ("use-spell", spell_strength, 38, "help-one"),
        22: ("use-spell", spell_strength, 40, "help-one"),
        23: ("use-spell", spell_strength, 48, "help-one"),
        24: ("use-hp", 10, 0, "help-one"),
        25: ("prot-petrify", 0, 0, "help-one"),
        26: ("speed", max(1, level), 0, "help-one"),
        27: ("use-status", 4, 4, "help-one"),
        31: ("use-skillpt", 2, 0, "help-one"),
        32: ("weap-status", 3, 2, "help-one"),
        33: ("weap-dmg", max(1, level), 1, "help-one"),
        34: ("weap-slay", max(1, level), 3, "help-one"),
        35: ("weap-slay", max(1, level), 2, "help-one"),
        36: ("prot-dmg", max(4, level), 5, "help-one"),
        37: ("use-spell", spell_strength, 54, "help-one"),
        38: ("use-spell", spell_strength, 31, "help-one"),
        39: ("use-spell", spell_strength, 12, "help-one"),
        41: ("use-spell", spell_strength, 162, "help-one"),
        42: ("status", 3, 3, "help-one"),
        44: ("use-spell", spell_strength, 132, "help-one"),
        45: ("use-spell", 1, 155, "help-one"),
        46: ("regen", 0, 0, "help-one"),
        47: ("status", 3, 1, "help-one"),
        48: ("prot-dmg", max(4, level), 6, "help-one"),
        49: ("poison-aug", 3, 0, "help-one"),
        50: ("weap-slay", max(1, level), 3, "help-one"),
        51: ("weap-slay", max(1, level), 5, "help-one"),
        52: ("holly", 0, 0, "help-one"),
        53: ("comfrey", 0, 0, "help-one"),
        54: ("nettle", 0, 0, "help-one"),
        55: ("wormgrass", 0, 0, "help-one"),
        56: ("asptongue", 0, 0, "help-one"),
        57: ("ember", 0, 0, "help-one"),
        58: ("graymold", 0, 0, "help-one"),
        59: ("use-status", 3, 7, "help-all"),
        60: ("use-hp", 2, 0, "help-one"),
        61: ("lockpick", 3, 0, "help-one"),
        63: ("use-xp", 8, 0, "harm-one"),
    }
    entry = mappings.get(code)
    if entry is None:
        return None
    kind, strength, data, use_flag = entry
    return {
        "type": kind,
        "strength": strength,
        "data": data,
        "use_flag": use_flag,
    }


def item_overrides(stats: dict[str, dict]) -> dict[str, dict]:
    overrides = {}
    for name, values in stats.items():
        entry = dict(values)
        entry["ability"] = _exile_item_ability(values)
        if values.get("ability_code") == 14:
            entry["cursed"] = True
        overrides[name] = entry
    return overrides


def item_definition_names(items: list) -> list[str]:
    names: list[str] = []
    for i, item in enumerate(items):
        if isinstance(item, str):
            name = item.strip()
        else:
            name = (
                getattr(item, "full_name", "") or getattr(item, "short_name", "")
            ).strip()
        names.append(name or f"Item {i}")
    return names


def records_items(record) -> list:
    for name in ("items", "preset_items", "item_records"):
        value = getattr(record, name, None)
        if value:
            return list(value)
    return []


def item_type(item, item_id_by_name: dict[str, int], item_count: int) -> int | None:
    for attr in ("code", "item_id", "type", "id"):
        value = getattr(item, attr, None)
        if isinstance(value, int) and 0 <= value < item_count:
            return value
    for attr in ("full_name", "name", "short_name"):
        value = getattr(item, attr, None)
        if not value:
            continue
        key = value.strip()
        if key in item_id_by_name:
            return item_id_by_name[key]
        normalized = convert_common.normalize_name(key)
        for name, item_id in item_id_by_name.items():
            if convert_common.normalize_name(name) == normalized:
                return item_id
    return None


def valid_creature(creature, dim: int, monster_count: int) -> bool:
    return (
        0 < creature.number < monster_count
        and valid_loc((creature.x, creature.y), dim)
    )


def nearest_walkable(
    terrain: list[list[int]], dim: int, loc: tuple[int, int], walkable: set[int]
) -> tuple[int, int] | None:
    candidates = [
        (abs(x - loc[0]) + abs(y - loc[1]), x, y)
        for x in range(dim)
        for y in range(dim)
        if terrain[x][y] in walkable
    ]
    if not candidates:
        return None
    _, x, y = min(candidates)
    return x, y


def sanitized_start_locs(
    town, walkable: set[int], start_town: int, start_loc: tuple[int, int]
) -> list[tuple[int, int]]:
    raw = list(getattr(town, "start_locs", None) or [])

    def usable(loc: tuple[int, int]) -> bool:
        return (
            valid_loc(loc, town.dim)
            and town.terrain[loc[0]][loc[1]] in walkable
        )

    fallback = None
    if town.index == start_town and usable(start_loc):
        fallback = start_loc
    if fallback is None:
        for loc in raw:
            if usable(loc):
                fallback = loc
                break
    if fallback is None:
        fallback = nearest_walkable(
            town.terrain, town.dim, (town.dim // 2, town.dim // 2), walkable
        )
    if fallback is None:
        fallback = (1, 1)

    result: list[tuple[int, int]] = []
    for i in range(4):
        loc = raw[i] if i < len(raw) else (0, 0)
        if town.index == start_town and i == 0:
            loc = start_loc
        if not valid_loc(loc, town.dim):
            loc = fallback
        elif town.terrain[loc[0]][loc[1]] not in walkable:
            loc = nearest_walkable(town.terrain, town.dim, loc, walkable) or fallback
        result.append(loc)
    return result


def add_feature(
    features: dict[tuple[int, int], list[str]],
    loc: tuple[int, int],
    marker: str,
    dim: int,
) -> None:
    if valid_loc(loc, dim):
        features.setdefault(loc, []).append(marker)


def write_town_map(
    out_dir: Path,
    town,
    signs: list[str],
    item_id_by_name: dict[str, int],
    item_count: int,
    monster_map: list[int],
    start_locs: list[tuple[int, int] | None],
    used: set[int],
) -> int:
    features: dict[tuple[int, int], list[str]] = {}
    creatures = 0
    if CONVERT_CREATURES:
        for i, creature in enumerate(town.creatures):
            if valid_creature(creature, town.dim, len(monster_map)):
                add_feature(features, (creature.x, creature.y), f"${i}", town.dim)
                creatures += 1
    for i, loc in enumerate(town.sign_locs):
        if loc != (0, 0) and i < len(signs) and signs[i]:
            add_feature(features, loc, f"!{i}", town.dim)
    items = 0
    if CONVERT_ITEMS:
        for i, item in enumerate(records_items(town)):
            loc = (getattr(item, "x", -1), getattr(item, "y", -1))
            item_id = item_type(item, item_id_by_name, item_count)
            if item_id is not None and valid_loc(loc, town.dim):
                add_feature(features, loc, f"@{i}", town.dim)
                items += 1
    for loc, sid in zip(town.special_locs, town.special_ids):
        if sid in used and loc != (0, 0):
            add_feature(features, loc, f":{sid}", town.dim)
    for marker, loc in zip(("v", "<", "^", ">"), start_locs):
        if loc is not None:
            add_feature(features, loc, marker, town.dim)
    if CONVERT_WANDERING:
        for i, loc in enumerate(getattr(town, "wandering_locs", []) or []):
            if loc != (0, 0):
                add_feature(features, loc, f"*{i}", town.dim)
    text = convert_common.format_map_grid(town.terrain, town.dim, features)
    (out_dir / f"town{town.index}.map").write_text(text, encoding="utf-8")
    return creatures + items


def valid_rect(rect, dim: int) -> bool:
    try:
        top, left, bottom, right = rect
    except (TypeError, ValueError):
        return False
    return 0 <= top < bottom <= dim and 0 <= left < right <= dim


def town_bounds(town) -> tuple[int, int, int, int]:
    rect = getattr(town, "in_town_rect", None)
    if valid_rect(rect, town.dim):
        return rect
    return (1, 1, town.dim - 2, town.dim - 2)


def write_area_descriptions(text: str, record, dim: int) -> str:
    descriptions = getattr(record, "area_desc", None) or []
    rects = getattr(record, "area_rects", None) or []
    for i, desc in enumerate(descriptions):
        if not desc or i >= len(rects) or not valid_rect(rects[i], dim):
            continue
        top, left, bottom, right = rects[i]
        text += (
            f'  <area top="{top}" left="{left}" bottom="{bottom}" right="{right}">'
            f"{esc(desc)}</area>\n"
        )
    return text


def write_string_nodes(text: str, strings: list[str]) -> str:
    for i, value in enumerate(strings):
        if value:
            text += f'  <string id="{i}">{esc(value)}</string>\n'
    return text


def write_town_xml(
    out_dir: Path,
    town,
    name: str,
    signs: list[str],
    item_id_by_name: dict[str, int],
    item_count: int,
    monster_map: list[int],
    spec_strings: list[str],
    creature_pids: dict[int, int] | None = None,
    creature_onkill: dict[int, int] | None = None,
    exit_loc: tuple[int, int] | None = None,
) -> int:
    dim = town.dim
    top, left, bottom, right = town_bounds(town)
    lighting_type = getattr(town, "lighting_type", None)
    light = (
        LIGHT_NAMES[lighting_type]
        if isinstance(lighting_type, int) and 0 <= lighting_type < len(LIGHT_NAMES)
        else "lit"
    )
    text = xml_header("town", "2.0.0")
    text += f"  <size>{dim}</size>\n"
    text += f"  <name>{esc(name)}</name>\n"
    text += f"  <comment>Converted from Exile I town slot {town.index}.</comment>\n"
    text += (
        f'  <bounds top="{top}" left="{left}" bottom="{bottom}" right="{right}" />\n'
    )
    text += "  <difficulty>0</difficulty>\n"
    text += f"  <lighting>{light}</lighting>\n"

    # Exile I exits are optional in the current reader.  When supplied, use
    # the same N,E,S,W order as the four start markers.
    exit_locs = getattr(town, "exit_locs", None) or []
    exit_specs = getattr(town, "exit_specs", None) or []
    if not exit_locs and exit_loc is not None:
        exit_locs = [exit_loc, exit_loc, exit_loc, exit_loc]
    for i, direction in enumerate(("n", "e", "s", "w")):
        if i < len(exit_locs):
            loc = exit_locs[i]
            if loc != (0, 0) and valid_loc(loc, OUTDOOR_DIM):
                text += f'  <exit dir="{direction}" x="{loc[0]}" y="{loc[1]}" />\n'
        if i < len(exit_specs) and exit_specs[i] > 0:
            text += f'  <onexit dir="{direction}">{exit_specs[i]}</onexit>\n'
    text += "  <flags>\n  </flags>\n"

    if CONVERT_WANDERING:
        groups = getattr(town, "wandering_lists", None) or getattr(town, "wandering", []) or []
        for wandering in groups:
            monsters = [
                m for m in wandering
                if isinstance(m, int) and 0 < m < len(monster_map)
            ]
            if monsters:
                text += "  <wandering>\n"
                for monster in monsters:
                    text += f"    <monster>{monster_map[monster]}</monster>\n"
                text += "  </wandering>\n"

    text = write_area_descriptions(text, town, dim)
    text = write_string_nodes(text, spec_strings)
    for i, sign_text in enumerate(signs):
        loc = town.sign_locs[i] if i < len(town.sign_locs) else (0, 0)
        if sign_text and loc != (0, 0) and valid_loc(loc, dim):
            text += f'  <sign id="{i}">{esc(sign_text)}</sign>\n'

    items = 0
    if CONVERT_ITEMS:
        for i, item in enumerate(records_items(town)):
            loc = (getattr(item, "x", -1), getattr(item, "y", -1))
            item_id = item_type(item, item_id_by_name, item_count)
            if item_id is None or not valid_loc(loc, dim):
                continue
            text += f'  <item id="{i}">\n'
            text += f"    <type>{item_id}</type>\n"
            for attr, tag in (("ability", "mod"), ("charges", "charges")):
                value = getattr(item, attr, None)
                if isinstance(value, int) and value:
                    text += f"    <{tag}>{value}</{tag}>\n"
            for attr, tag in (
                ("always_there", "always"), ("property", "property"),
                ("contained", "contained"),
            ):
                if getattr(item, attr, False):
                    text += f"    <{tag}>true</{tag}>\n"
            text += "  </item>\n"
            items += 1

    creatures = 0
    if CONVERT_CREATURES:
        for i, creature in enumerate(town.creatures):
            if not valid_creature(creature, dim, len(monster_map)):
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
            text += f"    <mobility>{int(creature.mobile != 0)}</mobility>\n"
            if creature_pids is not None and i in creature_pids:
                text += f"    <personality>{creature_pids[i]}</personality>\n"
            if creature_onkill is not None and i in creature_onkill:
                text += f"    <onkill>{creature_onkill[i]}</onkill>\n"
            text += "  </creature>\n"
            creatures += 1
    text += "</town>\n"
    path = out_dir / f"town{town.index}.xml"
    path.write_text(text, encoding="utf-8")
    return creatures + items


def outdoor_basename(index: int) -> str:
    return f"out{index % OUT_WIDTH}~{index // OUT_WIDTH}"


def outdoor_entrances(sector) -> list[tuple[int, int, int]]:
    dests = getattr(sector, "town_entrance_dests", None) or []
    result: list[tuple[int, int, int]] = []
    for i, loc in enumerate(sector.town_entrance_locs):
        if loc == (0, 0) or not valid_loc(loc, sector.dim) or i >= len(dests):
            continue
        dest = dests[i]
        if 0 <= dest < NUM_TOWNS:
            result.append((loc[0], loc[1], dest))
    return result


def write_outdoor_map(
    out_dir: Path,
    sector,
    entrances: list[tuple[int, int, int]],
    signs: list[str],
    used: set[int],
) -> None:
    features: dict[tuple[int, int], list[str]] = {}
    for x, y, dest in entrances:
        add_feature(features, (x, y), f"@{dest}", sector.dim)
    for i, loc in enumerate(sector.sign_locs):
        if loc != (0, 0) and i < len(signs) and signs[i]:
            add_feature(features, loc, f"!{i}", sector.dim)
    for loc, sid in zip(sector.special_locs, sector.special_ids):
        if sid in used and loc != (0, 0):
            add_feature(features, loc, f":{sid}", sector.dim)
    if CONVERT_WANDERING:
        for i, loc in enumerate(getattr(sector, "wandering_locs", []) or []):
            if loc != (0, 0) and valid_loc(loc, sector.dim):
                add_feature(features, loc, f"*{i}", sector.dim)
    text = convert_common.format_map_grid(sector.terrain, sector.dim, features)
    (out_dir / f"{outdoor_basename(sector.index)}.map").write_text(
        text, encoding="utf-8"
    )


def write_outdoor_xml(
    out_dir: Path,
    sector,
    name: str,
    signs: list[str],
    spec_strings: list[str],
    monster_map: list[int] | None = None,
) -> None:
    text = xml_header("sector", "2.0.0")
    text += f"  <name>{esc(name)}</name>\n"
    text += f"  <comment>Converted from Exile I outdoor sector {sector.index}.</comment>\n"
    if CONVERT_WANDERING and monster_map is not None:
        for wandering in getattr(sector, "wandering_lists", []) or []:
            monsters = [
                m for m in wandering
                if isinstance(m, int) and 0 < m < len(monster_map)
            ]
            if monsters:
                text += "  <wandering>\n"
                for monster in monsters:
                    text += f"    <monster>{monster_map[monster]}</monster>\n"
                text += "  </wandering>\n"
    text = write_area_descriptions(text, sector, sector.dim)
    text = write_string_nodes(text, spec_strings)
    for i, sign_text in enumerate(signs):
        loc = sector.sign_locs[i] if i < len(sector.sign_locs) else (0, 0)
        if sign_text and loc != (0, 0) and valid_loc(loc, sector.dim):
            text += f'  <sign id="{i}">{esc(sign_text)}</sign>\n'
    text += "</sector>\n"
    path = out_dir / f"{outdoor_basename(sector.index)}.xml"
    path.write_text(text, encoding="utf-8")


def convert(
    game_dir: Path,
    out_dir: Path,
    template_dir: Path,
    exile2_game_dir: Path | None = None,
) -> dict[str, int]:
    global ENCOUNTER_SDF_SLOT

    ENCOUNTER_SDF_SLOT = 0
    data = load_exile1(game_dir)
    data.shop_item_names["magic"] = data.magic_shop_names
    if len(data.towns) != NUM_TOWNS or len(data.outdoors) != OUT_WIDTH * OUT_HEIGHT:
        raise ValueError("unexpected Exile I record counts")

    unknown_terrain = sum(
        normalize_terrain(record, data.terrain_names)
        for record in [*data.towns, *data.outdoors]
    )
    if out_dir.exists():
        shutil.rmtree(out_dir)
    (out_dir / "towns").mkdir(parents=True)
    (out_dir / "out").mkdir()

    monster_root = ET.parse(template_dir / "monsters.xml").getroot()
    boe_names: list[tuple[int, str]] = []
    for block in monster_root.findall("monster"):
        try:
            monster_id = int(block.get("id", "-1"))
        except ValueError:
            continue
        boe_names.append((monster_id, block.findtext("name") or ""))
    monster_map, missing = convert_common.build_monster_map(
        data.monster_names, boe_names
    )
    if missing:
        print(
            f"warning: {len(missing)} Exile monster names have no BoE match; "
            "using Townsperson",
            file=sys.stderr,
        )
    shutil.copyfile(template_dir / "monsters.xml", out_dir / "monsters.xml")

    item_names = item_definition_names(data.item_names)
    for table_names in data.shop_item_names.values():
        for name in table_names:
            if name and name not in item_names:
                item_names.append(name)
    for name in data.magic_shop_names:
        if name and name not in item_names:
            item_names.append(name)
    event_item_names = {
        event["name"]
        for town_events in TOWN_EVENTS.values()
        for event_actions in town_events.values()
        for event in event_actions
        if event.get("action") == "give_item" and event.get("name")
    }
    event_item_names.update(
        event["name"]
        for sector_actions in OUTDOOR_EVENT_ACTIONS.values()
        for sid_actions in sector_actions.values()
        for event in sid_actions
        if event.get("action") == "give_item" and event.get("name")
    )
    for name in sorted(event_item_names):
        if name not in item_names:
            item_names.append(name)
    convert_common.build_item_xml(
        template_dir / "items.xml", out_dir / "items.xml", item_names,
        item_overrides(data.item_stats), name_aliases=ITEM_NAME_ALIASES,
    )
    item_id_by_name = {name: i for i, name in enumerate(item_names)}
    tile_count = ex1g.build_terrain_sheets(
        game_dir, out_dir, data.terrain_pictures, exile2_game_dir
    )
    blockage_map, unknown_names = build_terrain_xml(
        template_dir, out_dir / "terrain.xml", data.terrain_names,
        data.terrain_pictures,
    )
    walkable = {
        tid for tid, blockage in blockage_map.items()
        if blockage in ("none", "sight", "monsters")
    }

    # Make outdoor entrance tiles actual town entrances, as in the Exile II
    # converter.  The name table currently identifies Town as terrain 61.
    town_terrain = next(
        (
            i for i, name in enumerate(data.terrain_names)
            if normalize_terrain_name(name) == "town"
        ),
        61,
    )
    entrances_by_sector: dict[int, list[tuple[int, int, int]]] = {}
    for sector in data.outdoors:
        entrances = outdoor_entrances(sector)
        entrances_by_sector[sector.index] = entrances
        for x, y, _ in entrances:
            sector.terrain[x][y] = town_terrain

    # Exile I towns have no stored exit coordinates.  Place the party on a
    # walkable neighbour of the outdoor town entrance instead of the entrance
    # tile itself so leaving the town does not immediately re-enter it.
    town_exit_locs: dict[int, tuple[int, int]] = {}
    for sector in data.outdoors:
        entrance_locs = {
            (x, y): dest for x, y, dest in entrances_by_sector[sector.index]
        }
        entrance_cells = set(entrance_locs)
        for dest in entrance_locs.values():
            if dest in town_exit_locs:
                continue
            for (ex, ey), _dest in entrance_locs.items():
                if _dest != dest:
                    continue
                candidates = []
                for dx, dy in ((-1, 0), (0, 1), (0, -1), (1, 0)):
                    nx, ny = ex + dx, ey + dy
                    if not (0 <= nx < OUTDOOR_DIM and 0 <= ny < OUTDOOR_DIM):
                        continue
                    if (nx, ny) in entrance_cells:
                        continue
                    if sector.terrain[nx][ny] in walkable:
                        candidates.append((nx, ny))
                if candidates:
                    town_exit_locs[dest] = candidates[0]
                    break

    starts: dict[int, list[tuple[int, int] | None]] = {}
    for town in data.towns:
        starts[town.index] = sanitized_start_locs(
            town, walkable, START_TOWN, START_LOC
        )

    write_header(out_dir, NUM_TOWNS)
    dialogs_by_id = {
        node["resource_id"]: node for node in data.special_nodes
        if "resource_id" in node
    }

    dialogue_events_by_town, dialogue_special_ids = build_dialogue_reward_events(
        data
    )
    shops = convert_common.ShopRegistry()
    write_scenario_xml(out_dir, shops, data.intro_text)

    stats = {
        "towns": len(data.towns),
        "sectors": len(data.outdoors),
        "creatures": 0,
        "items": 0,
        "special_markers": 0,
        "special_nodes": 1,
        "talk_files": 0,
        "talk_nodes": 0,
        "talk_personalities": 0,
        "talk_reg_nodes": 0,
        "talk_node_types": {},
        "talk_towns_with_records": sum(
            bool(dialogue.records) for dialogue in data.town_dialogue
        ),
        "talk_deferred_actions": 0,
        "dialogue_reward_specials": len(dialogue_special_ids),
        "item_definitions": len(item_names),
        "unknown_terrain": unknown_terrain,
        "unknown_terrain_names": unknown_names,
    }
    (
        talk_personalities_by_town,
        creature_pids_by_town,
        wildcard_nodes_by_town,
        stats["talk_deferred_actions"],
    ) = build_talk_personalities(
        data, dialogue_special_ids, shops, item_names, item_id_by_name
    )
    convert_common.write_scenario_shops(out_dir / "scenario.xml", shops)

    for town in data.towns:
        town_text = data.town_texts[town.index] if town.index < len(data.town_texts) else None
        name = clean_name(town_text.name if town_text else "", f"Town {town.index}")
        signs = [
            decode_sign_text(sign)
            for sign in (town_text.signs if town_text else [])
        ]
        spec_strings: list[str] = []
        town_dialogue_events = dialogue_events_by_town.get(town.index, {})
        town_onkill_events: dict[str, list[dict]] = {}
        town_onkill_by_creature: dict[int, int] = {}
        onkill_next_sid = max(
            used_special_ids(town, town.dim)
            | {int(sid) for sid in town_dialogue_events}
            | {0}
        ) + 1
        onkill_sid_by_monster: dict[str, int] = {}
        for creature_index, creature in enumerate(town.creatures):
            if not valid_creature(creature, town.dim, len(monster_map)):
                continue
            monster_key = str(creature.number)
            actions = CREATURE_ONKILL.get(monster_key)
            if not actions:
                continue
            sid = onkill_sid_by_monster.get(monster_key)
            if sid is None:
                sid = onkill_next_sid
                onkill_next_sid += 1
                onkill_sid_by_monster[monster_key] = sid
                town_onkill_events[str(sid)] = actions
            town_onkill_by_creature[creature_index] = sid
        event_nodes = build_town_event_nodes(
            town,
            data.special_nodes,
            spec_strings,
            item_id_by_name,
            dialogue_events=town_dialogue_events,
            onkill_events=town_onkill_events,
        )
        used, messages, spec_strings = prepare_specials(
            town, town.dim, dialogs_by_id, outdoor=False, strings=spec_strings
        )
        stats["special_markers"] += sum(
            1 for loc, sid in zip(town.special_locs, town.special_ids)
            if sid in used and loc != (0, 0) and valid_loc(loc, town.dim)
        )
        write_town_map(
            out_dir / "towns", town, signs, item_id_by_name, len(item_names),
            monster_map, starts[town.index], used,
        )
        write_town_xml(
            out_dir / "towns", town, name, signs, item_id_by_name,
            len(item_names), monster_map, spec_strings,
            creature_pids_by_town[town.index],
            creature_onkill=town_onkill_by_creature,
            exit_loc=town_exit_locs.get(town.index),
        )
        # Count directly to keep the report independent of optional item APIs.
        stats["creatures"] += sum(
            1 for creature in town.creatures
            if CONVERT_CREATURES and valid_creature(creature, town.dim, len(monster_map))
        )
        stats["items"] += sum(
            1 for item in records_items(town)
            if CONVERT_ITEMS
            and item_type(item, item_id_by_name, len(item_names)) is not None
            and valid_loc((getattr(item, "x", -1), getattr(item, "y", -1)), town.dim)
        )
        stats["special_nodes"] += write_town_special_xml(
            out_dir / "towns" / f"town{town.index}.xml",
            town,
            event_nodes,
            messages,
            spec_strings,
            dialogue_special_ids={int(sid) for sid in town_dialogue_events},
            onkill_special_ids=set(town_onkill_by_creature.values()),
        )
        personality_count, node_count, type_counts = write_talk_xml(
            out_dir / "towns",
            town.index,
            talk_personalities_by_town.get(town.index),
            wildcard_nodes_by_town.get(town.index),
        )
        stats["talk_files"] += 1
        stats["talk_personalities"] += personality_count
        stats["talk_reg_nodes"] += type_counts.get("reg", 0)
        stats["talk_nodes"] += node_count
        for type_name, count in type_counts.items():
            stats["talk_node_types"][type_name] = (
                stats["talk_node_types"].get(type_name, 0) + count
            )

    for sector in data.outdoors:
        sector_text = (
            data.outdoor_texts[sector.index]
            if sector.index < len(data.outdoor_texts) else None
        )
        name = clean_name(
            getattr(sector, "name", None) or (sector_text.name if sector_text and getattr(sector_text, "name", None) else ""),
            f"Outdoor sector {sector.index}",
        )
        signs = [
            decode_sign_text(sign)
            for sign in (sector_text.signs if sector_text else [])
        ]
        used, messages, spec_strings = prepare_specials(
            sector, sector.dim, dialogs_by_id, outdoor=True
        )
        outdoor_writes = OUTDOOR_EVENT_WRITES.get(str(sector.index), {})
        outdoor_actions = OUTDOOR_EVENT_ACTIONS.get(str(sector.index), {})
        stats["special_markers"] += sum(
            1 for loc, sid in zip(sector.special_locs, sector.special_ids)
            if sid in used and loc != (0, 0) and valid_loc(loc, sector.dim)
        )
        write_outdoor_map(
            out_dir / "out", sector, entrances_by_sector[sector.index], signs, used
        )
        write_outdoor_xml(
            out_dir / "out", sector, name, signs, spec_strings, monster_map
        )
        stats["special_nodes"] += write_special_xml(
            out_dir / "out" / f"{outdoor_basename(sector.index)}.xml",
            used,
            messages,
            outdoor_writes,
            outdoor_actions,
            item_id_by_name,
            strings=spec_strings,
            repeatable_sids={
                int(sid)
                for sid in OUTDOOR_REPEATABLE.get(str(sector.index), [])
            },
        )

    print(
        f"Wrote {stats['towns']} towns and {stats['sectors']} outdoor sectors "
        f"to {out_dir}; creatures {stats['creatures']}, items {stats['items']}, "
        f"special markers {stats['special_markers']}, special nodes "
        f"{stats['special_nodes']}, talk files {stats['talk_files']} "
        f"({stats['talk_nodes']} dialogue nodes)."
    )
    mapped_counts = ", ".join(
        f"{type_name}={stats['talk_node_types'].get(type_name, 0)}"
        for type_name in (
            "set-sdf", "inn", "sell-prot", "sell-weap", "sell-any",
            "train", "buy-info", "id", "buy-ship", "call-local",
        )
    )
    print(
        f"Talk conversion: {stats['talk_towns_with_records']} towns with records, "
        f"{stats['talk_personalities']} personalities, "
        f"{stats['talk_reg_nodes']} reg nodes, "
        f"{stats['talk_deferred_actions']} non-zero actions deferred. "
        f"Mapped nodes: {mapped_counts}."
    )
    print(
        f"Dialogue rewards: {stats['dialogue_reward_specials']} generated "
        f"specials, {stats['talk_node_types'].get('call-local', 0)} "
        "call-local nodes."
    )
    if unknown_terrain:
        print(
            f"warning: replaced {unknown_terrain} terrain bytes outside the "
            "decoded name table with Ground",
            file=sys.stderr,
        )
    print(f"Terrain pictures: generated {tile_count} custom tiles.")
    return stats


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--game-dir", type=Path, default=ex1.DEFAULT_GAME_DIR,
        help="Directory containing EXILE.EXE, TOWN.DAT and OUTDOOR.DAT",
    )
    parser.add_argument(
        "--out", type=Path, default=find_repo_root() / "build" / "exile1-scenario",
        help="Output scenario directory",
    )
    parser.add_argument(
        "--template", type=Path, default=default_template(),
        help="BoE scenario directory supplying terrain/items/monsters",
    )
    parser.add_argument(
        "--exile2-game", type=Path, default=None,
        help="Optional Exile II game directory supplying open-door art",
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
    exile2_game = args.exile2_game
    if exile2_game is None:
        for candidate in (
            args.game_dir.parent / "exile2-game",
            args.game_dir.parent / "Exile 2",
        ):
            if (candidate / "TERRAIN.BMP").is_file():
                exile2_game = candidate
                break
    try:
        convert(args.game_dir, args.out, args.template, exile2_game)
    except (OSError, ValueError, ET.ParseError) as exc:
        print(f"convert_exile1: error: {exc}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
