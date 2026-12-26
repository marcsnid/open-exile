#!/usr/bin/env python3
"""Convert Exile II terrain art into BoE custom-graphics sheets.

BoE scenario custom graphics use 280x360 PNG sheets (10x10 tiles of 28x36).
Exile II stores static terrain in TERRAIN.BMP and four-frame animated strips
in ANIM.BMP.  The terrain picture table in EXILE2.EXE selects the static tile
or animation strip for each terrain id.  Frame zero of an animated strip is
used for the static BoE scenario tile.

Only terrain sheets are built here.  STANIM.BMP, MONST*.BMP, and other art are
out of scope for this slice.

This module is standard-library only: it reads uncompressed 8-bit BMPs and
writes RGB PNGs directly (zlib + struct).
"""

from __future__ import annotations

import argparse
import struct
import sys
import zlib
from pathlib import Path

try:
    from . import exile2_format as ex2
except ImportError:
    import exile2_format as ex2

TILE_W = 28
TILE_H = 36
SHEET_COLS = 10
SHEET_ROWS = 10
SHEET_W = TILE_W * SHEET_COLS
SHEET_H = TILE_H * SHEET_ROWS
TILES_PER_SHEET = SHEET_COLS * SHEET_ROWS
TERRAIN_ID_COUNT = ex2.TERRAIN_NAME_COUNT
ANIM_STRIP_W = TILE_W * 4
ANIM_STRIPS_PER_ROW = 6

Pixel = tuple[int, int, int]
Tile = list[list[Pixel]]
IndexedImage = tuple[int, int, list[Pixel], list[list[int]]]


def _read_u16(data: bytes, off: int) -> int:
    return struct.unpack_from("<H", data, off)[0]


def _read_u32(data: bytes, off: int) -> int:
    return struct.unpack_from("<I", data, off)[0]


def read_indexed_bmp(path: Path) -> IndexedImage:
    """Read an 8-bit indexed BMP.  Returns width, height, palette, rows top-down."""
    data = path.read_bytes()
    if data[:2] != b"BM":
        raise ValueError(f"{path}: not a BMP")
    if len(data) < 54:
        raise ValueError(f"{path}: truncated BMP header")
    pixel_offset = _read_u32(data, 10)
    header_size = _read_u32(data, 14)
    if header_size < 40:
        raise ValueError(f"{path}: unsupported BMP header")
    width = struct.unpack_from("<i", data, 18)[0]
    height = struct.unpack_from("<i", data, 22)[0]
    bpp = _read_u16(data, 28)
    compression = _read_u32(data, 30)
    if bpp != 8:
        raise ValueError(f"{path}: expected 8-bit indexed BMP, got {bpp} bpp")
    if compression != 0:
        raise ValueError(f"{path}: expected an uncompressed BMP")
    if width <= 0 or height == 0:
        raise ValueError(f"{path}: invalid BMP dimensions")
    top_down = height < 0
    height = abs(height)

    # Palette entries are B,G,R,0 and follow the BMP information header.
    palette_count = _read_u32(data, 46) or 256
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
        end = start + width
        if start < 0 or end > len(data):
            raise ValueError(f"{path}: truncated BMP pixel data")
        rows.append(list(data[start:end]))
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


def _extract_tile(palette: list[Pixel], rows: list[list[int]], x: int, y: int) -> Tile:
    if x < 0 or y < 0 or y + TILE_H > len(rows):
        raise ValueError("tile origin is outside the source image")
    tile = []
    for source_y in range(y, y + TILE_H):
        source_row = rows[source_y]
        if x + TILE_W > len(source_row):
            raise ValueError("tile extends beyond the source image")
        tile.append(
            [palette[source_row[source_x]] for source_x in range(x, x + TILE_W)]
        )
    return tile


def extract_tiles(path: Path, tile_w: int = TILE_W, tile_h: int = TILE_H) -> list[Tile]:
    """Extract tiles left-to-right, top-to-bottom as RGB pixel grids."""
    width, height, palette, rows = read_indexed_bmp(path)
    if tile_w != TILE_W or tile_h != TILE_H:
        # The sheet layout is fixed by BoE, so do not silently change tile size.
        raise ValueError("Exile II terrain tiles must be 28x36 pixels")
    tiles = []
    for ty in range(height // tile_h):
        for tx in range(width // tile_w):
            tiles.append(_extract_tile(palette, rows, tx * tile_w, ty * tile_h))
    return tiles


def _read_static_tiles(game_dir: Path) -> list[Tile]:
    path = game_dir / "TERRAIN.BMP"
    width, height, palette, rows = read_indexed_bmp(path)
    expected_width = ex2.TERRAIN_SHEET_COLUMNS * TILE_W
    expected_height = ex2.TERRAIN_SHEET_ROWS * TILE_H
    if (width, height) != (expected_width, expected_height):
        raise ValueError(
            f"{path}: expected {expected_width}x{expected_height} terrain sheet, "
            f"got {width}x{height}"
        )
    return [
        _extract_tile(palette, rows, (index % ex2.TERRAIN_SHEET_COLUMNS) * TILE_W,
                      (index // ex2.TERRAIN_SHEET_COLUMNS) * TILE_H)
        for index in range(ex2.TERRAIN_SHEET_COLUMNS * ex2.TERRAIN_SHEET_ROWS)
    ]


def _read_anim_image(game_dir: Path) -> IndexedImage:
    path = game_dir / "ANIM.BMP"
    image = read_indexed_bmp(path)
    width, height = image[:2]
    expected_width = ANIM_STRIP_W * 2
    expected_height = TILE_H * 8
    if (width, height) != (expected_width, expected_height):
        raise ValueError(
            f"{path}: expected {expected_width}x{expected_height} animation sheet, "
            f"got {width}x{height}"
        )
    return image


def _anim_frame_zero(image: IndexedImage, strip: int) -> Tile:
    if not 0 <= strip < ex2.TERRAIN_ANIM_STRIP_COUNT:
        raise ValueError(f"animation strip {strip} is outside 0..9")
    _, _, palette, rows = image
    x = (strip // ANIM_STRIPS_PER_ROW) * ANIM_STRIP_W
    y = (strip % ANIM_STRIPS_PER_ROW) * TILE_H
    return _extract_tile(palette, rows, x, y)


def _terrain_tiles(game_dir: Path, terrain_pictures: list[int] | None) -> list[Tile]:
    if terrain_pictures is None:
        exe_data = (game_dir / "EXILE2.EXE").read_bytes()
        terrain_pictures = ex2.read_terrain_pictures(exe_data)
    if len(terrain_pictures) < TERRAIN_ID_COUNT:
        raise ValueError(
            f"terrain picture table has {len(terrain_pictures)} entries; "
            f"expected at least {TERRAIN_ID_COUNT}"
        )

    static_tiles = _read_static_tiles(game_dir)
    anim_image: IndexedImage | None = None
    tiles = []
    for terrain_id in range(TERRAIN_ID_COUNT):
        picture = terrain_pictures[terrain_id]
        if 0 <= picture <= ex2.TERRAIN_STATIC_TILE_MAX:
            if picture >= len(static_tiles):
                raise ValueError(
                    f"terrain {terrain_id}: static tile {picture} is outside "
                    f"0..{len(static_tiles) - 1}"
                )
            tiles.append(static_tiles[picture])
        elif ex2.TERRAIN_ANIM_BASE <= picture < ex2.TERRAIN_ANIM_BASE + ex2.TERRAIN_ANIM_STRIP_COUNT:
            if anim_image is None:
                anim_image = _read_anim_image(game_dir)
            tiles.append(_anim_frame_zero(anim_image, picture - ex2.TERRAIN_ANIM_BASE))
        else:
            raise ValueError(f"terrain {terrain_id}: invalid picture value {picture}")
    return tiles


def _sheet_rows(tiles: list[Tile], sheet_index: int) -> list[bytes]:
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
    return [bytes(row) for row in rows]


def build_terrain_sheets(
    game_dir: Path,
    out_dir: Path,
    terrain_pictures: list[int] | None = None,
) -> int:
    """Build BoE custom terrain sheets and return the number of terrain tiles.

    Terrain id N is written to custom-graphics slot N (sheet N // 100, slot
    N % 100), so a scenario can keep using picture 1000 + terrain_id.  If
    ``terrain_pictures`` is omitted, the table is read from EXILE2.EXE.
    """
    game_dir = Path(game_dir)
    out_dir = Path(out_dir)
    tiles = _terrain_tiles(game_dir, terrain_pictures)
    graphics_dir = out_dir / "graphics"
    graphics_dir.mkdir(parents=True, exist_ok=True)

    sheet_count = (len(tiles) + TILES_PER_SHEET - 1) // TILES_PER_SHEET
    for sheet_index in range(sheet_count):
        write_png(
            graphics_dir / f"sheet{sheet_index}.png",
            SHEET_W,
            SHEET_H,
            _sheet_rows(tiles, sheet_index),
        )
    return len(tiles)


def _read_png_rgb(path: Path) -> tuple[int, int, int, int, list[bytes]]:
    """Read the non-interlaced, filter-zero RGB PNGs written by this module."""
    data = path.read_bytes()
    signature = b"\x89PNG\r\n\x1a\n"
    if not data.startswith(signature):
        raise ValueError(f"{path}: invalid PNG signature")
    offset = len(signature)
    ihdr = None
    idat = []
    saw_iend = False
    while offset < len(data):
        if offset + 12 > len(data):
            raise ValueError(f"{path}: truncated PNG chunk")
        length = struct.unpack_from(">I", data, offset)[0]
        end = offset + 12 + length
        if end > len(data):
            raise ValueError(f"{path}: truncated PNG chunk payload")
        tag = data[offset + 4 : offset + 8]
        payload = data[offset + 8 : offset + 8 + length]
        expected_crc = struct.unpack_from(">I", data, offset + 8 + length)[0]
        actual_crc = zlib.crc32(tag + payload) & 0xFFFFFFFF
        if actual_crc != expected_crc:
            raise ValueError(f"{path}: PNG chunk CRC mismatch")
        if tag == b"IHDR":
            if ihdr is not None or length != 13:
                raise ValueError(f"{path}: invalid PNG IHDR")
            ihdr = struct.unpack(">IIBBBBB", payload)
        elif tag == b"IDAT":
            idat.append(payload)
        elif tag == b"IEND":
            saw_iend = True
            break
        offset = end
    if ihdr is None or not idat or not saw_iend:
        raise ValueError(f"{path}: incomplete PNG")
    width, height, bit_depth, color_type, compression, filter_method, interlace = ihdr
    if compression != 0 or filter_method != 0 or interlace != 0:
        raise ValueError(f"{path}: unsupported PNG encoding")
    if bit_depth != 8 or color_type != 2:
        raise ValueError(
            f"{path}: expected 8-bit RGB PNG, got bit depth {bit_depth}, "
            f"color type {color_type}"
        )
    try:
        raw = zlib.decompress(b"".join(idat))
    except zlib.error as exc:
        raise ValueError(f"{path}: invalid PNG image data") from exc
    stride = width * 3
    if len(raw) != height * (stride + 1):
        raise ValueError(f"{path}: PNG pixel data has the wrong size")
    rows = []
    for y in range(height):
        start = y * (stride + 1)
        if raw[start] != 0:
            raise ValueError(f"{path}: unsupported PNG row filter {raw[start]}")
        rows.append(raw[start + 1 : start + 1 + stride])
    return width, height, bit_depth, color_type, rows


def _png_slot_tile(rows: list[bytes], terrain_id: int) -> Tile:
    sheet_index = terrain_id // TILES_PER_SHEET
    slot = terrain_id % TILES_PER_SHEET
    if sheet_index > 2:
        raise ValueError(f"terrain {terrain_id} is outside the three output sheets")
    ox = (slot % SHEET_COLS) * TILE_W
    oy = (slot // SHEET_COLS) * TILE_H
    tile = []
    for y in range(oy, oy + TILE_H):
        row = rows[y]
        tile.append(
            [
                tuple(row[(ox + x) * 3 : (ox + x + 1) * 3])
                for x in range(TILE_W)
            ]
        )
    return tile


def _check_anchor(
    actual: Tile, expected: Tile, terrain_id: int, source_description: str
) -> None:
    if actual != expected:
        raise ValueError(
            f"terrain {terrain_id} pixel anchor failed: generated slot does not "
            f"match {source_description}"
        )


def check_terrain_sheets(game_dir: Path, out_dir: Path) -> None:
    """Check output PNG headers and the shipped-data terrain pixel anchors."""
    game_dir = Path(game_dir)
    out_dir = Path(out_dir)
    graphics_dir = out_dir / "graphics"
    png_rows = {}
    for sheet_index in range(3):
        path = graphics_dir / f"sheet{sheet_index}.png"
        if not path.is_file():
            raise ValueError(f"missing terrain sheet: {path}")
        width, height, bit_depth, color_type, rows = _read_png_rgb(path)
        if (width, height) != (SHEET_W, SHEET_H):
            raise ValueError(
                f"{path}: expected {SHEET_W}x{SHEET_H} PNG, got {width}x{height}"
            )
        if bit_depth != 8 or color_type != 2:
            raise ValueError(f"{path}: expected 8-bit RGB PNG")
        png_rows[sheet_index] = rows

    static_tiles = _read_static_tiles(game_dir)
    anim_image = _read_anim_image(game_dir)
    anchors = {
        0: (static_tiles[0], "TERRAIN.BMP tile 0"),
        1: (static_tiles[99], "TERRAIN.BMP tile 99"),
        2: (static_tiles[158], "TERRAIN.BMP tile 158"),
        76: (static_tiles[40], "TERRAIN.BMP tile 40"),
        146: (_anim_frame_zero(anim_image, 8), "ANIM.BMP strip 8 frame 0"),
        180: (_anim_frame_zero(anim_image, 0), "ANIM.BMP strip 0 frame 0"),
        187: (_anim_frame_zero(anim_image, 7), "ANIM.BMP strip 7 frame 0"),
        221: (_anim_frame_zero(anim_image, 9), "ANIM.BMP strip 9 frame 0"),
        231: (static_tiles[0], "TERRAIN.BMP tile 0"),
    }
    for terrain_id, (expected, source_description) in anchors.items():
        sheet_index = terrain_id // TILES_PER_SHEET
        actual = _png_slot_tile(png_rows[sheet_index], terrain_id)
        _check_anchor(actual, expected, terrain_id, source_description)


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--game-dir", type=Path, default=ex2.DEFAULT_GAME_DIR)
    parser.add_argument("--out", type=Path, required=True)
    parser.add_argument("--check", action="store_true", help="Verify PNG headers and pixel anchors")
    args = parser.parse_args(argv)

    try:
        tile_count = build_terrain_sheets(args.game_dir, args.out)
        sheet_count = (tile_count + TILES_PER_SHEET - 1) // TILES_PER_SHEET
        if args.check:
            check_terrain_sheets(args.game_dir, args.out)
            print(
                f"Checked {sheet_count} terrain sheets ({tile_count} tiles); "
                "PNG headers and pixel anchors passed."
            )
        else:
            print(f"Built {sheet_count} terrain sheets ({tile_count} tiles).")
    except (OSError, ValueError, struct.error) as exc:
        print(f"exile2_graphics: error: {exc}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
