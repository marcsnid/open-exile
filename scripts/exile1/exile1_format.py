#!/usr/bin/env python3
"""Readers for the Exile I EXILE.EXE, TOWN.DAT, and OUTDOOR.DAT files.

The offsets below are verified against EXILE.EXE, NE code segment 13
(Ghidra address 1060), and against the extracted data files.  The game
assets are not checked in.

TOWN.DAT is 80 fixed records of 0xa16 bytes.  Code13 0xe39 multiplies the
record index by 0xa16 and reads that many bytes.  Its 0x30 by 0x30 loop
addresses record offset 0x90, verifying a 48 by 48 terrain map there.
There are also 24 six-byte records at offset 0; their field names are not
asserted.  The loader normalizes blocks at 0x9a8 (16 words), 0x9c8 (16
bytes), and 0x9d8 (8 words).  Their coordinate and id patterns support
the names special locations, special ids, and sign locations, but those
semantic names are inferred rather than source-symbol verified.  Area
rectangles, area descriptions, and start locations are not verified and
are returned as None.  The complete raw record is retained.

OUTDOOR.DAT is 42 fixed records of 0x95c bytes.  Code13 0x1f00 computes
(a * 7 + b) * 0x95c and reads 0x95c bytes.  The terrain is a 48 by 48 map
at offset 0.  Metadata starts at 0x900.  The loader normalizes 13 words at 0x900, 13 bytes at 0x91a,
3 words at 0x928, and 7 words at 0x932.  Coordinate and id patterns support
interpreting these as special locations[13], special ids[13], entrance
locations[3], and sign locations[7]; those semantic names are inferred,
while the block offsets and counts are verified.  The bytes at 0x92e are
present but their destination encoding is not verified.  The block at
0x954 looks like locations, but is not named here.  Area rectangles and
descriptions are not verified.  The flat index formula is verified; the
world-grid axis names are not.

Code13 rewrites 0x0d to 0x0a in the location and metadata blocks listed
above.  Parsed location and metadata fields apply that same rewrite.
Terrain bytes are returned in their raw on-disk form.  Raw records are
available in the record objects for independent inspection.

EXILE.EXE uses the NE resource format.  RT_DIALOG is type 0x8005 and has
899 resources.  A standard record starts at resource offset 0x18 with a
four-byte index, followed by the three-byte magics 02 50 82 or 03 50 80,
a NUL-terminated label, an optional NUL, and an eight-byte rectangle.
The standard parser fully consumes 879 resources.  Twenty resources are
not fully consumed by this grammar and are marked incomplete rather than
being silently misparsed; their trailing bytes are retained.  No N_M
labels were found in the shipped data, but
they are recognized for compatibility with the Exile II reader.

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
TOWN_SPECIAL_LOCS_OFFSET = 0x9A8
TOWN_SPECIAL_IDS_OFFSET = 0x9C8
TOWN_SIGN_LOCS_OFFSET = 0x9D8
TOWN_SPECIAL_COUNT = 16
TOWN_SIGN_COUNT = 8


@dataclass
class TownRecord:
    """A verified town record; unverified fields are explicitly None."""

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
    special_raw = normalize_cr(raw[TOWN_SPECIAL_LOCS_OFFSET : TOWN_SPECIAL_LOCS_OFFSET + TOWN_SPECIAL_COUNT * 2])
    ids_raw = normalize_cr(raw[TOWN_SPECIAL_IDS_OFFSET : TOWN_SPECIAL_IDS_OFFSET + TOWN_SPECIAL_COUNT])
    signs_raw = normalize_cr(raw[TOWN_SIGN_LOCS_OFFSET : TOWN_SIGN_LOCS_OFFSET + TOWN_SIGN_COUNT * 2])
    return TownRecord(
        index=index,
        dim=TOWN_DIM,
        terrain=_map(terrain_raw, 0, TOWN_DIM),
        creature_records=creatures,
        special_locs=_locations(special_raw, 0, TOWN_SPECIAL_COUNT),
        special_ids=list(ids_raw),
        sign_locs=_locations(signs_raw, 0, TOWN_SIGN_COUNT),
        raw=raw,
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
OUTDOOR_OBJECT_OFFSET = 0x944
OUTDOOR_SPECIAL_COUNT = 13
OUTDOOR_ENTRANCE_COUNT = 3
OUTDOOR_SIGN_COUNT = 7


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
    )


def read_all_outdoors(outdoor_data: bytes) -> list[OutdoorRecord]:
    _require_min_size(outdoor_data, OUTDOOR_DAT_SIZE, "OUTDOOR.DAT")
    return [read_outdoor(outdoor_data, i) for i in range(OUTDOOR_RECORD_COUNT)]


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
        f"town 0: creatures {len(town.creature_records)}, specials {len(town.special_locs)}, "
        f"signs {len(town.sign_locs)}, first special {town.special_locs[0]}, first sign {town.sign_locs[0]}"
    )
    outdoor = outdoors[0]
    print(
        f"outdoor 0: specials {len(outdoor.special_locs)}, entrances {len(outdoor.town_entrance_locs)}, "
        f"signs {len(outdoor.sign_locs)}, first entrance {outdoor.town_entrance_locs[0]}"
    )
    return 0


if __name__ == "__main__":
    sys.exit(main())
