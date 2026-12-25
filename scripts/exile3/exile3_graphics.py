#!/usr/bin/env python3
"""
Convert Exile III's indexed BMP art into BoE custom-graphics sheets.

BoE scenario custom graphics use 280x360 PNG sheets (10x10 tiles of 28x36).
Exile III stores terrain tiles as 280x180 BMP sheets (10x5 tiles each) in
TER1.BMP..TER5.BMP, plus animation/extra tiles in TERANIM.BMP.

This module is standard-library only: it reads uncompressed 8-bit BMPs and
writes RGB PNGs directly (zlib + struct).
"""

from __future__ import annotations

import struct
import zlib
from pathlib import Path

TILE_W = 28
TILE_H = 36
SHEET_COLS = 10
SHEET_ROWS = 10
SHEET_W = TILE_W * SHEET_COLS
SHEET_H = TILE_H * SHEET_ROWS


def _read_u16(data: bytes, off: int) -> int:
    return struct.unpack_from("<H", data, off)[0]


def _read_u32(data: bytes, off: int) -> int:
    return struct.unpack_from("<I", data, off)[0]


def read_indexed_bmp(path: Path) -> tuple[int, int, list[tuple[int, int, int]], list[list[int]]]:
    """Read an 8-bit indexed BMP.  Returns width, height, palette, rows top-down."""
    data = path.read_bytes()
    if data[:2] != b"BM":
        raise ValueError(f"{path}: not a BMP")
    pixel_offset = _read_u32(data, 10)
    header_size = _read_u32(data, 14)
    if header_size < 40:
        raise ValueError(f"{path}: unsupported BMP header")
    width = struct.unpack_from("<i", data, 18)[0]
    height = struct.unpack_from("<i", data, 22)[0]
    bpp = _read_u16(data, 28)
    if bpp != 8:
        raise ValueError(f"{path}: expected 8-bit indexed BMP, got {bpp} bpp")
    top_down = height < 0
    height = abs(height)

    # Palette entries are B,G,R,0.
    palette_count = _read_u32(data, 46) or 256
    palette = []
    for i in range(palette_count):
        b, g, r, _ = data[54 + i * 4 : 58 + i * 4]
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
    """Write an 8-bit RGB PNG from top-down RGB row bytes."""
    if len(rows) != height or any(len(row) != width * 3 for row in rows):
        raise ValueError("PNG row dimensions do not match")
    raw = b"".join(b"\x00" + row for row in rows)
    ihdr = struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)
    png = b"\x89PNG\r\n\x1a\n"
    png += _png_chunk(b"IHDR", ihdr)
    png += _png_chunk(b"IDAT", zlib.compress(raw, 9))
    png += _png_chunk(b"IEND", b"")
    path.write_bytes(png)


def extract_tiles(
    path: Path, tile_w: int = TILE_W, tile_h: int = TILE_H
) -> list[list[list[tuple[int, int, int]]]]:
    """Extract tiles left-to-right, top-to-bottom as RGB pixel grids."""
    width, height, palette, rows = read_indexed_bmp(path)
    tiles = []
    for ty in range(height // tile_h):
        for tx in range(width // tile_w):
            tile = []
            for y in range(tile_h):
                tile.append(
                    [
                        palette[rows[ty * tile_h + y][tx * tile_w + x]]
                        for x in range(tile_w)
                    ]
                )
            tiles.append(tile)
    return tiles


def build_terrain_sheets(
    game_dir: Path,
    out_dir: Path,
    pictures: list[tuple[str, int]] | None = None,
) -> int:
    """Build BoE custom terrain sheets from Exile III's TER*.BMP files.

    ``pictures`` should contain one ``(sheet_name, tile_index)`` entry per
    terrain id.  Tile ``i`` is written to BoE custom-graphics slot ``i`` so
    the scenario can keep using ``picture = 1000 + terrain_id``.  The source
    of that mapping is the Exile III terrain picture table; see
    exile3_format.read_terrain_picture_table().

    Without ``pictures`` the old native-order concatenation is used, which
    is only useful for inspecting the raw sheets.
    """
    game_dir = Path(game_dir)
    sheet_cache: dict[str, list[list[list[tuple[int, int, int]]]]] = {}

    def sheet_tiles(name: str):
        if name not in sheet_cache:
            sheet_cache[name] = extract_tiles(game_dir / name)
        return sheet_cache[name]

    tiles: list[list[list[tuple[int, int, int]]]] = []
    if pictures is None:
        for name in ("TER1.BMP", "TER2.BMP", "TER3.BMP", "TER4.BMP", "TER5.BMP"):
            tiles.extend(sheet_tiles(name))
        tiles.extend(sheet_tiles("TERANIM.BMP")[:16])
    else:
        for terrain_id, (sheet_name, tile_index) in enumerate(pictures):
            source = sheet_tiles(sheet_name)
            if tile_index < 0 or tile_index >= len(source):
                raise ValueError(
                    f"terrain {terrain_id}: {sheet_name} tile {tile_index} "
                    f"is outside 0..{len(source) - 1}"
                )
            tiles.append(source[tile_index])

    graphics_dir = Path(out_dir) / "graphics"
    graphics_dir.mkdir(parents=True, exist_ok=True)

    # BoE custom sheets: 100 tiles per 280x360 sheet.
    sheet_count = (len(tiles) + 99) // 100
    for sheet_index in range(sheet_count):
        sheet_rows = [bytearray(SHEET_W * 3) for _ in range(SHEET_H)]
        for slot in range(100):
            tile_index = sheet_index * 100 + slot
            if tile_index >= len(tiles):
                continue
            tile = tiles[tile_index]
            ox = (slot % SHEET_COLS) * TILE_W
            oy = (slot // SHEET_COLS) * TILE_H
            for y in range(TILE_H):
                row = sheet_rows[oy + y]
                for x in range(TILE_W):
                    r, g, b = tile[y][x]
                    p = (ox + x) * 3
                    row[p] = r
                    row[p + 1] = g
                    row[p + 2] = b
        write_png(
            graphics_dir / f"sheet{sheet_index}.png",
            SHEET_W,
            SHEET_H,
            [bytes(row) for row in sheet_rows],
        )
    return len(tiles)
