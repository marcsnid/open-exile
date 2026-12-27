#!/usr/bin/env python3
"""Extract the game files from the Exile I Setup Factory installer.

Usage:
    python3 scripts/exile1/exile1_installer.py \
        --installer "$HOME/Downloads/Exile Anthology/Exile/INSTALL.EXE" \
        --out /path/to/exile1-game

Only the Python standard library is used.  The output directory defaults to
the gitignored build/exile1-game directory at the repository root.
"""

from __future__ import annotations

import argparse
import struct
import sys
from dataclasses import dataclass
from pathlib import Path


# ---------------------------------------------------------------------------
# PKWARE DCL implode decompression
# ---------------------------------------------------------------------------

# After the literal-mode and dictionary-size bytes, bits select literals or
# length/distance pairs; length 519 is the end code.  The fixed Huffman tables
# below use canonical codes transmitted least-significant bit first.

# The compact tables are repeated code lengths: the high nibble plus one is
# a repeat count and the low nibble is the code length.
_LITERAL_LENGTHS = (
    11, 124, 8, 7, 28, 7, 188, 13, 76, 4, 10, 8, 12, 10, 12, 10, 8, 23, 8,
    9, 7, 6, 7, 8, 7, 6, 55, 8, 23, 24, 12, 11, 7, 9, 11, 12, 6, 7, 22, 5,
    7, 24, 6, 11, 9, 6, 7, 22, 7, 11, 38, 7, 9, 8, 25, 11, 8, 11, 9, 12,
    8, 12, 5, 38, 5, 38, 5, 11, 7, 5, 6, 21, 6, 10, 53, 8, 7, 24, 10, 27,
    44, 253, 253, 253, 252, 252, 252, 13, 12, 45, 12, 45, 12, 61, 12, 45,
    44, 173,
)
_LENGTH_LENGTHS = (2, 35, 36, 53, 38, 23)
_DISTANCE_LENGTHS = (2, 20, 53, 230, 247, 151, 248)
_LENGTH_BASE = (3, 2, 4, 5, 6, 7, 8, 9, 10, 12, 16, 24, 40, 72, 136, 264)
_LENGTH_EXTRA = (0, 0, 0, 0, 0, 0, 0, 0, 1, 2, 3, 4, 5, 6, 7, 8)
_MAX_BITS = 13


class DCLFormatError(ValueError):
    """The input is not a valid PKWARE DCL stream."""


class _BitReader:
    """Read an LSB-first bitstream without creating per-bit strings."""

    __slots__ = ("data", "position", "buffer", "available")

    def __init__(self, data: bytes) -> None:
        self.data = data
        self.position = 0
        self.buffer = 0
        self.available = 0

    def read(self, count: int) -> int:
        if count == 0:
            return 0
        while self.available < count:
            if self.position == len(self.data):
                raise DCLFormatError("truncated DCL bitstream")
            self.buffer |= self.data[self.position] << self.available
            self.position += 1
            self.available += 8
        value = self.buffer & ((1 << count) - 1)
        self.buffer >>= count
        self.available -= count
        return value

    @property
    def consumed(self) -> int:
        # The next stream starts at the next byte, not in unused padding bits.
        return self.position


@dataclass(frozen=True)
class _HuffmanTable:
    counts: tuple[int, ...]
    symbols: tuple[int, ...]


def _expand_lengths(compact: tuple[int, ...], symbol_count: int) -> list[int]:
    lengths: list[int] = []
    for value in compact:
        lengths.extend([value & 15] * ((value >> 4) + 1))
    if len(lengths) != symbol_count:
        raise DCLFormatError("invalid fixed Huffman table")
    return lengths


def _make_huffman_table(compact: tuple[int, ...], symbol_count: int) -> _HuffmanTable:
    lengths = _expand_lengths(compact, symbol_count)
    counts = [0] * (_MAX_BITS + 1)
    for length in lengths:
        if length > _MAX_BITS:
            raise DCLFormatError("Huffman code is too long")
        counts[length] += 1

    # Check the canonical code space before constructing the decode table.
    left = 1
    for length in range(1, _MAX_BITS + 1):
        left = (left << 1) - counts[length]
        if left < 0:
            raise DCLFormatError("over-subscribed Huffman table")

    offsets = [0] * (_MAX_BITS + 1)
    for length in range(1, _MAX_BITS):
        offsets[length + 1] = offsets[length] + counts[length]
    symbols = [0] * symbol_count
    for symbol, length in enumerate(lengths):
        if length:
            symbols[offsets[length]] = symbol
            offsets[length] += 1
    return _HuffmanTable(tuple(counts), tuple(symbols))


_LITERAL_TABLE = _make_huffman_table(_LITERAL_LENGTHS, 256)
_LENGTH_TABLE = _make_huffman_table(_LENGTH_LENGTHS, 16)
_DISTANCE_TABLE = _make_huffman_table(_DISTANCE_LENGTHS, 64)


def _decode_huffman(reader: _BitReader, table: _HuffmanTable) -> int:
    code = 0
    first = 0
    index = 0
    for length in range(1, _MAX_BITS + 1):
        # DCL transmits Huffman codes least-significant bit first.  Inverting
        # each incoming bit gives the canonical code ordering used here.
        code = (code << 1) | (reader.read(1) ^ 1)
        count = table.counts[length]
        if first <= code < first + count:
            return table.symbols[index + code - first]
        index += count
        first = (first + count) << 1
    raise DCLFormatError("invalid Huffman code")


def decompress_dcl(data: bytes, expected_size: int | None = None) -> tuple[bytes, int]:
    """Decompress one DCL stream and return (output, bytes consumed)."""
    if len(data) < 2:
        raise DCLFormatError("DCL stream is shorter than its header")
    reader = _BitReader(data)
    literal_mode = reader.read(8)
    dictionary_code = reader.read(8)
    if literal_mode not in (0, 1):
        raise DCLFormatError("invalid DCL literal mode")
    if dictionary_code not in (4, 5, 6):
        raise DCLFormatError("invalid DCL dictionary size")

    output = bytearray()
    while True:
        if reader.read(1):
            symbol = _decode_huffman(reader, _LENGTH_TABLE)
            length = _LENGTH_BASE[symbol] + reader.read(_LENGTH_EXTRA[symbol])
            if length == 519:
                break
            distance_bits = 2 if length == 2 else dictionary_code
            distance = _decode_huffman(reader, _DISTANCE_TABLE) << distance_bits
            distance += reader.read(distance_bits) + 1
            if distance > len(output):
                raise DCLFormatError("DCL distance points before output start")
            # Index from the moving output end so overlapping copies work.
            for _ in range(length):
                output.append(output[-distance])
        else:
            symbol = (
                _decode_huffman(reader, _LITERAL_TABLE)
                if literal_mode
                else reader.read(8)
            )
            output.append(symbol)
        if expected_size is not None and len(output) > expected_size:
            raise DCLFormatError(
                f"DCL output exceeds expected size {expected_size}"
            )

    result = bytes(output)
    if expected_size is not None and len(result) != expected_size:
        raise DCLFormatError(
            f"DCL output size {len(result)} does not match expected {expected_size}"
        )
    return result, reader.consumed


# ---------------------------------------------------------------------------
# Installer entries and metadata
# ---------------------------------------------------------------------------


@dataclass(frozen=True)
class _NamedEntry:
    name: str
    offset: int
    compressed_size: int

    @property
    def stream_offset(self) -> int:
        return self.offset + 24

    @property
    def end(self) -> int:
        return self.stream_offset + self.compressed_size


def _find_named_entry(installer: bytes, name: str) -> _NamedEntry:
    try:
        field = name.encode("ascii").ljust(16, b"\0")
    except UnicodeEncodeError as exc:
        raise ValueError(f"invalid entry name {name!r}") from exc
    candidates: list[_NamedEntry] = []
    start = 0
    while True:
        offset = installer.find(field, start)
        if offset < 0:
            break
        start = offset + 1
        if offset + 24 > len(installer):
            continue
        compressed_size = struct.unpack_from("<I", installer, offset + 16)[0]
        stream_offset = offset + 24
        stream_end = stream_offset + compressed_size
        if compressed_size < 2 or stream_end > len(installer):
            continue
        if installer[stream_offset] not in (0, 1):
            continue
        if installer[stream_offset + 1] not in (4, 5, 6):
            continue
        candidates.append(_NamedEntry(name, offset, compressed_size))
    if not candidates:
        raise ValueError(f"could not find named entry {name}")
    if len(candidates) != 1:
        offsets = ", ".join(str(entry.offset) for entry in candidates)
        raise ValueError(f"ambiguous named entry {name} at offsets {offsets}")
    return candidates[0]


def _read_metadata(installer: bytes) -> tuple[bytes, list[_NamedEntry]]:
    metadata_entry = _find_named_entry(installer, "irsetup.dat")
    try:
        metadata, consumed = decompress_dcl(
            installer[metadata_entry.stream_offset:metadata_entry.end]
        )
    except DCLFormatError as exc:
        raise ValueError(f"could not decompress irsetup.dat: {exc}") from exc
    if consumed != metadata_entry.compressed_size:
        raise ValueError(
            f"irsetup.dat stream consumed {consumed} of "
            f"{metadata_entry.compressed_size} bytes"
        )
    images = [_find_named_entry(installer, f"IRIMG{i}.BMP") for i in range(1, 8)]
    for previous, current in zip(images, images[1:]):
        if previous.end > current.offset:
            raise ValueError("installer image entries overlap")
    return metadata, images


def _parse_metadata(metadata: bytes) -> list[tuple[str, int]]:
    prefix = b"d:\\tcwin45\\exile\\exilev10\\"
    path_starts: list[int] = []
    position = 0
    while True:
        path_start = metadata.find(prefix, position)
        if path_start < 0:
            break
        path_starts.append(path_start)
        position = path_start + len(prefix)
    if len(path_starts) != 32:
        raise ValueError(f"expected 32 game paths, found {len(path_starts)}")

    # The 24 bytes after a path are binary file flags, not a string terminator.
    filename_bytes = frozenset(
        b"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789._-"
    )
    records: list[tuple[str, int]] = []
    for path_start in path_starts:
        name_start = path_start + len(prefix)
        path_end = name_start
        while path_end < len(metadata) and metadata[path_end] in filename_bytes:
            path_end += 1
        if path_end == name_start:
            raise ValueError("empty game file name in irsetup.dat")
        name = metadata[name_start:path_end].decode("ascii")
        if name in (".", ".."):
            raise ValueError(f"unsafe game file name in irsetup.dat: {name!r}")
        size_offset = path_end + 24
        if size_offset + 4 > len(metadata):
            raise ValueError(f"missing size for {name} in irsetup.dat")
        size = struct.unpack_from("<I", metadata, size_offset)[0]
        records.append((name, size))
    if len({name for name, _ in records}) != len(records):
        raise ValueError("duplicate game file name in irsetup.dat")
    return records


def extract(installer_path: Path, output_directory: Path) -> list[tuple[str, int]]:
    installer = installer_path.read_bytes()
    metadata, images = _read_metadata(installer)
    records = _parse_metadata(metadata)
    stream_offset = images[-1].end
    extracted: list[tuple[str, bytes]] = []
    for index, (name, expected_size) in enumerate(records, 1):
        stream = installer[stream_offset:]
        try:
            contents, consumed = decompress_dcl(stream, expected_size)
        except DCLFormatError as exc:
            raise ValueError(f"could not decompress {name}: {exc}") from exc
        if index == len(records) and stream_offset + consumed != len(installer):
            raise ValueError(
                f"last game stream ends at {stream_offset + consumed}, "
                f"but installer has {len(installer)} bytes"
            )
        extracted.append((name, contents))
        stream_offset += consumed
    output_directory.mkdir(parents=True, exist_ok=True)
    for name, contents in extracted:
        (output_directory / name).write_bytes(contents)
    return [(name, len(contents)) for name, contents in extracted]


def main(argv: list[str] | None = None) -> int:
    repo_root = Path(__file__).resolve().parents[2]
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--installer",
        type=Path,
        default=Path.home() / "Downloads" / "Exile Anthology" / "Exile" / "INSTALL.EXE",
        help="installer path (default: ~/Downloads/Exile Anthology/Exile/INSTALL.EXE)",
    )
    parser.add_argument(
        "--out",
        type=Path,
        default=repo_root / "build" / "exile1-game",
        help="output directory (default: build/exile1-game)",
    )
    args = parser.parse_args(argv)
    try:
        records = extract(args.installer, args.out)
    except (OSError, ValueError) as exc:
        print(f"exile1_installer: error: {exc}", file=sys.stderr)
        return 1
    for name, size in records:
        print(f"{name} {size}")
    print(f"Extracted {len(records)} files to {args.out}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
