#!/usr/bin/env python3
"""Extract direct Exile I raw state-word writes and mirror them as SDF writes."""
import argparse
import json
import re
from pathlib import Path

FUNCTION_RE = re.compile(r"^=== FUNCTION ([0-9a-fA-F]+):([0-9a-fA-F]+) .*$", re.M)
DISPATCH_RE = re.compile(r"^\s*town\s+(\d+)\b")
CALL_RE = re.compile(r"\('(0x[0-9a-fA-F]+)',\s*'(0x[0-9a-fA-F]+)'")
SWITCH_RE = re.compile(r"\bswitch\s*\(\s*param_2\s*\)")
IF_RE = re.compile(r"\b(?:else\s+)?if\s*\(\s*param_2\s*==\s*(0[xX][0-9a-fA-F]+|\d+)\s*\)\s*\{")
CASE_RE = re.compile(r"\bcase\s+(0[xX][0-9a-fA-F]+|\d+)\s*:")
DEFAULT_RE = re.compile(r"\s*default\s*:")
ASSIGN_RE = re.compile(
    r"\b(?:[ui]Ram10b8|DAT_10b8_)([0-9a-fA-F]{4})\s*"
    r"(?P<operator>=|\+=|-=)(?!=)\s*(?P<expression>[^;]+);"
)
CONSTANT_RE = re.compile(r"(?:0[xX][0-9a-fA-F]+|-?\d+)\Z")


def read_dispatch(path):
    offset_towns, towns = {}, set()
    for line in path.read_text(encoding="utf-8").splitlines():
        match = DISPATCH_RE.match(line)
        if match is None:
            continue
        town = int(match.group(1))
        towns.add(town)
        for segment, offset in CALL_RE.findall(line):
            if int(segment, 16) == 7:
                offset_towns.setdefault(int(offset, 16), []).append(town)
    mapped = {town for values in offset_towns.values() for town in values}
    return offset_towns, sorted(towns - mapped)


def extract_body(body, towns, writer, records):
    depth = 0
    switch_depth = None
    pending, active, branch_stack = [], [], []
    found = skipped = 0
    for line in body.splitlines():
        if switch_depth is None and SWITCH_RE.search(line):
            switch_depth = depth + 1
            pending.clear()
            active.clear()
        if switch_depth is not None:
            labels = list(CASE_RE.finditer(line))
            if labels:
                if not pending:
                    active.clear()
                pending.extend(int(label.group(1), 0) for label in labels)
                if line[labels[-1].end():].strip():
                    active, pending = pending, []
            elif line.strip():
                if DEFAULT_RE.match(line):
                    active.clear()
                    pending.clear()
                elif pending:
                    active, pending = pending, []
        branch = IF_RE.search(line)
        if branch:
            prefix = line[:branch.start()]
            branch_depth = depth + prefix.count("{") - prefix.count("}") + 1
            while branch_stack and branch_stack[-1][0] > branch_depth - 1:
                branch_stack.pop()
            branch_stack.append((branch_depth, int(branch.group(1), 0)))
        attribution = [branch_stack[-1][1]] if branch_stack else active
        for match in ASSIGN_RE.finditer(line):
            expression = match.group("expression").strip()
            if CONSTANT_RE.fullmatch(expression) is None:
                skipped += 1
                continue
            found += 1
            address = int(match.group(1), 16)
            value = int(expression, 16 if expression.lower().startswith("0x") else 10)
            operator = match.group("operator")
            for town in towns:
                for sid in attribution or [None]:
                    records.append((town, sid, address, value, writer, operator))
        depth += line.count("{") - line.count("}")
        while branch_stack and depth < branch_stack[-1][0]:
            branch_stack.pop()
        if switch_depth is not None and depth < switch_depth:
            switch_depth = None
            pending.clear()
            active.clear()
    return found, skipped


def extract(decomp_path, offset_towns):
    text = decomp_path.read_text(encoding="utf-8")
    headers = list(FUNCTION_RE.finditer(text))
    records, writers = [], {}
    found = skipped = 0
    for index, header in enumerate(headers):
        if int(header.group(1), 16) != 0x1030:
            continue
        offset = int(header.group(2), 16)
        if offset not in offset_towns:
            continue
        end = headers[index + 1].start() if index + 1 < len(headers) else len(text)
        writer = f"1030:{offset:04x}"
        before = len(records)
        count, computed = extract_body(text[header.end():end], offset_towns[offset], writer, records)
        found += count
        skipped += computed
        for record in records[before:]:
            writers.setdefault(record[2], writer)
    return records, writers, found, skipped


def cell_set(value):
    cells = set()
    if isinstance(value, dict):
        if isinstance(value.get("row"), int) and isinstance(value.get("col"), int):
            cells.add((value["row"], value["col"]))
        for item in value.values():
            cells.update(cell_set(item))
    elif isinstance(value, list):
        for item in value:
            cells.update(cell_set(item))
    return cells


def make_word_map(data, addresses, writers):
    result = {key: dict(value) for key, value in data.get("state_word_map", {}).items()}
    occupied = set()
    for section in ("conditions", "events", "writes", "state_byte_map", "state_word_map"):
        occupied.update(cell_set(data.get(section, {})))
    cells = [(entry["row"], entry["col"]) for entry in result.values()]
    if len(cells) != len(set(cells)):
        raise ValueError("colliding state_word_map entries")
    for address in sorted(addresses):
        key = f"0010b8:{address:04x}"
        if key in result:
            continue
        cell = next(((row, col) for row in range(180, 200) for col in range(50)
                     if (row, col) not in occupied), None)
        if cell is None:
            raise ValueError("no free SDF cells in rows 180..199")
        row, col = cell
        result[key] = {"row": row, "col": col, "width": 2,
                       "writer": writers[address], "note": "raw Exile I state word"}
        occupied.add(cell)
    return result


def apply_writes(path, records, word_map):
    data = json.loads(path.read_text(encoding="utf-8"))
    data["state_word_map"] = word_map
    events, writes = data.setdefault("events", {}), data.setdefault("writes", {})
    changed, added, inactive = set(), 0, 0
    for town, sid, address, value, _, operator in records:
        if sid is None or sid <= 0:
            inactive += 1
            continue
        entry = word_map[f"0010b8:{address:04x}"]
        if operator == "=":
            write = {"set_sdf": {"row": entry["row"], "col": entry["col"], "value": value}}
        else:
            delta = value if operator == "+=" else -value
            write = {"inc_sdf": {"row": entry["row"], "col": entry["col"], "delta": delta}}
        town_key, sid_key = str(town), str(sid)
        town_events = events.setdefault(town_key, {})
        town_writes = writes.setdefault(town_key, {})
        if sid_key not in town_events:
            town_events[sid_key] = []
            changed.add((town_key, sid_key))
        entries = town_writes.setdefault(sid_key, [])
        if write not in entries:
            entries.append(write)
            added += 1
            changed.add((town_key, sid_key))
    path.write_text(json.dumps(data, indent=2) + "\n", encoding="utf-8")
    return len(changed), added, inactive


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--decomp", type=Path, default=Path("/tmp/exile1-full-decomp.txt"))
    parser.add_argument("--dispatch", type=Path, default=Path("/tmp/exile1-town-dispatch-map.out"))
    parser.add_argument("--json", type=Path, default=Path("scripts/exile1/town_events.json"))
    parser.add_argument("--apply", action="store_true")
    args = parser.parse_args()
    offset_towns, skipped_towns = read_dispatch(args.dispatch)
    records, writers, found, skipped = extract(args.decomp, offset_towns)
    addresses = {record[2] for record in records}
    data = json.loads(args.json.read_text(encoding="utf-8"))
    word_map = make_word_map(data, addresses, writers)
    if args.apply:
        updated, added, inactive = apply_writes(args.json, records, word_map)
    else:
        updated = len({(town, sid) for town, sid, *_ in records if sid is not None and sid > 0})
        added = 0
        inactive = sum(sid is None or sid <= 0 for _, sid, *_ in records)
    print(f"summary: assignments_found={found} extracted={len(records)} "
          f"addresses_mapped={len(addresses)} events_updated={updated} writes_added={added} "
          f"skipped_computed={skipped} writes_skipped_inactive={inactive} "
          f"towns_skipped={len(skipped_towns)}")


if __name__ == "__main__":
    main()
