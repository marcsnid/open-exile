#!/usr/bin/env python3
"""Extract FUN_1010_0e77 trap calls from Exile II town handler decompilations.

Each handler case that calls FUN_1010_0e77(seg, selector, dialog, state, seg)
runs the original trap effect on the selected PC.  The selector maps to an
engine trap type after the FUN_1010_1165 normalization (values above 19 are
strong traps with two extra hit levels and 20 subtracted).
"""

import argparse
import json
import re
from pathlib import Path

TOWN_RE = re.compile(r"exile2-handler-(\d+)\.c\.txt$")
CASE_RE = re.compile(r"^  case\s+(0x[0-9a-fA-F]+|\d+)\s*:")
DEFAULT_RE = re.compile(r"^  default\s*:")
END_RE = re.compile(r"^  \}")
LABEL_RE = re.compile(r"^([A-Za-z_]\w*):\s*$")
CALL_RE = re.compile(r"FUN_1010_0e77\s*\(\s*[^,]+,\s*([^,]+),")
ASSIGN_RE = re.compile(r"^\s*([A-Za-z_]\w*)\s*=\s*([^;]+);")


def parse_blocks(path: Path) -> dict[int, str]:
    """Return a mapping from case value to its resolved body text."""
    lines = path.read_text(encoding="utf-8", errors="replace").splitlines()
    groups: list[tuple[list[int], list[str]]] = []
    pending: list[int] = []
    body: list[str] = []
    in_switch = False
    for line in lines:
        if not in_switch:
            if "switch(param_2)" in line:
                in_switch = True
            continue
        match = CASE_RE.match(line)
        if match:
            if body:
                groups.append((pending, body))
                pending = []
                body = []
            pending.append(int(match.group(1), 0))
            continue
        if DEFAULT_RE.match(line):
            if body:
                groups.append((pending, body))
            pending = []
            body = []
            continue
        if END_RE.match(line):
            if body:
                groups.append((pending, body))
            break
        if pending or body:
            body.append(line)
    blocks: dict[int, str] = {}
    for labels, group_body in groups:
        text = "\n".join(group_body)
        for sid in labels:
            blocks[sid] = text
    return blocks, "\n".join(lines)


def resolve_label(body: str, function_text: str) -> str:
    found = re.search(r"goto\s+([A-Za-z_]\w*)\s*;", body)
    if not found:
        return body
    label = found.group(1)
    match = re.search(rf"^{label}:\s*$", function_text, re.MULTILINE)
    if not match:
        return body
    tail = function_text[match.end():]
    end = re.search(r"\bbreak\s*;", tail)
    if end:
        tail = tail[: end.start() + len("break;")]
    return body + "\n" + tail


def evaluate(expr: str, sid: int, variables: dict[str, str]) -> int | None:
    expr = expr.strip()
    for _ in range(6):
        names = set(re.findall(r"\b[A-Za-z_]\w*\b", expr))
        changed = False
        for name in names:
            if name == "param_2":
                expr = re.sub(r"\bparam_2\b", f"({sid})", expr)
                changed = True
            elif name in variables:
                expr = re.sub(
                    r"\b" + re.escape(name) + r"\b",
                    f"({variables[name]})",
                    expr,
                )
                changed = True
            elif name in ("true", "false"):
                expr = re.sub(
                    r"\b" + name + r"\b", "1" if name == "true" else "0", expr
                )
                changed = True
        if not changed:
            break
    expr = expr.replace("/", "//")
    try:
        return int(eval(expr, {"__builtins__": {}}, {}))
    except Exception:
        return None


def selector_for(body: str, sid: int, function_text: str) -> int | None:
    resolved = resolve_label(body, function_text)
    variables: dict[str, str] = {}
    for line in resolved.splitlines():
        assign = ASSIGN_RE.match(line)
        if assign and CALL_RE.search(resolved):
            variables[assign.group(1)] = assign.group(2).strip()
    call = CALL_RE.search(resolved)
    if not call:
        return None
    expression = call.group(1)
    value = evaluate(expression, sid, variables)
    if value is None:
        # fall back to assignments that precede the call in the same body
        vars_before: dict[str, str] = {}
        for line in resolved.splitlines():
            if CALL_RE.search(line):
                break
            assign = ASSIGN_RE.match(line)
            if assign:
                vars_before[assign.group(1)] = assign.group(2).strip()
        value = evaluate(expression, sid, {**variables, **vars_before})
    return value


def normalize(selector: int) -> tuple[int, int] | None:
    level = 0
    if selector >= 20:
        selector -= 20
        level = 2
    if selector in (5, 6):
        return None
    if selector == 0:
        return (0, level)
    if selector > 12:
        return None
    return (selector, level)


def load_audit_raw_selectors(path: Path) -> dict[tuple[str, str], int]:
    """Recover raw selectors that the decompiler dropped in a few handlers."""
    if not path.is_file():
        return {}
    data = json.loads(path.read_text(encoding="utf-8"))
    result = {}
    for call in data.get("calls", []):
        match = re.search(r"raw selector (\d+)", call.get("evidence", ""))
        if match:
            result[(str(call["town"]), str(call["sid"]))] = int(match.group(1))
    return result


def build_actions(
    directory: Path, audit_path: Path | None = None
) -> dict[str, dict[str, list[dict]]]:
    raw_fallback = (
        load_audit_raw_selectors(audit_path) if audit_path is not None else {}
    )
    actions: dict[str, dict[str, list[dict]]] = {}
    for path in sorted(directory.glob("exile2-handler-*.c.txt")):
        match = TOWN_RE.search(path.name)
        if not match:
            continue
        town = str(int(match.group(1)))
        blocks, function_text = parse_blocks(path)
        for sid, body in sorted(blocks.items()):
            selector = selector_for(body, sid, function_text)
            if selector is None:
                selector = raw_fallback.get((town, str(sid)))
            if selector is None:
                continue
            trap = normalize(selector)
            if trap is None:
                continue
            trap_type, level = trap
            actions.setdefault(town, {})[str(sid)] = [
                {"action": "trap", "trap_type": trap_type, "level": level}
            ]
    return actions


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--decomp-dir", type=Path, default=Path("/tmp"))
    parser.add_argument(
        "--audit", type=Path, default=Path("/tmp/exile2-0e77-audit.json")
    )
    parser.add_argument(
        "--json", type=Path, default=Path("scripts/exile2/town_events.json")
    )
    parser.add_argument("--apply", action="store_true")
    args = parser.parse_args()
    traps = build_actions(args.decomp_dir, args.audit)
    data = json.loads(args.json.read_text(encoding="utf-8"))
    events = data.setdefault("events", {})
    added = 0
    for town, sids in sorted(traps.items(), key=lambda item: int(item[0])):
        for sid, new_actions in sorted(sids.items(), key=lambda item: int(item[0])):
            existing = events.get(town, {}).get(sid)
            if existing:
                # Keep existing message/dialog actions; only replace or add
                # the trap action when it is missing.
                if any(a.get("action") == "trap" for a in existing):
                    continue
                existing.extend(new_actions)
                added += 1
                continue
            events.setdefault(town, {})[sid] = new_actions
            added += 1
    if args.apply and added:
        args.json.write_text(json.dumps(data, indent=2) + "\n", encoding="utf-8")
    print(f"summary: traps={sum(len(v) for v in traps.values())} added={added} applied={str(args.apply).lower()}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
