#!/usr/bin/env python3
"""Extract FUN_1010_0efa reward calls from Exile II outdoor handlers.

Outdoor special handlers in FUN_1048_0044 / FUN_1050_00f9 build the five
arguments for FUN_1000_10ca before calling FUN_1010_0efa.  The argument order
matches the town reward calls: state offset, state segment, dialog id, reward
code, action code.
"""

import argparse
import json
import re
from pathlib import Path

DEFAULT_DECOMP = (
    Path("/tmp/exile2-outdoor-handler-1048.c"),
    Path("/tmp/exile2-outdoor-handler-1050.c"),
)
SWITCH4_RE = re.compile(r"switch\s*\(\s*param_4\s*\)")
SWITCH3_RE = re.compile(r"switch\s*\(\s*param_3\s*\)")
CASE_RE = re.compile(r"\s*case\s+(0x[0-9a-fA-F]+|\d+)\s*:")
CALL_RE = re.compile(r"FUN_1000_10ca\s*\(")
ASSIGN_RE = re.compile(r"^\s*([A-Za-z_]\w*(?:\.[A-Za-z0-9_]+)?)\s*=\s*([^;]+);")
CONST_RE = re.compile(r"^(0x[0-9a-fA-F]+|\d+)$")


def parse_cases(paths):
    result = {}
    for path in paths:
        if not path.is_file():
            continue
        lines = path.read_text(encoding="utf-8", errors="replace").splitlines()
        depth = 0
        switch4 = None
        switch3 = None
        sector = None
        sid = None
        body = []

        def flush():
            if sector is not None and sid is not None and body:
                result.setdefault((sector, sid), "\n".join(body))
            body.clear()

        for line in lines:
            if switch4 is None and SWITCH4_RE.search(line):
                switch4 = depth + 1
                depth += line.count("{") - line.count("}")
                continue
            if switch4 is not None:
                case = CASE_RE.match(line)
                if case and switch3 is None and depth == switch4:
                    flush()
                    sector = int(case.group(1), 0)
                    sid = None
                    depth += line.count("{") - line.count("}")
                    continue
                if switch3 is None and SWITCH3_RE.search(line):
                    switch3 = depth + 1
                    depth += line.count("{") - line.count("}")
                    continue
                if switch3 is not None:
                    inner = CASE_RE.match(line)
                    if inner and depth == switch3:
                        flush()
                        sid = int(inner.group(1), 0)
                        depth += line.count("{") - line.count("}")
                        continue
                    if depth < switch3:
                        flush()
                        sid = None
                        switch3 = None
                if sid is not None:
                    body.append(line)
            depth += line.count("{") - line.count("}")
            if switch4 is not None and depth < switch4:
                break
        flush()
    return result


def split_args(text):
    args = []
    depth = 0
    current = []
    for ch in text:
        if ch == "(":
            depth += 1
        elif ch == ")":
            depth -= 1
        if ch == "," and depth == 0:
            args.append("".join(current).strip())
            current = []
        else:
            current.append(ch)
    tail = "".join(current).strip()
    if tail:
        args.append(tail)
    return args


def find_call_args(body):
    for call in CALL_RE.finditer(body):
        start = call.end()
        depth = 1
        index = start
        while index < len(body) and depth:
            if body[index] == "(":
                depth += 1
            elif body[index] == ")":
                depth -= 1
            index += 1
        if depth:
            continue
        args = split_args(body[start : index - 1])
        if len(args) == 5:
            return args, body[: call.start()]
    return None


def resolve_literals(arg, variables):
    arg = arg.strip()
    for _ in range(5):
        if CONST_RE.match(arg):
            return int(arg, 0)
        if arg in variables:
            arg = variables[arg].strip()
            continue
        # Very small arithmetic on literals (e.g. 0x800 + 2).
        if re.fullmatch(r"[0-9a-fA-FxX\s+\-*/()]+", arg) and not arg.startswith("param_"):
            try:
                return int(eval(arg, {"__builtins__": {}}, {}))
            except Exception:
                pass
        return None
    return int(arg, 0) if CONST_RE.match(arg) else None


def variables_in(body):
    values = {}
    for line in body.splitlines():
        match = ASSIGN_RE.match(line)
        if not match:
            continue
        name, value = match.group(1), match.group(2).strip()
        if CONST_RE.match(value):
            values[name] = value
    return values


def _resolve_goto_body(body, file_text):
    match = re.search(r"goto\s+([A-Za-z_]\w*)\s*;", body)
    if not match:
        return body
    label = match.group(1)
    found = re.search(rf"^{re.escape(label)}:\s*$", file_text, re.M)
    if not found:
        return body
    out = []
    for line in file_text[found.end():].splitlines():
        if re.match(r"^\s*case\s+", line):
            break
        out.append(line)
        if re.search(r"\bbreak\s*;", line):
            break
    return body + "\n" + "\n".join(out)


def build_rewards(paths, exe_path):
    import sys

    sys.path.insert(0, str(Path(__file__).resolve().parent))
    import exile2_format as ex2

    exe = exe_path.read_bytes()
    resources = ex2.read_ne_resources(exe).get(0x8005, [])
    nodes = ex2.read_exe_special_nodes(exe)
    node_by_dialog = {}
    for index, ((_, _, rid), _node) in enumerate(zip(resources, nodes)):
        node_by_dialog.setdefault(rid & 0x7FFF, index)

    events = {}
    writes = {}
    for path in paths:
        if not path.is_file():
            continue
        file_text = path.read_text(encoding="utf-8", errors="replace")
        for (sector, sid), body in sorted(parse_cases([path]).items()):
            resolved = _resolve_goto_body(body, file_text)
            found = find_call_args(resolved)
            if not found:
                continue
            args, before = found
            variables = variables_in(before)
            dialog = resolve_literals(args[2], variables)
            action_code = resolve_literals(args[4], variables)
            if dialog is None or action_code is None:
                continue
            actions = []
            delta = None
            if 1000 <= action_code < 2000:
                delta = {"food": action_code - 1000}
            elif 2000 <= action_code < 3000:
                delta = {"gold": action_code - 2000}
            elif 300 <= action_code < 400:
                # Item reward: the state word points at an 80-byte item record.
                # The outdoor item records are not decoded yet.
                continue
            if delta:
                writes.setdefault(str(sector), {}).setdefault(str(sid), []).append(delta)
            if dialog in node_by_dialog:
                actions.append({"action": "show", "node": node_by_dialog[dialog]})
            if not actions and not delta:
                continue
            events.setdefault(str(sector), {})[str(sid)] = actions
    return events, writes


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--decomp", type=Path, nargs="+", default=list(DEFAULT_DECOMP))
    parser.add_argument(
        "--exe", type=Path, default=Path("build/exile2-game/EXILE2.EXE")
    )
    parser.add_argument(
        "--json", type=Path, default=Path("scripts/exile2/town_events.json")
    )
    parser.add_argument("--apply", action="store_true")
    args = parser.parse_args()
    events, writes = build_rewards(args.decomp, args.exe)
    data = json.loads(args.json.read_text(encoding="utf-8"))
    outdoor_events = data.setdefault("outdoor_events", {})
    outdoor_writes = data.setdefault("outdoor_writes", {})
    added = 0
    for sector, sids in sorted(events.items(), key=lambda item: int(item[0])):
        for sid, actions in sorted(sids.items(), key=lambda item: int(item[0])):
            existing = outdoor_events.get(sector, {}).get(sid)
            if existing:
                if not any(a.get("action") == "show" for a in existing):
                    existing.extend(actions)
                    added += 1
                continue
            outdoor_events.setdefault(sector, {})[sid] = actions
            added += 1
    for sector, sids in sorted(writes.items(), key=lambda item: int(item[0])):
        for sid, deltas in sorted(sids.items(), key=lambda item: int(item[0])):
            target = outdoor_writes.setdefault(sector, {})
            if sid not in target:
                target[sid] = deltas
                added += 1
    if args.apply and added:
        args.json.write_text(json.dumps(data, indent=2) + "\n", encoding="utf-8")
    print(
        f"summary: events={sum(len(v) for v in events.values())} "
        f"writes={sum(len(v) for v in writes.values())} added={added} "
        f"applied={str(args.apply).lower()}"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
