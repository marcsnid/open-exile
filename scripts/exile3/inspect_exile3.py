#!/usr/bin/env python3
"""
Small inspection tool for the Exile III data files.

Useful while extending the converter: it prints the record layout the parser
believes in, plus a decoded town/outdoor record.

    python3 scripts/exile3/inspect_exile3.py --game-dir "$HOME/Downloads/Exile Anthology/Exile 3"
    python3 scripts/exile3/inspect_exile3.py --town 0 --sector 0
    python3 scripts/exile3/inspect_exile3.py --town 0 --dump-header
"""

from __future__ import annotations

import argparse
from pathlib import Path

import exile3_format as ex3


def print_layouts() -> None:
    print("TOWN.DAT layouts:")
    for layout in ex3.TOWN_LAYOUTS:
        print(
            f"  slots {layout.first:3d}..{layout.first + layout.count - 1:3d}: "
            f"record {layout.record_size:5d}, map {layout.dim or '-':>2}, "
            f"rects {layout.rect_count:2d}, creatures {layout.creature_count:2d}, "
            f"lighting rows {layout.lighting_rows}"
        )
        if layout.dim:
            print(
                f"    block 0x{layout.block_offset:x}..0x{layout.record_size:x}: "
                f"terrain@0x{layout.block_offset:x}, rects@0x{layout.rect_offset:x}, "
                f"areas@0x{layout.area_offset:x}, creatures@0x{layout.creature_offset:x}, "
                f"lighting@0x{layout.lighting_offset:x}"
            )
    print(f"OUTDOOR.DAT: {ex3.OUTDOOR_RECORD_COUNT} records of {ex3.OUTDOOR_RECORD_SIZE} bytes")


def print_town(town: ex3.TownRecord) -> None:
    print(f"\nTown {town.index}: {town.layout.dim}x{town.layout.dim}, "
          f"chop {town.chop_time}/{town.chop_key}, lighting {town.lighting_type}, "
          f"entry text bank/slot {town.entry_bank}/{town.spec_on_entry} "
          f"dead {town.spec_on_entry_if_dead}/{town.entry_dead_slot}")
    print(f"  bounds: {town.in_town_rect}")
    print(f"  start locs: {town.start_locs}")
    print(f"  exits: {town.exit_locs}, specs {town.exit_specs}")
    print(f"  wandering: {town.wandering}, locs {town.wandering_locs}")
    print(f"  area descs ({len(town.area_desc)}): {town.area_desc}")
    print(f"  sign locs: {town.sign_locs}")
    print(f"  specials: {list(zip(town.special_locs, town.spec_id))[:10]} ...")
    print(f"  creatures: {len(town.creatures)}")
    for c in town.creatures[:8]:
        print(
            f"    #{c.number} at ({c.x},{c.y}) att {c.attitude} mobile {c.mobile} "
            f"time {c.time_flag}/{c.time_code} sdf {c.spec1},{c.spec2} enc {c.spec_enc_code}"
        )
    items = [i for i in town.preset_items if i.code >= 0]
    print(f"  preset items with code >= 0: {len(items)}")
    for i in items[:8]:
        print(f"    code {i.code} at ({i.x},{i.y}) abil {i.ability} charges {i.charges}")
    fields = [f for f in town.preset_fields if f.field_type >= 0]
    print(f"  preset fields: {len(fields)}")
    for f in fields[:8]:
        print(f"    type {f.field_type} at ({f.x},{f.y})")


def print_sector(sector: ex3.OutdoorRecord) -> None:
    print(f"\nOutdoor sector {sector.index}: {sector.name!r}")
    print(f"  area descs: {sector.area_desc}")
    print(f"  terrain sample (row y=0): {[sector.terrain[x][0] for x in range(16)]}")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--game-dir",
        type=Path,
        default=Path.home() / "Downloads" / "Exile Anthology" / "Exile 3",
    )
    parser.add_argument("--town", type=int, help="Print this town slot")
    parser.add_argument("--sector", type=int, help="Print this outdoor sector")
    parser.add_argument("--dump-header", action="store_true", help="Also dump raw town header bytes")
    args = parser.parse_args()

    data = ex3.load_exile3(args.game_dir)
    print_layouts()
    print(f"\nEXE terrain names: {len(data.terrain_names)}")
    print(f"EXE town string records: {len(data.exe_towns)}")
    for rec in data.exe_towns[:10]:
        print(f"  {rec.name!r} difficulty {rec.difficulty}, {len(rec.signs)} signs")

    if args.town is not None:
        town = data.towns[args.town]
        if town is None:
            print(f"\nTown {args.town} is a map-less slot")
        else:
            print_town(town)
            if args.dump_header:
                layout = ex3.layout_for_town(args.town)
                base = ex3.town_record_offset(args.town)
                raw = data.town_bytes[base : base + layout.record_size]
                for off in range(0, min(0x422, len(raw)), 16):
                    chunk = raw[off : off + 16]
                    print(
                        f"    {off:04x}  "
                        + " ".join(f"{b:02x}" for b in chunk)
                        + "  |"
                        + "".join(chr(b) if 32 <= b < 127 else "." for b in chunk)
                        + "|"
                    )

    if args.sector is not None:
        print_sector(data.outdoors[args.sector])

    return 0


if __name__ == "__main__":
    raise SystemExit(main())
