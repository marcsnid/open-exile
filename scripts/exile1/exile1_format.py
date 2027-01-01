#!/usr/bin/env python3
"""Readers for the Exile I EXILE.EXE, TOWN.DAT, and OUTDOOR.DAT files.

The record sizes and map offsets are verified against EXILE.EXE NE code
segment 13 and the extracted data files.  The game assets are not checked
in.

TOWN.DAT is 80 fixed records of 0xa16 bytes.  Code13 0xe39 multiplies the
record index by 0xa16 and reads that many bytes.  Its 0x30 by 0x30 loop
addresses record offset 0x90, verifying a 48 by 48 terrain map there.
There are 24 six-byte creature records at offset 0.  Their byte offsets
are exposed as number, attitude, x, y, mobile, and time; the semantic
names are inferred from the coordinate ranges and the Exile II model,
while the six-byte stride and raw values are verified.  Creature values
are raw on-disk values; the loader's CR rewrite at creature offsets 0, 2,
and 3 is not applied.

The loader also normalizes a 4 by 4 byte block at 0x990 and four words at
0x9a0.  The original spawn routine at 1070:0259 uses these as the four
4-monster wandering groups and the four wandering spawn locations.  The
same 0x9a0 locations are exposed as start_locs for the existing map
start-marker conversion.  The loader normalizes 16 words at 0x9a8, 16
bytes at 0x9c8, and 8 words at 0x9d8, supporting special locations[16],
special ids[16], and sign locations[8].  The byte at 0x9e8 is exposed as
an inferred lighting value.  Area descriptions, exit specs, the in-town
rectangle, wall/door specials, and the remaining footer bytes are not
decoded; the complete raw record is retained.

OUTDOOR.DAT is 42 fixed records of 0x95c bytes.  Code13 0x1f00 computes
(a * 7 + b) * 0x95c and reads 0x95c bytes.  The terrain is a 48 by 48 map
at offset 0.  Metadata starts at 0x900.  The loader normalizes 13 words at
0x900, 13 bytes at 0x91a, 3 words at 0x928, 7 words at 0x932, and 4 words
at 0x954.  These support special locations[13], special ids[13], entrance
locations[3], sign locations[7], and four locations at 0x954.  The last
block is exposed as inferred start locations, not as verified exits.
The first three bytes at 0x92e are exposed as entrance destination town
numbers; every destination paired with a non-empty entrance location is
in 0..79.  The fourth auxiliary byte remains raw.  The 4 by 4 byte block
at 0x944 and four words at 0x954 are the four wandering monster groups
and four wandering spawn locations used by 1070:0259.  No distinct
outdoor exit locations, area descriptions, or sector name are verified.
The flat index formula is verified; world-grid axis names are not.

Code13 rewrites 0x0d to 0x0a in the location and metadata blocks listed
above.  Parsed location and metadata fields apply that same rewrite.
Terrain bytes are returned in their raw on-disk form.

EXILE.EXE uses the NE resource format.  RT_DIALOG is type 0x8005 and has
899 resources.  A standard record starts at resource offset 0x18 with a
four-byte index, followed by the three-byte magics 02 50 82 or 03 50 80,
a NUL-terminated label, an optional NUL, and an eight-byte rectangle.
The standard parser fully consumes 879 resources.  Twenty resources are
not fully consumed by this grammar and are marked incomplete rather than
being silently misparsed; their trailing bytes are retained.  No N_M
labels were found in the shipped data, but they are recognized for
compatibility with the Exile II reader.

RT_STRING uses the Windows LoadString layout.  Code segment 9 verifies
town sign ids 0x3ea + town * 0x190 + slot and outdoor sign ids
2 + sector * 10 + slot.  Town names use 0x3e9 + town * 0x190.  The
sequential pool at 0x4a200 contains 125 terrain names followed by 119
monster names; the last monster, id 118, is Chasm drake, matching town 70.
A 40-record item table at 0x32a00 is readable with 0x4f-byte records and
30-byte short/full names at offsets 0x0a and 0x28.  NE segment 27 is exactly
0xc58 bytes, so this table ends at 0x33658.  It is only a partial item table;
later item-like data in other segments remains unknown.  The 125-byte terrain
picture lookup table is at file offset 0x3825c and maps terrain ids to
TERRAIN.BMP tile indices; the animated terrain ids use the ANIM.BMP strips.

Only the Python standard library is used.
"""

from __future__ import annotations

import re
import struct
import sys
from dataclasses import dataclass, field
from pathlib import Path


# ---------------------------------------------------------------------------
# Basic helpers
# ---------------------------------------------------------------------------


def le16(data: bytes, offset: int) -> int:
    """Read an unsigned little-endian 16-bit integer."""
    return struct.unpack_from("<H", data, offset)[0]


def c_string(raw: bytes) -> str:
    """Decode a NUL-padded fixed-width string without losing bytes."""
    return raw.split(b"\0", 1)[0].decode("latin-1", errors="replace")


def normalize_cr(raw: bytes) -> bytes:
    """Apply the EXE loader's verified CR-to-LF rewrite to a block."""
    return raw.replace(b"\x0d", b"\x0a")


def _locations(data: bytes, offset: int, count: int) -> list[tuple[int, int]]:
    return [(data[offset + i * 2], data[offset + i * 2 + 1]) for i in range(count)]


def _byte_rects(data: bytes, offset: int, count: int) -> list[tuple[int, int, int, int]]:
    """Read raw four-byte rectangles without assigning corner semantics."""
    return [
        tuple(data[offset + i * 4 : offset + i * 4 + 4])
        for i in range(count)
    ]


def _map(data: bytes, offset: int, dim: int) -> list[list[int]]:
    """Expose a slow-x map as terrain[x][y]."""
    return [[data[offset + x * dim + y] for y in range(dim)] for x in range(dim)]


def _require_min_size(data: bytes, expected: int, name: str) -> None:
    if len(data) < expected:
        raise ValueError(
            f"{name} is too short: expected at least {expected} bytes, got {len(data)}"
        )


# ---------------------------------------------------------------------------
# NE executable resources
# ---------------------------------------------------------------------------


NE_HEADER_POINTER_OFFSET = 0x3C
NE_RESOURCE_TABLE_OFFSET = 0x24
NE_RESOURCE_ENTRY_SIZE = 12
NE_RESOURCE_MASK = 0x7FFF
NE_RT_DIALOG = 0x8005
NE_RT_STRING = 0x8006
NE_STRING_SLOT_COUNT = 16


def read_ne_resources(exe_data: bytes) -> dict[int, list[tuple[int, int, int]]]:
    """Return NE entries as ``{type_id: [(offset, length, id)]}``.

    Offsets and lengths are file offsets and byte counts, not paragraph
    units.  Resource ids have the NE high bit removed.
    """
    _require_min_size(exe_data, NE_HEADER_POINTER_OFFSET + 4, "EXILE.EXE NE pointer")
    ne = le16(exe_data, NE_HEADER_POINTER_OFFSET) | (le16(exe_data, NE_HEADER_POINTER_OFFSET + 2) << 16)
    _require_min_size(exe_data, ne + 2, "EXILE.EXE NE header")
    if exe_data[ne : ne + 2] != b"NE":
        raise ValueError(f"invalid NE signature at 0x{ne:x}")
    _require_min_size(exe_data, ne + NE_RESOURCE_TABLE_OFFSET + 2, "NE resource table pointer")
    table = ne + le16(exe_data, ne + NE_RESOURCE_TABLE_OFFSET)
    _require_min_size(exe_data, table + 2, "NE resource table")
    align_shift = le16(exe_data, table)
    cursor = table + 2
    result: dict[int, list[tuple[int, int, int]]] = {}
    while True:
        _require_min_size(exe_data, cursor + 2, "NE resource type")
        resource_type = le16(exe_data, cursor)
        if resource_type == 0:
            break
        _require_min_size(exe_data, cursor + 8, "NE resource group")
        count = le16(exe_data, cursor + 2)
        entries = cursor + 8
        entries_end = entries + count * NE_RESOURCE_ENTRY_SIZE
        _require_min_size(exe_data, entries_end, "NE resource entries")
        for entry in range(count):
            p = entries + entry * NE_RESOURCE_ENTRY_SIZE
            paragraphs, length_paragraphs, _, resource_id = struct.unpack_from("<HHHH", exe_data, p)
            offset = paragraphs << align_shift
            length = length_paragraphs << align_shift
            if offset > len(exe_data) or length > len(exe_data) - offset:
                raise ValueError(
                    f"NE resource type 0x{resource_type:x} id {resource_id & NE_RESOURCE_MASK:x} "
                    f"is outside the file"
                )
            result.setdefault(resource_type, []).append(
                (offset, length, resource_id & NE_RESOURCE_MASK)
            )
        cursor = entries_end
    return result


def read_ne_string_resources(exe_data: bytes) -> dict[int, str]:
    """Read Windows LoadString ids from RT_STRING resource blocks."""
    resources = read_ne_resources(exe_data)
    entries = resources.get(NE_RT_STRING) or resources.get(NE_RT_STRING & NE_RESOURCE_MASK, [])
    strings: dict[int, str] = {}
    for offset, length, resource_id in entries:
        if resource_id == 0:
            raise ValueError("RT_STRING resource has id 0")
        block = exe_data[offset : offset + length]
        p = 0
        for slot in range(NE_STRING_SLOT_COUNT):
            if p == len(block):
                break
            size = block[p]
            p += 1
            if size > len(block) - p:
                raise ValueError(f"RT_STRING resource {resource_id} slot {slot} overruns block")
            strings[(resource_id - 1) * NE_STRING_SLOT_COUNT + slot] = block[p : p + size].decode(
                "latin-1"
            )
            p += size
    return strings


# ---------------------------------------------------------------------------
# EXE string and item tables
# ---------------------------------------------------------------------------


EXE_STRING_POOL_OFFSET = 0x4A200
TERRAIN_NAME_COUNT = 125
TERRAIN_PICTURE_TABLE_OFFSET = 0x3825C
TERRAIN_PICTURE_COUNT = 125
MONSTER_NAME_OFFSET = 0x4A597
MONSTER_NAME_COUNT = 119
ITEM_NAME_TABLE_OFFSET = 0x32A00
ITEM_NAME_TABLE_COUNT = 40
ITEM_NAME_RECORD_SIZE = 0x4F
ITEM_NAME_TABLE_END_OFFSET = ITEM_NAME_TABLE_OFFSET + ITEM_NAME_TABLE_COUNT * ITEM_NAME_RECORD_SIZE
ITEM_SHORT_NAME_OFFSET = 0x0A
ITEM_FULL_NAME_OFFSET = 0x28
ITEM_NAME_WIDTH = 30

# Shop stock tables in EXILE.EXE, each a run of 0x4f-byte item records.
SHOP_ITEM_RECORD_SIZE = 0x4F
SHOP_ITEM_TABLES = {
    "weapon": (0xF498, 33),
    "armor": (0xFEC8, 17),
    "items": (0x10408, 39),
}
MAGIC_SHOP_OFFSET = 0x370CA
MAGIC_SHOP_COUNT = 2


INTRO_MARKERS = (
    "The trial was completed",
    "After all, you had not committed",
    "No, your crime was one of not fitting in",
    "Well, at least it was considered lenient",
    "Living in the light of the sun",
    "You come to in a giant cave",
    "The cave goes on for what looks",
    "It is especially difficult to see things",
    "There are people too",
)


def read_intro_text(exe_data: bytes) -> str:
    """Return the original opening narrative stored in EXILE.EXE."""
    paragraphs = []
    for marker in INTRO_MARKERS:
        start = exe_data.find(marker.encode("ascii"))
        if start < 0:
            continue
        end = exe_data.find(b"\0", start)
        if end < 0:
            continue
        text = exe_data[start:end].decode("latin-1", errors="replace").strip()
        if text:
            paragraphs.append(text)
    return "\n\n".join(paragraphs)


def read_exe_string_pool(exe_data: bytes, offset: int, count: int) -> list[str]:
    """Read exactly count NUL-terminated Latin-1 strings, including empty ones."""
    _require_min_size(exe_data, offset + 1, "EXILE.EXE string pool")
    strings = []
    for index in range(count):
        end = exe_data.find(b"\0", offset)
        if end < 0:
            raise ValueError(f"EXILE.EXE string pool string {index} is not NUL-terminated")
        strings.append(exe_data[offset:end].decode("latin-1"))
        offset = end + 1
    return strings


def read_terrain_names(exe_data: bytes) -> list[str]:
    """Read terrain names 0..124 from the verified sequential pool."""
    return read_exe_string_pool(exe_data, EXE_STRING_POOL_OFFSET, TERRAIN_NAME_COUNT)


def read_terrain_pictures(exe_data: bytes) -> list[int]:
    """Read the 125-byte terrain-id -> TERRAIN.BMP tile lookup table."""
    _require_min_size(
        exe_data,
        TERRAIN_PICTURE_TABLE_OFFSET + TERRAIN_PICTURE_COUNT,
        "EXILE.EXE terrain picture table",
    )
    pictures = list(
        exe_data[TERRAIN_PICTURE_TABLE_OFFSET:
                 TERRAIN_PICTURE_TABLE_OFFSET + TERRAIN_PICTURE_COUNT]
    )
    if pictures[:6] != [0, 86, 86, 1, 1, 2]:
        raise ValueError(
            "Unexpected Exile I terrain picture table start "
            f"({pictures[:6]!r}); this EXILE.EXE build may use another offset"
        )
    if max(pictures) > 89:
        raise ValueError("Exile I terrain picture index exceeds the 15x6 tile sheet")
    return pictures


def read_monster_names(exe_data: bytes) -> list[str]:
    """Read monster names 0..118, including the empty placeholder entries."""
    return read_exe_string_pool(exe_data, MONSTER_NAME_OFFSET, MONSTER_NAME_COUNT)


@dataclass(frozen=True)
class ItemName:
    short_name: str
    full_name: str


def read_shop_item_names(exe_data: bytes) -> dict[str, list[str]]:
    """Read the weapon, armor, and general-store stock item names."""
    tables: dict[str, list[str]] = {}
    for key, (offset, count) in SHOP_ITEM_TABLES.items():
        _require_min_size(
            exe_data,
            offset + count * SHOP_ITEM_RECORD_SIZE,
            f"EXILE.EXE {key} shop table",
        )
        names = []
        for index in range(count):
            start = offset + index * SHOP_ITEM_RECORD_SIZE
            raw = exe_data[start + 30 : start + 60]
            names.append(c_string(raw).strip())
        tables[key] = names
    if (
        tables["weapon"][0] != "Stone dagger"
        or tables["armor"][0] != "Leather baldric"
        or tables["items"][0] != "Torches"
    ):
        raise ValueError("Unexpected Exile I shop item table anchors")
    return tables


def read_magic_shop_names(exe_data: bytes) -> list[str]:
    """Read the two special magic-shop wares used by dialogue action A=17."""
    _require_min_size(
        exe_data,
        MAGIC_SHOP_OFFSET + MAGIC_SHOP_COUNT * SHOP_ITEM_RECORD_SIZE,
        "EXILE.EXE magic shop table",
    )
    names = []
    for index in range(MAGIC_SHOP_COUNT):
        start = MAGIC_SHOP_OFFSET + index * SHOP_ITEM_RECORD_SIZE
        names.append(c_string(exe_data[start : start + 30]).strip())
    if names != ["Resurrection balm", "Graymold salve"]:
        raise ValueError(f"Unexpected Exile I magic shop names: {names!r}")
    return names


ITEM_VARIETY_NAMES = {
    1: "weapon-1hand",
    2: "weapon-2hand",
    4: "bow",
    5: "arrow",
    6: "thrown-missile",
    9: "tool",
    10: "shield",
    11: "armor",
    12: "helm",
    13: "ring",
    14: "necklace",
    15: "poison",
    16: "object",
    17: "gloves",
}
ITEM_CONSUMABLE_VARIETIES = {1: "potion", 2: "scroll", 3: "wand"}


def _decode_item_stats(record: bytes) -> dict:
    variety_code = int.from_bytes(record[0:2], "little")
    item_level = int.from_bytes(record[2:4], "little")
    modifier = record[4]
    protection = record[5]
    charges = int.from_bytes(record[6:8], "little")
    use_code = record[8]
    if variety_code == 7:
        variety = ITEM_CONSUMABLE_VARIETIES.get(use_code, "object")
    else:
        variety = ITEM_VARIETY_NAMES.get(variety_code, "object")
    identified = bool(record[0x46])
    value = int.from_bytes(record[0x4D:0x4F], "little")
    stats = {
        "variety": variety,
        "variety_code": variety_code,
        "level": item_level,
        "protection": protection,
        "charges": charges,
        "use_code": use_code,
        "ability_code": record[0x49],
        "value": value,
        "identified": identified,
    }
    if variety in ("weapon-1hand", "weapon-2hand"):
        stats["bonus"] = modifier
        stats["awkward"] = 0
        stats["weapon_type"] = {1: "edged", 2: "bashing", 3: "pole"}.get(use_code)
    elif variety in ("armor", "shield", "helm"):
        stats["awkward"] = modifier
        stats["bonus"] = 0
    else:
        stats["bonus"] = 0
        stats["awkward"] = 0
    return stats


def read_shop_item_stats(exe_data: bytes) -> dict[str, dict]:
    """Read numeric item stats from the Exile I item record tables."""
    stats_by_name: dict[str, dict] = {}
    table_ranges = [
        (name_offset - 0x0A, count)
        for name_offset, count in SHOP_ITEM_TABLES.values()
    ]
    table_ranges.append((ITEM_NAME_TABLE_OFFSET, ITEM_NAME_TABLE_COUNT))
    table_ranges.append((MAGIC_SHOP_OFFSET - 0x0A, MAGIC_SHOP_COUNT))
    for base, count in table_ranges:
        _require_min_size(
            exe_data, base + count * SHOP_ITEM_RECORD_SIZE, "EXILE.EXE item table"
        )
        for index in range(count):
            start = base + index * SHOP_ITEM_RECORD_SIZE
            record = exe_data[start : start + SHOP_ITEM_RECORD_SIZE]
            full_name = c_string(record[0x28:0x46]).strip()
            if not full_name:
                continue
            stats_by_name[full_name] = _decode_item_stats(record)
    return stats_by_name


def read_item_name_table(exe_data: bytes) -> list[ItemName]:
    """Read the verified 40-record partial item table, not later item data."""
    _require_min_size(
        exe_data,
        ITEM_NAME_TABLE_END_OFFSET,
        "EXILE.EXE item name table",
    )
    result = []
    for index in range(ITEM_NAME_TABLE_COUNT):
        record = exe_data[
            ITEM_NAME_TABLE_OFFSET + index * ITEM_NAME_RECORD_SIZE :
            ITEM_NAME_TABLE_OFFSET + (index + 1) * ITEM_NAME_RECORD_SIZE
        ]
        result.append(
            ItemName(
                short_name=c_string(record[ITEM_SHORT_NAME_OFFSET : ITEM_SHORT_NAME_OFFSET + ITEM_NAME_WIDTH]),
                full_name=c_string(record[ITEM_FULL_NAME_OFFSET : ITEM_FULL_NAME_OFFSET + ITEM_NAME_WIDTH]),
            )
        )
    return result


# ---------------------------------------------------------------------------
# Dialog resources
# ---------------------------------------------------------------------------


DIALOG_RECORD_HEADER = 0x18
DIALOG_MESSAGE_MAGIC = b"\x02\x50\x82"
DIALOG_BUTTON_MAGIC = b"\x03\x50\x80"


def read_exe_special_nodes(exe_data: bytes) -> list[dict]:
    """Read RT_DIALOG records, retaining incomplete variant resources.

    Each result has the Exile II messages/buttons/action keys plus
    ``resource_id``, ``records``, ``complete``, and ``trailing``.  A resource
    is complete only when all remaining bytes are zero padding.
    """
    nodes: list[dict] = []
    for offset, length, resource_id in read_ne_resources(exe_data).get(NE_RT_DIALOG, []):
        raw = exe_data[offset : offset + length]
        p = DIALOG_RECORD_HEADER
        messages: list[str] = []
        buttons: list[str] = []
        set_sdfs: list[int] = []
        give_items: list[int] = []
        text_controls: list[int] = []
        records = 0
        while p + 7 <= len(raw):
            p += 4  # record index
            magic = raw[p : p + 3]
            if magic not in (DIALOG_MESSAGE_MAGIC, DIALOG_BUTTON_MAGIC):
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
            records += 1
            if magic == DIALOG_BUTTON_MAGIC:
                if label.strip():
                    buttons.append(label)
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
        trailing = raw[p:]
        nodes.append(
            {
                "resource_id": resource_id,
                "messages": messages,
                "buttons": buttons,
                "set_sdfs": set_sdfs,
                "give_items": give_items,
                "text_controls": text_controls,
                "records": records,
                "complete": not any(trailing),
                "trailing": trailing,
            }
        )
    return nodes


# ---------------------------------------------------------------------------
# Town records
# ---------------------------------------------------------------------------


TOWN_RECORD_COUNT = 80
TOWN_RECORD_SIZE = 0xA16
TOWN_DAT_SIZE = TOWN_RECORD_COUNT * TOWN_RECORD_SIZE
TOWN_DIM = 48
TOWN_CREATURE_OFFSET = 0x000
TOWN_CREATURE_COUNT = 24
TOWN_CREATURE_RECORD_SIZE = 6
TOWN_TERRAIN_OFFSET = 0x090
TOWN_WANDERING_LISTS_OFFSET = 0x990
TOWN_WANDERING_LIST_COUNT = 4
TOWN_WANDERING_LIST_SIZE = 4
TOWN_WANDERING_LOCS_OFFSET = 0x9A0
TOWN_WANDERING_LOC_COUNT = 4
TOWN_START_LOCS_OFFSET = 0x9A0
TOWN_START_LOC_COUNT = 4
TOWN_SPECIAL_LOCS_OFFSET = 0x9A8
TOWN_SPECIAL_IDS_OFFSET = 0x9C8
TOWN_SIGN_LOCS_OFFSET = 0x9D8
TOWN_SPECIAL_COUNT = 16
TOWN_SIGN_COUNT = 8
TOWN_LIGHTING_OFFSET = 0x9E8


@dataclass(frozen=True)
class TownCreature:
    """Raw six-byte creature fields; semantic names are inferred."""

    number: int
    attitude: int
    x: int
    y: int
    mobile: int
    time: int


@dataclass
class TownRecord:
    """A town record; undecoded fields are explicitly None."""

    index: int
    dim: int
    terrain: list[list[int]]
    creature_records: list[bytes]
    special_locs: list[tuple[int, int]]
    special_ids: list[int]
    sign_locs: list[tuple[int, int]]
    raw: bytes = field(repr=False)
    area_rects: list[tuple[int, int, int, int]] | None = None
    area_desc: list[str] | None = None
    start_locs: list[tuple[int, int]] | None = None
    wandering_lists: list[list[int]] = field(default_factory=list)
    wandering_locs: list[tuple[int, int]] = field(default_factory=list)
    creatures: list[TownCreature] = field(default_factory=list)
    lighting_type: int | None = None
    footer: bytes = field(default=b"", repr=False)
    exit_specs: list[int] | None = None
    in_town_rect: tuple[int, int, int, int] | None = None


def read_town(town_data: bytes, index: int) -> TownRecord:
    """Parse one of the 80 town records."""
    if not 0 <= index < TOWN_RECORD_COUNT:
        raise ValueError(f"town index out of range: {index}")
    base = index * TOWN_RECORD_SIZE
    end = base + TOWN_RECORD_SIZE
    _require_min_size(town_data, end, f"TOWN.DAT town {index}")
    raw = town_data[base:end]
    terrain_raw = raw[TOWN_TERRAIN_OFFSET : TOWN_TERRAIN_OFFSET + TOWN_DIM * TOWN_DIM]
    creatures = [
        raw[TOWN_CREATURE_OFFSET + i * TOWN_CREATURE_RECORD_SIZE :
            TOWN_CREATURE_OFFSET + (i + 1) * TOWN_CREATURE_RECORD_SIZE]
        for i in range(TOWN_CREATURE_COUNT)
    ]
    creature_values = [
        TownCreature(
            number=creature[0],
            attitude=creature[1],
            x=creature[2],
            y=creature[3],
            mobile=creature[4],
            time=creature[5],
        )
        for creature in creatures
    ]
    wander_lists_raw = normalize_cr(
        raw[TOWN_WANDERING_LISTS_OFFSET :
            TOWN_WANDERING_LISTS_OFFSET + TOWN_WANDERING_LIST_COUNT * TOWN_WANDERING_LIST_SIZE]
    )
    wandering_lists = [
        list(wander_lists_raw[i * TOWN_WANDERING_LIST_SIZE :
                               (i + 1) * TOWN_WANDERING_LIST_SIZE])
        for i in range(TOWN_WANDERING_LIST_COUNT)
    ]
    start_raw = normalize_cr(
        raw[TOWN_START_LOCS_OFFSET : TOWN_START_LOCS_OFFSET + TOWN_START_LOC_COUNT * 2]
    )
    wandering_locs = _locations(start_raw, 0, TOWN_WANDERING_LOC_COUNT)
    special_raw = normalize_cr(raw[TOWN_SPECIAL_LOCS_OFFSET : TOWN_SPECIAL_LOCS_OFFSET + TOWN_SPECIAL_COUNT * 2])
    ids_raw = normalize_cr(raw[TOWN_SPECIAL_IDS_OFFSET : TOWN_SPECIAL_IDS_OFFSET + TOWN_SPECIAL_COUNT])
    signs_raw = normalize_cr(raw[TOWN_SIGN_LOCS_OFFSET : TOWN_SIGN_LOCS_OFFSET + TOWN_SIGN_COUNT * 2])
    return TownRecord(
        index=index,
        dim=TOWN_DIM,
        terrain=_map(terrain_raw, 0, TOWN_DIM),
        creature_records=creatures,
        creatures=creature_values,
        special_locs=_locations(special_raw, 0, TOWN_SPECIAL_COUNT),
        special_ids=list(ids_raw),
        sign_locs=_locations(signs_raw, 0, TOWN_SIGN_COUNT),
        start_locs=wandering_locs,
        wandering_lists=wandering_lists,
        wandering_locs=wandering_locs,
        lighting_type=raw[TOWN_LIGHTING_OFFSET],
        raw=raw,
        footer=raw[TOWN_LIGHTING_OFFSET:],
    )


def read_all_towns(town_data: bytes) -> list[TownRecord]:
    _require_min_size(town_data, TOWN_DAT_SIZE, "TOWN.DAT")
    return [read_town(town_data, i) for i in range(TOWN_RECORD_COUNT)]


# ---------------------------------------------------------------------------
# Outdoor records
# ---------------------------------------------------------------------------


OUTDOOR_RECORD_COUNT = 42
OUTDOOR_RECORD_SIZE = 0x95C
OUTDOOR_DAT_SIZE = OUTDOOR_RECORD_COUNT * OUTDOOR_RECORD_SIZE
OUTDOOR_DIM = 48
OUTDOOR_METADATA_OFFSET = 0x900
OUTDOOR_SPECIAL_LOCS_OFFSET = 0x900
OUTDOOR_SPECIAL_IDS_OFFSET = 0x91A
OUTDOOR_ENTRANCE_LOCS_OFFSET = 0x928
OUTDOOR_ENTRANCE_AUX_OFFSET = 0x92E
OUTDOOR_SIGN_LOCS_OFFSET = 0x932
OUTDOOR_WANDERING_LISTS_OFFSET = 0x944
OUTDOOR_WANDERING_LIST_COUNT = 4
OUTDOOR_WANDERING_LIST_SIZE = 4
OUTDOOR_WANDERING_LOCS_OFFSET = 0x954
OUTDOOR_WANDERING_LOC_COUNT = 4
OUTDOOR_OBJECT_OFFSET = 0x944
OUTDOOR_START_LOCS_OFFSET = 0x954
OUTDOOR_SPECIAL_COUNT = 13
OUTDOOR_ENTRANCE_COUNT = 3
OUTDOOR_SIGN_COUNT = 7
OUTDOOR_START_LOC_COUNT = 4

TOWN_STRING_NAME_BASE = 0x3E9
TOWN_STRING_SIGN_BASE = 0x3EA
TOWN_STRING_STRIDE = 0x190
TOWN_SIGN_TEXT_COUNT = 8
TOWN_DIALOGUE_FALLBACK_BASE = 0x3F4
TOWN_DIALOGUE_RECORD_BASE = 0x3F5
TOWN_DIALOGUE_RECORD_COUNT = 70
TOWN_DIALOGUE_RECORD_SIZE = 5
TOWN_DIALOGUE_WILDCARD_SLOT = 25
TOWN_DIALOGUE_UNUSED_SLOT = 26
OUTDOOR_STRING_SIGN_BASE = 2
OUTDOOR_STRING_STRIDE = 10
OUTDOOR_SIGN_TEXT_COUNT = 7


@dataclass
class OutdoorRecord:
    """A verified outdoor record with raw undecoded blocks retained."""

    index: int
    dim: int
    terrain: list[list[int]]
    special_locs: list[tuple[int, int]]
    special_ids: list[int]
    town_entrance_locs: list[tuple[int, int]]
    sign_locs: list[tuple[int, int]]
    entrance_aux: bytes = field(repr=False)
    object_data: bytes = field(repr=False)
    raw: bytes = field(repr=False)
    town_entrance_dests: list[int] | None = None
    area_rects: list[tuple[int, int, int, int]] | None = None
    area_desc: list[str] | None = None
    start_locs: list[tuple[int, int]] | None = None
    wandering_lists: list[list[int]] = field(default_factory=list)
    wandering_locs: list[tuple[int, int]] = field(default_factory=list)
    exit_locs: list[tuple[int, int]] | None = None
    name: str | None = None


def read_outdoor(outdoor_data: bytes, index: int) -> OutdoorRecord:
    """Parse one of the 42 outdoor records."""
    if not 0 <= index < OUTDOOR_RECORD_COUNT:
        raise ValueError(f"outdoor sector index out of range: {index}")
    base = index * OUTDOOR_RECORD_SIZE
    end = base + OUTDOOR_RECORD_SIZE
    _require_min_size(outdoor_data, end, f"OUTDOOR.DAT sector {index}")
    raw = outdoor_data[base:end]
    terrain_raw = raw[: OUTDOOR_DIM * OUTDOOR_DIM]
    special_raw = normalize_cr(
        raw[OUTDOOR_SPECIAL_LOCS_OFFSET : OUTDOOR_SPECIAL_LOCS_OFFSET + OUTDOOR_SPECIAL_COUNT * 2]
    )
    ids_raw = normalize_cr(
        raw[OUTDOOR_SPECIAL_IDS_OFFSET : OUTDOOR_SPECIAL_IDS_OFFSET + OUTDOOR_SPECIAL_COUNT]
    )
    entrances_raw = normalize_cr(
        raw[OUTDOOR_ENTRANCE_LOCS_OFFSET : OUTDOOR_ENTRANCE_LOCS_OFFSET + OUTDOOR_ENTRANCE_COUNT * 2]
    )
    signs_raw = normalize_cr(
        raw[OUTDOOR_SIGN_LOCS_OFFSET : OUTDOOR_SIGN_LOCS_OFFSET + OUTDOOR_SIGN_COUNT * 2]
    )
    entrance_aux = normalize_cr(raw[OUTDOOR_ENTRANCE_AUX_OFFSET : OUTDOOR_ENTRANCE_AUX_OFFSET + 3])
    entrance_aux += raw[OUTDOOR_ENTRANCE_AUX_OFFSET + 3 : OUTDOOR_ENTRANCE_AUX_OFFSET + 4]
    object_data = normalize_cr(raw[OUTDOOR_OBJECT_OFFSET : OUTDOOR_OBJECT_OFFSET + 16])
    wandering_lists = [
        list(object_data[i * OUTDOOR_WANDERING_LIST_SIZE :
                         (i + 1) * OUTDOOR_WANDERING_LIST_SIZE])
        for i in range(OUTDOOR_WANDERING_LIST_COUNT)
    ]
    start_raw = normalize_cr(raw[OUTDOOR_START_LOCS_OFFSET : OUTDOOR_START_LOCS_OFFSET + OUTDOOR_START_LOC_COUNT * 2])
    wandering_locs = _locations(start_raw, 0, OUTDOOR_WANDERING_LOC_COUNT)
    return OutdoorRecord(
        index=index,
        dim=OUTDOOR_DIM,
        terrain=_map(terrain_raw, 0, OUTDOOR_DIM),
        special_locs=_locations(special_raw, 0, OUTDOOR_SPECIAL_COUNT),
        special_ids=list(ids_raw),
        town_entrance_locs=_locations(entrances_raw, 0, OUTDOOR_ENTRANCE_COUNT),
        sign_locs=_locations(signs_raw, 0, OUTDOOR_SIGN_COUNT),
        entrance_aux=entrance_aux,
        object_data=object_data,
        raw=raw,
        town_entrance_dests=list(entrance_aux[:OUTDOOR_ENTRANCE_COUNT]),
        start_locs=wandering_locs,
        wandering_lists=wandering_lists,
        wandering_locs=wandering_locs,
    )


def read_all_outdoors(outdoor_data: bytes) -> list[OutdoorRecord]:
    _require_min_size(outdoor_data, OUTDOOR_DAT_SIZE, "OUTDOOR.DAT")
    return [read_outdoor(outdoor_data, i) for i in range(OUTDOOR_RECORD_COUNT)]


@dataclass(frozen=True)
class TownText:
    index: int
    name: str
    signs: list[str]


@dataclass(frozen=True)
class OutdoorText:
    index: int
    signs: list[str]
    # No non-empty sector name was verified in the shipped EXE.
    name: str | None = None


@dataclass(frozen=True)
class TownDialogueRecord:
    p: int
    a: int
    b: int
    c: int
    keyword: str
    text1: str
    text2: str
    text3: str


@dataclass(frozen=True)
class TownDialogue:
    index: int
    name: str
    fallback: str
    records: list[TownDialogueRecord]


def read_town_dialogue(exe_data: bytes) -> list[TownDialogue]:
    """Read the 70 five-string dialogue records owned by each town.

    P=26 is unused in the shipped data and its records have no response text;
    omit it along with missing, empty, and malformed record slots.
    """
    strings = read_ne_string_resources(exe_data)
    result = []
    for index in range(TOWN_RECORD_COUNT):
        town_base = TOWN_STRING_STRIDE * index
        records = []
        for entry in range(TOWN_DIALOGUE_RECORD_COUNT):
            base = TOWN_DIALOGUE_RECORD_BASE + town_base + entry * TOWN_DIALOGUE_RECORD_SIZE
            format_text = strings.get(base, "")
            if not format_text.strip():
                continue
            match = re.fullmatch(
                r"(\d+)\D+(\d+)\D+(\d+)\D+(\d+)", format_text.strip()
            )
            if match is None:
                continue
            p, a, b, c = (int(value) for value in match.groups())
            if p == TOWN_DIALOGUE_UNUSED_SLOT:
                continue
            keyword = strings.get(base + 1, "")
            text1, text2, text3 = (
                strings.get(base + offset, "") for offset in (2, 3, 4)
            )
            if not keyword and not any((text1, text2, text3)):
                continue
            records.append(
                TownDialogueRecord(p, a, b, c, keyword, text1, text2, text3)
            )
        result.append(
            TownDialogue(
                index=index,
                name=strings.get(TOWN_STRING_NAME_BASE + town_base, ""),
                fallback=strings.get(TOWN_DIALOGUE_FALLBACK_BASE + town_base, ""),
                records=records,
            )
        )
    return result


def read_town_texts(exe_data: bytes) -> list[TownText]:
    """Read town names and eight sign texts using the code-verified ids."""
    strings = read_ne_string_resources(exe_data)
    result = []
    for index in range(TOWN_RECORD_COUNT):
        name_id = TOWN_STRING_NAME_BASE + TOWN_STRING_STRIDE * index
        sign_id = TOWN_STRING_SIGN_BASE + TOWN_STRING_STRIDE * index
        result.append(
            TownText(
                index=index,
                name=strings.get(name_id, ""),
                signs=[strings.get(sign_id + slot, "") for slot in range(TOWN_SIGN_TEXT_COUNT)],
            )
        )
    return result


def read_outdoor_texts(exe_data: bytes) -> list[OutdoorText]:
    """Read seven sign texts per sector; sector names remain unverified."""
    strings = read_ne_string_resources(exe_data)
    return [
        OutdoorText(
            index=index,
            signs=[
                strings.get(
                    OUTDOOR_STRING_SIGN_BASE + OUTDOOR_STRING_STRIDE * index + slot,
                    "",
                )
                for slot in range(OUTDOOR_SIGN_TEXT_COUNT)
            ],
        )
        for index in range(OUTDOOR_RECORD_COUNT)
    ]


# ---------------------------------------------------------------------------
# Small self-check
# ---------------------------------------------------------------------------


REPO_ROOT = Path(__file__).resolve().parents[2]
DEFAULT_GAME_DIR = REPO_ROOT / "build" / "exile1-game"


def main(argv: list[str] | None = None) -> int:
    args = sys.argv[1:] if argv is None else argv
    if len(args) > 1:
        print("usage: python3 scripts/exile1/exile1_format.py [game-directory]", file=sys.stderr)
        return 2
    game_dir = Path(args[0]) if args else DEFAULT_GAME_DIR
    try:
        exe_data = (game_dir / "EXILE.EXE").read_bytes()
        town_data = (game_dir / "TOWN.DAT").read_bytes()
        outdoor_data = (game_dir / "OUTDOOR.DAT").read_bytes()
        resources = read_ne_resources(exe_data)
        towns = read_all_towns(town_data)
        outdoors = read_all_outdoors(outdoor_data)
        nodes = read_exe_special_nodes(exe_data)
        town_texts = read_town_texts(exe_data)
        outdoor_texts = read_outdoor_texts(exe_data)
        terrain_names = read_terrain_names(exe_data)
        terrain_pictures = read_terrain_pictures(exe_data)
        monster_names = read_monster_names(exe_data)
        item_names = read_item_name_table(exe_data)
    except (OSError, ValueError, struct.error) as exc:
        print(f"exile1_format: error: {exc}", file=sys.stderr)
        return 1
    complete = sum(bool(node["complete"]) for node in nodes)
    print(f"EXILE.EXE: {sum(len(v) for v in resources.values())} resources in {len(resources)} types")
    print(f"RT_DIALOG: {len(nodes)} resources; standard-complete {complete}; variant/incomplete {len(nodes) - complete}")
    print(f"TOWN.DAT: {len(towns)} records, size 0x{TOWN_RECORD_SIZE:x}, dim {TOWN_DIM}")
    print(f"OUTDOOR.DAT: {len(outdoors)} records, size 0x{OUTDOOR_RECORD_SIZE:x}, dim {OUTDOOR_DIM}")
    town = towns[0]
    print(
        f"town 0: creatures {len(town.creatures)}, wandering lists {len(town.wandering_lists)}, "
        f"wandering locs {len(town.wandering_locs)}, lighting {town.lighting_type}, "
        f"specials {len(town.special_locs)}, signs {len(town.sign_locs)}, "
        f"first creature {town.creatures[0]}, first wandering loc {town.wandering_locs[0]}"
    )
    outdoor = outdoors[0]
    print(
        f"outdoor 0: specials {len(outdoor.special_locs)}, entrances {len(outdoor.town_entrance_locs)}, "
        f"destinations {outdoor.town_entrance_dests}, wandering lists {len(outdoor.wandering_lists)}, "
        f"wandering locs {len(outdoor.wandering_locs)}, "
        f"signs {len(outdoor.sign_locs)}, first entrance {outdoor.town_entrance_locs[0]}"
    )
    print(
        f"RT_STRING texts: town {len(town_texts)} names/{TOWN_SIGN_TEXT_COUNT} signs each, "
        f"outdoor {len(outdoor_texts)} sectors/{OUTDOOR_SIGN_TEXT_COUNT} signs each"
    )
    print(
        f"town text 0: {town_texts[0].name.strip()!r}; first sign {town_texts[0].signs[0]!r}; "
        f"outdoor text 5: first sign {outdoor_texts[5].signs[0]!r}; sector name {outdoor_texts[5].name!r}"
    )
    print(
        f"terrain names: {len(terrain_names)}; first {terrain_names[0]!r}; "
        f"monster names: {len(monster_names)}; first two {monster_names[:2]!r}; last {monster_names[-1]!r}"
    )
    print(
        f"item table: {len(item_names)} records (partial), end 0x{ITEM_NAME_TABLE_END_OFFSET:x}; "
        f"record 8 {item_names[8].short_name!r}/{item_names[8].full_name!r}"
    )
    print(
        f"terrain picture table: {len(terrain_pictures)} entries, "
        f"min {min(terrain_pictures)}, max {max(terrain_pictures)}; "
        "area descriptions and outdoor exit locations: unknown"
    )
    return 0


if __name__ == "__main__":
    sys.exit(main())
