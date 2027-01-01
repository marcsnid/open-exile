#!/usr/bin/env python3
"""Extract outdoor special-handler message actions from decompilation text.

The low-id outdoor special handlers are FUN_1048_0044 (sectors 0..24) and
FUN_1050_00f9 (sectors 25..55). Their top-level switch is on param_4 (the
sector index) and the inner switch is on param_3 (the special id). Message
calls use string id base + offset.
"""

import argparse
import json
import re
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import exile2_format
try:
    import extract_outdoor_rewards as outdoor_rewards
except ImportError:
    outdoor_rewards = None


CALL_RE = re.compile(
    r"(?:FUN_1020_54f6|func_0x102054f6)\s*\(([^)]*)\)"
)
DIALOG_RE = re.compile(r"FUN_1078_27b6\s*\(([^)]*)\)")
CASE_RE = re.compile(r"\bcase\s+(0[xX][0-9a-fA-F]+|\d+)\s*:")
IF_SID_RE = re.compile(
    r"\b(?:else\s+)?if\s*\([^)]*\bparam_3\s*==\s*"
    r"(0[xX][0-9a-fA-F]+|\d+)"
)
ASSIGN_RE = re.compile(r"\b([A-Za-z_]\w*)\s*=\s*([^;,)]+);")
CONST_RE = re.compile(r"^(0x[0-9a-fA-F]+|\d+)$")


def evaluate(expr, sid, variables):
    expr = expr.strip()
    for _ in range(5):
        names = set(re.findall(r"\b[A-Za-z_]\w*\b", expr))
        changed = False
        for name in names:
            if name == "param_3":
                expr = re.sub(r"\bparam_3\b", f"({sid})", expr)
                changed = True
            elif name in variables:
                expr = re.sub(
                    r"\b" + re.escape(name) + r"\b",
                    f"({variables[name]})",
                    expr,
                )
                changed = True
        if not changed:
            break
    expr = expr.replace("/", "//")
    try:
        return int(eval(expr, {"__builtins__": {}}, {}))
    except Exception:
        return None


OUTDOOR_HANDLER_FILES = (
    Path("/tmp/exile2-outdoor-handler-1048.c"),
    Path("/tmp/exile2-outdoor-handler-1050.c"),
)


def extract(
    path: Path, node_index_by_id: dict[int, int]
) -> list[tuple[int, int, dict]]:
    results: list[tuple[int, int, dict]] = []
    active_sectors: list[int] = []
    pending_sectors: list[int] = []
    active_sids: list[int] = []
    pending_sids: list[int] = []
    depth = 0
    branch_stack: list[tuple[int, int]] = []
    variables: dict[str, str] = {}
    body_depth: int | None = None

    def flush_labels(line_text: str, labels: list[int], indent: int) -> None:
        nonlocal active_sectors, pending_sectors, active_sids, pending_sids
        if labels and indent == 2:
            if not pending_sectors:
                active_sectors = []
                active_sids = []
                pending_sids = []
            pending_sectors.extend(labels)
            rest = line_text.split(":", 1)[1] if ":" in line_text else ""
            if rest.strip():
                active_sectors = pending_sectors[:]
                pending_sectors = []
        elif labels and indent == 4:
            if not pending_sids:
                active_sids = []
                variables.clear()
                body_depth = depth
            pending_sids.extend(labels)
            rest = line_text.split(":", 1)[1] if ":" in line_text else ""
            if rest.strip():
                active_sids = pending_sids[:]
                pending_sids = []
        elif line_text.strip():
            if pending_sectors:
                active_sectors = pending_sectors[:]
                pending_sectors = []
            if pending_sids:
                active_sids = pending_sids[:]
                pending_sids = []

    for line in path.read_text(encoding="utf-8", errors="replace").splitlines():
        indent = len(line) - len(line.lstrip())
        labels = [int(match.group(1), 0) for match in CASE_RE.finditer(line)]
        flush_labels(line, labels, indent)

        branch_match = IF_SID_RE.search(line)
        if branch_match:
            prefix = line[: branch_match.start()]
            branch_depth = depth + prefix.count("{") - prefix.count("}") + 1
            while branch_stack and branch_stack[-1][0] > branch_depth - 1:
                branch_stack.pop()
            branch_stack.append((branch_depth, int(branch_match.group(1), 0)))

        if (
            "=" in line
            and "==" not in line
            and body_depth is not None
            and depth == body_depth
        ):
            rhs = line.split("=", 1)[1]
            if "(" not in rhs:
                for assign in ASSIGN_RE.finditer(line):
                    name, value = assign.group(1), assign.group(2).strip()
                    if CONST_RE.match(value) or "param_3" in value:
                        variables[name] = value
        calls = []
        for match in CALL_RE.finditer(line):
            calls.append((match.start(), "message", match))
        for match in DIALOG_RE.finditer(line):
            calls.append((match.start(), "show", match))
        calls.sort(key=lambda item: item[0])

        if branch_stack:
            sids = [branch_stack[-1][1]]
        else:
            sids = active_sids
        for match_pos, kind, match in calls:
            args = [arg.strip() for arg in match.group(1).split(",")]
            try:
                values = [int(arg, 0) for arg in args]
            except ValueError:
                values = None
            if values is None:
                for sid in sids:
                    if kind == "message" and len(args) == 4:
                        base = evaluate(args[1], sid, variables)
                        offset = evaluate(args[2], sid, variables)
                        if base is None or offset is None:
                            continue
                        if not (2900 <= base < 4000 and 0 <= offset < 200):
                            continue
                        action = {
                            "action": "message",
                            "string_id": base + offset,
                        }
                    elif kind == "show" and len(args) == 2:
                        dialog = evaluate(args[1], sid, variables)
                        if dialog is None:
                            continue
                        node_index = node_index_by_id.get(dialog)
                        if node_index is None:
                            continue
                        action = {"action": "show", "node": node_index}
                    else:
                        continue
                    for sector in active_sectors:
                        results.append((sector, sid, action))
                continue
            if kind == "message":
                if len(values) != 4:
                    continue
                _, base, offset, _ = values
                if not (2900 <= base < 4000 and 0 <= offset < 200):
                    continue
                action = {"action": "message", "string_id": base + offset}
            else:
                if len(values) != 2:
                    continue
                node_index = node_index_by_id.get(values[1])
                if node_index is None:
                    continue
                action = {"action": "show", "node": node_index}
            for sector in active_sectors:
                for sid in sids:
                    results.append((sector, sid, action))

        depth += line.count("{") - line.count("}")
        while branch_stack and depth < branch_stack[-1][0]:
            branch_stack.pop()
    return results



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


def _static_messages(path):
    """Resolve static message slots reached through goto labels or
    param_3 conditionals."""
    if outdoor_rewards is None:
        return {}
    file_text = path.read_text(encoding="utf-8", errors="replace")
    cases = outdoor_rewards.parse_cases([path])
    result = {}
    for (sector, sid), body in cases.items():
        resolved = _resolve_goto_body(body, file_text)
        variables = {}
        for match in re.finditer(
            r"if\s*\(param_3 == (0x[0-9a-fA-F]+|\d+)\)\s*\{\s*"
            r"(\w+)\s*=\s*([^;]+);\s*\}\s*else\s*\{\s*"
            r"(\w+)\s*=\s*([^;]+);\s*\}",
            resolved,
            re.S,
        ):
            cond = int(match.group(1), 0)
            if match.group(2) == match.group(4):
                variables[match.group(2)] = (
                    match.group(3).strip()
                    if sid == cond
                    else match.group(5).strip()
                )
        for match in re.finditer(
            r"^\s*(\w+)\s*=\s*([^;]+);", resolved, re.M
        ):
            name, value = match.group(1), match.group(2).strip()
            if "(" not in value:
                variables[name] = value
        for match in re.finditer(
            r"(?:func_0x102054f6|FUN_1020_54f6)\s*\(([^)]*)\)",
            resolved,
        ):
            args = [arg.strip() for arg in match.group(1).split(",")]
            if len(args) != 4:
                continue
            base = evaluate(args[1], sid, variables)
            slot = evaluate(args[2], sid, variables)
            if base is None or slot is None:
                continue
            if 2900 <= base < 4000 and 0 <= slot < 200:
                result.setdefault((sector, sid), []).append(
                    {"action": "message", "string_id": base + slot}
                )
    return result

def apply_messages(path: Path, actions: dict[tuple[int, int], list[dict]]) -> None:
    data = json.loads(path.read_text(encoding="utf-8"))
    outdoor = data.setdefault("outdoor_events", {})
    for (sector, sid), event_actions in sorted(actions.items()):
        sector_key = str(sector)
        sid_key = str(sid)
        events = outdoor.setdefault(sector_key, {})
        existing = events.get(sid_key, [])
        seen = {json.dumps(action, sort_keys=True) for action in existing}
        merged = list(existing)
        for action in event_actions:
            key = json.dumps(action, sort_keys=True)
            if key not in seen:
                merged.append(action)
                seen.add(key)
        events[sid_key] = merged
    path.write_text(json.dumps(data, indent=2) + "\n", encoding="utf-8")


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--json", type=Path, default=Path("scripts/exile2/town_events.json")
    )
    parser.add_argument(
        "--game-dir", type=Path, default=Path("build/exile2-game")
    )
    parser.add_argument("--apply", action="store_true")
    args = parser.parse_args()

    exe_data = (args.game_dir / "EXILE2.EXE").read_bytes()
    resources = exile2_format.read_ne_resources(exe_data).get(0x8005, [])
    node_index_by_id = {
        resource_id & 0x7FFF: index
        for index, (_off, _len, resource_id) in enumerate(resources)
    }

    by_pair: dict[tuple[int, int], list[dict]] = {}
    for handler_path in OUTDOOR_HANDLER_FILES:
        if not handler_path.is_file():
            continue
        for sector, sid, action in extract(handler_path, node_index_by_id):
            by_pair.setdefault((sector, sid), []).append(action)
    for handler_path in OUTDOOR_HANDLER_FILES:
        if not handler_path.is_file():
            continue
        for pair, static_actions in _static_messages(handler_path).items():
            by_pair.setdefault(pair, [])
            for action in static_actions:
                if action not in by_pair[pair]:
                    by_pair[pair].append(action)
    for actions_list in by_pair.values():
        seen = set()
        unique = []
        for action in actions_list:
            key = json.dumps(action, sort_keys=True)
            if key not in seen:
                unique.append(action)
                seen.add(key)
        actions_list[:] = unique

    print(
        f"summary: sectors={len({s for s, _ in by_pair})} "
        f"events={len(by_pair)} actions={sum(len(v) for v in by_pair.values())} "
        f"apply={str(args.apply).lower()}"
    )
    if args.apply:
        apply_messages(args.json, by_pair)


if __name__ == "__main__":
    main()
