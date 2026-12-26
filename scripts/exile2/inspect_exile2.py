#!/usr/bin/env python3
"""Inspect the Exile II data files and verify their decoded layout.

    python3 scripts/exile2/inspect_exile2.py --game-dir /path/to/game
    python3 scripts/exile2/inspect_exile2.py --town 0 --sector 0
    python3 scripts/exile2/inspect_exile2.py --check

Without --check, the tool prints the record layouts and any requested town or
sector summaries. With --check, it reads every record and verifies the known
layout invariants and shipped-data anchors.
"""

from __future__ import annotations

import argparse
import sys
from pathlib import Path

import exile2_format as ex2


def print_layouts() -> None:
    print("TOWN.DAT layouts:")
    for layout in ex2.TOWN_LAYOUTS:
        print(
            f"  slots {layout.first:3d}..{layout.first + layout.count - 1:3d}: "
            f"record {layout.record_size:5d}, map {layout.dim:2d}x{layout.dim:2d}, "
            f"rects {layout.area_rect_count:2d}, descriptions {layout.area_desc_count:2d}"
        )
        print(
            f"    tail 0x{layout.terrain_offset:x}..0x{layout.map_b_end:x}: "
            f"terrain@0x{layout.terrain_offset:x}, rects@0x{layout.rect_offset:x}, "
            f"areas@0x{layout.area_offset:x}, map_b@0x{layout.map_b_offset:x}"
        )
    print(
        f"OUTDOOR.DAT: {ex2.OUTDOOR_RECORD_COUNT} records of "
        f"{ex2.OUTDOOR_RECORD_SIZE} bytes, {ex2.OUTDOOR_DIM}x{ex2.OUTDOOR_DIM} "
        f"x-major terrain (terrain[x][y]), metadata@0x{ex2.OUTDOOR_METADATA_OFFSET:x}"
    )


def print_exe_summary(data: ex2.Exile2Data) -> None:
    string_count = len(ex2.read_exe_string_pool(data.exe_bytes))
    print("EXILE2.EXE tables:")
    print(
        f"  string pool @0x{ex2.EXE_STRING_POOL_OFFSET:x}: "
        f"{string_count} strings"
    )
    print(
        f"  names: {len(data.terrain_names)} terrain, "
        f"{len(data.monster_names)} monster"
    )
    print(
        f"  terrain pictures @0x{ex2.TERRAIN_PICTURE_OFFSET:x}: "
        f"{len(data.terrain_pictures)} entries"
    )
    named_town_count = sum(bool(town.name) for town in data.town_texts)
    print(
        f"  town texts: {named_town_count} named of {len(data.town_texts)} towns"
    )


def _active_locations(locations: list[tuple[int, int]]) -> int:
    return sum(location != (0, 0) for location in locations)


def _terrain_sample(record: ex2.TownRecord | ex2.OutdoorRecord) -> list[int]:
    return [record.terrain[x][0] for x in range(16)]


def print_town(town: ex2.TownRecord) -> None:
    first_description = town.area_desc[0] if town.area_desc else ""
    creature_count = sum(creature.number != 0 for creature in town.creatures)
    item_count = sum(bool(item.full_name) for item in town.items)
    print(f"\nTown {town.index}: {town.dim}x{town.dim}, lighting {town.lighting_type}")
    print(f"  first area description: {first_description!r}")
    print(f"  creatures: {creature_count} used of {len(town.creatures)}")
    print(f"  items: {item_count} non-empty of {len(town.items)}")
    print(f"  start locations (N,E,S,W): {town.start_locs}")
    print(f"  exit specs (N,E,S,W): {town.exit_specs}")
    print(f"  in-town rect (left,top,right,bottom): {town.in_town_rect}")
    print(
        f"  special count: {_active_locations(town.special_locs)} of "
        f"{len(town.special_locs)}"
    )
    print(f"  sign count: {_active_locations(town.sign_locs)} of {len(town.sign_locs)}")
    print(f"  terrain sample (row y=0, first 16 x): {_terrain_sample(town)}")


def print_sector(sector: ex2.OutdoorRecord) -> None:
    first_description = sector.area_desc[0] if sector.area_desc else ""
    print(
        f"\nOutdoor sector {sector.index}: {ex2.OUTDOOR_DIM}x{ex2.OUTDOOR_DIM}, "
        f"name {sector.name!r}"
    )
    print(f"  first area description: {first_description!r}")
    print(
        f"  special count: {_active_locations(sector.special_locs)} of "
        f"{len(sector.special_locs)}"
    )
    print(
        f"  exit count: {_active_locations(sector.exit_locs)} of "
        f"{len(sector.exit_locs)}"
    )
    print(
        f"  sign count: {_active_locations(sector.sign_locs)} of "
        f"{len(sector.sign_locs)}"
    )
    print(f"  terrain sample (row y=0, first 16 x): {_terrain_sample(sector)}")


def _require(condition: bool, message: str) -> None:
    if not condition:
        raise ValueError(message)


def _check_location(
    location: tuple[int, int], dim: int, label: str, nonzero_only: bool
) -> None:
    if nonzero_only and location == (0, 0):
        return
    x, y = location
    _require(
        0 <= x < dim and 0 <= y < dim,
        f"{label} out of bounds: {location} for map dimension {dim}",
    )


def _check_specials(
    locations: list[tuple[int, int]],
    ids: list[int],
    dim: int,
    label: str,
    check_bounds: bool,
) -> None:
    _require(len(locations) == len(ids), f"{label}: special location/id length mismatch")
    for i, (location, special_id) in enumerate(zip(locations, ids)):
        _require(
            (special_id != 0) == (location != (0, 0)),
            f"{label}: special id/location mismatch at slot {i}: "
            f"id {special_id}, location {location}",
        )
        if check_bounds:
            _check_location(location, dim, f"{label} special location {i}", True)


def _check_rects(
    rects: list[tuple[int, int, int, int]],
    dim: int,
    description_count: int,
    label: str,
    check_unused_zero: bool,
) -> None:
    for i, rect in enumerate(rects):
        top, left, bottom, right = rect
        if any(rect):
            _require(
                0 <= top <= bottom < dim and 0 <= left <= right < dim,
                f"{label} rect {i} out of bounds or inverted: {rect} "
                f"for map dimension {dim}",
            )
        if check_unused_zero and i >= description_count:
            _require(
                not any(rect),
                f"{label} unused rect {i} is nonzero: {rect}",
            )


def _check_string_bytes(raw: bytes, label: str) -> None:
    for i, value in enumerate(raw):
        _require(
            value == 0 or 32 <= value <= 126,
            f"{label} contains non-printable/non-ASCII byte 0x{value:02x} at {i}",
        )


def _check_raw_strings(data: ex2.Exile2Data) -> None:
    for town in data.towns:
        layout = ex2.layout_for_town(town.index)
        base = ex2.town_record_offset(town.index)
        rec = data.town_bytes[base : base + layout.record_size]
        for i in range(layout.area_desc_count):
            start = layout.area_offset + i * 30
            _check_string_bytes(
                rec[start : start + 30], f"town {town.index} area description {i}"
            )

    for sector in data.outdoors:
        base = sector.index * ex2.OUTDOOR_RECORD_SIZE
        rec = data.outdoor_bytes[base : base + ex2.OUTDOOR_RECORD_SIZE]
        meta = ex2.OUTDOOR_METADATA_OFFSET
        for i in range(ex2.OUTDOOR_AREA_COUNT):
            start = meta + ex2.OUTDOOR_META_AREA_DESC + i * ex2.OUTDOOR_STRING_WIDTH
            _check_string_bytes(
                rec[start : start + ex2.OUTDOOR_STRING_WIDTH],
                f"outdoor sector {sector.index} area description {i}",
            )
        start = meta + ex2.OUTDOOR_META_NAME
        _check_string_bytes(
            rec[start : start + ex2.OUTDOOR_STRING_WIDTH],
            f"outdoor sector {sector.index} name",
        )


def _check_layout_constants() -> None:
    _require(
        sum(layout.count for layout in ex2.TOWN_LAYOUTS) == ex2.TOWN_RECORD_COUNT,
        "town layout class counts do not total 130",
    )
    _require(
        sum(layout.count * layout.record_size for layout in ex2.TOWN_LAYOUTS)
        == ex2.TOWN_DAT_SIZE,
        "town record sizes do not total TOWN.DAT size",
    )
    for layout in ex2.TOWN_LAYOUTS:
        _require(
            layout.map_b_end == layout.record_size,
            f"town layout at slot {layout.first} has inconsistent tail size",
        )
    _require(
        ex2.OUTDOOR_GRID_WIDTH * ex2.OUTDOOR_GRID_HEIGHT == ex2.OUTDOOR_RECORD_COUNT,
        "outdoor grid dimensions do not total 56 sectors",
    )
    _require(
        ex2.OUTDOOR_RECORD_COUNT * ex2.OUTDOOR_RECORD_SIZE == ex2.OUTDOOR_DAT_SIZE,
        "outdoor record sizes do not total OUTDOOR.DAT size",
    )
    _require(
        ex2.OUTDOOR_METADATA_OFFSET == ex2.OUTDOOR_DIM * ex2.OUTDOOR_DIM,
        "outdoor metadata does not follow the terrain map",
    )


def _check_exe_tables(data: ex2.Exile2Data) -> None:
    _require(
        len(data.exe_bytes) == ex2.EXILE2_EXE_SIZE,
        f"EXILE2.EXE has size {len(data.exe_bytes)}, expected {ex2.EXILE2_EXE_SIZE}",
    )
    strings = ex2.read_exe_string_pool(data.exe_bytes)
    _require(
        len(strings) == ex2.EXE_STRING_COUNT,
        f"EXE string pool has {len(strings)} strings, expected {ex2.EXE_STRING_COUNT}",
    )
    _require(
        len(data.terrain_names) == ex2.TERRAIN_NAME_COUNT,
        f"terrain name count is {len(data.terrain_names)}, "
        f"expected {ex2.TERRAIN_NAME_COUNT}",
    )
    _require(
        len(data.monster_names) == ex2.MONSTER_NAME_COUNT,
        f"monster name count is {len(data.monster_names)}, "
        f"expected {ex2.MONSTER_NAME_COUNT}",
    )
    # Terrain ids 119..121 have empty names in the shipped EXE; every
    # non-empty string must still be printable ASCII.
    for label, names in (
        ("string pool", strings),
        ("terrain names", data.terrain_names),
        ("monster names", data.monster_names),
    ):
        for index, name in enumerate(names):
            _require(
                all(32 <= ord(char) <= 126 for char in name),
                f"{label} {index} is not printable ASCII: {name!r}",
            )

    terrain_anchors = {
        0: "Ground",
        1: "Pit",
        2: "Wall",
        76: "Floor",
        146: "Bonfire",
        177: "Ground",
        180: "Water",
        187: "Lava",
        190: "Crumbly wall",
        221: "Portal",
        231: "Ground",
    }
    for index, expected in terrain_anchors.items():
        _require(
            data.terrain_names[index] == expected,
            f"terrain name anchor {index} failed: {data.terrain_names[index]!r}",
        )
    monster_anchors = {0: "null", 1: "Merchant", 32: "Goblin", 168: "Official"}
    for index, expected in monster_anchors.items():
        _require(
            data.monster_names[index] == expected,
            f"monster name anchor {index} failed: {data.monster_names[index]!r}",
        )

    pictures = data.terrain_pictures
    _require(
        len(pictures) == ex2.TERRAIN_PICTURE_COUNT,
        f"terrain picture count is {len(pictures)}, "
        f"expected {ex2.TERRAIN_PICTURE_COUNT}",
    )
    for terrain_id in range(ex2.TERRAIN_NAME_COUNT):
        picture = pictures[terrain_id]
        _require(
            picture <= ex2.TERRAIN_STATIC_TILE_MAX
            or ex2.TERRAIN_ANIM_BASE
            <= picture
            < ex2.TERRAIN_ANIM_BASE + ex2.TERRAIN_ANIM_STRIP_COUNT,
            f"terrain {terrain_id} has invalid picture value {picture}",
        )
    animated_ids = {
        terrain_id
        for terrain_id in range(ex2.TERRAIN_NAME_COUNT)
        if ex2.TERRAIN_ANIM_BASE
        <= pictures[terrain_id]
        < ex2.TERRAIN_ANIM_BASE + ex2.TERRAIN_ANIM_STRIP_COUNT
    }
    expected_animated_ids = {
        146, 180, 181, 182, 183, 184, 185, 186, 187, 188, 221, 222
    }
    _require(
        animated_ids == expected_animated_ids,
        f"animated terrain ids are {sorted(animated_ids)}, "
        f"expected {sorted(expected_animated_ids)}",
    )
    picture_anchors = {0: 0, 1: 99, 2: 158, 180: 250, 187: 257, 221: 259, 231: 0}
    for terrain_id, expected in picture_anchors.items():
        _require(
            pictures[terrain_id] == expected,
            f"terrain picture anchor {terrain_id} failed: {pictures[terrain_id]}",
        )


def _check_special_nodes(data: ex2.Exile2Data) -> None:
    nodes = data.special_nodes
    _require(len(nodes) == 730, f"expected 730 special nodes, got {len(nodes)}")
    message_anchors = {
        0: "Beneath one of the barrels",
        119: "This small, dusty barracks",
        120: "Before you is a shallow, clear pool",
    }
    for index, prefix in message_anchors.items():
        _require(
            any(message.startswith(prefix) for message in nodes[index]["messages"]),
            f"special node {index} message anchor failed: {nodes[index]!r}",
        )
    _require(
        nodes[120]["buttons"] == ["Leave", "Kneel"],
        f"special node 120 buttons anchor failed: {nodes[120]['buttons']!r}",
    )


def _check_town_texts(data: ex2.Exile2Data) -> None:
    _require(
        len(data.town_texts) == ex2.TOWN_RECORD_COUNT,
        f"expected 130 town text records, got {len(data.town_texts)}",
    )
    named_count = sum(bool(town.name) for town in data.town_texts)
    _require(named_count == 119, f"expected 119 named towns, got {named_count}")
    unnamed_indices = [town.index for town in data.town_texts if not town.name]
    expected_unnamed = [17, 18, 19, 68, 69, 84, 118, 119, 120, 128, 129]
    _require(
        unnamed_indices == expected_unnamed,
        f"unnamed town indices are {unnamed_indices}, expected {expected_unnamed}",
    )

    name_anchors = {
        0: "Nephilim Castle",
        1: "Formello",
        5: "Cotra",
        11: "Dharmon",
        41: "Fort Duvno",
        51: "Harston",
        62: "Kothtar",
        70: "Fort Ganrick",
        127: "Peculiar Cave",
    }
    for index, expected in name_anchors.items():
        _require(
            data.town_texts[index].name == expected,
            f"town name anchor {index} failed: {data.town_texts[index].name!r}",
        )

    for town in data.town_texts:
        _require(
            len(town.signs) == ex2.TOWN_SIGN_COUNT,
            f"town {town.index} has {len(town.signs)} sign texts, "
            f"expected {ex2.TOWN_SIGN_COUNT}",
        )
        values = [("name", town.name)] + [
            (f"sign {slot}", sign) for slot, sign in enumerate(town.signs)
        ]
        for label, value in values:
            _require(
                all(32 <= ord(char) <= 126 for char in value),
                f"town {town.index} {label} is not printable ASCII: {value!r}",
            )

    for town in data.towns:
        town_text = data.town_texts[town.index]
        for slot, location in enumerate(town.sign_locs):
            _require(
                bool(town_text.signs[slot]) == (location != (0, 0)),
                f"town {town.index} sign {slot} text/location mismatch: "
                f"text {town_text.signs[slot]!r}, location {location}",
            )

    sign_anchors = {
        (1, 0): "A brass plaque reads:    Jen and Ken's Stockyard   Fine provisions of all sorts",
        (11, 1): "Some words on this sign have been painted over, and the words ~Gone east!~ are written underneath.",
        (70, 5): "The sign says:     Storage",
    }
    for (town_index, slot), expected in sign_anchors.items():
        actual = data.town_texts[town_index].signs[slot]
        _require(
            actual == expected,
            f"town {town_index} sign {slot} anchor failed: {actual!r}",
        )
    _require(
        "Storage Bay #1" in data.town_texts[11].signs[5],
        f"town 11 sign 5 anchor failed: {data.town_texts[11].signs[5]!r}",
    )
    fort_sign = data.town_texts[41].signs[0]
    _require(
        fort_sign.startswith("There is a wooden sign on the wall:")
        and "Walner the Mage" in fort_sign,
        f"town 41 sign 0 anchor failed: {fort_sign!r}",
    )
    _require(
        ex2.decode_game_text("a~b#c^d\te") == 'a"b\rc@d e',
        "decode_game_text control-character conversion failed",
    )


def _check_town_objects(data: ex2.Exile2Data) -> None:
    creature_count = 0
    item_count = 0
    for town in data.towns:
        label = f"town {town.index}"
        _require(
            len(town.creatures) == ex2.TOWN_CREATURE_COUNT,
            f"{label}: expected 80 creature records, got {len(town.creatures)}",
        )
        _require(
            len(town.items) == ex2.TOWN_ITEM_COUNT,
            f"{label}: expected 24 item records, got {len(town.items)}",
        )
        for i, creature in enumerate(town.creatures):
            if creature.number == 0:
                continue
            creature_count += 1
            _require(
                1 <= creature.number <= 168,
                f"{label} creature {i} has invalid monster number {creature.number}",
            )
            _check_location(
                (creature.x, creature.y), town.dim, f"{label} creature {i}", False
            )
        for i, item in enumerate(town.items):
            if not item.full_name:
                continue
            item_count += 1
            _check_location(
                (item.x, item.y), town.dim, f"{label} item {i}", False
            )

    _require(
        creature_count == 4300,
        f"used creature record count is {creature_count}, expected 4300",
    )
    _require(
        item_count == 1341,
        f"non-empty item record count is {item_count}, expected 1341",
    )
    first_item = data.towns[41].items[0]
    _require(
        (first_item.full_name, first_item.x, first_item.y) == ("Stone Mace", 33, 18),
        "town 41 item 0 anchor failed: "
        f"{(first_item.full_name, first_item.x, first_item.y)!r}",
    )


def check_exile2(data: ex2.Exile2Data) -> None:
    """Verify all record invariants and the known shipped-data anchors."""
    _check_layout_constants()
    _check_exe_tables(data)
    _check_special_nodes(data)
    _require(len(data.towns) == ex2.TOWN_RECORD_COUNT, "expected 130 town records")
    _require(len(data.outdoors) == ex2.OUTDOOR_RECORD_COUNT, "expected 56 outdoor records")
    _require(
        len(data.town_bytes) == ex2.TOWN_DAT_SIZE,
        f"TOWN.DAT has size {len(data.town_bytes)}, expected {ex2.TOWN_DAT_SIZE}",
    )
    _require(
        len(data.outdoor_bytes) == ex2.OUTDOOR_DAT_SIZE,
        f"OUTDOOR.DAT has size {len(data.outdoor_bytes)}, expected {ex2.OUTDOOR_DAT_SIZE}",
    )
    _check_town_texts(data)
    _check_town_objects(data)

    for town in data.towns:
        layout = ex2.layout_for_town(town.index)
        label = f"town {town.index}"
        _require(town.dim == layout.dim, f"{label}: incorrect map dimension")
        _require(
            len(town.terrain) == town.dim
            and all(len(row) == town.dim for row in town.terrain),
            f"{label}: terrain is not {town.dim}x{town.dim}",
        )
        _require(
            len(town.map_b) == town.dim and all(len(row) == town.dim for row in town.map_b),
            f"{label}: second map is not {town.dim}x{town.dim}",
        )
        _require(
            all(value <= 255 for row in town.terrain for value in row),
            f"{label}: terrain value exceeds 255",
        )
        _require(
            all(
                value < ex2.TERRAIN_NAME_COUNT
                for row in town.terrain
                for value in row
            ),
            f"{label}: terrain id lacks a name and picture "
            f"(must be < {ex2.TERRAIN_NAME_COUNT})",
        )
        _check_specials(
            town.special_locs, town.special_ids, town.dim, label, check_bounds=True
        )
        for i, location in enumerate(town.wandering_locs):
            _check_location(location, town.dim, f"{label} wandering location {i}", True)
        for i, location in enumerate(town.sign_locs):
            _check_location(location, town.dim, f"{label} sign location {i}", True)
        for i, location in enumerate(town.start_locs):
            _check_location(location, town.dim, f"{label} start location {i}", False)
        _require(
            len(town.exit_specs) == 4,
            f"{label}: expected four exit specs, got {town.exit_specs}",
        )
        for i, spec in enumerate(town.exit_specs):
            _require(
                0 <= spec < len(data.special_nodes),
                f"{label} exit spec {i} out of range: {spec}",
            )
        top = town.in_town_rect[1]
        left = town.in_town_rect[0]
        bottom = town.in_town_rect[3]
        right = town.in_town_rect[2]
        _require(
            0 <= top < bottom <= town.dim and 0 <= left < right <= town.dim,
            f"{label}: invalid converted BoE bounds "
            f"{(top, left, bottom, right)} for dim {town.dim}",
        )
        _require(
            town.lighting_type in (0, 1, 2),
            f"{label}: invalid lighting type {town.lighting_type}",
        )
        _check_rects(
            town.area_rects,
            town.dim,
            layout.area_desc_count,
            label,
            check_unused_zero=True,
        )

    active_exit_count = 0
    zero_dest_exit_count = 0
    ground_exit_count = 0
    active_sign_count = 0
    outdoor_exit_terrains = {171, 172, 173, 174, 175, 176, 177, 178, 179}
    for sector in data.outdoors:
        label = f"outdoor sector {sector.index}"
        _require(
            len(sector.terrain) == ex2.OUTDOOR_DIM
            and all(len(row) == ex2.OUTDOOR_DIM for row in sector.terrain),
            f"{label}: terrain is not 48x48",
        )
        _require(
            all(value <= 255 for row in sector.terrain for value in row),
            f"{label}: terrain value exceeds 255",
        )
        _require(
            all(
                value < ex2.TERRAIN_NAME_COUNT
                for row in sector.terrain
                for value in row
            ),
            f"{label}: terrain id lacks a name and picture "
            f"(must be < {ex2.TERRAIN_NAME_COUNT})",
        )
        _check_specials(
            sector.special_locs,
            sector.special_ids,
            ex2.OUTDOOR_DIM,
            label,
            check_bounds=False,
        )
        _check_rects(
            sector.area_rects,
            ex2.OUTDOOR_DIM,
            ex2.OUTDOOR_AREA_COUNT,
            label,
            check_unused_zero=False,
        )
        _require(
            len(sector.exit_locs) == ex2.OUTDOOR_EXIT_COUNT
            and len(sector.exit_dests) == ex2.OUTDOOR_EXIT_COUNT
            and len(sector.sign_locs) == ex2.OUTDOOR_SIGN_COUNT
            and len(sector.sign_texts) == ex2.OUTDOOR_SIGN_COUNT,
            f"{label}: incorrect exit or sign field length",
        )
        for slot, (location, destination) in enumerate(
            zip(sector.exit_locs, sector.exit_dests)
        ):
            _check_location(
                location, ex2.OUTDOOR_DIM, f"{label} exit location {slot}", True
            )
            _require(
                0 <= destination <= 127,
                f"{label} exit {slot} destination out of range: {destination}",
            )
            if location == (0, 0):
                continue
            active_exit_count += 1
            if destination == 0:
                zero_dest_exit_count += 1
            terrain_id = sector.terrain[location[0]][location[1]]
            if terrain_id == 177:
                ground_exit_count += 1
            else:
                _require(
                    terrain_id in outdoor_exit_terrains,
                    f"{label} exit {slot} has unexpected terrain {terrain_id} "
                    f"at {location}",
                )
        for slot, (location, text) in enumerate(
            zip(sector.sign_locs, sector.sign_texts)
        ):
            _check_location(
                location, ex2.OUTDOOR_DIM, f"{label} sign location {slot}", True
            )
            _require(
                bool(text) == (location != (0, 0)),
                f"{label} sign {slot} text/location mismatch: "
                f"text {text!r}, location {location}",
            )
            _require(
                all(32 <= ord(char) <= 126 for char in text),
                f"{label} sign {slot} is not printable ASCII: {text!r}",
            )
            if location == (0, 0):
                continue
            active_sign_count += 1
            terrain_id = sector.terrain[location[0]][location[1]]
            _require(
                terrain_id in (164, 166),
                f"{label} sign {slot} has unexpected terrain {terrain_id} "
                f"at {location}",
            )

    _require(
        active_exit_count == 100,
        f"active outdoor exit count is {active_exit_count}, expected 100",
    )
    _require(
        zero_dest_exit_count == 2,
        f"active outdoor exits with destination 0 total {zero_dest_exit_count}, "
        "expected 2",
    )
    _require(
        ground_exit_count == 9,
        f"active outdoor exits on Ground total {ground_exit_count}, expected 9",
    )
    _require(
        active_sign_count == 64,
        f"active outdoor sign count is {active_sign_count}, expected 64",
    )

    _check_raw_strings(data)

    town0 = data.towns[0]
    town1 = data.towns[1]
    town20 = data.towns[20]
    town41 = data.towns[41]
    _require(
        town41.terrain[14][28] == 68,
        f"town 41 terrain anchor failed: {town41.terrain[14][28]}",
    )
    _require(
        (26, 7, 29, 13) in town41.area_rects,
        f"town 41 Walner the Sage rect anchor failed: {town41.area_rects}",
    )
    _require(
        (5, 25, 9, 29) in town41.area_rects,
        f"town 41 Rorik's Rations rect anchor failed: {town41.area_rects}",
    )
    _require(
        town0.area_desc[0] == "Goblin Quarters",
        f"town 0 area description anchor failed: {town0.area_desc[0]!r}",
    )
    _require(
        town20.area_desc[0] == "Warehouse Storeroom",
        f"town 20 area description anchor failed: {town20.area_desc[0]!r}",
    )
    _require(
        town1.start_locs == [(32, 4), (59, 32), (32, 59), (4, 32)],
        f"town 1 start location anchor failed: {town1.start_locs}",
    )
    _require(
        town41.in_town_rect == (3, 3, 44, 44),
        f"town 41 in-town rect anchor failed: {town41.in_town_rect}",
    )
    _require(
        town41.exit_specs == [0, 0, 0, 0],
        f"town 41 exit specs anchor failed: {town41.exit_specs}",
    )
    _require(
        data.towns[15].exit_specs == [0, 0, 8, 0],
        f"town 15 exit specs anchor failed: {data.towns[15].exit_specs}",
    )
    _require(
        data.towns[16].in_town_rect == (0, 0, 60, 63),
        f"town 16 in-town rect anchor failed: {data.towns[16].in_town_rect}",
    )
    _require(
        town0.lighting_type in (0, 1, 2),
        f"town 0 lighting anchor failed: {town0.lighting_type}",
    )

    sector0 = data.outdoors[0]
    sector1 = data.outdoors[1]
    sector2 = data.outdoors[2]
    _require(
        (sector0.exit_locs[0], sector0.exit_dests[0]) == ((5, 3), 16),
        f"outdoor sector 0 exit 0 anchor failed: "
        f"{sector0.exit_locs[0]}, {sector0.exit_dests[0]}",
    )
    _require(
        sector0.terrain[5][3] == 171,
        f"outdoor sector 0 terrain anchor failed: {sector0.terrain[5][3]}",
    )
    _require(
        sector0.name == "Very Deep in Empire Lands",
        f"outdoor sector 0 name anchor failed: {sector0.name!r}",
    )
    _require(
        sector0.area_desc[0] == "Bridge to Garzahd's Castle",
        f"outdoor sector 0 area description anchor failed: {sector0.area_desc[0]!r}",
    )
    _require(
        sector0.area_rects[0] == (2, 2, 6, 9),
        f"outdoor sector 0 rect anchor failed: {sector0.area_rects[0]}",
    )
    _require(
        sector1.sign_locs[0] == (24, 23),
        f"outdoor sector 1 sign 0 location anchor failed: {sector1.sign_locs[0]}",
    )
    _require(
        sector1.terrain[24][23] == 164,
        f"outdoor sector 1 sign 0 terrain anchor failed: "
        f"{sector1.terrain[24][23]}",
    )
    _require(
        sector1.sign_texts[0]
        == "The sign reads:    Staging Point D - 15 mi. w.    Khoth's Plains - 17 mi. n.",
        f"outdoor sector 1 sign 0 text anchor failed: {sector1.sign_texts[0]!r}",
    )
    _require(
        sector2.name == "Northern Islands",
        f"outdoor sector 2 name anchor failed: {sector2.name!r}",
    )


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--game-dir", type=Path, default=ex2.DEFAULT_GAME_DIR)
    parser.add_argument("--town", type=int, help="Print this town slot")
    parser.add_argument("--sector", type=int, help="Print this outdoor sector")
    parser.add_argument("--check", action="store_true", help="Check every record and anchor")
    args = parser.parse_args(argv)

    try:
        data = ex2.load_exile2(args.game_dir)
        if args.check:
            check_exile2(data)
            class_counts = ", ".join(
                f"{layout.count} slots {layout.first}..{layout.first + layout.count - 1}"
                for layout in ex2.TOWN_LAYOUTS
            )
            print(
                f"Checked 130 towns ({class_counts}) and 56 outdoor sectors; "
                "all layout and anchor checks passed."
            )
            return 0

        print_layouts()
        print_exe_summary(data)
        print(f"\nLoaded {len(data.towns)} towns and {len(data.outdoors)} outdoor sectors.")
        if args.town is not None:
            if not 0 <= args.town < len(data.towns):
                raise ValueError(f"town index out of range: {args.town}")
            print_town(data.towns[args.town])
        if args.sector is not None:
            if not 0 <= args.sector < len(data.outdoors):
                raise ValueError(f"outdoor sector index out of range: {args.sector}")
            print_sector(data.outdoors[args.sector])
    except (OSError, ValueError) as exc:
        print(f"inspect_exile2: error: {exc}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
