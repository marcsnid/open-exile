#!/usr/bin/env python3
"""Compare two capture directories written by test/visual_ab.sh.

Frames are BMP (SDL_SaveBMP), which this reads with no third-party modules.

Reported per file:
  mean   mean absolute per-channel difference, 0-255
  diff%  share of pixels with any channel differing

Exit status is non-zero if any frame is missing on either side, has a different
size, or exceeds the tolerance.
"""

import struct
import sys
from pathlib import Path


def read_bmp(path):
    """Returns (width, height, bytes_per_pixel, rows) with rows in top-down order.

    Pixels are returned as raw bytes: channel order does not matter for
    comparison, and comparing raw bytes keeps this honest about what changed.
    """
    data = path.read_bytes()
    if data[:2] != b"BM":
        raise ValueError(f"{path}: not a BMP file")
    (pixel_offset,) = struct.unpack_from("<I", data, 10)
    (header_size,) = struct.unpack_from("<I", data, 14)
    width, height = struct.unpack_from("<ii", data, 18)
    (bpp,) = struct.unpack_from("<H", data, 28)
    (compression,) = struct.unpack_from("<I", data, 30)
    # SDL_SaveBMP writes BI_BITFIELDS (3) with a V4/V5 header; the masks live in
    # the header but we never need them because we compare raw pixel bytes.
    if header_size < 40 or compression not in (0, 3) or bpp not in (24, 32):
        raise ValueError(f"{path}: unsupported BMP (header {header_size}, {bpp}bpp, compression {compression})")
    bottom_up = height > 0
    height = abs(height)
    stride = ((width * bpp // 8) + 3) & ~3
    step = bpp // 8
    rows = []
    for row in range(height):
        source = row if bottom_up else height - 1 - row
        start = pixel_offset + source * stride
        rows.append(data[start:start + width * step])
    return width, height, step, rows


def diff(a_path, b_path):
    aw, ah, astep, arows = read_bmp(a_path)
    bw, bh, _bstep, brows = read_bmp(b_path)
    if (aw, ah) != (bw, bh):
        raise ValueError(f"size mismatch: {aw}x{ah} vs {bw}x{bh}")
    total = 0
    differing = 0
    pixels = aw * ah
    step = astep
    for arow, brow in zip(arows, brows):
        if arow == brow:
            continue
        for x in range(aw):
            a = arow[x * step:x * step + 3]
            b = brow[x * step:x * step + 3]
            if a != b:
                differing += 1
                total += abs(a[0] - b[0]) + abs(a[1] - b[1]) + abs(a[2] - b[2])
    mean = total / (pixels * 3) if pixels else 0.0
    return mean, 100.0 * differing / pixels if pixels else 0.0


def main(argv):
    if len(argv) < 3:
        print(__doc__)
        return 2
    tolerance = 0.0
    args = [a for a in argv[1:] if not a.startswith("--")]
    for a in argv[1:]:
        if a.startswith("--tolerance="):
            tolerance = float(a.split("=", 1)[1])
    if len(args) != 2:
        print(__doc__)
        return 2
    left, right = Path(args[0]), Path(args[1])
    left_frames = {p.name: p for p in left.glob("*.bmp")}
    right_frames = {p.name: p for p in right.glob("*.bmp")}
    if not left_frames and not right_frames:
        print(f"no frames in either {left} or {right}")
        return 1

    failures = 0
    for name in sorted(set(left_frames) | set(right_frames)):
        if name not in left_frames:
            print(f"MISSING  {name} (only in {right})")
            failures += 1
            continue
        if name not in right_frames:
            print(f"MISSING  {name} (only in {left})")
            failures += 1
            continue
        try:
            mean, pct = diff(left_frames[name], right_frames[name])
        except ValueError as err:
            print(f"ERROR    {name}: {err}")
            failures += 1
            continue
        verdict = "SAME    " if mean <= tolerance else "DIFF    "
        if mean > tolerance:
            failures += 1
        print(f"{verdict} {name}  mean={mean:.3f}  diff={pct:.2f}%")

    print(f"\n{len(left_frames)} frame(s) compared, {failures} over tolerance {tolerance}")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
