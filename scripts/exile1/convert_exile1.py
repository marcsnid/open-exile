#!/usr/bin/env python3
"""Convert extracted Exile I data into a BoE v3 scenario skeleton.

This first converter preserves the town and outdoor maps, creature and sign
placements, and the simple dialog messages which can be paired with a map
special.  Terrain art, dialogue, items, and most special behavior remain
work in progress.  The original Exile I terrain picture table is not decoded
yet, so the BoE bladbase graphics are retained.
"""

from __future__ import annotations

import argparse
import copy
import html
import shutil
import sys
from dataclasses import dataclass
from pathlib import Path
from xml.etree import ElementTree as ET

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import convert_common

try:
    from . import exile1_format as ex1
except ImportError:
    import exile1_format as ex1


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
# Wandering groups are read when the reader exposes them, but are disabled
# until their Exile I event semantics are converted.
CONVERT_WANDERING = False

LIGHT_NAMES = ("lit", "dark", "drains", "none")
ATTITUDE_NAMES = ("docile", "hostile-a", "friendly", "hostile-b")


@dataclass
class Exile1Data:
    towns: list
    outdoors: list
    special_nodes: list[dict]
    town_texts: list
    outdoor_texts: list
    terrain_names: list[str]
    monster_names: list[str]
    item_names: list


def esc(text: str) -> str:
    return html.escape(text, quote=False)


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
        outdoor_texts=ex1.read_outdoor_texts(exe_data),
        terrain_names=ex1.read_terrain_names(exe_data),
        monster_names=ex1.read_monster_names(exe_data),
        item_names=ex1.read_item_name_table(exe_data),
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


def build_terrain_xml(
    template_dir: Path, out_xml: Path, exile_names: list[str]
) -> tuple[dict[int, str], int]:
    """Use Exile I names with bladbase presentation and behaviour.

    No Exile I terrain picture table is available in this slice.  Consequently
    pic and map deliberately remain the selected template graphics rather than
    pointing at nonexistent custom sheets.
    """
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
        if terrain_id < len(exile_names) and exile_names[terrain_id].strip():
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
) -> str:
    attrs = {
        "id": str(node_id),
        "type": opcode,
        "sdf": "-1,-1",
        "msg": f"{msg[0]},{msg[1]},{msg[2]}",
        "pic": "0,4",
        "ex1": "-1,-1,-1",
        "ex2": "-1,-1,-1",
        "goto": str(jump),
    }
    return "    <node " + " ".join(
        f'{key}="{html.escape(value, quote=True)}"'
        for key, value in attrs.items()
    ) + " />\n"


def insert_specials(path: Path, nodes: list[str]) -> None:
    text = path.read_text(encoding="utf-8")
    closing = text.rfind("</")
    if closing < 0:
        raise ValueError(f"no closing root tag in {path}")
    specials = "  <specials>\n" + "".join(nodes) + "  </specials>\n"
    path.write_text(text[:closing] + specials + text[closing:], encoding="utf-8")


def write_scenario_xml(out_dir: Path) -> None:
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
        "    <intro-msg><![CDATA[Welcome to the converted Exile I world. "
        "This is a work in progress: terrain art, dialogue, items, and most "
        "special behavior are not converted yet.]]></intro-msg>\n"
    )
    text += "  </text>\n"
    text += "  <ratings>\n"
    text += "    <content>PG</content>\n"
    text += "    <difficulty>3</difficulty>\n"
    text += "  </ratings>\n"
    text += "  <flags>\n"
    text += "    <adjust-difficulty>true</adjust-difficulty>\n"
    text += "    <legacy>false</legacy>\n"
    text += "    <custom-graphics>false</custom-graphics>\n"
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


def used_special_ids(record, dim: int) -> set[int]:
    used: set[int] = set()
    for loc, sid in zip(record.special_locs, record.special_ids):
        if valid_loc(loc, dim) and loc != (0, 0) and sid > 0:
            used.add(sid)
    for sid in getattr(record, "exit_specs", None) or []:
        if sid > 0:
            used.add(sid)
    return used


def dialog_for(
    record_index: int,
    sid: int,
    dialogs_by_id: dict[int, dict],
    outdoor: bool,
) -> dict | None:
    # Each town/sector owns ten dialog resource ids.  Specials above 10 do
    # not have a safe direct pairing in this first converter; leaving them as
    # nop is preferable to attaching the next sector's dialog.
    if not 1 <= sid <= 10:
        return None
    base = 3000 if outdoor else 2000
    resource_id = base + record_index * 10 + sid - 1
    return dialogs_by_id.get(resource_id)


def prepare_specials(
    record,
    dim: int,
    dialogs_by_id: dict[int, dict],
    outdoor: bool,
) -> tuple[set[int], dict[int, list[int]], list[str]]:
    used = used_special_ids(record, dim)
    messages: dict[int, list[int]] = {}
    strings: list[str] = []
    for sid in sorted(used):
        node = dialog_for(record.index, sid, dialogs_by_id, outdoor)
        ids: list[int] = []
        if node is not None:
            for text in node.get("messages", []):
                if not text:
                    continue
                value = decode_special_text(text)
                ids.append(convert_common.intern_scenario_string(strings, value))
        messages[sid] = ids
    return used, messages, strings


def write_special_xml(
    path: Path, used: set[int], messages: dict[int, list[int]]
) -> int:
    nodes: list[str] = []
    next_id = max(used | {0}) + 1
    node_count = 0
    for sid in sorted(used):
        ids = messages.get(sid, [])
        if not ids:
            nodes.append(special_node_xml(sid, "nop"))
            node_count += 1
            continue
        # The map references sid, so sid is the head of a message chain.
        chain = [sid]
        if len(ids) > 1:
            chain.extend(range(next_id, next_id + len(ids) - 1))
            next_id += len(ids) - 1
        end_id = next_id
        next_id += 1
        for i, msg in enumerate(ids):
            jump = chain[i + 1] if i + 1 < len(chain) else end_id
            nodes.append(special_node_xml(chain[i], "disp-msg", (msg, -1, -1), jump))
            node_count += 1
        nodes.append(special_node_xml(end_id, "nop"))
        node_count += 1
    if not nodes:
        nodes.append(special_node_xml(0, "nop"))
        node_count = 1
    insert_specials(path, nodes)
    return node_count


def write_talk_xml(out_dir: Path, town_index: int) -> None:
    text = xml_header("dialogue", "2.0.0") + "</dialogue>\n"
    (out_dir / f"talk{town_index}.xml").write_text(text, encoding="utf-8")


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
) -> list[tuple[int, int] | None]:
    raw = list(getattr(town, "start_locs", None) or [])
    result: list[tuple[int, int] | None] = []
    for i in range(4):
        loc = raw[i] if i < len(raw) else (0, 0)
        if town.index == start_town and i == 0:
            loc = start_loc
        if not valid_loc(loc, town.dim):
            result.append(None)
            continue
        if town.terrain[loc[0]][loc[1]] not in walkable:
            loc = nearest_walkable(town.terrain, town.dim, loc, walkable)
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
) -> None:
    text = xml_header("sector", "2.0.0")
    text += f"  <name>{esc(name)}</name>\n"
    text += f"  <comment>Converted from Exile I outdoor sector {sector.index}.</comment>\n"
    text = write_area_descriptions(text, sector, sector.dim)
    text = write_string_nodes(text, spec_strings)
    for i, sign_text in enumerate(signs):
        loc = sector.sign_locs[i] if i < len(sector.sign_locs) else (0, 0)
        if sign_text and loc != (0, 0) and valid_loc(loc, sector.dim):
            text += f'  <sign id="{i}">{esc(sign_text)}</sign>\n'
    text += "</sector>\n"
    path = out_dir / f"{outdoor_basename(sector.index)}.xml"
    path.write_text(text, encoding="utf-8")


def convert(game_dir: Path, out_dir: Path, template_dir: Path) -> dict[str, int]:
    data = load_exile1(game_dir)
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
    convert_common.build_item_xml(
        template_dir / "items.xml", out_dir / "items.xml", item_names
    )
    item_id_by_name = {name: i for i, name in enumerate(item_names)}
    blockage_map, unknown_names = build_terrain_xml(
        template_dir, out_dir / "terrain.xml", data.terrain_names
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

    starts: dict[int, list[tuple[int, int] | None]] = {}
    for town in data.towns:
        starts[town.index] = sanitized_start_locs(
            town, walkable, START_TOWN, START_LOC
        )

    write_header(out_dir, NUM_TOWNS)
    write_scenario_xml(out_dir)
    dialogs_by_id = {
        node["resource_id"]: node for node in data.special_nodes
        if "resource_id" in node
    }

    stats = {
        "towns": len(data.towns),
        "sectors": len(data.outdoors),
        "creatures": 0,
        "items": 0,
        "special_markers": 0,
        "special_nodes": 1,
        "talk_files": 0,
        "talk_nodes": 0,
        "item_definitions": len(item_names),
        "unknown_terrain": unknown_terrain,
        "unknown_terrain_names": unknown_names,
    }

    for town in data.towns:
        town_text = data.town_texts[town.index] if town.index < len(data.town_texts) else None
        name = clean_name(town_text.name if town_text else "", f"Town {town.index}")
        signs = [
            decode_sign_text(sign)
            for sign in (town_text.signs if town_text else [])
        ]
        used, messages, spec_strings = prepare_specials(
            town, town.dim, dialogs_by_id, outdoor=False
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
        stats["special_nodes"] += write_special_xml(
            out_dir / "towns" / f"town{town.index}.xml", used, messages
        )
        write_talk_xml(out_dir / "towns", town.index)
        stats["talk_files"] += 1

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
        stats["special_markers"] += sum(
            1 for loc, sid in zip(sector.special_locs, sector.special_ids)
            if sid in used and loc != (0, 0) and valid_loc(loc, sector.dim)
        )
        write_outdoor_map(
            out_dir / "out", sector, entrances_by_sector[sector.index], signs, used
        )
        write_outdoor_xml(out_dir / "out", sector, name, signs, spec_strings)
        stats["special_nodes"] += write_special_xml(
            out_dir / "out" / f"{outdoor_basename(sector.index)}.xml", used, messages
        )

    print(
        f"Wrote {stats['towns']} towns and {stats['sectors']} outdoor sectors "
        f"to {out_dir}; creatures {stats['creatures']}, items {stats['items']}, "
        f"special markers {stats['special_markers']}, special nodes "
        f"{stats['special_nodes']}, talk files {stats['talk_files']} "
        f"({stats['talk_nodes']} dialogue nodes)."
    )
    if unknown_terrain:
        print(
            f"warning: replaced {unknown_terrain} terrain bytes outside the "
            "decoded name table with Ground",
            file=sys.stderr,
        )
    print("Terrain pictures: retained bladbase graphics (Exile I picture table not decoded).")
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
        print(f"convert_exile1: error: {exc}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
