#!/usr/bin/env python3
"""
Readers for the Exile III (Ruined World) data files.

This module is deliberately dependency-free (Python 3 standard library only)
and only knows about Exile III's on-disk formats.  The BoE-conversion logic
lives in convert_exile3.py.

Everything here was derived from the shipped EXILE3.EXE by disassembly (the
loader is FUN_1038_1e1c for TOWN.DAT) plus direct inspection of the data.

======================================================================
TOWN.DAT
======================================================================

TOWN.DAT is a flat array of 200 town slots.  The record size depends on the
slot index (this is hard-coded in the game):

    slots   0.. 39 : 6962 bytes, 64x64 map (big)
    slots  40.. 79 : 4590 bytes, 48x48 map (medium)
    slots  80..119 : 2782 bytes, 32x32 map (small)
    slots 120..199 : 1698 bytes, no map (special/empty slots)

Every record is laid out as:

    +0x000  town header (1058 bytes, 0x422)
    +0x422  size-specific block (6962-1058 = 5904 etc.)

The header is *not* the same layout as BoE's legacy town record.  The game
byteswaps selected 16-bit fields after loading (all values below are
big-endian on disk).  Reconstructed header layout (file offsets):

    0x000  int16  town_chop_time
    0x002  int16  town_chop_key
    0x004  u8[4][4] wandering monster lists
    0x014  location[4] wandering_locs
    0x01c  location[40] special_locs
    0x06c  u8[40] spec_id
    0x094  location[12] sign_locs
    0x0ac  int16  lighting type
    0x0ae  location[4] start_locs          (N,E,S,W: the side the party enters from)
    0x0b6  int16[4] exit_specs
    0x0be  location[4] exit_locs          (N,S,E,W; verified against the
                                            town-exit code FUN_10d0_252b)
    0x0c6  rectangle in_town_rect         (top,left,bottom,right)
    0x0ce  preset_item[64] (10 bytes each)
    0x34e  int16  max_num_monst (?)       (not currently used)
    0x350  int16  (unused)
    0x354  preset_field[50] (4 bytes each: int16 type, location)
    0x41a  int16  entry_bank        (message bank for the alive entry text)
    0x41c  int16  spec_on_entry    (message slot for the alive entry text)
    0x41e  int16  spec_on_entry_if_dead (message bank for the dead entry text)
    0x420  int16  entry_dead_slot  (message slot for the dead entry text)
    0x422  end of header

The size-specific block has this layout (offsets relative to block start):

    terrain[dim][dim]
    rectangle[rect_count]          (area description rectangles)
    char[rect_count][30]           (area description strings)
    creature_start[creature_count] (14 bytes each)
    u8[dim][lighting_rows]         (lighting)

Counts per map size:

    big    (64): rects 12, creatures 60, lighting rows 8
    medium (48): rects 10, creatures 40, lighting rows 6
    small  (32): rects  4, creatures 30, lighting rows 4

The 12 big-town rectangles include 2 unused extra rectangles; only the
first 10 descriptions are copied by the game, but storing all 12 is safe.

creature_start (14 bytes, big-endian where noted):

    u8 number           monster id
    u8 start_attitude   0=docile, 1=hostile-a, 2=friendly, 3=hostile-b
    u8 start_loc.x
    u8 start_loc.y
    u8 mobile
    u8 time_flag
    u8 extra1
    u8 extra2
    int16 spec1
    int16 spec2
    u8 spec_enc_code
    u8 time_code

preset_item (10 bytes, big-endian where noted):

    location loc
    int16 item_code
    int16 ability
    u8 charges
    u8 always_there
    u8 property
    u8 contained

preset_field (4 bytes, big-endian where noted):

    int16 field_type
    location loc

======================================================================
OUTDOOR.DAT
======================================================================

OUTDOOR.DAT is 90 fixed-size 3220-byte sectors:

    terrain[48][48]                 2304 bytes
    metadata                        916 bytes

Metadata appears to follow the BoE outdoor record closely, but with fixed
30-byte strings instead of BoE's length-prefixed string table.  The fields
we currently extract are:

    +262  char[8][30]  area description strings
    +502  char[30]     sector name

The adventure data in the shipped EXE also contains the town names and the
town sign strings, which TOWN.DAT itself does not store.  See
read_exe_town_strings().

======================================================================
EXILE3.EXE
======================================================================

The executable holds several string tables as 1-byte-length-prefixed
strings.  Two are used here:

* The 256 terrain type names, beginning at the first "\x0aCave Floor".
* The 256-entry terrain-id -> picture-index table at file offset 0x00B6A0
  (segment 0x10F8 offset 0x00A0).  Values below 300 index TER1.BMP..TER5.BMP
  (50 tiles per sheet, TER5 has 40); values 300+ are four-frame animation
  groups in TERANIM.BMP.  See read_terrain_picture_table() and
  terrain_picture_source().
* The per-town string table, beginning at the first "\x07Krizsan".  Each
  town record starts with:

      name (length-prefixed string)
      difficulty (length-prefixed decimal string, e.g. "2", "120")
      "" (length 0)
      "" (length 0)
      ...sign strings (length-prefixed, may be empty)...

  The record continues until the next name/difficulty/empty/empty pattern.
  This gives us town names, town difficulty ratings, and sign texts.

These are *game assets*, not code.  This module only reads them from a
user-supplied installation; nothing is copied into the repository.
"""

from __future__ import annotations

import re
import struct
from dataclasses import dataclass, field
from pathlib import Path

# ---------------------------------------------------------------------------
# Basic helpers
# ---------------------------------------------------------------------------


def be16(data: bytes, offset: int) -> int:
    """Read a big-endian signed 16-bit integer."""
    return struct.unpack_from(">h", data, offset)[0]


def beu16(data: bytes, offset: int) -> int:
    """Read a big-endian unsigned 16-bit integer."""
    return struct.unpack_from(">H", data, offset)[0]


def loc(data: bytes, offset: int) -> tuple[int, int]:
    return data[offset], data[offset + 1]


def c_string(raw: bytes) -> str:
    """Decode a NUL-padded fixed-width string."""
    return raw.split(b"\0", 1)[0].decode("latin-1", errors="replace")


@dataclass(frozen=True)
class TownLayout:
    first: int
    count: int
    record_size: int
    dim: int
    terrain_size: int
    rect_count: int
    creature_count: int
    lighting_rows: int

    @property
    def block_offset(self) -> int:
        return 0x422

    @property
    def rect_offset(self) -> int:
        return self.block_offset + self.terrain_size

    @property
    def area_offset(self) -> int:
        return self.rect_offset + 8 * self.rect_count

    @property
    def creature_offset(self) -> int:
        return self.area_offset + 30 * self.rect_count

    @property
    def lighting_offset(self) -> int:
        return self.creature_offset + 14 * self.creature_count


# The four record classes used by the game.  The last one has no map and is
# represented for completeness (the converter skips those slots).
TOWN_LAYOUTS: tuple[TownLayout, ...] = (
    TownLayout(0, 40, 6962, 64, 0x1000, 12, 60, 8),
    TownLayout(40, 40, 4590, 48, 0x900, 10, 40, 6),
    TownLayout(80, 40, 2782, 32, 0x400, 4, 30, 4),
    # Map-less slots: 1698 bytes; 30 creature starts, 15x8 and 10x10 blocks.
    TownLayout(120, 80, 1698, 0, 0, 0, 30, 0),
)

TOWN_RECORD_COUNT = 200
OUTDOOR_RECORD_COUNT = 90
OUTDOOR_RECORD_SIZE = 3220
OUTDOOR_DIM = 48


def layout_for_town(index: int) -> TownLayout:
    for layout in TOWN_LAYOUTS:
        if layout.first <= index < layout.first + layout.count:
            return layout
    raise ValueError(f"town index out of range: {index}")


def town_record_offset(index: int) -> int:
    offset = 0
    for layout in TOWN_LAYOUTS:
        if index < layout.first:
            break
        if index < layout.first + layout.count:
            return offset + (index - layout.first) * layout.record_size
        offset += layout.count * layout.record_size
    raise ValueError(f"town index out of range: {index}")


# ---------------------------------------------------------------------------
# Town records
# ---------------------------------------------------------------------------


@dataclass
class CreatureStart:
    number: int
    attitude: int
    x: int
    y: int
    mobile: int
    time_flag: int
    extra1: int
    extra2: int
    spec1: int
    spec2: int
    spec_enc_code: int
    time_code: int

    @property
    def in_bounds(self) -> bool:
        return self.x >= 0 and self.y >= 0


@dataclass
class PresetItem:
    x: int
    y: int
    code: int
    ability: int
    charges: int
    always_there: int
    property: int
    contained: int


@dataclass
class PresetField:
    x: int
    y: int
    field_type: int


@dataclass
class ChunkPlacement:
    """One 8x8 template chunk placed into a mapless town (slots 120..199)."""
    chunk: int
    flag: int
    rotation: int
    x: int
    y: int


@dataclass
class MaplessArea:
    """One of the ten 8-byte rect + terrain/mode records in a mapless town.

    The raw rect is top,left,bottom,right; it is stored here as
    ``(left, top, right, bottom)`` so the assembler can use it directly as
    x1,y1,x2,y2.  ``terrain`` is the fill terrain and ``mode`` selects
    border-only vs. full fill in the original game.
    """
    rect: tuple[int, int, int, int]
    terrain: int
    mode: int


@dataclass
class TownRecord:
    index: int
    layout: TownLayout
    terrain: list[list[int]]
    lighting: list[list[int]]
    area_rects: list[tuple[int, int, int, int]]
    area_desc: list[str]
    creatures: list[CreatureStart]
    special_locs: list[tuple[int, int]]
    spec_id: list[int]
    sign_locs: list[tuple[int, int]]
    start_locs: list[tuple[int, int]]
    exit_locs: list[tuple[int, int]]
    exit_specs: list[int]
    in_town_rect: tuple[int, int, int, int]
    wandering: list[list[int]]
    wandering_locs: list[tuple[int, int]]
    preset_items: list[PresetItem]
    preset_fields: list[PresetField]
    chop_time: int
    chop_key: int
    lighting_type: int
    entry_bank: int
    spec_on_entry: int
    spec_on_entry_if_dead: int
    entry_dead_slot: int
    difficulty: int
    chunks: list[ChunkPlacement] = field(default_factory=list)
    mapless_areas: list[MaplessArea] = field(default_factory=list)
    mapless: bool = False


def _read_creature_starts(data: bytes, offset: int, count: int) -> list[CreatureStart]:
    creatures = []
    for i in range(count):
        p = offset + i * 14
        creatures.append(
            CreatureStart(
                number=data[p],
                attitude=data[p + 1],
                x=data[p + 2],
                y=data[p + 3],
                mobile=data[p + 4],
                time_flag=data[p + 5],
                extra1=data[p + 6],
                extra2=data[p + 7],
                # The original loader byte-swaps the two words at +10 and
                # +12; the two bytes at +8/+9 are the encounter and time
                # codes.  (The old parser had these shifted by two bytes.)
                spec1=be16(data, p + 10),
                spec2=be16(data, p + 12),
                spec_enc_code=data[p + 8],
                time_code=data[p + 9],
            )
        )
    return creatures


def _read_preset_items(data: bytes, offset: int, count: int) -> list[PresetItem]:
    items = []
    for i in range(count):
        p = offset + i * 10
        items.append(
            PresetItem(
                x=data[p],
                y=data[p + 1],
                code=be16(data, p + 2),
                ability=be16(data, p + 4),
                charges=data[p + 6],
                always_there=data[p + 7],
                property=data[p + 8],
                contained=data[p + 9],
            )
        )
    return items


def _read_preset_fields(data: bytes, offset: int, count: int) -> list[PresetField]:
    fields = []
    for i in range(count):
        p = offset + i * 4
        fields.append(PresetField(x=data[p + 2], y=data[p + 3], field_type=be16(data, p)))
    return fields


def read_town(town_data: bytes, index: int) -> TownRecord | None:
    """Parse one town slot.  Returns None for the map-less slots 120..199."""
    layout = layout_for_town(index)
    mapless = layout.dim == 0
    chunks: list[ChunkPlacement] = []
    mapless_areas: list[MaplessArea] = []

    base = town_record_offset(index)
    rec = town_data[base : base + layout.record_size]
    if len(rec) != layout.record_size:
        raise ValueError(f"TOWN.DAT is truncated at town {index}")

    if mapless:
        # Slots 120..199 have a header plus a 640-byte block of 30 creature
        # starts, 15x8 and 10x10 records.  They have no terrain of their own:
        # the game reuses the outdoor sector's terrain for these "outdoor
        # towns".  The converter fills in that terrain.
        terrain = []
        lighting = []
        area_rects = []
        area_desc = []
        creatures = _read_creature_starts(rec, 0x422, 30)

        # The 640-byte block after the header is:
        #   +0x000  30 creature starts (14 bytes each)
        #   +0x1A4  15 chunk placements (8 bytes each)
        #   +0x21C  10 area records (8-byte rect + terrain + mode)
        # The terrain itself is assembled from the chunk library (town 20's
        # 64x64 map) by FUN_1038_1600 in the original game.
        for i in range(15):
            p = 0x422 + 0x1A4 + i * 8
            chunks.append(
                ChunkPlacement(
                    chunk=be16(rec, p),
                    flag=be16(rec, p + 2),
                    rotation=rec[p + 4],
                    x=rec[p + 6],
                    y=rec[p + 7],
                )
            )
        for i in range(10):
            p = 0x422 + 0x21C + i * 10
            # The loader pair-swaps the four words (Windows RECT order) and
            # then byte-swaps each word.  [A,B,C,D] becomes [B,A,D,C].
            a, b, c, d = (
                be16(rec, p),
                be16(rec, p + 2),
                be16(rec, p + 4),
                be16(rec, p + 6),
            )
            mapless_areas.append(
                MaplessArea(rect=(b, a, d, c), terrain=rec[p + 8], mode=rec[p + 9])
            )
    else:
        # The TOWN.DAT terrain block is x-major: terrain[x][y], x is the slow
        # index.  This is what the large-town loader reads directly into the
        # game's x-major terrain buffer, and what FUN_1048_3B36 indexes with
        # stride 0x40 (x * 64 + y).
        terrain = [
            [rec[layout.block_offset + x * layout.dim + y] for y in range(layout.dim)]
            for x in range(layout.dim)
        ]

        # Town area rectangles are stored top,left,bottom,right (the same order
        # as the game's legacy Rect struct), NOT Windows left,top,right,bottom.
        # Reading them as Windows RECTs transposes every room: the Fort
        # Emergence guest quarters is at x=57..63, y=3..18, and its raw rect is
        # (3,57,18,63).  The bounds rect below is different; see in_town_rect.
        area_rects = []
        for i in range(layout.rect_count):
            p = layout.rect_offset + i * 8
            top, left, bottom, right = (
                be16(rec, p),
                be16(rec, p + 2),
                be16(rec, p + 4),
                be16(rec, p + 6),
            )
            area_rects.append((top, left, bottom, right))

        area_desc = []
        for i in range(layout.rect_count):
            p = layout.area_offset + i * 30
            area_desc.append(c_string(rec[p : p + 30]))

        creatures = _read_creature_starts(rec, layout.creature_offset, layout.creature_count)

        lighting = []
        for r in range(layout.lighting_rows):
            p = layout.lighting_offset + r * layout.dim
            lighting.append([rec[p + c] for c in range(layout.dim)])

    special_locs = [loc(rec, 0x1C + i * 2) for i in range(40)]
    # 0xFF is the unused sentinel; valid special ids may legitimately be
    # greater than 127, so only translate the sentinel.
    spec_id = [
        -1 if rec[0x6C + i] == 0xFF else rec[0x6C + i]
        for i in range(40)
    ]
    sign_locs = [loc(rec, 0x94 + i * 2) for i in range(12)]
    start_locs = [loc(rec, 0xAE + i * 2) for i in range(4)]
    exit_specs = [be16(rec, 0xB6 + i * 2) for i in range(4)]
    exit_locs = [loc(rec, 0xBE + i * 2) for i in range(4)]
    # The town activity rectangle uses the same top,left,bottom,right order
    # as the area rectangles.  Treating it as a Windows left,top,right,bottom
    # RECT transposes it; Fort Emergence then excludes its own guest quarters
    # and the party is pushed outdoors as soon as it moves.
    top, left, bottom, right = (
        be16(rec, 0xC6),
        be16(rec, 0xC8),
        be16(rec, 0xCA),
        be16(rec, 0xCC),
    )
    in_town_rect = (top, left, bottom, right)
    wandering = [[rec[0x04 + w * 4 + m] for m in range(4)] for w in range(4)]
    wandering_locs = [loc(rec, 0x14 + i * 2) for i in range(4)]
    preset_items = _read_preset_items(rec, 0xCE, 64)
    preset_fields = _read_preset_fields(rec, 0x354, 50)

    return TownRecord(
        index=index,
        layout=layout,
        terrain=terrain,
        lighting=lighting,
        area_rects=area_rects,
        area_desc=area_desc,
        creatures=creatures,
        special_locs=special_locs,
        spec_id=spec_id,
        sign_locs=sign_locs,
        start_locs=start_locs,
        exit_locs=exit_locs,
        exit_specs=exit_specs,
        in_town_rect=in_town_rect,
        wandering=wandering,
        wandering_locs=wandering_locs,
        preset_items=preset_items,
        preset_fields=preset_fields,
        chop_time=be16(rec, 0x000),
        chop_key=be16(rec, 0x002),
        lighting_type=be16(rec, 0x0AC),
        entry_bank=be16(rec, 0x41A),
        spec_on_entry=be16(rec, 0x41C),
        spec_on_entry_if_dead=be16(rec, 0x41E),
        entry_dead_slot=be16(rec, 0x420),
        difficulty=be16(rec, 0x420),
        chunks=chunks,
        mapless_areas=mapless_areas,
        mapless=mapless,
    )


# ---------------------------------------------------------------------------
# Mapless-town chunk assembler (FUN_1038_1600)
# ---------------------------------------------------------------------------
# Slots 120..199 have no terrain of their own.  The original game assembles
# their 48x48 map from 8x8 chunks taken from a 64x64 chunk library, which in
# turn is loaded from town slot 20's terrain (FUN_1038_3f89).  Chunk index 70
# is the "skip" marker.  A rotation of 4..7 means "mirror rows, then rotate".
CHUNK_SKIP = 70
CHUNK_LIBRARY_TOWN = 20
CHUNK_GRID = 8
CHUNK_TILE = 8
CHUNK_MAP_DIM = 48
CHUNK_DEFAULT_TERRAIN = 2  # grass

# Terrain-id cycles applied after a 90-degree chunk rotation.  These keep
# directional wall/door pieces pointing the right way.
CHUNK_ROT_CYCLES: tuple[tuple[int, int, int, int], ...] = (
    (0xAB, 0xAA, 0xA9, 0xA8),
    (0xB5, 0x9E, 0xB3, 0x9C),
    (0x46, 0x41, 0x44, 0x43),
    (0x33, 0x39, 0x37, 0x35),
)
CHUNK_ROT_SWAPS: tuple[tuple[int, int], ...] = (
    (0xAF, 0xB0),
    (0xB1, 0xB2),
    (0x9D, 0xB4),
    (0x42, 0x45),
    (0xE4, 0xE5),
    (0xFD, 0xFE),
)
# Mirrored chunks use a smaller set of swaps (the 0x43/0x41 flip).
CHUNK_FLIP_SWAPS: tuple[tuple[int, int], ...] = (
    (0xA9, 0xAB),
    (0x9C, 0x9E),
    (0x41, 0x43),
)


def _apply_chunk_rotation_rules(
    block: list[list[int]],
    cycles: tuple[tuple[int, int, int, int], ...],
    swaps: tuple[tuple[int, int], ...],
) -> None:
    lookup: dict[int, int] = {}
    for a, b, c, d in cycles:
        lookup[a] = b
        lookup[b] = c
        lookup[c] = d
        lookup[d] = a
    for a, b in swaps:
        if a not in lookup:
            lookup[a] = b
        if b not in lookup:
            lookup[b] = a
    if not lookup:
        return
    for x in range(CHUNK_TILE):
        row = block[x]
        for y in range(CHUNK_TILE):
            row[y] = lookup.get(row[y], row[y])


def apply_mapless_areas(
    terrain: list[list[int]], areas: list[MaplessArea]
) -> None:
    """Apply the ten mapless-town area records (FUN_1038_1440).

    Mode 0 fills the whole rect; mode 1 fills only its border.  Modes 2/3
    are border fills with a random density in the original; using a solid
    border is close enough and deterministic.  Modes >= 4 are skipped by
    the original loader as well.
    """
    dim = len(terrain)
    for area in areas:
        x1, y1, x2, y2 = area.rect
        if not (0 <= x1 <= x2 < dim and 0 <= y1 <= y2 < dim):
            continue
        if area.mode >= 4:
            continue
        for x in range(x1, x2 + 1):
            for y in range(y1, y2 + 1):
                if area.mode != 0 and not (
                    x == x1 or x == x2 or y == y1 or y == y2
                ):
                    continue
                terrain[x][y] = area.terrain


def assemble_mapless_terrain(
    library: list[list[int]],
    chunks: list[ChunkPlacement],
    areas: list[MaplessArea] | None = None,
    dim: int = CHUNK_MAP_DIM,
    default_terrain: int = CHUNK_DEFAULT_TERRAIN,
) -> list[list[int]]:
    """Assemble a mapless town from the town-20 chunk library.

    Returns an x-major ``terrain[x][y]`` grid, matching the rest of the
    converter (and the game's internal x*64+y town buffer).
    """
    terrain = [[default_terrain] * dim for _ in range(dim)]
    # The original applies the area fills before placing the chunks.
    if areas:
        apply_mapless_areas(terrain, areas)
    if not library:
        return terrain
    lib_dim = len(library)

    for place in chunks:
        if place.chunk >= CHUNK_SKIP:
            continue
        origin_x = (place.chunk % CHUNK_GRID) * CHUNK_TILE
        origin_y = (place.chunk // CHUNK_GRID) * CHUNK_TILE
        block = [
            [
                library[origin_x + x][origin_y + y]
                if origin_x + x < lib_dim and origin_y + y < lib_dim
                else 0
                for y in range(CHUNK_TILE)
            ]
            for x in range(CHUNK_TILE)
        ]
        if place.rotation >= 4:
            # Mirror the rows (x -> 7-x), then fix the directional pieces.
            block = [[block[CHUNK_TILE - 1 - x][y] for y in range(CHUNK_TILE)] for x in range(CHUNK_TILE)]
            _apply_chunk_rotation_rules(block, (), CHUNK_FLIP_SWAPS)
        for _ in range(place.rotation % 4):
            # new[7-y][x] = old[x][y]  (90-degree rotation)
            rotated = [[0] * CHUNK_TILE for _ in range(CHUNK_TILE)]
            for x in range(CHUNK_TILE):
                for y in range(CHUNK_TILE):
                    rotated[CHUNK_TILE - 1 - y][x] = block[x][y]
            block = rotated
            _apply_chunk_rotation_rules(block, CHUNK_ROT_CYCLES, CHUNK_ROT_SWAPS)
        for x in range(CHUNK_TILE):
            dst_x = place.x + x
            if dst_x < 0 or dst_x >= dim:
                continue
            for y in range(CHUNK_TILE):
                dst_y = place.y + y
                if dst_y < 0 or dst_y >= dim:
                    continue
                value = block[x][y]
                # Values 0..4 are transparent (the default fill shows through).
                if value > 4:
                    terrain[dst_x][dst_y] = value
    return terrain


def read_all_towns(town_data: bytes) -> list[TownRecord | None]:
    return [read_town(town_data, i) for i in range(TOWN_RECORD_COUNT)]


# ---------------------------------------------------------------------------
# Outdoor records
# ---------------------------------------------------------------------------

OUTDOOR_AREA_OFFSET = 262
OUTDOOR_AREA_COUNT = 8
OUTDOOR_AREA_WIDTH = 30
OUTDOOR_AREA_RECT_OFFSET = 198  # meta + 198 = file 0x9C6
OUTDOOR_NAME_OFFSET = 502
OUTDOOR_NAME_WIDTH = 30

# The 20-byte records at meta+0x5E are outdoor object placements (terrain
# objects such as wall paintings, crossed weapons and doors), not wandering
# monster groups.  Do not parse them as encounters.


@dataclass
class OutdoorRecord:
    index: int
    terrain: list[list[int]]
    area_desc: list[str]
    # BoE-style (top, left, bottom, right) rectangles; one per area_desc.
    area_rects: list[tuple[int, int, int, int]]
    # special_locs[18] / special_id[18] at meta+0 / meta+36.
    special_locs: list[tuple[int, int]]
    special_ids: list[int]
    name: str
    # Town entrances: (x, y, town number).  The legacy outdoor record stores
    # exit_locs[8] followed by exit_dests[8].
    city_locs: list[tuple[int, int, int]]
    # Outdoor sign locations (8 entries, including (0,0) placeholders) and
    # the corresponding text from the EXE sign table.
    sign_locs: list[tuple[int, int]]
    sign_texts: list[str] = field(default_factory=list)
    # Four 24-byte encounter groups at meta+0x5E: 7 hostile and 3 friendly
    # monster ids.  The same four groups drive wandering and scripted outdoor
    # encounters in the original engine.
    encounters: list[tuple[list[int], list[int]]] = field(default_factory=list)
    # Four wandering monster spawn locations at meta+0xBE.
    wandering_locs: list[tuple[int, int]] = field(default_factory=list)


def read_outdoor(outdoor_data: bytes, index: int) -> OutdoorRecord:
    base = index * OUTDOOR_RECORD_SIZE
    rec = outdoor_data[base : base + OUTDOOR_RECORD_SIZE]
    if len(rec) != OUTDOOR_RECORD_SIZE:
        raise ValueError(f"OUTDOOR.DAT is truncated at sector {index}")

    # x-major, same as TOWN.DAT and the legacy outdoor_record_type.
    terrain = [
        [rec[x * OUTDOOR_DIM + y] for y in range(OUTDOOR_DIM)]
        for x in range(OUTDOOR_DIM)
    ]
    meta = rec[OUTDOOR_DIM * OUTDOOR_DIM :]
    area_desc = [
        c_string(
            meta[
                OUTDOOR_AREA_OFFSET
                + i * OUTDOOR_AREA_WIDTH : OUTDOOR_AREA_OFFSET
                + (i + 1) * OUTDOOR_AREA_WIDTH
            ]
        )
        for i in range(OUTDOOR_AREA_COUNT)
    ]
    # Outdoor area rectangles are top,left,bottom,right, the same as town
    # area rectangles.  For sector 73, "Near Fort Emergence" is raw
    # (22,20,24,25) and covers x=20..25, y=22..24, including the town
    # entrance at (20,25).  Treating it as a Windows RECT transposes it.
    area_rects = []
    for i in range(OUTDOOR_AREA_COUNT):
        p = OUTDOOR_AREA_RECT_OFFSET + i * 8
        top, left, bottom, right = (
            be16(meta, p),
            be16(meta, p + 2),
            be16(meta, p + 4),
            be16(meta, p + 6),
        )
        area_rects.append((top, left, bottom, right))
    special_locs = [loc(meta, i * 2) for i in range(18)]
    special_ids = [meta[36 + i] for i in range(18)]
    name = c_string(
        meta[OUTDOOR_NAME_OFFSET : OUTDOOR_NAME_OFFSET + OUTDOOR_NAME_WIDTH]
    )
    # Same layout as BoE's legacy outdoor record: exit_locs[8] then
    # exit_dests[8], then sign_locs[8].
    city_locs = []
    for i in range(8):
        x = meta[54 + i * 2]
        y = meta[55 + i * 2]
        dest = meta[70 + i]
        if (x, y) != (0, 0) and dest < 200:
            city_locs.append((x, y, dest))
    # Keep all eight entries so the sign-text mapping stays aligned.
    sign_locs = [loc(meta, 78 + i * 2) for i in range(8)]
    encounters = []
    for group in range(4):
        base = 94 + group * 24
        monsters = [
            meta[base + i] for i in range(7)
            if meta[base + i] not in (0, 255)
        ]
        friendly = [
            meta[base + 7 + i] for i in range(3)
            if meta[base + 7 + i] not in (0, 255)
        ]
        encounters.append((monsters, friendly))
    wandering_locs = [loc(meta, 190 + i * 2) for i in range(4)]
    return OutdoorRecord(
        index=index,
        terrain=terrain,
        area_desc=area_desc,
        area_rects=area_rects,
        special_locs=special_locs,
        special_ids=special_ids,
        name=name,
        city_locs=city_locs,
        sign_locs=sign_locs,
        encounters=encounters,
        wandering_locs=wandering_locs,
    )


OUTDOOR_SIGN_CATEGORY_BASE = 90
OUTDOOR_SIGN_CATEGORY_STRIDE = 300
OUTDOOR_SIGN_SLOTS_PER_BLOCK = 16


def read_outdoor_sign_texts(
    exe_data: bytes, outdoors: list[OutdoorRecord]
) -> list[list[str]]:
    """Read the outdoor sign strings using the game's category/index rule.

    FUN_1010_10bb compares each of the eight sign_locs with the look tile and
    calls FUN_1020_4bce with (sector + 200, sign_index).  The outdoor branch
    of FUN_1020_4bce computes:

        category = 90 + sector // 10
        index = 20 * (sector % 10) + sign_index + 1
        string_id = category * 300 + index

    LOADSTRING addresses 16 length-prefixed strings per NE resource block:
    block = (string_id >> 4) + 1 and slot = string_id & 15.  Keep the slot
    positions intact; in particular, do not compact empty or "Sign" entries.
    """
    resources = read_ne_resources(exe_data).get(0x8006, [])
    blocks: dict[int, list[str]] = {}
    for off, length, rid in resources:
        block_id = rid & 0x7FFF
        raw = exe_data[off : off + length]
        strings: list[str] = []
        p = 0
        for _ in range(OUTDOOR_SIGN_SLOTS_PER_BLOCK):
            if p >= len(raw):
                strings.append("")
                continue
            string_length = raw[p]
            p += 1
            if string_length == 0:
                strings.append("")
                continue
            if p + string_length > len(raw):
                strings.append("")
                break
            strings.append(
                raw[p : p + string_length].decode("latin-1", errors="replace")
            )
            p += string_length
        strings.extend([""] * (OUTDOOR_SIGN_SLOTS_PER_BLOCK - len(strings)))
        blocks[block_id] = strings

    result: list[list[str]] = []
    for sector in outdoors:
        texts = [""] * 8
        category = OUTDOOR_SIGN_CATEGORY_BASE + sector.index // 10
        for sign_index in range(8):
            string_id = (
                category * OUTDOOR_SIGN_CATEGORY_STRIDE
                + 20 * (sector.index % 10)
                + sign_index
                + 1
            )
            block_id = (string_id >> 4) + 1
            slot = string_id & (OUTDOOR_SIGN_SLOTS_PER_BLOCK - 1)
            text = blocks.get(block_id, [""] * OUTDOOR_SIGN_SLOTS_PER_BLOCK)[slot]
            if text == "Sign" or any(
                (ord(ch) < 32 or 127 <= ord(ch) <= 159) and ch not in "\n\t"
                for ch in text
            ):
                text = ""
            texts[sign_index] = text
        result.append(texts)
    return result


def read_all_outdoors(outdoor_data: bytes) -> list[OutdoorRecord]:
    return [read_outdoor(outdoor_data, i) for i in range(OUTDOOR_RECORD_COUNT)]


# ---------------------------------------------------------------------------
# EXE string tables
# ---------------------------------------------------------------------------


def _read_lp_strings(data: bytes, offset: int, count: int, skip_nul_padding: bool = False) -> list[str]:
    result = []
    p = offset
    for _ in range(count):
        if skip_nul_padding:
            while p < len(data) and data[p] == 0:
                p += 1
        length = data[p]
        result.append(data[p + 1 : p + 1 + length].decode("latin-1", errors="replace"))
        p += 1 + length
    return result


def read_terrain_names(exe_data: bytes) -> list[str]:
    """Read the 256 Exile III terrain names from the executable."""
    marker = b"\x0aCave Floor"
    p = exe_data.find(marker)
    if p < 0:
        raise ValueError("Could not find the Exile III terrain-name table")
    names = _read_lp_strings(exe_data, p, 256, skip_nul_padding=True)
    if names[0] != "Cave Floor":
        raise ValueError("Unexpected terrain-name table")
    return names


# ---------------------------------------------------------------------------
# Terrain picture table
# ---------------------------------------------------------------------------

# EXILE3.EXE stores the terrain-id -> picture-index mapping as 256
# little-endian 16-bit values at segment 0x10F8 offset 0x00A0, i.e. file
# offset 0x00B6A0.  The map renderer FUN_1048_2F5F reads a terrain byte and
# calls FUN_1048_2A2A(terrain); that function indexes this table and queues
# the returned graphic via FUN_1048_2825.  The lazy graphics loader
# FUN_1048_3200 then loads the sheet that contains the graphic.
#
# Values below 300 are flat tile numbers in TER1.BMP..TER5.BMP (50 tiles
# per sheet, except TER5 which has 40).  Values 300+ are four-frame
# animation groups in TERANIM.BMP.  For a value v >= 300 the first frame is:
#
#     group = v - 300
#     row   = group % 5
#     col   = (group // 5) * 4
#     tile  = row * 12 + col          (TERANIM.BMP is 12 tiles wide)
#
# The game forms the other three frames by adding 800/900/1000 to v.  For
# the scenario converter the first frame is a deterministic static picture.
TERRAIN_PICTURE_TABLE_OFFSET = 0x00B6A0
TERRAIN_PICTURE_TABLE_COUNT = 256
TERRAIN_PICTURE_SHEETS = ("TER1.BMP", "TER2.BMP", "TER3.BMP", "TER4.BMP", "TER5.BMP")
TERANIM_SHEET = "TERANIM.BMP"
TERANIM_COLUMNS = 12

# Sanity anchors from the shipped build.  If a different EXILE3.EXE build
# moves the table these will fail loudly instead of producing wrong maps.
TERRAIN_PICTURE_ANCHORS = {
    0: 0,       # Cave Floor -> TER1 tile 0
    2: 2,       # Grass      -> TER1 tile 2
    50: 46,     # Water      -> TER1 tile 46
    75: 304,    # Lava       -> TERANIM tile 48 (first frame)
    100: 88,    # Wall       -> TER2 tile 38
    232: 202,   # Road       -> TER5 tile 2
}


def read_terrain_picture_table(exe_data: bytes) -> list[int]:
    """Read the terrain-id -> picture-index table from EXILE3.EXE."""
    need = TERRAIN_PICTURE_TABLE_OFFSET + TERRAIN_PICTURE_TABLE_COUNT * 2
    if len(exe_data) < need:
        raise ValueError("EXILE3.EXE is too short for the terrain picture table")
    table = [
        struct.unpack_from(
            "<H", exe_data, TERRAIN_PICTURE_TABLE_OFFSET + i * 2
        )[0]
        for i in range(TERRAIN_PICTURE_TABLE_COUNT)
    ]
    for terrain_id, expected in TERRAIN_PICTURE_ANCHORS.items():
        if table[terrain_id] != expected:
            raise ValueError(
                "Unexpected Exile III terrain picture table "
                f"(terrain {terrain_id} = {table[terrain_id]}, expected {expected}); "
                "this EXILE3.EXE build may use a different offset"
            )
    return table


def terrain_picture_source(picture: int) -> tuple[str, int]:
    """Map a terrain picture index to ``(BMP sheet, tile index in sheet)``.

    Animated pictures (>= 300) return their first animation frame.  The
    converter uses that static frame for the BoE scenario.
    """
    if picture < 0:
        raise ValueError(f"negative terrain picture: {picture}")
    if picture < 300:
        if picture < 50:
            return (TERRAIN_PICTURE_SHEETS[0], picture)
        if picture < 100:
            return (TERRAIN_PICTURE_SHEETS[1], picture - 50)
        if picture < 150:
            return (TERRAIN_PICTURE_SHEETS[2], picture - 100)
        if picture < 200:
            return (TERRAIN_PICTURE_SHEETS[3], picture - 150)
        if picture < 250:
            return (TERRAIN_PICTURE_SHEETS[4], picture - 200)
        raise ValueError(f"terrain picture {picture} is outside TER1..TER5")
    group = picture - 300
    row = group % 5
    col = (group // 5) * 4
    return (TERANIM_SHEET, row * TERANIM_COLUMNS + col)


@dataclass
class ExeTownStrings:
    offset: int
    name: str
    difficulty: int
    signs: list[str] = field(default_factory=list)


def _looks_like_exe_town_strings(data: bytes, p: int) -> bool:
    """Check for the name / decimal difficulty / empty / empty pattern."""
    if p >= len(data):
        return False
    name_len = data[p]
    if name_len == 0 or name_len > 60:
        return False
    q = p + 1 + name_len
    if q >= len(data):
        return False
    diff_len = data[q]
    if diff_len == 0 or diff_len > 4:
        return False
    diff = data[q + 1 : q + 1 + diff_len]
    if not all(48 <= c <= 57 for c in diff):
        return False
    q2 = q + 1 + diff_len
    if q2 + 2 > len(data):
        return False
    if data[q2] != 0 or data[q2 + 1] != 0:
        return False
    name = data[p + 1 : p + 1 + name_len]
    return all(32 <= c < 127 for c in name)


def read_exe_town_strings(exe_data: bytes) -> list[ExeTownStrings]:
    """Extract the per-town name / difficulty / sign strings.

    The table is scanned for the structural pattern rather than relying on
    a fixed offset, so this keeps working with the Exile III shareware and
    registered builds (which differ in a few strings).  Each record holds the
    name, difficulty, two empty comment strings, and the town's 12 sign
    strings (empty strings are meaningful positions).
    """
    starts = []
    for p in range(len(exe_data) - 80):
        if _looks_like_exe_town_strings(exe_data, p):
            starts.append(p)
    starts.sort()

    records: list[ExeTownStrings] = []
    for i, start in enumerate(starts):
        end = starts[i + 1] if i + 1 < len(starts) else len(exe_data)
        name_len = exe_data[start]
        name = exe_data[start + 1 : start + 1 + name_len].decode(
            "latin-1", errors="replace"
        )
        q = start + 1 + name_len
        diff_len = exe_data[q]
        difficulty = int(exe_data[q + 1 : q + 1 + diff_len].decode("ascii"))
        q += 1 + diff_len
        # Two empty comment strings.
        q += 1
        q += 1
        # Exile III assigns sign text to the town header's 12 sign_locs by
        # position.  The record has a fixed-size string table with long runs of
        # empty padding between sign entries, so read the non-empty strings in
        # order until all 12 positions are filled or this record ends.  Do not
        # read past `end`: the next record begins with its name/difficulty and
        # used to be pulled in as bogus sign text.
        signs = []
        while len(signs) < 12 and q < end:
            length = exe_data[q]
            text = exe_data[q + 1 : q + 1 + length]
            q += 1 + length
            if not text:
                continue
            signs.append(text.decode("latin-1", errors="replace"))
        records.append(ExeTownStrings(offset=start, name=name, difficulty=difficulty, signs=signs))
    return records


OUTDOOR_TEXT_RESOURCE_BASE = 173
OUTDOOR_TEXT_SECTORS = 90


def read_ne_resources(exe_data: bytes) -> dict[int, list[tuple[int, int, int]]]:
    """Return NE resource entries as ``{type_id: [(offset, length, id)]}``.

    Exile's resources are stored with the standard 12-byte entry layout, but
    the table begins with a type count word before the type blocks.
    """
    if len(exe_data) < 0x40:
        return {}
    ne = struct.unpack_from("<I", exe_data, 0x3C)[0]
    if exe_data[ne : ne + 2] != b"NE":
        return {}
    def le16(offset: int) -> int:
        return struct.unpack_from("<H", exe_data, offset)[0]

    rsrc = le16(ne + 0x24)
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
            p += 12
            entries.append((off << align, length << align, rid))
        result[tid] = entries
    return result


RT_STRING_SLOTS_PER_BLOCK = 16


def read_rt_string_blocks(exe_data: bytes) -> dict[int, list[str]]:
    """Read the 0x8006 RT_STRING resources, keyed by their masked id."""
    blocks: dict[int, list[str]] = {}
    for off, length, rid in read_ne_resources(exe_data).get(0x8006, []):
        raw = exe_data[off : off + length]
        strings: list[str] = []
        p = 0
        for _ in range(RT_STRING_SLOTS_PER_BLOCK):
            if p >= len(raw):
                strings.extend([""] * (RT_STRING_SLOTS_PER_BLOCK - len(strings)))
                break
            string_length = raw[p]
            p += 1
            if string_length == 0:
                strings.append("")
                continue
            if p + string_length > len(raw):
                strings.append("")
                strings.extend([""] * (RT_STRING_SLOTS_PER_BLOCK - len(strings)))
                break
            strings.append(
                raw[p : p + string_length].decode("latin-1", errors="replace")
            )
            p += string_length
        # Alignment zeroes after the sixteenth string are resource padding.
        blocks[rid & 0x7FFF] = strings
    return blocks


def town_text_bank(town_index: int) -> int:
    """Return the executable text-bank index used by a town."""
    if town_index < 20:
        return (town_index - town_index % 4) // 5 + 52
    if town_index < 40:
        return town_index // 5 + 52
    return (town_index - 40) // 10 + 60


def town_special_messages(
    exe_data: bytes,
    town_index: int,
    spec_id: int,
    blocks: dict[int, list[str]] | None = None,
) -> list[str]:
    """Return the non-empty town-local strings displayed by a special id."""
    if spec_id < 100:
        return []
    if blocks is None:
        blocks = read_rt_string_blocks(exe_data)
    if spec_id < 200:
        slot_requests = [spec_id - 100]
    else:
        slot_requests = [spec_id - 200, spec_id - 199]

    messages = []
    for slot_request in slot_requests:
        string_id = town_text_bank(town_index) * 300 + slot_request
        block = blocks.get(string_id // RT_STRING_SLOTS_PER_BLOCK + 1)
        if block is None:
            continue
        slot = string_id % RT_STRING_SLOTS_PER_BLOCK
        if slot < len(block) and block[slot]:
            messages.append(block[slot])
    return messages


def read_intro_text(exe_data: bytes) -> str:
    """Return the original Exile III opening narrative."""
    start = exe_data.find(b"You were sent up to Fort Emergence")
    if start < 0:
        return ""
    end = exe_data.find(b"Good luck.", start)
    if end < 0:
        return ""
    end = exe_data.find(b"\0", end)
    if end < 0:
        end = len(exe_data)
    raw = exe_data[start:end]
    lines = [part.strip() for part in raw.split(b"\0") if part.strip()]
    return " ".join(line.decode("latin-1", errors="replace") for line in lines)


def read_exe_outdoor_text_blocks(exe_data: bytes) -> list[list[str]]:
    """Read Exile's per-outdoor-sector length-prefixed text blocks.

    The 0x8006 text resource list starts with global monster/item/spell text.
    Outdoor sector 0 begins at resource index 173; sector N uses 173+N.  Each
    block is a run of 1-byte-length-prefixed strings.  Some blocks have leading
    zero padding bytes; those are skipped before assigning special id 1.
    """
    resources = read_ne_resources(exe_data).get(0x8006, [])
    blocks: list[list[str]] = []
    for sector in range(OUTDOOR_TEXT_SECTORS):
        idx = OUTDOOR_TEXT_RESOURCE_BASE + sector
        if idx >= len(resources):
            blocks.append([])
            continue
        off, length, _ = resources[idx]
        raw = exe_data[off : off + length]
        strings: list[str] = []
        p = 0
        while p < len(raw):
            n = raw[p]
            p += 1
            if n == 0:
                strings.append("")
                continue
            if p + n > len(raw):
                break
            strings.append(raw[p : p + n].decode("latin-1", errors="replace"))
            p += n
        while strings and not strings[0]:
            strings.pop(0)
        while strings and not strings[-1]:
            strings.pop()
        blocks.append(strings)
    return blocks


# Resource 17 is the first monster-name block.  It begins with nine zero
# padding bytes, then seven "Townsperson" entries (the seven townsperson
# variants, monster ids 0..6).  Resources 18..29 continue the list.  Starting
# at resource 18 (as the old reader did) shifted every id by seven, so a
# Fort Emergence guard could be drawn as a bear and a named NPC as a random
# monster.  The zero bytes are padding, not empty monster slots.
MONSTER_NAME_RESOURCES = range(17, 30)


def read_exe_monster_names(exe_data: bytes) -> list[str]:
    """Read Exile III's monster-name table.

    The 0x8006 text resources 17..29 are runs of length-prefixed monster
    names.  Resource 17 has nine leading zero padding bytes followed by the
    seven Townsperson variants; resources 18..29 are sixteen names each
    (resource 29 has the last seven).  The index in this flattened list is the
    monster id used by town creature records.
    """
    resources = read_ne_resources(exe_data).get(0x8006, [])
    names: list[str] = []
    for idx in MONSTER_NAME_RESOURCES:
        if idx >= len(resources):
            break
        off, length, _ = resources[idx]
        raw = exe_data[off : off + length]
        p = 0
        while p < len(raw):
            n = raw[p]
            p += 1
            if n == 0:
                continue
            if p + n > len(raw):
                break
            names.append(raw[p : p + n].decode("latin-1", errors="replace"))
            p += n
    return names


def read_exe_special_texts(exe_data: bytes) -> list[str]:
    """Read the 0x8005 special-node text resources.

    Each 0x8005 resource is a small script/dialog record.  The useful prose is
    stored as a plain printable string; short labels like ``5_138`` are table
    references, not text.  Return the first real prose string per resource
    index, or an empty string when the script has no prose.

    This is a best-effort text source: the full Exile node-action table is not
    decoded, so the action/condition references in the same record are not
    interpreted here.  It does give every white-spot special a real message
    instead of a generic placeholder when one exists.
    """
    resources = read_ne_resources(exe_data).get(0x8005, [])
    texts: list[str] = []
    for off, length, _ in resources:
        raw = exe_data[off : off + length]
        text = ""
        for match in re.finditer(rb"[\x20-\x7e\|]{10,}", raw):
            candidate = match.group().decode("latin-1", errors="replace").strip()
            if not candidate or re.fullmatch(r"\d+_\d+", candidate):
                continue
            text = candidate
            break
        texts.append(text)
    return texts


ITEM_TABLE_OFFSET = 0x17A13
ITEM_RECORD_SIZE = 59
ITEM_RECORD_COUNT = 499


TALK_TABLE_OFFSET = 0xB600
TALK_TABLE_COUNT = 37
TALK_TABLE_BASE_ID = 20


def read_exe_talk_table(exe_data: bytes) -> list[int]:
    """Read the Fort Emergence talk-id -> 0x8006 resource table.

    The table at file offset 0xB600 has 37 u16 entries.  Talk id 20 uses
    entry 0, id 21 entry 1, and so on.  The values are 0x8006 resource
    indices (89 = Anaximander, 95 = Levy, ...).
    """
    return [
        int.from_bytes(exe_data[TALK_TABLE_OFFSET + i * 2 : TALK_TABLE_OFFSET + i * 2 + 2], "little")
        for i in range(TALK_TABLE_COUNT)
    ]


def read_exe_dialogue_strings(exe_data: bytes, resource_index: int) -> list[str]:
    """Read the length-prefixed strings from one 0x8006 dialogue resource."""
    resources = read_ne_resources(exe_data).get(0x8006, [])
    if resource_index < 0 or resource_index >= len(resources):
        return []
    off, length, _ = resources[resource_index]
    raw = exe_data[off : off + length]
    strings: list[str] = []
    p = 0
    while p < len(raw):
        n = raw[p]
        p += 1
        if n == 0:
            continue
        if p + n > len(raw):
            break
        strings.append(raw[p : p + n].decode("latin-1", errors="replace"))
        p += n
    return strings


def read_exe_item_names(exe_data: bytes) -> list[str]:
    """Read Exile III's item-name table.

    The table starts at file offset 0x17A13.  Each 59-byte record begins with
    a 30-byte NUL-padded full item name, followed by a 20-byte short-name
    field and 9 bytes of stats.  The record index is the Exile item id used by
    preset items and by the ``1_N`` give-item node action.
    """
    names: list[str] = []
    for i in range(ITEM_RECORD_COUNT):
        start = ITEM_TABLE_OFFSET + i * ITEM_RECORD_SIZE
        if start + ITEM_RECORD_SIZE > len(exe_data):
            break
        raw = exe_data[start : start + 30]
        name = raw.split(b"\0", 1)[0].decode("latin-1", errors="replace").strip()
        names.append(name)
    return names


def read_exe_item_values(exe_data: bytes) -> list[int]:
    """Read each item's base gold value from the 9-byte stat block."""
    values: list[int] = []
    for i in range(ITEM_RECORD_COUNT):
        start = ITEM_TABLE_OFFSET + i * ITEM_RECORD_SIZE
        if start + ITEM_RECORD_SIZE > len(exe_data):
            break
        values.append(int.from_bytes(exe_data[start + 53 : start + 55], "little"))
    return values


def read_exe_special_nodes(exe_data: bytes) -> list[dict]:
    """Decode the 0x8005 special-node action records.

    Each 0x8005 resource is a dialog/action script.  The records start at
    offset 0x18 and have this layout::

        u32 index
        02 50 82 (message/action) or 03 50 80 (button)
        NUL-terminated label or prose
        optional padding NUL byte
        u16 x, u16 y, u16 w, u16 h   (layout only)

    In the map-node range (resource index >= 100) the labels are actions:

        0_N   set Stuff Done flag N
        1_N   give item N
        5_N   text control (the prose is the message; not an action)

    Non-empty button labels are returned in ``buttons``.  Resources 0..99 are
    UI dialogs and also use 2_/6_/7_/8_ controls; those are not map-node
    actions and are ignored here.  The returned list is indexed by resource
    id (the Exile special-node id).
    """
    resources = read_ne_resources(exe_data).get(0x8005, [])
    nodes: list[dict] = []
    for off, length, _ in resources:
        raw = exe_data[off : off + length]
        p = 0x18
        set_sdfs: list[int] = []
        give_items: list[int] = []
        text_controls: list[int] = []
        messages: list[str] = []
        buttons: list[str] = []
        while p + 4 + 3 <= len(raw):
            p += 4  # record index
            magic = raw[p : p + 3]
            if magic not in (b"\x02\x50\x82", b"\x03\x50\x80"):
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
            match = re.fullmatch(r"(\d+)_(\d+)", label)
            if match:
                kind, value = int(match.group(1)), int(match.group(2))
                if kind == 0:
                    set_sdfs.append(value)
                elif kind == 1:
                    give_items.append(value)
                elif kind == 5:
                    text_controls.append(value)
            elif label.strip():
                messages.append(label)
        nodes.append(
            {
                "set_sdfs": set_sdfs,
                "give_items": give_items,
                "text_controls": text_controls,
                "messages": messages,
                "buttons": buttons,
            }
        )
    return nodes


def find_exe_text(exe_data: bytes, needle: str) -> str:
    """Return the first length-prefixed EXE text string containing ``needle``.

    Exile's outdoor/town message blocks are stored as runs of 1-byte-length-
    prefixed strings.  Searching for the known event text and walking back to
    the length byte keeps the converter independent of the exact resource
    index as long as the shipped EXE text is present.
    """
    raw = needle.encode("latin-1")
    pos = exe_data.find(raw)
    if pos < 0:
        return ""
    # The known event strings begin at ``pos``; the previous byte is length.
    start = pos
    length = exe_data[start - 1] if start > 0 else 0
    if length and start + length <= len(exe_data):
        text = exe_data[start : start + length].decode("latin-1", errors="replace")
        if needle in text:
            return text
    # Fallback: scan backward for a length byte whose string contains it.
    for start in range(pos, max(-1, pos - 512), -1):
        if start <= 0:
            break
        length = exe_data[start - 1]
        if not length or start + length > len(exe_data):
            continue
        text = exe_data[start : start + length].decode("latin-1", errors="replace")
        if needle in text:
            return text
    return ""


# ---------------------------------------------------------------------------
# Convenience loaders
# ---------------------------------------------------------------------------


# Exile III keeps the terrain movement/obstacle class in the executable's
# initialized data segment at 0x1170:0x1c7e (file offset 0x5dc7e below).
# FUN_1078_14f9 and FUN_1078_0459 read this byte per terrain id: values 0..2
# are walkable, 3 is water, 4 is a blocking object/closed portcullis and 5 is
# a wall/solid object.  The anchors make a wrong executable build fail loudly.
TERRAIN_FLAGS_OFFSET = 0x5DC7E
TERRAIN_FLAGS_COUNT = 256
TERRAIN_FLAGS_ANCHORS = {
    0: 0,    # Cave Floor
    2: 0,    # Grass
    5: 5,    # Cave Wall
    50: 3,   # Water
    107: 0,  # Open Door
    213: 4,  # Sign
    255: 3,  # Townsperson
}


def read_terrain_flags(exe_data: bytes) -> list[int]:
    """Read Exile III's 256-entry terrain movement/obstacle class table."""
    need = TERRAIN_FLAGS_OFFSET + TERRAIN_FLAGS_COUNT
    if len(exe_data) < need:
        raise ValueError("EXILE3.EXE is too short for the terrain flag table")
    flags = list(exe_data[TERRAIN_FLAGS_OFFSET:need])
    for terrain_id, expected in TERRAIN_FLAGS_ANCHORS.items():
        if flags[terrain_id] != expected:
            raise ValueError(
                "Unexpected Exile III terrain flag table "
                f"(terrain {terrain_id} = {flags[terrain_id]}, expected {expected}); "
                "this EXILE3.EXE build may use a different offset"
            )
    return flags


TALK_NODE_HEADER_RE = re.compile(
    rb"^\d+\^[a-z?]{4}\^[a-z?]{4}\^\d+\^(\d+\^){3}\d+\^\d+$"
)


def read_exe_talk_nodes(
    exe_data: bytes, wanted_ids: set[int] | None = None
) -> dict[int, list[dict]]:
    """Read Exile III's global talk-node table from the executable.

    The table is a flat run of records.  Each record is two length-prefixed
    strings::

        <header>  personality^link1^link2^type^ex0^ex1^ex2^ex3^99
        <text>    the response text

    ``personality`` here is the talk id stored in a creature's ``spec2``.
    Headers with a valid talk type (0..30) and a non-empty text are returned,
    grouped by talk id.  Scanning is restricted to ids actually used by the
    loaded towns so unrelated byte patterns cannot become dialogue.
    """
    found: dict[int, list[dict]] = {}
    limit = len(exe_data) - 4
    for pos in range(limit):
        header_len = exe_data[pos]
        if header_len < 20 or header_len > 40:
            continue
        header_end = pos + 1 + header_len
        if header_end >= len(exe_data):
            continue
        header = exe_data[pos + 1 : header_end]
        if not TALK_NODE_HEADER_RE.match(header):
            continue
        fields = header.decode("latin-1", errors="replace").split("^")
        try:
            talk_id = int(fields[0])
            node_type = int(fields[3])
        except (ValueError, IndexError):
            continue
        if wanted_ids is not None and talk_id not in wanted_ids:
            continue
        if not (0 <= node_type <= 30):
            continue
        text_len = exe_data[header_end]
        text_start = header_end + 1
        text_end = text_start + text_len
        if text_end > len(exe_data):
            continue
        text = exe_data[text_start:text_end].decode("latin-1", errors="replace")
        text = text.replace("\r", "").replace("\x00", "")
        if not text:
            continue
        if any(ord(ch) < 9 for ch in text):
            continue
        extras = []
        for value in fields[4:8]:
            try:
                extras.append(int(value))
            except ValueError:
                extras.append(-1)
        while len(extras) < 4:
            extras.append(-1)
        found.setdefault(talk_id, []).append({
            "type": node_type,
            "link1": fields[1],
            "link2": fields[2],
            "extras": extras,
            "text": text,
        })
    return found


@dataclass
class Exile3Data:
    town_bytes: bytes
    outdoor_bytes: bytes
    exe_bytes: bytes
    towns: list[TownRecord | None]
    outdoors: list[OutdoorRecord]
    terrain_names: list[str]
    terrain_pictures: list[int]
    terrain_flags: list[int]
    monster_names: list[str]
    special_texts: list[str]
    special_nodes: list[dict]
    item_names: list[str]
    talk_table: list[int]
    talk_nodes: dict[int, list[dict]]
    exe_towns: list[ExeTownStrings]
    intro_text: str


def load_exile3(game_dir: str | Path) -> Exile3Data:
    game_dir = Path(game_dir)
    town_bytes = (game_dir / "TOWN.DAT").read_bytes()
    outdoor_bytes = (game_dir / "OUTDOOR.DAT").read_bytes()
    exe_bytes = (game_dir / "EXILE3.EXE").read_bytes()
    outdoors = read_all_outdoors(outdoor_bytes)
    outdoor_sign_texts = read_outdoor_sign_texts(exe_bytes, outdoors)
    for out in outdoors:
        out.sign_texts = outdoor_sign_texts[out.index]
    towns = read_all_towns(town_bytes)
    used_talk_ids = {
        creature.spec2
        for town in towns if town is not None
        for creature in town.creatures
        if creature.number not in (0, 255) and creature.spec2 > 0
    }
    return Exile3Data(
        town_bytes=town_bytes,
        outdoor_bytes=outdoor_bytes,
        exe_bytes=exe_bytes,
        towns=towns,
        outdoors=outdoors,
        terrain_names=read_terrain_names(exe_bytes),
        terrain_pictures=read_terrain_picture_table(exe_bytes),
        terrain_flags=read_terrain_flags(exe_bytes),
        monster_names=read_exe_monster_names(exe_bytes),
        special_texts=read_exe_special_texts(exe_bytes),
        special_nodes=read_exe_special_nodes(exe_bytes),
        item_names=read_exe_item_names(exe_bytes),
        talk_table=read_exe_talk_table(exe_bytes),
        talk_nodes=read_exe_talk_nodes(exe_bytes, used_talk_ids),
        exe_towns=read_exe_town_strings(exe_bytes),
        intro_text=read_intro_text(exe_bytes),
    )
