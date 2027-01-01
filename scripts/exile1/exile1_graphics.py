#!/usr/bin/env python3
"""Convert Exile I terrain art into BoE custom-graphics sheets.

TERRAIN.BMP is a 15x6 grid of 28x36 tiles.  The 125-byte table at EXILE.EXE
offset 0x3825c maps static terrain ids to tile indices.  Nine terrain ids use
ANIM.BMP animation strips instead; frame zero of the strip is used for the
static scenario tile.
"""

from __future__ import annotations

import struct
import sys
import zlib
from pathlib import Path

try:
    from . import exile1_format as ex1
except ImportError:
    import exile1_format as ex1

TILE_W = 28
TILE_H = 36
SHEET_COLS = 10
SHEET_ROWS = 10
SHEET_W = TILE_W * SHEET_COLS
SHEET_H = TILE_H * SHEET_ROWS
TILES_PER_SHEET = SHEET_COLS * SHEET_ROWS
SOURCE_COLS = 15
SOURCE_ROWS = 6
ANIM_COLS = 4
ANIM_ROWS = 9

# Terrain ids handled by the switch table at 1058:31e3 in the original EXE.
ANIMATED_TERRAIN_STRIPS = {
    36: 0,    # Water
    65: 1,    # Bridge
    66: 2,    # Bridge
    56: 3,    # Rock
    54: 4,    # Portal
    55: 4,    # Portal
    37: 5,    # Lava
    38: 5,    # Lava
    68: 6,    # Magic Barrier
    69: 6,
    70: 6,
    102: 6,
    103: 6,
    104: 6,
    119: 7,   # Bonfire
    53: 8,    # Waterfall
}

ANIM_SLOT_BASE = 131
ANIM_SLOT_COUNT = ANIM_ROWS * 4

Pixel = tuple[int, int, int]
Tile = list[list[Pixel]]


def read_indexed_bmp(path: Path) -> tuple[int, int, list[Pixel], list[list[int]]]:
    data = path.read_bytes()
    if data[:2] != b"BM":
        raise ValueError(f"{path}: not a BMP")
    if len(data) < 54:
        raise ValueError(f"{path}: truncated BMP header")
    pixel_offset = struct.unpack_from("<I", data, 10)[0]
    header_size = struct.unpack_from("<I", data, 14)[0]
    if header_size < 40:
        raise ValueError(f"{path}: unsupported BMP header")
    width = struct.unpack_from("<i", data, 18)[0]
    height = struct.unpack_from("<i", data, 22)[0]
    bpp = struct.unpack_from("<H", data, 28)[0]
    compression = struct.unpack_from("<I", data, 30)[0]
    if bpp != 8 or compression != 0:
        raise ValueError(f"{path}: expected uncompressed 8-bit indexed BMP")
    top_down = height < 0
    height = abs(height)
    palette_count = struct.unpack_from("<I", data, 46)[0] or 256
    palette_offset = 14 + header_size
    palette_end = palette_offset + palette_count * 4
    if palette_end > len(data) or palette_end > pixel_offset:
        raise ValueError(f"{path}: truncated BMP palette")
    palette = []
    for i in range(palette_count):
        b, g, r, _ = data[palette_offset + i * 4 : palette_offset + i * 4 + 4]
        palette.append((r, g, b))
    row_stride = (width + 3) & ~3
    rows: list[list[int]] = []
    for y in range(height):
        src_y = y if top_down else height - 1 - y
        start = pixel_offset + src_y * row_stride
        rows.append(list(data[start : start + width]))
    return width, height, palette, rows


def _png_chunk(tag: bytes, payload: bytes) -> bytes:
    return (
        struct.pack(">I", len(payload))
        + tag
        + payload
        + struct.pack(">I", zlib.crc32(tag + payload) & 0xFFFFFFFF)
    )


def write_png(path: Path, width: int, height: int, rows: list[bytes]) -> None:
    raw = b"".join(b"\x00" + row for row in rows)
    ihdr = struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)
    png = b"\x89PNG\r\n\x1a\n"
    png += _png_chunk(b"IHDR", ihdr)
    png += _png_chunk(b"IDAT", zlib.compress(raw, 9))
    png += _png_chunk(b"IEND", b"")
    path.write_bytes(png)


def _extract_tile(palette: list[Pixel], rows: list[list[int]], x: int, y: int) -> Tile:
    tile = []
    for source_y in range(y, y + TILE_H):
        row = rows[source_y]
        tile.append([palette[row[source_x]] for source_x in range(x, x + TILE_W)])
    return tile


def _static_tiles(game_dir: Path) -> list[Tile]:
    path = game_dir / "TERRAIN.BMP"
    width, height, palette, rows = read_indexed_bmp(path)
    if (width, height) != (SOURCE_COLS * TILE_W, SOURCE_ROWS * TILE_H):
        raise ValueError(f"{path}: unexpected terrain sheet dimensions {width}x{height}")
    return [
        _extract_tile(
            palette, rows, (index % SOURCE_COLS) * TILE_W,
            (index // SOURCE_COLS) * TILE_H,
        )
        for index in range(SOURCE_COLS * SOURCE_ROWS)
    ]


def _anim_tiles(game_dir: Path) -> list[list[Tile]]:
    path = game_dir / "ANIM.BMP"
    width, height, palette, rows = read_indexed_bmp(path)
    if (width, height) != (ANIM_COLS * TILE_W, ANIM_ROWS * TILE_H):
        raise ValueError(f"{path}: unexpected animation sheet dimensions {width}x{height}")
    return [
        [
            _extract_tile(palette, rows, frame * TILE_W, strip * TILE_H)
            for frame in range(ANIM_COLS)
        ]
        for strip in range(ANIM_ROWS)
    ]


def terrain_picture_value(terrain_id: int) -> int:
    strip = ANIMATED_TERRAIN_STRIPS.get(terrain_id)
    if strip is not None:
        return 2000 + ANIM_SLOT_BASE + strip * 4
    return 1000 + terrain_id


EXILE2_OPEN_DOOR_COLUMNS = 15
# terrain_id: (Exile II closed picture, Exile II open picture, Exile I closed terrain)
EXILE2_DOOR_PAIRS = {
    129: (14, 16, 22),
    130: (25, 26, 80),
}


def _exile2_static_tiles(game_dir: Path) -> list[Tile]:
    path = Path(game_dir) / "TERRAIN.BMP"
    width, height, palette, rows = read_indexed_bmp(path)
    if width % TILE_W or height % TILE_H:
        raise ValueError(f"{path}: unexpected terrain sheet dimensions {width}x{height}")
    tiles = []
    for tile_y in range(height // TILE_H):
        for tile_x in range(width // TILE_W):
            tiles.append(
                _extract_tile(palette, rows, tile_x * TILE_W, tile_y * TILE_H)
            )
    return tiles


def _remap_door_tile(e2_closed, e1_closed, e2_open):
    """Recolor an Exile II open-door tile with the Exile I palette mapping
    learned from the matching closed-door pair."""
    mapping = {}
    for y in range(TILE_H):
        for x in range(TILE_W):
            mapping[e2_closed[y][x]] = e1_closed[y][x]
    known = list(set(mapping.values()))

    def nearest(color):
        return min(
            known,
            key=lambda p: (color[0] - p[0]) ** 2
            + (color[1] - p[1]) ** 2
            + (color[2] - p[2]) ** 2,
        )

    cache = {}
    out = []
    for row in e2_open:
        new_row = []
        for color in row:
            if color not in cache:
                cache[color] = mapping.get(color, nearest(color))
            new_row.append(cache[color])
        out.append(new_row)
    return out


def build_terrain_sheets(
    game_dir: Path,
    out_dir: Path,
    terrain_pictures: list[int] | None = None,
    exile2_game_dir: Path | None = None,
) -> int:
    game_dir = Path(game_dir)
    out_dir = Path(out_dir)
    if terrain_pictures is None:
        terrain_pictures = ex1.read_terrain_pictures((game_dir / "EXILE.EXE").read_bytes())
    static = _static_tiles(game_dir)
    anim = _anim_tiles(game_dir)
    tiles = []
    for terrain_id, picture in enumerate(terrain_pictures):
        strip = ANIMATED_TERRAIN_STRIPS.get(terrain_id)
        if strip is not None:
            tiles.append(anim[strip][0])
        else:
            if not 0 <= picture < len(static):
                raise ValueError(
                    f"terrain {terrain_id}: picture {picture} outside 0..{len(static) - 1}"
                )
            tiles.append(static[picture])
    floor_tile = tiles[0] if tiles else static[0]
    if len(tiles) < 129:
        tiles.extend([floor_tile] * (129 - len(tiles)))
    open_tiles = {}
    if exile2_game_dir is not None and Path(exile2_game_dir).is_dir():
        try:
            e2_tiles = _exile2_static_tiles(Path(exile2_game_dir))
            for terrain_id, (closed_pic, open_pic, e1_closed_id) in EXILE2_DOOR_PAIRS.items():
                e1_closed = static[terrain_pictures[e1_closed_id]]
                open_tiles[terrain_id] = _remap_door_tile(
                    e2_tiles[closed_pic], e1_closed, e2_tiles[open_pic]
                )
        except (OSError, ValueError):
            open_tiles = {}
    for terrain_id in (129, 130):
        tiles.append(open_tiles.get(terrain_id, floor_tile))
    while len(tiles) < ANIM_SLOT_BASE:
        tiles.append(floor_tile)
    for strip in range(ANIM_ROWS):
        tiles.extend(anim[strip])
    graphics_dir = out_dir / "graphics"
    graphics_dir.mkdir(parents=True, exist_ok=True)
    sheet_count = (len(tiles) + TILES_PER_SHEET - 1) // TILES_PER_SHEET
    for sheet_index in range(sheet_count):
        rows = [bytearray(SHEET_W * 3) for _ in range(SHEET_H)]
        for slot in range(TILES_PER_SHEET):
            tile_index = sheet_index * TILES_PER_SHEET + slot
            if tile_index >= len(tiles):
                continue
            tile = tiles[tile_index]
            ox = (slot % SHEET_COLS) * TILE_W
            oy = (slot // SHEET_COLS) * TILE_H
            for y in range(TILE_H):
                row = rows[oy + y]
                for x in range(TILE_W):
                    r, g, b = tile[y][x]
                    p = (ox + x) * 3
                    row[p] = r
                    row[p + 1] = g
                    row[p + 2] = b
        write_png(
            graphics_dir / f"sheet{sheet_index}.png",
            SHEET_W, SHEET_H, [bytes(row) for row in rows],
        )
    return len(tiles)
