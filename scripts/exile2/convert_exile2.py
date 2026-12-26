#!/usr/bin/env python3
"""Convert extracted Exile II data into a BoE v3 scenario skeleton.

Usage:
    python3 scripts/exile2/convert_exile2.py \
        --game-dir build/exile2-game \
        --out build/exile2-scenario \
        --template rsrc/scenarios/busywork

This slice converts the 130 town maps, 56 outdoor maps, terrain names and
pictures, town names/signs, area descriptions, and basic scenario metadata.
Creature, item, special-node, dialogue, and remaining outdoor metadata
conversion is intentionally deferred.  The item and monster tables are copied
from the BoE template unchanged.
"""

from __future__ import annotations

import argparse
import copy
import html
import shutil
import sys
from pathlib import Path
from xml.etree import ElementTree as ET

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
START_TOWN = 41
LIGHT_NAMES = ("lit", "dark", "drains", "none")
TRIM_FRILLS = {"Water", "Lava", "Small Pool", "Pit/Combat Border"}


def esc(text: str) -> str:
    return html.escape(text, quote=False)


def xml_header(root: str, version: str = "2.0.0") -> str:
    return (
        '<?xml version="1.0" encoding="UTF-8" standalone="no" ?>\n'
        f'<{root} boes="{version}">\n'
    )


def find_repo_root() -> Path:
    # scripts/exile2/convert_exile2.py -> repository root
    return Path(__file__).resolve().parents[2]


def default_template() -> Path:
    return find_repo_root() / "rsrc" / "scenarios" / "busywork"


def normalize_terrain_name(name: str) -> str:
    """Normalize only case and whitespace for exact template-name matching."""
    return " ".join(name.lower().split())


def set_child_text(block: ET.Element, tag: str, text: str) -> None:
    elem = block.find(tag)
    if elem is None:
        elem = ET.SubElement(block, tag)
    elem.text = text


def build_terrain_xml(
    template_xml: Path, out_xml: Path, exile_names: list[str]
) -> None:
    """Build a 256-entry terrain table using Exile II names and custom art."""
    tree = ET.parse(template_xml)
    root = tree.getroot()
    template_blocks: dict[int, ET.Element] = {}
    blocks_by_name: dict[str, ET.Element] = {}
    for elem in root.findall("terrain"):
        terrain_id = int(elem.get("id", "-1"))
        template_blocks[terrain_id] = elem
        key = normalize_terrain_name(elem.findtext("name") or "")
        if key:
            blocks_by_name.setdefault(key, elem)

    new_root = ET.Element(root.tag, dict(root.attrib))
    for terrain_id in range(256):
        source = template_blocks.get(terrain_id)
        if source is None:
            raise ValueError(f"template terrain.xml has no terrain id {terrain_id}")

        if terrain_id >= len(exile_names):
            # Exile II only uses ids 0..231.  Preserve the unused BoE entries.
            block = copy.deepcopy(source)
            block.set("id", str(terrain_id))
            new_root.append(block)
            continue

        exile_name = exile_names[terrain_id]
        key = normalize_terrain_name(exile_name)
        named_source = blocks_by_name.get(key) if key else None
        if named_source is not None:
            source = named_source
        block = copy.deepcopy(source)
        block.set("id", str(terrain_id))

        name = exile_name or (source.findtext("name") or "")
        set_child_text(block, "name", name)
        set_child_text(block, "pic", str(1000 + terrain_id))
        set_child_text(block, "map", "-1")

        trim = "frills" if name in TRIM_FRILLS else "none"
        set_child_text(block, "trim", trim)
        set_child_text(block, "trim-for", "-1")
        set_child_text(block, "transform", "0")
        for editor in block.findall("editor"):
            for child in list(editor):
                if child.tag == "frill":
                    editor.remove(child)
        new_root.append(block)

    ET.indent(new_root, space="    ")
    out_xml.write_bytes(
        b'<?xml version="1.0" encoding="UTF-8" standalone="no" ?>\n'
        + ET.tostring(new_root, encoding="utf-8")
        + b"\n"
    )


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


def write_scenario_xml(out_dir: Path, data: ex2.Exile2Data) -> None:
    start_town = data.towns[START_TOWN]
    start_loc = start_town.start_locs[0]
    for x, y in start_town.start_locs:
        if (
            0 <= x < start_town.dim
            and 0 <= y < start_town.dim
            and start_town.terrain[x][y] == 0
        ):
            start_loc = (x, y)
            break

    sector_start = (24, 24)
    first_sector = data.outdoors[0]
    for y in range(1, OUTDOOR_DIM - 1):
        for x in range(1, OUTDOOR_DIM - 1):
            if first_sector.terrain[x][y] == 0:
                sector_start = (x, y)
                break
        else:
            continue
        break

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
    text += "    <intro-msg><![CDATA[Welcome to the converted Exile II world.  This is a work in progress: the maps are original, but specials, dialogue and the game-specific monster/item data are not converted yet.]]></intro-msg>\n"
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
    text += f'    <town-start x="{start_loc[0]}" y="{start_loc[1]}" />\n'
    text += '    <outdoor-start x="0" y="0" />\n'
    text += f'    <sector-start x="{sector_start[0]}" y="{sector_start[1]}" />\n'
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


def write_nop_spec(path: Path) -> None:
    path.write_text(
        _spec_node("nop", 0, (-1, -1, -1), (-1, -1, -1)),
        encoding="utf-8",
    )


def valid_rect(rect: tuple[int, int, int, int], dim: int) -> bool:
    top, left, bottom, right = rect
    return 0 <= top < bottom <= dim and 0 <= left < right <= dim


def write_town_map(
    out_dir: Path, town: ex2.TownRecord, signs: list[str]
) -> None:
    features: dict[tuple[int, int], list[str]] = {}

    def add(x: int, y: int, marker: str) -> None:
        if 0 <= x < town.dim and 0 <= y < town.dim:
            features.setdefault((x, y), []).append(marker)

    for i, (x, y) in enumerate(town.sign_locs):
        if i < len(signs) and signs[i]:
            add(x, y, f"!{i}")

    # Exile II and BoE both store the four start markers in N,E,S,W order.
    for marker, (x, y) in zip(("v", "<", "^", ">"), town.start_locs):
        add(x, y, marker)

    lines = []
    for y in range(town.dim):
        cells = []
        for x in range(town.dim):
            value = str(town.terrain[x][y])
            if (x, y) in features:
                value += "".join(features[(x, y)])
            cells.append(value)
        lines.append(",".join(cells))
    (out_dir / f"town{town.index}.map").write_text(
        "\n".join(lines) + "\n", encoding="utf-8"
    )


def write_town_xml(
    out_dir: Path, town: ex2.TownRecord, name: str, signs: list[str]
) -> None:
    dim = town.dim
    light = (
        LIGHT_NAMES[town.lighting_type]
        if 0 <= town.lighting_type < len(LIGHT_NAMES)
        else "lit"
    )
    text = xml_header("town", "2.0.0")
    text += f"  <size>{dim}</size>\n"
    text += f"  <name>{esc(name)}</name>\n"
    text += f"  <comment>Converted from Exile II town slot {town.index}.</comment>\n"
    text += (
        f'  <bounds top="3" left="3" bottom="{dim - 4}" right="{dim - 4}" />\n'
    )
    text += "  <difficulty>0</difficulty>\n"
    text += f"  <lighting>{light}</lighting>\n"
    # The engine requires a flags element even when no flags are converted.
    text += "  <flags>\n"
    text += "  </flags>\n"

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

    for i, sign_text in enumerate(signs):
        if sign_text:
            text += f'  <sign id="{i}">{esc(sign_text)}</sign>\n'

    text += "</town>\n"
    (out_dir / f"town{town.index}.xml").write_text(text, encoding="utf-8")


def write_talk_xml(out_dir: Path, town_index: int) -> None:
    text = xml_header("dialogue", "2.0.0") + "</dialogue>\n"
    (out_dir / f"talk{town_index}.xml").write_text(text, encoding="utf-8")


def write_outdoor_map(out_dir: Path, sector: ex2.OutdoorRecord) -> None:
    lines = []
    for y in range(OUTDOOR_DIM):
        cells = [str(sector.terrain[x][y]) for x in range(OUTDOOR_DIM)]
        lines.append(",".join(cells))
    basename = f"out{sector.index % OUT_WIDTH}~{sector.index // OUT_WIDTH}"
    (out_dir / f"{basename}.map").write_text(
        "\n".join(lines) + "\n", encoding="utf-8"
    )


def write_outdoor_xml(out_dir: Path, sector: ex2.OutdoorRecord) -> None:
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
    text += "</sector>\n"
    (out_dir / f"{basename}.xml").write_text(text, encoding="utf-8")


def convert(game_dir: Path, out_dir: Path, template_dir: Path) -> None:
    data = ex2.load_exile2(game_dir)

    if out_dir.exists():
        shutil.rmtree(out_dir)
    (out_dir / "towns").mkdir(parents=True)
    (out_dir / "out").mkdir()

    for name in ("items.xml", "monsters.xml"):
        shutil.copyfile(template_dir / name, out_dir / name)

    build_terrain_xml(
        template_dir / "terrain.xml", out_dir / "terrain.xml", data.terrain_names
    )
    tile_count = ex2g.build_terrain_sheets(
        game_dir, out_dir, data.terrain_pictures
    )

    write_header(out_dir, NUM_TOWNS)
    write_scenario_xml(out_dir, data)
    write_nop_spec(out_dir / "scenario.spec")

    for town in data.towns:
        town_text = data.town_texts[town.index]
        name = town_text.name or f"Town {town.index}"
        write_town_map(out_dir / "towns", town, town_text.signs)
        write_town_xml(out_dir / "towns", town, name, town_text.signs)
        write_nop_spec(out_dir / "towns" / f"town{town.index}.spec")
        write_talk_xml(out_dir / "towns", town.index)

    for sector in data.outdoors:
        write_outdoor_map(out_dir / "out", sector)
        write_outdoor_xml(out_dir / "out", sector)
        basename = f"out{sector.index % OUT_WIDTH}~{sector.index // OUT_WIDTH}"
        write_nop_spec(out_dir / "out" / f"{basename}.spec")

    print(
        f"Wrote {len(data.towns)} towns and {len(data.outdoors)} outdoor sectors "
        f"to {out_dir} ({tile_count} terrain tiles)."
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
