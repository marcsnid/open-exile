#!/usr/bin/env python3
"""Extract town handler text-message actions from decompilation text files."""

import argparse
import json
import re
from pathlib import Path


CALL_RE = re.compile(r"\bFUN_1020_54f6\s*\(([^)]*)\)")
TOWN_RE = re.compile(r"(\d+)\.c\.txt$")
SWITCH_RE = re.compile(r"\bswitch\s*\(\s*param_2\s*\)")
IF_RE = re.compile(
    r"\b(?:else\s+)?if\s*\(\s*param_2\s*==\s*"
    r"(0[xX][0-9a-fA-F]+|\d+)\s*\)\s*\{"
)
CASE_RE = re.compile(r"\bcase\s+(0[xX][0-9a-fA-F]+|\d+)\s*:")
DEFAULT_RE = re.compile(r"\s*default\s*:")
ASSIGN_RE = re.compile(r"\b([A-Za-z_]\w*)\s*=\s*([^;,)]+);")
CONST_RE = re.compile(r"^(0x[0-9a-fA-F]+|\d+)$")


def evaluate(expr, sid, variables):
    expr = expr.strip()
    for _ in range(5):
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
        if not changed:
            break
    expr = expr.replace("/", "//")
    try:
        return int(eval(expr, {"__builtins__": {}}, {}))
    except Exception:
        return None



CASE_BLOCK_RE = re.compile(r"^  case\s+(0x[0-9a-fA-F]+|\d+)\s*:")
GOTO_RE = re.compile(r"goto\s+([A-Za-z_]\w*)\s*;")
SIMPLE_ASSIGN_RE = re.compile(r"^\s*([A-Za-z_]\w*)\s*=\s*([^;]+);")


def _case_blocks(path):
    lines = path.read_text(encoding="utf-8", errors="replace").splitlines()
    blocks = {}
    pending = []
    body = []
    in_switch = False
    for line in lines:
        if not in_switch:
            if "switch(param_2)" in line:
                in_switch = True
            continue
        match = CASE_BLOCK_RE.match(line)
        if match:
            if body:
                for sid in pending:
                    blocks[sid] = "\n".join(body)
                pending = []
                body = []
            pending.append(int(match.group(1), 0))
            continue
        if re.match(r"^  default\s*:", line):
            if body:
                for sid in pending:
                    blocks[sid] = "\n".join(body)
            pending = []
            body = []
            continue
        if line.startswith("  }"):
            if body:
                for sid in pending:
                    blocks[sid] = "\n".join(body)
            break
        if pending or body:
            body.append(line)
    if body:
        for sid in pending:
            blocks[sid] = "\n".join(body)
    return blocks, "\n".join(lines)


def extract_goto_messages(directory):
    """Resolve messages reached through a shared goto label."""
    records = []
    for path in sorted(directory.glob("exile2-handler-*.c.txt")):
        town_match = TOWN_RE.search(path.name)
        if town_match is None:
            continue
        town = town_match.group(1)
        blocks, function_text = _case_blocks(path)
        for sid, body in sorted(blocks.items()):
            if "FUN_1020_54f6" not in body and "goto " not in body:
                continue
            resolved = body
            goto = GOTO_RE.search(body)
            if goto:
                label = goto.group(1)
                found = re.search(rf"^{label}:\s*$", function_text, re.M)
                if found:
                    tail = function_text[found.end():]
                    stop = re.search(r"\bbreak\s*;", tail)
                    if stop:
                        tail = tail[: stop.start() + len("break;")]
                    resolved = body + "\n" + tail
            variables = {}
            for line in resolved.splitlines():
                assign = SIMPLE_ASSIGN_RE.match(line)
                if assign:
                    variables[assign.group(1)] = assign.group(2).strip()
            for call in CALL_RE.finditer(resolved):
                args = [arg.strip() for arg in call.group(1).split(",")]
                if len(args) != 4:
                    continue
                values = [evaluate(arg, sid, variables) for arg in args]
                if any(v is None for v in values):
                    continue
                _, base, slot, _ = values
                if not 2000 <= base < 2100 or not 0 <= slot < 100:
                    continue
                records.append((town, sid, (base - 2000) * 100 + 900 + slot))
                break
    return records


def extract(directory, messages=None):
    calls = 0
    skipped_dynamic = 0
    skipped_unattributed = 0

    for path in sorted(directory.glob("exile2-handler-*.c.txt")):
        town_match = TOWN_RE.search(path.name)
        if town_match is None:
            continue
        town = town_match.group(1)
        depth = 0
        switch_depth = None
        pending = []
        active = []
        branch_stack = []
        variables = {}
        with path.open(encoding="utf-8") as source:
            for line_number, line in enumerate(source, 1):
                if switch_depth is None and SWITCH_RE.search(line):
                    switch_depth = depth + 1
                    pending.clear()
                    active.clear()

                if switch_depth is not None:
                    labels = list(CASE_RE.finditer(line))
                    if labels:
                        if not pending:
                            active.clear()
                            variables.clear()
                        pending.extend(
                            int(label.group(1), 0) for label in labels
                        )
                        if line[labels[-1].end():].strip():
                            active = pending
                            pending = []
                    elif line.strip():
                        if DEFAULT_RE.match(line):
                            active.clear()
                            pending.clear()
                        elif pending:
                            active = pending
                            pending = []

                branch_match = IF_RE.search(line)
                if branch_match:
                    prefix = line[:branch_match.start()]
                    branch_depth = (
                        depth + prefix.count("{") - prefix.count("}") + 1
                    )
                    while (
                        branch_stack
                        and branch_stack[-1][0] > branch_depth - 1
                    ):
                        branch_stack.pop()
                    branch_stack.append(
                        (branch_depth, int(branch_match.group(1), 0))
                    )

                attribution = (
                    [branch_stack[-1][1]] if branch_stack else active
                )
                assign_text = line.split("=", 1)[1] if "=" in line else ""
                if "=" in line and "(" not in assign_text and "==" not in line:
                    for assign in ASSIGN_RE.finditer(line):
                        name, value = assign.group(1), assign.group(2).strip()
                        if CONST_RE.match(value) or "param_" in value:
                            variables[name] = value
                for match in CALL_RE.finditer(line):
                    args = [arg.strip() for arg in match.group(1).split(",")]
                    if len(args) != 4:
                        skipped_dynamic += 1
                        continue
                    try:
                        values = [int(arg, 0) for arg in args]
                        base, slot = values[1], values[2]
                    except ValueError:
                        evaluated = None
                        for sid in attribution or [None]:
                            if sid is None:
                                continue
                            base = evaluate(args[1], sid, variables)
                            slot = evaluate(args[2], sid, variables)
                            if base is not None and slot is not None:
                                evaluated = (sid, base, slot)
                                break
                        if evaluated is None:
                            skipped_dynamic += 1
                            continue
                        sid_eval, base, slot = evaluated
                        if not 2000 <= base < 2100 or not 0 <= slot < 100:
                            continue
                        string_id = (base - 2000) * 100 + 900 + slot
                        calls += 1
                        print(
                            f"{town} {line_number} sid={sid_eval} "
                            f"string_id={string_id}"
                        )
                        if messages is not None:
                            messages.append((town, sid_eval, string_id))
                        continue
                    base, slot = values[1], values[2]
                    if not 2000 <= base < 2100 or not 0 <= slot < 100:
                        continue
                    string_id = (base - 2000) * 100 + 900 + slot
                    for sid in attribution or [None]:
                        calls += 1
                        sid_text = "?" if sid is None else str(sid)
                        if sid is None:
                            skipped_unattributed += 1
                        print(
                            f"{town} {line_number} sid={sid_text} "
                            f"string_id={string_id}"
                        )
                        if messages is not None and sid is not None:
                            messages.append((town, sid, string_id))

                depth += line.count("{") - line.count("}")
                while branch_stack and depth < branch_stack[-1][0]:
                    branch_stack.pop()
                if switch_depth is not None and depth < switch_depth:
                    switch_depth = None
                    pending.clear()
                    active.clear()

    return calls, skipped_dynamic, skipped_unattributed


def apply_messages(path, messages):
    data = json.loads(path.read_text(encoding="utf-8"))
    events = data["events"]
    original_town_keys = list(events)
    original_sid_keys = {
        town: list(town_events) for town, town_events in events.items()
    }

    grouped = {}
    for town, sid, string_id in messages:
        if sid is None or sid == "?":
            continue
        grouped.setdefault((town, sid), []).append(string_id)

    towns_updated = set()
    events_updated = 0
    new_events = 0
    message_actions_written = 0
    for (town, sid), string_ids in grouped.items():
        town_key = str(town)
        sid_key = str(sid)
        if town_key not in events:
            events[town_key] = {}
        town_events = events[town_key]
        if sid_key in town_events:
            events_updated += 1
        else:
            town_events[sid_key] = []
            new_events += 1
        actions = [
            action for action in town_events[sid_key]
            if action.get("action") != "message"
        ]
        message_actions = [
            {"action": "message", "string_id": string_id}
            for string_id in string_ids
        ]
        town_events[sid_key] = message_actions + actions
        towns_updated.add(town_key)
        message_actions_written += len(message_actions)

    new_town_keys = sorted(
        (key for key in events if key not in original_town_keys), key=int
    )
    ordered_events = {}
    for town in original_town_keys + new_town_keys:
        town_events = events[town]
        old_sids = original_sid_keys.get(town, [])
        new_sids = sorted(
            (sid for sid in town_events if sid not in old_sids), key=int
        )
        ordered_events[town] = {
            sid: town_events[sid] for sid in old_sids + new_sids
        }
    data["events"] = ordered_events
    path.write_text(json.dumps(data, indent=2) + "\n", encoding="utf-8")
    return len(towns_updated), events_updated, new_events, message_actions_written


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--decomp-dir", type=Path, default=Path("/tmp"))
    parser.add_argument(
        "--json", type=Path, default=Path("scripts/exile2/town_events.json")
    )
    parser.add_argument("--apply", action="store_true")
    args = parser.parse_args()
    messages = []
    calls, skipped_dynamic, skipped_unattributed = extract(
        args.decomp_dir, messages
    )
    existing = {(town, sid) for town, sid, _ in messages}
    for town, sid, string_id in extract_goto_messages(args.decomp_dir):
        if (town, sid) not in existing:
            messages.append((town, sid, string_id))
            existing.add((town, sid))
    if not args.apply:
        print(
            f"summary: calls={calls} skipped_dynamic={skipped_dynamic} "
            f"skipped_unattributed={skipped_unattributed}"
        )
        return
    towns_updated, events_updated, new_events, messages_written = apply_messages(
        args.json, messages
    )
    print(
        f"summary: towns_updated={towns_updated} events_updated={events_updated} "
        f"new_events={new_events} message_actions_written={messages_written} "
        f"skipped_dynamic={skipped_dynamic} "
        f"skipped_unattributed={skipped_unattributed}"
    )


if __name__ == "__main__":
    main()
