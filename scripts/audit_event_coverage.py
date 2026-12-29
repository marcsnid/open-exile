#!/usr/bin/env python3
"""Audit converted town-event and special-node coverage for Exile I, II, III."""
import argparse
from collections import Counter
import json
from pathlib import Path
import re
import subprocess
import sys
import xml.etree.ElementTree as ET

ROOT = Path(__file__).resolve().parents[1]
sys.dont_write_bytecode = True
sys.path.insert(0, str(ROOT))
from scripts.exile1 import exile1_format as ex1
from scripts.exile2 import exile2_format as ex2
from scripts.exile3 import exile3_format as ex3

ACTION_KEYS = ("messages", "set_sdfs", "give_items", "text_controls")
GAME_NAMES = {1: "Exile I", 2: "Exile II", 3: "Exile III"}
GRID = {1: (7, 6), 2: (8, 7), 3: (9, 10)}  # Exile III converter constants: 9x10.


def load_game(game):
    if game == 1:
        d = ROOT / "build" / "exile1-game"
        exe = (d / "EXILE.EXE").read_bytes()
        return ex1.read_all_towns((d / "TOWN.DAT").read_bytes()), ex1.read_all_outdoors((d / "OUTDOOR.DAT").read_bytes()), ex1.read_exe_special_nodes(exe)
    if game == 2:
        d = ex2.load_exile2(ROOT / "build" / "exile2-game")
        return d.towns, d.outdoors, ex2.read_exe_special_nodes(d.exe_bytes)
    d = ex3.load_exile3(Path.home() / "Downloads" / "Exile Anthology" / "Exile 3")
    return d.towns, d.outdoors, ex3.read_exe_special_nodes(d.exe_bytes)


def xml_nodes(path):
    if not path.is_file(): return {}
    root = ET.parse(path).getroot()
    return {int(n.attrib["id"]): n.attrib.get("type", "") for n in root.iter("node")}


def spec_nodes(path):
    if not path.is_file(): return {}
    result = {}
    pattern = re.compile(r"^\s*@(\S+)\s*=\s*(\d+)\s*$")
    for line in path.read_text(encoding="utf-8").splitlines():
        match = pattern.match(line)
        if match:
            result[int(match.group(2))] = match.group(1)
    return result


def coverage(records, nodes_for, id_attr="special_ids"):
    total = covered = 0
    uncovered = Counter()
    for record in records:
        if record is None:
            continue
        nodes = nodes_for(record)
        for loc, sid in zip(record.special_locs, getattr(record, id_attr)):
            if loc == (0, 0) or sid <= 0:
                continue
            total += 1
            if sid in nodes and nodes[sid] != "nop":
                covered += 1
            else:
                uncovered[sid] += 1
    top = sorted(uncovered.items(), key=lambda item: (-item[1], item[0]))[:12]
    return {"total_placements": total, "covered": covered, "uncovered": total - covered,
            "top_uncovered": [{"id": sid, "count": count} for sid, count in top]}


def event_metrics(data):
    events, conditions, writes = (data.get(k, {}) for k in ("events", "conditions", "writes"))
    condition_items = [c for town in conditions.values() for c in town.values()]
    write_items = [w for town in writes.values() for values in town.values() for w in values]
    action_items = [a for town in events.values() for values in town.values() for a in values]
    write_names = {key for item in write_items for key in item}
    action_names = {a.get("action") for a in action_items if a.get("action")}
    return {"town_event_pairs": sum(len(town) for town in events.values()),
            "conditions": len(condition_items),
            "unverified_conditions": sum("unverified" in c for c in condition_items),
            "write_kinds": len(write_names), "action_kinds": len(action_names)}


def show_action_metrics(events, node_table):
    targets = [a["node"] for t in events.values() for values in t.values() for a in values
               if a.get("action") == "show" and isinstance(a.get("node"), int)]
    result = {"show_targets": len(targets)}
    for key in ACTION_KEYS:
        result[key] = sum(0 <= n < len(node_table) and bool(node_table[n].get(key)) for n in targets)
    return result


def terrain_specials(path):
    if not path.is_file(): return {}
    counts = Counter()
    for special in ET.parse(path).getroot().iter("special"):
        value = special.findtext("type")
        if value:
            counts[value] += 1
    return dict(sorted(counts.items()))


def exit_entry_metrics(game, towns, town_nodes):
    if game == 1:
        return {"parsed": False, "status": "not parsed"}
    refs = []
    for town in towns:
        if town is None:
            continue
        values = list(getattr(town, "exit_specs", []))
        if game == 3:
            values += [town.spec_on_entry, town.spec_on_entry_if_dead]
        refs.extend((town.index, sid) for sid in values if sid != 0)
    missing = sum(sid not in town_nodes.get(t, {}) or town_nodes[t][sid] == "nop" for t, sid in refs)
    return {"parsed": True, "total_refs": len(refs), "uncovered": missing}


def handler_audit(events):
    paths = sorted(Path("/tmp").glob("exile2-handler-*.c.txt"))
    result = {"parsed": bool(paths), "files": len(paths), "towns": {},
              "towns_with_missing": [], "total_missing_ids": 0}
    switch_re = re.compile(r"\bswitch\s*\(\s*param_2\s*\)")
    case_re = re.compile(r"\bcase\s+(0[xX][0-9a-fA-F]+|\d+)\s*:")
    compare_re = re.compile(r"\bparam_2\s*==\s*(0[xX][0-9a-fA-F]+|\d+)")
    for path in paths:
        match = re.search(r"(\d+)\.c\.txt$", path.name)
        if not match:
            continue
        town, ids, depth, switch_depth = int(match.group(1)), set(), 0, None
        for line in path.read_text(encoding="utf-8", errors="replace").splitlines():
            if switch_depth is None and switch_re.search(line):
                switch_depth = depth + 1
            if switch_depth is not None:
                ids.update(int(m.group(1), 0) for m in case_re.finditer(line))
                ids.update(int(m.group(1), 0) for m in compare_re.finditer(line))
            depth += line.count("{") - line.count("}")
            if switch_depth is not None and depth < switch_depth:
                switch_depth = None
        event_ids = {int(sid) for sid in events.get(str(town), {})}
        missing = ids - event_ids
        result["towns"][str(town)] = {"handler_ids": sorted(ids), "event_ids": sorted(event_ids),
                                      "missing_ids": sorted(missing)}
        if missing:
            result["towns_with_missing"].append(town)
            result["total_missing_ids"] += len(missing)
    return result


def handler_write_summary():
    script = ROOT / "scripts" / "exile2" / "extract_handler_writes.py"
    if not script.is_file():
        return {"available": False}
    proc = subprocess.run([sys.executable, str(script), "--decomp-dir", "/tmp"],
                          cwd=ROOT, text=True, capture_output=True)
    lines = proc.stdout.splitlines() + proc.stderr.splitlines()
    summaries = [line for line in lines if line.startswith("summary:")]
    return {"available": True, "returncode": proc.returncode,
            "summary": summaries[-1] if summaries else None,
            "last_output": lines[-1] if lines else None}


def audit_game(game):
    towns, outdoors, node_table = load_game(game)
    data = json.loads((ROOT / "scripts" / f"exile{game}" / "town_events.json").read_text(encoding="utf-8"))
    events = data.get("events", {})
    scenario = ROOT / "build" / f"exile{game}-scenario"
    town_nodes = {t.index: xml_nodes(scenario / "towns" / f"town{t.index}.xml")
                  for t in towns if t is not None}
    width, height = GRID[game]

    def outdoor_nodes(record):
        basename = f"out{record.index % width}~{record.index // width}"
        if game == 3:
            legacy = scenario / "out" / f"{basename}.spec"
            if legacy.is_file():
                return spec_nodes(legacy)
        return xml_nodes(scenario / "out" / f"{basename}.xml")

    talks = sorted((scenario / "towns").glob("talk*.xml"))
    nonempty = sum("<node" in p.read_text(encoding="utf-8") or "<message" in p.read_text(encoding="utf-8") for p in talks)
    report = {
        "event_table": event_metrics(data),
        "town_special_coverage": coverage(towns, lambda t: town_nodes.get(t.index, {}), "spec_id" if game == 3 else "special_ids"),
        "outdoor_special_coverage": coverage(outdoors, outdoor_nodes),
        "talk_xml": {"nonempty": nonempty, "total": len(talks)},
        "terrain_specials": terrain_specials(scenario / "terrain.xml"),
        "exit_entry_refs": exit_entry_metrics(game, towns, town_nodes),
        "event_show_node_actions": show_action_metrics(events, node_table),
    }
    if game == 2:
        report["handler_audit"] = handler_audit(events)
        report["handler_write_extract"] = handler_write_summary()
    return report


def print_report(report):
    for name, sections in report.items():
        print(f"\n=== {name} ===")
        for section, value in sections.items():
            print(f"{section}: {json.dumps(value, sort_keys=True)}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--json", type=Path, help="write the complete report as JSON")
    args = parser.parse_args()
    report = {GAME_NAMES[game]: audit_game(game) for game in (1, 2, 3)}
    if args.json:
        args.json.parent.mkdir(parents=True, exist_ok=True)
        args.json.write_text(json.dumps(report, indent=2, sort_keys=True) + "\n", encoding="utf-8")
        print(f"Wrote {args.json}")
    else:
        print_report(report)
    return 0


if __name__ == "__main__":
    sys.exit(main())
