#!/usr/bin/env python3
"""Readers for the Exile II EXILE2.EXE, TOWN.DAT, and OUTDOOR.DAT files.

EXILE2.EXE contains a sequential NUL-terminated ASCII string pool at
0x6b200 and a 256-entry little-endian terrain picture table at 0x19e00.
The offsets below are verified from EXILE2.EXE, including the town loaders
FUN_10a8_1375, FUN_10a8_143f, and FUN_10a8_15f5, the byte-swap helper
FUN_10a8_1321, and the outdoor loader FUN_10a8_271b. Multi-byte numeric
fields in the DAT files are big-endian on disk. Terrain maps are x-major
and are exposed as terrain[x][y].

TOWN.DAT contains 130 records in three classes:

    slots   0.. 19: 0x2ea4 bytes, 64x64 map, 16 area rects, 12 descriptions
    slots  20.. 69: 0x2048 bytes, 48x48 map, 12 area rects, 10 descriptions
    slots  70..129: 0x11d4 bytes, 24x24 map,  4 area rects,  4 descriptions

Each record has a 0xcbc-byte prefix followed by terrain, area rects,
descriptions, and a second map. The prefix fields exposed here are the 80
14-byte creature records at 0x000, the wandering monster lists and locations,
special locations and ids, sign locations, lighting, start locations, exit
specs and the in-town rectangle, and the 24 80-byte item slots at 0x522..0xca2. The 26
trailer bytes at 0xca2..0xcbc are deferred and are not included in TownRecord.

Area rectangle words on disk are (top, left, bottom, right), matching the
BoE/Exile record order. Area descriptions and the second map follow the
rectangles; the second map is raw and its semantics are undecoded in this
slice.

OUTDOOR.DAT contains 56 fixed-size 0xc10-byte records in an 8 by 7 grid.
Record index is y * 8 + x. Each record starts with a 48x48 x-major terrain
map, exposed as terrain[x][y]. The fields decoded from metadata are special
locations and ids, area rects, area descriptions, exit/town-entrance locations
and destinations, the sector name, and sign locations. Outdoor sign texts are
read from EXILE2.EXE RT_STRING resources. Other metadata, including object
records, is left undecoded; only the verified offsets listed here are used.
"""

from __future__ import annotations

import re
import struct
from dataclasses import dataclass
from pathlib import Path


# ---------------------------------------------------------------------------
# Basic helpers
# ---------------------------------------------------------------------------


def be16(data: bytes, offset: int) -> int:
    """Read an unsigned big-endian 16-bit integer."""
    return struct.unpack_from(">H", data, offset)[0]


def c_string(raw: bytes) -> str:
    """Decode a NUL-padded fixed-width ASCII string."""
    return raw.split(b"\0", 1)[0].decode("ascii", errors="replace")


def _loc(data: bytes, offset: int) -> tuple[int, int]:
    return data[offset], data[offset + 1]


def _locations(data: bytes, offset: int, count: int) -> list[tuple[int, int]]:
    return [_loc(data, offset + i * 2) for i in range(count)]


def _rects(data: bytes, offset: int, count: int) -> list[tuple[int, int, int, int]]:
    rects = []
    for i in range(count):
        p = offset + i * 8
        top = be16(data, p)
        left = be16(data, p + 2)
        bottom = be16(data, p + 4)
        right = be16(data, p + 6)
        rects.append((top, left, bottom, right))
    return rects


def _map(data: bytes, offset: int, dim: int) -> list[list[int]]:
    return [
        [data[offset + x * dim + y] for y in range(dim)]
        for x in range(dim)
    ]


def _require_min_size(data: bytes, expected: int, name: str) -> None:
    if len(data) < expected:
        raise ValueError(
            f"{name} is too short: expected at least {expected} bytes, "
            f"got {len(data)}"
        )


# ---------------------------------------------------------------------------
# EXILE2.EXE tables
# ---------------------------------------------------------------------------


# Extracted EXILE2.EXE size and table locations verified from the shipped EXE
# and Ghidra segments 1020 and 1120.
EXILE2_EXE_SIZE = 3246592
EXE_STRING_POOL_OFFSET = 0x6B200
EXE_STRING_COUNT = 454
TERRAIN_NAME_COUNT = 232
MONSTER_NAME_COUNT = 169
TERRAIN_PICTURE_OFFSET = 0x19E00
TERRAIN_PICTURE_COUNT = 256
TERRAIN_STATIC_TILE_MAX = 164
TERRAIN_ANIM_BASE = 250
TERRAIN_ANIM_STRIP_COUNT = 10

# Exile II's 256-entry terrain movement/obstacle class table lives in the
# initialized data segment (file offset below). Values are the original
# engine's obstruction classes: 0/2 clear, 1 secret/transparent wall,
# 3 blocks movement, 4 blocks movement and missiles, 5 blocks movement and
# sight, 9 unused.
TERRAIN_FLAGS_OFFSET = 0x51F60
TERRAIN_FLAGS_COUNT = 256
TERRAIN_FLAGS_ANCHORS = {
    0: 0,
    2: 5,
    4: 1,
    21: 1,
    22: 5,
    26: 0,
    27: 4,
    76: 0,
    180: 3,
    181: 0,
    187: 2,
    189: 4,
    207: 5,
}

# NE executable resource layout, verified from EXILE2.EXE. RT_STRING blocks
# use the Windows LoadString id mapping (resource id - 1) * 16 + slot.
NE_HEADER_POINTER_OFFSET = 0x3C
NE_RESOURCE_TABLE_OFFSET = 0x24
NE_RESOURCE_MASK = 0x7FFF
NE_RT_STRING = 6
NE_RESOURCE_ENTRY_SIZE = 12
NE_STRING_SLOT_COUNT = 16
INTRO_STRING_ID = 815

# TERRAIN.BMP is a 15 by 11 sheet of 28x36 tiles. Picture values <=164 are
# static tile indices. Values 250..259 select four-frame strips in ANIM.BMP:
# strip = value - 250, and frame 0 is at x=(strip//6)*112, y=(strip%6)*36.
TERRAIN_SHEET_COLUMNS = 15
TERRAIN_SHEET_ROWS = 11


def read_exe_string_pool(exe_data: bytes) -> list[str]:
    """Read the 454 sequential NUL-terminated ASCII strings in EXILE2.EXE."""
    _require_min_size(exe_data, EXE_STRING_POOL_OFFSET + 1, "EXILE2.EXE string pool")
    strings = []
    offset = EXE_STRING_POOL_OFFSET
    for index in range(EXE_STRING_COUNT):
        end = exe_data.find(b"\0", offset)
        if end < 0:
            raise ValueError(
                f"EXILE2.EXE string pool string {index} is not NUL-terminated"
            )
        raw = exe_data[offset:end]
        try:
            value = raw.decode("ascii")
        except UnicodeDecodeError as exc:
            raise ValueError(
                f"EXILE2.EXE string pool string {index} is not ASCII"
            ) from exc
        strings.append(value)
        offset = end + 1
    return strings


def read_ne_string_resources(exe_data: bytes) -> dict[int, str]:
    """Read Windows LoadString ids from the EXE's NE RT_STRING resources."""
    _require_min_size(
        exe_data, NE_HEADER_POINTER_OFFSET + 4, "EXILE2.EXE NE header pointer"
    )
    ne_header = struct.unpack_from("<I", exe_data, NE_HEADER_POINTER_OFFSET)[0]
    _require_min_size(
        exe_data, ne_header + 2, f"EXILE2.EXE NE header at 0x{ne_header:x}"
    )
    if exe_data[ne_header : ne_header + 2] != b"NE":
        raise ValueError(
            f"EXILE2.EXE has invalid NE signature at 0x{ne_header:x}: "
            f"{exe_data[ne_header : ne_header + 2]!r}"
        )

    table_offset_field = ne_header + NE_RESOURCE_TABLE_OFFSET
    _require_min_size(
        exe_data, table_offset_field + 2, "EXILE2.EXE NE resource table offset"
    )
    resource_table_offset = struct.unpack_from("<H", exe_data, table_offset_field)[0]
    table_offset = ne_header + resource_table_offset
    _require_min_size(exe_data, table_offset + 2, "EXILE2.EXE NE resource table")
    align_shift = struct.unpack_from("<H", exe_data, table_offset)[0]

    strings: dict[int, str] = {}
    cursor = table_offset + 2
    while True:
        _require_min_size(
            exe_data, cursor + 2, "EXILE2.EXE NE resource type or terminator"
        )
        resource_type = struct.unpack_from("<H", exe_data, cursor)[0]
        if resource_type == 0:
            break
        _require_min_size(
            exe_data, cursor + 8, "EXILE2.EXE NE resource group header"
        )
        count = struct.unpack_from("<H", exe_data, cursor + 2)[0]
        entries_offset = cursor + 8
        entries_end = entries_offset + count * NE_RESOURCE_ENTRY_SIZE
        _require_min_size(
            exe_data, entries_end, "EXILE2.EXE NE resource group entries"
        )

        if (resource_type & NE_RESOURCE_MASK) == NE_RT_STRING:
            for entry_index in range(count):
                entry_offset = entries_offset + entry_index * NE_RESOURCE_ENTRY_SIZE
                file_offset, file_length, _, resource_id = struct.unpack_from(
                    "<HHHH", exe_data, entry_offset
                )
                data_offset = file_offset << align_shift
                data_length = file_length << align_shift
                actual_id = resource_id & NE_RESOURCE_MASK
                if actual_id == 0:
                    raise ValueError("EXILE2.EXE RT_STRING resource has id 0")
                if data_offset > len(exe_data) or data_length > len(exe_data) - data_offset:
                    raise ValueError(
                        f"EXILE2.EXE RT_STRING resource {actual_id} data at "
                        f"0x{data_offset:x} with length {data_length} is outside the file"
                    )

                block = exe_data[data_offset : data_offset + data_length]
                block_offset = 0
                for slot in range(NE_STRING_SLOT_COUNT):
                    if block_offset == len(block):
                        break
                    length = block[block_offset]
                    block_offset += 1
                    if length > len(block) - block_offset:
                        raise ValueError(
                            f"EXILE2.EXE RT_STRING resource {actual_id} slot {slot} "
                            f"length {length} overruns the {len(block)}-byte block"
                        )
                    raw = block[block_offset : block_offset + length]
                    block_offset += length
                    uid = (actual_id - 1) * NE_STRING_SLOT_COUNT + slot
                    strings[uid] = raw.decode("latin-1")

        cursor = entries_end

    return strings


def read_ne_resources(exe_data: bytes) -> dict[int, list[tuple[int, int, int]]]:
    """Return NE resource entries as ``{type_id: [(offset, length, id)]}``."""
    if len(exe_data) < 0x40:
        return {}
    ne = struct.unpack_from("<I", exe_data, 0x3C)[0]
    if exe_data[ne : ne + 2] != b"NE":
        return {}

    def le16(offset: int) -> int:
        return struct.unpack_from("<H", exe_data, offset)[0]

    rsrc = le16(ne + NE_RESOURCE_TABLE_OFFSET)
    align = le16(ne + 0x32)
    p = ne + rsrc
    ntypes = le16(p)
    p += 2
    result: dict[int, list[tuple[int, int, int]]] = {}
    for _ in range(ntypes):
        tid = le16(p)
        count = le16(p + 2)
        p += 8
        entries = []
        for _ in range(count):
            off = le16(p)
            length = le16(p + 2)
            rid = le16(p + 6)
            p += NE_RESOURCE_ENTRY_SIZE
            entries.append((off << align, length << align, rid))
        result[tid] = entries
    return result


def read_exe_special_nodes(exe_data: bytes) -> list[dict]:
    """Decode the 0x8005 dialog and action records in resource order."""
    resources = read_ne_resources(exe_data).get(0x8005, [])
    nodes: list[dict] = []
    for off, length, _ in resources:
        raw = exe_data[off : off + length]
        p = 0x18
        messages: list[str] = []
        buttons: list[str] = []
        text_inputs: list[str] = []
        set_sdfs: list[int] = []
        give_items: list[int] = []
        text_controls: list[int] = []
        while p + 4 + 3 <= len(raw):
            p += 4  # record index
            magic = raw[p : p + 3]
            if magic not in (
                b"\x02\x50\x82",
                b"\x03\x50\x80",
                b"\x81\x50\x81",
            ):
                break
            p += 3
            end = raw.find(b"\0", p)
            if end < 0:
                break
            label = raw[p:end].decode("latin-1", errors="replace")
            p = end + 1
            if p < len(raw) and raw[p] == 0:
                p += 1
            if p + 8 > len(raw):
                break
            p += 8  # layout rectangle

            if magic == b"\x03\x50\x80":
                if label.strip():
                    buttons.append(label)
                continue
            if magic == b"\x81\x50\x81":
                text_inputs.append(label)
                continue

            match = re.fullmatch(r"(\d+)_(\d+)", label)
            if match and int(match.group(1)) in (0, 1, 5):
                kind, value = int(match.group(1)), int(match.group(2))
                if kind == 0:
                    set_sdfs.append(value)
                elif kind == 1:
                    give_items.append(value)
                else:
                    text_controls.append(value)
            elif label.strip():
                messages.append(label)
        nodes.append(
            {
                "messages": messages,
                "buttons": buttons,
                "text_inputs": text_inputs,
                "set_sdfs": set_sdfs,
                "give_items": give_items,
                "text_controls": text_controls,
            }
        )
    return nodes


def decode_game_text(text: str) -> str:
    """Convert Exile display control characters to their printed forms."""
    return (
        text.replace("~", '"')
        .replace("#", "\r")
        .replace("^", "@")
        .replace("\t", " ")
    )


ITEM_NAME_TABLE_OFFSET = 0x13E12
ITEM_NAME_RECORD_SIZE = 68
ITEM_NAME_COUNT = 353


def read_exe_item_names(exe_data: bytes) -> list[str]:
    """Read the 353 item records from the EXE item table (full names)."""
    _require_min_size(
        exe_data,
        ITEM_NAME_TABLE_OFFSET + ITEM_NAME_COUNT * ITEM_NAME_RECORD_SIZE,
        "EXILE2.EXE item name table",
    )
    names: list[str] = []
    for index in range(ITEM_NAME_COUNT):
        start = ITEM_NAME_TABLE_OFFSET + index * ITEM_NAME_RECORD_SIZE
        raw = exe_data[start : start + 25]
        names.append(c_string(raw))
    return names


def read_terrain_names(exe_data: bytes) -> list[str]:
    """Read terrain names for ids 0..231 from the EXE string pool."""
    return read_exe_string_pool(exe_data)[:TERRAIN_NAME_COUNT]


def read_monster_names(exe_data: bytes) -> list[str]:
    """Read monster names for ids 0..168 from the EXE string pool."""
    start = TERRAIN_NAME_COUNT
    return read_exe_string_pool(exe_data)[start : start + MONSTER_NAME_COUNT]


def read_terrain_flags(exe_data: bytes) -> list[int]:
    """Read Exile II's 256-entry terrain movement/obstacle class table."""
    need = TERRAIN_FLAGS_OFFSET + TERRAIN_FLAGS_COUNT
    if len(exe_data) < need:
        raise ValueError("EXILE2.EXE is too short for the terrain flag table")
    flags = list(exe_data[TERRAIN_FLAGS_OFFSET:need])
    for terrain_id, expected in TERRAIN_FLAGS_ANCHORS.items():
        if flags[terrain_id] != expected:
            raise ValueError(
                "Unexpected Exile II terrain flag table "
                f"(terrain {terrain_id} = {flags[terrain_id]}, expected {expected}); "
                "this EXILE2.EXE build may use a different offset"
            )
    return flags


def read_terrain_pictures(exe_data: bytes) -> list[int]:
    """Read the 256 little-endian terrain picture values from EXILE2.EXE."""
    table_size = TERRAIN_PICTURE_COUNT * 2
    _require_min_size(
        exe_data,
        TERRAIN_PICTURE_OFFSET + table_size,
        "EXILE2.EXE terrain picture table",
    )
    return list(
        struct.unpack_from(
            f"<{TERRAIN_PICTURE_COUNT}H", exe_data, TERRAIN_PICTURE_OFFSET
        )
    )


# ---------------------------------------------------------------------------
# Town layouts and records
# ---------------------------------------------------------------------------


TOWN_RECORD_COUNT = 130
TOWN_DAT_SIZE = 925840
TOWN_PREFIX_SIZE = 0xCBC
TOWN_CREATURE_OFFSET = 0x000
TOWN_CREATURE_COUNT = 80
TOWN_CREATURE_RECORD_SIZE = 14
TOWN_ITEM_OFFSET = 0x522
TOWN_ITEM_COUNT = 24
TOWN_ITEM_RECORD_SIZE = 80

# Town names and signs use Windows LoadString ids in EXILE2.EXE RT_STRING
# resources. Each town has a name slot followed by 12 sign text slots.
TOWN_STRING_BASE = 4000
TOWN_STRING_STRIDE = 400
TOWN_NAME_SLOT = 1
TOWN_SIGN_BASE_SLOT = 2
TOWN_SIGN_COUNT = 12

# Each town dialogue bank occupies one 400-slot RT_STRING bank. Slots 14..16
# are a raw prefix; dialogue records start at slot 17 and use six strings.
TOWN_DIALOGUE_PREFIX_SLOTS = (14, 15, 16)
TOWN_DIALOGUE_RECORD_START = 17
TOWN_DIALOGUE_RECORD_STRIDE = 6

# Verified town-prefix offsets from the EXILE2.EXE loaders.
TOWN_WANDERING_LISTS_OFFSET = 0x460
TOWN_WANDERING_LOCS_OFFSET = 0x470
TOWN_SPECIAL_LOCS_OFFSET = 0x478
TOWN_SPECIAL_IDS_OFFSET = 0x4C8
TOWN_SIGN_LOCS_OFFSET = 0x4F0
TOWN_LIGHTING_OFFSET = 0x508
TOWN_START_LOCS_OFFSET = 0x50A
# FUN_1018_0305 selects these specs in N,E,S,W order and reads the bounds
# in left,top,right,bottom order. Both are big-endian u16 fields on disk.
TOWN_EXIT_SPECS_OFFSET = 0x512
TOWN_IN_TOWN_RECT_OFFSET = 0x51A
# The special-message base is the final big-endian u16 in the common prefix.
TOWN_SPECIAL_TEXT_BASE_OFFSET = 0xCBA


@dataclass(frozen=True)
class TownLayout:
    first: int
    count: int
    record_size: int
    dim: int
    area_rect_count: int
    area_desc_count: int

    @property
    def terrain_size(self) -> int:
        return self.dim * self.dim

    @property
    def terrain_offset(self) -> int:
        return TOWN_PREFIX_SIZE

    @property
    def rect_offset(self) -> int:
        return self.terrain_offset + self.terrain_size

    @property
    def area_offset(self) -> int:
        return self.rect_offset + self.area_rect_count * 8

    @property
    def map_b_offset(self) -> int:
        return self.area_offset + self.area_desc_count * 30

    @property
    def map_b_end(self) -> int:
        return self.map_b_offset + self.terrain_size


TOWN_LAYOUTS: tuple[TownLayout, ...] = (
    TownLayout(0, 20, 0x2EA4, 64, 16, 12),
    TownLayout(20, 50, 0x2048, 48, 12, 10),
    TownLayout(70, 60, 0x11D4, 24, 4, 4),
)


def layout_for_town(index: int) -> TownLayout:
    for layout in TOWN_LAYOUTS:
        if layout.first <= index < layout.first + layout.count:
            return layout
    raise ValueError(f"town index out of range: {index}")


def town_record_offset(index: int) -> int:
    layout_for_town(index)
    offset = 0
    for layout in TOWN_LAYOUTS:
        if index < layout.first:
            break
        if index < layout.first + layout.count:
            return offset + (index - layout.first) * layout.record_size
        offset += layout.count * layout.record_size
    raise ValueError(f"town index out of range: {index}")


@dataclass
class TownCreature:
    number: int
    attitude: int
    x: int
    y: int
    mobile: int
    encounter: int
    spec1: int = 0
    spec2: int = 0


@dataclass
class TownItem:
    x: int
    y: int
    full_name: str
    short_name: str
    variety: int = 0
    level: int = 0
    awkward: int = 0
    bonus: int = 0
    protection: int = 0
    charges: int = 0
    weapon_type: int = 0
    graphic_num: int = 0
    ability: int = 0
    ability_strength: int = 0
    type_flag: int = 0
    value: int = 0
    identified: int = 0
    magic: int = 0


def special_message_string_id(base: int, special_id: int) -> int:
    """Map a town-local special id to its EXE RT_STRING id."""
    if special_id < 100:
        raise ValueError(f"special id must be at least 100: {special_id}")
    if base < 2000:
        raise ValueError(f"special text base must be at least 2000: {base}")
    return (base - 2000) * 100 + 900 + (special_id - 100)


@dataclass
class TownRecord:
    """A town record with x-major terrain, indexed as terrain[x][y]."""

    index: int
    dim: int
    terrain: list[list[int]]
    map_b: list[list[int]]
    area_rects: list[tuple[int, int, int, int]]
    area_desc: list[str]
    creatures: list[TownCreature]
    items: list[TownItem]
    wandering_lists: list[list[int]]
    wandering_locs: list[tuple[int, int]]
    special_locs: list[tuple[int, int]]
    special_ids: list[int]
    special_text_base: int
    sign_locs: list[tuple[int, int]]
    lighting_type: int
    start_locs: list[tuple[int, int]]
    exit_specs: list[int]
    # EXE order is left, top, right, bottom. This differs from BoE XML order.
    in_town_rect: tuple[int, int, int, int]


def read_town(town_data: bytes, index: int) -> TownRecord:
    """Parse one of the 130 town records."""
    layout = layout_for_town(index)
    base = town_record_offset(index)
    end = base + layout.record_size
    if len(town_data) < end:
        raise ValueError(
            f"TOWN.DAT is truncated at town {index}: need {end} bytes, "
            f"got {len(town_data)}"
        )
    rec = town_data[base:end]

    terrain = _map(rec, layout.terrain_offset, layout.dim)
    map_b = _map(rec, layout.map_b_offset, layout.dim)
    area_rects = _rects(rec, layout.rect_offset, layout.area_rect_count)
    area_desc = [
        c_string(rec[layout.area_offset + i * 30 : layout.area_offset + (i + 1) * 30])
        for i in range(layout.area_desc_count)
    ]

    wandering_lists = [
        list(rec[TOWN_WANDERING_LISTS_OFFSET + i * 4 : TOWN_WANDERING_LISTS_OFFSET + (i + 1) * 4])
        for i in range(4)
    ]
    wandering_locs = _locations(rec, TOWN_WANDERING_LOCS_OFFSET, 4)
    special_locs = _locations(rec, TOWN_SPECIAL_LOCS_OFFSET, 40)
    special_ids = list(rec[TOWN_SPECIAL_IDS_OFFSET : TOWN_SPECIAL_IDS_OFFSET + 40])
    sign_locs = _locations(rec, TOWN_SIGN_LOCS_OFFSET, 12)
    start_locs = _locations(rec, TOWN_START_LOCS_OFFSET, 4)
    exit_specs = [be16(rec, TOWN_EXIT_SPECS_OFFSET + i * 2) for i in range(4)]
    in_town_rect = tuple(
        be16(rec, TOWN_IN_TOWN_RECT_OFFSET + i * 2) for i in range(4)
    )

    creatures = []
    for i in range(TOWN_CREATURE_COUNT):
        p = TOWN_CREATURE_OFFSET + i * TOWN_CREATURE_RECORD_SIZE
        creatures.append(
            TownCreature(
                number=rec[p],
                attitude=rec[p + 4],
                x=rec[p + 2],
                y=rec[p + 3],
                mobile=rec[p + 5],
                encounter=be16(rec, p + 10),
                spec1=be16(rec, p + 10),
                spec2=be16(rec, p + 12),
            )
        )

    items = []
    for i in range(TOWN_ITEM_COUNT):
        p = TOWN_ITEM_OFFSET + i * TOWN_ITEM_RECORD_SIZE
        raw = rec[p : p + TOWN_ITEM_RECORD_SIZE]
        stats = [be16(raw, j * 2) for j in range(14)]
        items.append(
            TownItem(
                x=raw[28],
                y=raw[29],
                full_name=c_string(raw[30:55]),
                short_name=c_string(raw[55:80]),
                variety=stats[0],
                level=stats[1],
                awkward=stats[2],
                bonus=stats[3],
                protection=stats[4],
                charges=stats[5],
                weapon_type=stats[6],
                graphic_num=stats[7],
                ability=stats[8],
                ability_strength=stats[9],
                type_flag=stats[10],
                value=stats[11],
                identified=stats[12],
                magic=stats[13],
            )
        )

    return TownRecord(
        index=index,
        dim=layout.dim,
        terrain=terrain,
        map_b=map_b,
        area_rects=area_rects,
        area_desc=area_desc,
        creatures=creatures,
        items=items,
        wandering_lists=wandering_lists,
        wandering_locs=wandering_locs,
        special_locs=special_locs,
        special_ids=special_ids,
        special_text_base=be16(rec, TOWN_SPECIAL_TEXT_BASE_OFFSET),
        sign_locs=sign_locs,
        lighting_type=be16(rec, TOWN_LIGHTING_OFFSET),
        start_locs=start_locs,
        exit_specs=exit_specs,
        in_town_rect=in_town_rect,
    )


def read_all_towns(town_data: bytes) -> list[TownRecord]:
    _require_min_size(town_data, TOWN_DAT_SIZE, "TOWN.DAT")
    return [read_town(town_data, i) for i in range(TOWN_RECORD_COUNT)]


@dataclass
class TownText:
    index: int
    name: str
    signs: list[str]


def read_town_texts(exe_data: bytes) -> list[TownText]:
    """Read raw town names and sign texts for all 130 towns."""
    strings = read_ne_string_resources(exe_data)
    town_texts = []
    for index in range(TOWN_RECORD_COUNT):
        base = TOWN_STRING_BASE + TOWN_STRING_STRIDE * index
        name = strings.get(base + TOWN_NAME_SLOT, "")
        signs = [
            strings.get(base + TOWN_SIGN_BASE_SLOT + slot, "")
            for slot in range(TOWN_SIGN_COUNT)
        ]
        town_texts.append(TownText(index=index, name=name, signs=signs))
    return town_texts


@dataclass(frozen=True)
class TownDialogueRecord:
    link1: int
    link2: str
    type: int
    text1: str
    text2: str
    text3: str


@dataclass(frozen=True)
class TownDialogue:
    index: int
    # The meanings of slots 14 and 15 are unresolved; slot 16 is text.
    prefix: tuple[str, str, str]
    records: list[TownDialogueRecord]


def read_town_dialogue(exe_data: bytes) -> list[TownDialogue]:
    """Read the six-string dialogue records in each 400-slot town bank."""
    strings = read_ne_string_resources(exe_data)
    result = []
    for index in range(TOWN_RECORD_COUNT):
        bank = TOWN_STRING_BASE + TOWN_STRING_STRIDE * index
        prefix = tuple(
            strings.get(bank + slot, "") for slot in TOWN_DIALOGUE_PREFIX_SLOTS
        )
        records = []
        # The final five slots cannot hold a complete six-string record.
        for slot in range(
            TOWN_DIALOGUE_RECORD_START,
            TOWN_STRING_STRIDE - TOWN_DIALOGUE_RECORD_STRIDE + 1,
            TOWN_DIALOGUE_RECORD_STRIDE,
        ):
            values = tuple(
                strings.get(bank + slot + offset, "")
                for offset in range(TOWN_DIALOGUE_RECORD_STRIDE)
            )
            if not any(values):
                break
            records.append(
                TownDialogueRecord(
                    link1=int(values[0]),
                    link2=values[1],
                    type=int(values[2]),
                    text1=values[3],
                    text2=values[4],
                    text3=values[5],
                )
            )
        result.append(TownDialogue(index=index, prefix=prefix, records=records))
    return result


# ---------------------------------------------------------------------------
# Outdoor records
# ---------------------------------------------------------------------------


OUTDOOR_RECORD_COUNT = 56
OUTDOOR_RECORD_SIZE = 0xC10
OUTDOOR_DAT_SIZE = 172928
OUTDOOR_DIM = 48
OUTDOOR_GRID_WIDTH = 8
OUTDOOR_GRID_HEIGHT = 7
OUTDOOR_METADATA_OFFSET = 0x900

# Metadata offsets are relative to OUTDOOR_METADATA_OFFSET and were verified
# from the outdoor loader FUN_10a8_271b.
OUTDOOR_META_SPECIAL_LOCS = 0x00
OUTDOOR_META_SPECIAL_IDS = 0x24
OUTDOOR_META_EXIT_LOCS = 0x36
OUTDOOR_META_EXIT_DESTS = 0x46
OUTDOOR_META_SIGN_LOCS = 0x4E
OUTDOOR_META_AREA_RECTS = 0xA2
OUTDOOR_META_AREA_DESC = 0xE2
OUTDOOR_META_NAME = 0x1D2
OUTDOOR_AREA_COUNT = 8
OUTDOOR_STRING_WIDTH = 30
OUTDOOR_EXIT_COUNT = 8
OUTDOOR_SIGN_COUNT = 8

# Outdoor sign texts use Windows LoadString ids in EXILE2.EXE RT_STRING
# resources. Each sector has eight sign text slots after its sector base.
OUTDOOR_STRING_BASE = 56000
OUTDOOR_STRING_STRIDE = 10
OUTDOOR_SIGN_BASE_SLOT = 2


@dataclass
class OutdoorRecord:
    """An outdoor record with x-major terrain, indexed as terrain[x][y]."""

    index: int
    terrain: list[list[int]]
    special_locs: list[tuple[int, int]]
    special_ids: list[int]
    area_rects: list[tuple[int, int, int, int]]
    area_desc: list[str]
    name: str
    exit_locs: list[tuple[int, int]]
    exit_dests: list[int]
    sign_locs: list[tuple[int, int]]
    sign_texts: list[str]


def read_outdoor_sign_texts(exe_data: bytes) -> list[list[str]]:
    """Read raw outdoor sign texts for all 56 sectors and 8 sign slots."""
    strings = read_ne_string_resources(exe_data)
    return [
        [
            strings.get(
                OUTDOOR_STRING_BASE
                + OUTDOOR_STRING_STRIDE * sector
                + OUTDOOR_SIGN_BASE_SLOT
                + slot,
                "",
            )
            for slot in range(OUTDOOR_SIGN_COUNT)
        ]
        for sector in range(OUTDOOR_RECORD_COUNT)
    ]


def read_outdoor(
    outdoor_data: bytes, index: int, sign_texts: list[str] | None = None
) -> OutdoorRecord:
    """Parse one sector; index is the flat y * 8 + x record index."""
    if not 0 <= index < OUTDOOR_RECORD_COUNT:
        raise ValueError(f"outdoor sector index out of range: {index}")
    base = index * OUTDOOR_RECORD_SIZE
    end = base + OUTDOOR_RECORD_SIZE
    if len(outdoor_data) < end:
        raise ValueError(
            f"OUTDOOR.DAT is truncated at sector {index}: need {end} bytes, "
            f"got {len(outdoor_data)}"
        )
    rec = outdoor_data[base:end]
    meta = OUTDOOR_METADATA_OFFSET

    terrain = _map(rec, 0, OUTDOOR_DIM)
    special_locs = _locations(rec, meta + OUTDOOR_META_SPECIAL_LOCS, 18)
    special_ids = list(
        rec[meta + OUTDOOR_META_SPECIAL_IDS : meta + OUTDOOR_META_SPECIAL_IDS + 18]
    )
    area_rects = _rects(rec, meta + OUTDOOR_META_AREA_RECTS, OUTDOOR_AREA_COUNT)
    area_desc = [
        c_string(
            rec[
                meta + OUTDOOR_META_AREA_DESC + i * OUTDOOR_STRING_WIDTH :
                meta + OUTDOOR_META_AREA_DESC + (i + 1) * OUTDOOR_STRING_WIDTH
            ]
        )
        for i in range(OUTDOOR_AREA_COUNT)
    ]
    name = c_string(
        rec[
            meta + OUTDOOR_META_NAME :
            meta + OUTDOOR_META_NAME + OUTDOOR_STRING_WIDTH
        ]
    )
    exit_locs = _locations(rec, meta + OUTDOOR_META_EXIT_LOCS, OUTDOOR_EXIT_COUNT)
    exit_dests = list(
        rec[
            meta + OUTDOOR_META_EXIT_DESTS :
            meta + OUTDOOR_META_EXIT_DESTS + OUTDOOR_EXIT_COUNT
        ]
    )
    sign_locs = _locations(rec, meta + OUTDOOR_META_SIGN_LOCS, OUTDOOR_SIGN_COUNT)
    if sign_texts is None:
        sign_texts = [""] * OUTDOOR_SIGN_COUNT

    return OutdoorRecord(
        index=index,
        terrain=terrain,
        special_locs=special_locs,
        special_ids=special_ids,
        area_rects=area_rects,
        area_desc=area_desc,
        name=name,
        exit_locs=exit_locs,
        exit_dests=exit_dests,
        sign_locs=sign_locs,
        sign_texts=list(sign_texts),
    )


def read_all_outdoors(
    outdoor_data: bytes, sign_texts: list[list[str]] | None = None
) -> list[OutdoorRecord]:
    _require_min_size(outdoor_data, OUTDOOR_DAT_SIZE, "OUTDOOR.DAT")
    return [
        read_outdoor(
            outdoor_data,
            i,
            None if sign_texts is None else sign_texts[i],
        )
        for i in range(OUTDOOR_RECORD_COUNT)
    ]


# ---------------------------------------------------------------------------
# Convenience loader
# ---------------------------------------------------------------------------


REPO_ROOT = Path(__file__).resolve().parents[2]
DEFAULT_GAME_DIR = REPO_ROOT / "build" / "exile2-game"


@dataclass
class Exile2Data:
    town_bytes: bytes
    outdoor_bytes: bytes
    towns: list[TownRecord]
    outdoors: list[OutdoorRecord]
    exe_bytes: bytes
    intro_text: str
    terrain_names: list[str]
    monster_names: list[str]
    terrain_pictures: list[int]
    terrain_flags: list[int]
    town_texts: list[TownText]
    special_nodes: list[dict]


def load_exile2(game_dir: str | Path = DEFAULT_GAME_DIR) -> Exile2Data:
    """Load all towns and outdoor sectors from an extracted game directory."""
    game_dir = Path(game_dir)
    town_bytes = (game_dir / "TOWN.DAT").read_bytes()
    outdoor_bytes = (game_dir / "OUTDOOR.DAT").read_bytes()
    exe_bytes = (game_dir / "EXILE2.EXE").read_bytes()
    _require_min_size(exe_bytes, EXILE2_EXE_SIZE, "EXILE2.EXE")
    outdoor_sign_texts = read_outdoor_sign_texts(exe_bytes)
    return Exile2Data(
        town_bytes=town_bytes,
        outdoor_bytes=outdoor_bytes,
        exe_bytes=exe_bytes,
        intro_text=read_ne_string_resources(exe_bytes).get(INTRO_STRING_ID, ""),
        towns=read_all_towns(town_bytes),
        town_texts=read_town_texts(exe_bytes),
        outdoors=read_all_outdoors(outdoor_bytes, outdoor_sign_texts),
        terrain_names=read_terrain_names(exe_bytes),
        monster_names=read_monster_names(exe_bytes),
        terrain_pictures=read_terrain_pictures(exe_bytes),
        terrain_flags=read_terrain_flags(exe_bytes),
        special_nodes=read_exe_special_nodes(exe_bytes),
    )
