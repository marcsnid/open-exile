#!/usr/bin/env python3
"""Recover Exile II handler messages from the raw TownDump instruction log.

Some handler decompilations lost the literal arguments of FUN_1020_54f6.
The raw instruction dump has the complete PUSH sequence before each call, so
this pass recovers those message slots for specials that still have no
message action.
"""

import argparse
import json
import re
from pathlib import Path

DEFAULT_LOG = Path("/tmp/ghidra-exile2-conds2-dump.log")
HANDLER_RE = re.compile(r"HANDLER towns=\[([^\]]*)\]")
JMPTABLE_RE = re.compile(r"address=[0-9a-f]+:([0-9a-f]+) bytes=([0-9a-f]+)")
INS_RE = re.compile(
    r" ([0-9a-f]{4}):([0-9a-f]{4}) bytes=([0-9a-f]+) (.*)$"
)


def parse_blocks(path):
    blocks = []
    cur = None
    for line in path.read_text(encoding="utf-8", errors="replace").splitlines():
        if "HANDLER towns=" in line:
            match = HANDLER_RE.search(line)
            if not match:
                continue
            towns = [int(x) for x in match.group(1).split(",") if x.strip()]
            cur = {"towns": towns, "ins": [], "jmptable": None}
            blocks.append(cur)
            continue
        if cur is None:
            continue
        if "JMPTABLE" in line:
            match = JMPTABLE_RE.search(line)
            if match:
                cur["jmptable"] = (int(match.group(1), 16), match.group(2))
            continue
        if " INS " not in line:
            continue
        match = INS_RE.search(line)
        if match:
            cur["ins"].append((int(match.group(2), 16), match.group(4).strip()))
    return blocks


def switch_range(block):
    ins = block["ins"]
    base = bound = None
    for index, (_off, text) in enumerate(ins):
        if "JMP word ptr" not in text:
            continue
        for other in ins[max(0, index - 6): index]:
            line = other[1]
            match = re.match(r"SUB\s+BX,(0x[0-9a-f]+|\d+)", line)
            if match:
                base = int(match.group(1), 0)
            if re.match(r"DEC\s+BX\b", line):
                base = 1
            if re.match(r"INC\s+BX\b", line):
                base = -1
            match = re.match(r"CMP\s+BX,(0x[0-9a-f]+|\d+)", line)
            if match:
                bound = int(match.group(1), 0)
        break
    return base, bound


def reachable_messages(block, target):
    ins = sorted(block["ins"])
    offsets = [off for off, _ in ins]
    by_off = dict(ins)
    index_of = {off: i for i, off in enumerate(offsets)}
    seen = set()
    stack = [target]
    messages = []
    while stack:
        off = stack.pop()
        if off in seen or off not in by_off:
            continue
        seen.add(off)
        text = by_off[off]
        if "1020:54f6" in text:
            index = index_of[off]
            pushes = []
            cursor = index - 1
            while cursor >= 0:
                prev = ins[cursor][1]
                match = re.match(r"PUSH\s+(0x[0-9a-f]+|\d+)", prev)
                if match:
                    pushes.append(int(match.group(1), 0))
                    cursor -= 1
                    continue
                break
            if len(pushes) >= 3:
                base, slot = pushes[0], pushes[1]
                if 2000 <= base < 2100 and 0 <= slot < 100:
                    messages.append(((base - 2000) * 100 + 900 + slot, off))
        mnemonic = text.split(None, 1)[0]
        if mnemonic in (
            "JMP", "JE", "JZ", "JNE", "JNZ", "JG", "JGE", "JL", "JLE",
            "JA", "JAE", "JB", "JBE", "JC", "JNC", "JS", "JNS", "JO",
            "JNO", "JP", "JPE", "JNP", "JPO",
        ):
            match = re.search(r"0x[0-9a-fA-F]+:([0-9a-fA-F]+)", text)
            if match:
                stack.append(int(match.group(1), 16))
            if mnemonic != "JMP":
                cursor = index_of[off] + 1
                if cursor < len(offsets):
                    stack.append(offsets[cursor])
        elif mnemonic in ("RETF", "RET"):
            pass
        else:
            cursor = index_of[off] + 1
            if cursor < len(offsets):
                stack.append(offsets[cursor])
    ordered = sorted(set(messages), key=lambda item: item[1])
    return [message_id for message_id, _off in ordered]


def extract(path):
    records = []
    for block in parse_blocks(path):
        base, bound = switch_range(block)
        if base is None or bound is None or not block["jmptable"]:
            continue
        raw = bytes.fromhex(block["jmptable"][1])
        words = [
            int.from_bytes(raw[i:i + 2], "little")
            for i in range(0, len(raw) - 1, 2)
        ]
        if len(words) < bound + 1:
            continue
        for index in range(bound + 1):
            sid = base + index
            messages = reachable_messages(block, words[index])
            if not messages:
                continue
            for town in block["towns"]:
                for message_id in messages:
                    records.append((str(town), str(sid), message_id))
    return records


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--log", type=Path, default=DEFAULT_LOG)
    parser.add_argument(
        "--json", type=Path, default=Path("scripts/exile2/town_events.json")
    )
    parser.add_argument("--apply", action="store_true")
    args = parser.parse_args()
    records = extract(args.log)
    data = json.loads(args.json.read_text(encoding="utf-8"))
    events = data.setdefault("events", {})
    added = 0
    grouped = {}
    for town, sid, message_id in records:
        grouped.setdefault((town, sid), []).append(message_id)
    for (town, sid), message_ids in sorted(
        grouped.items(), key=lambda item: (int(item[0][0]), int(item[0][1]))
    ):
        actions = events.setdefault(town, {}).setdefault(sid, [])
        if any(action.get("action") == "message" for action in actions):
            continue
        unique = []
        for message_id in message_ids:
            if message_id not in unique:
                unique.append(message_id)
        for message_id in unique:
            actions.insert(0, {"action": "message", "string_id": message_id})
            added += 1
    if args.apply and added:
        args.json.write_text(json.dumps(data, indent=2) + "\n", encoding="utf-8")
    print(
        f"summary: records={len(records)} added={added} "
        f"applied={str(args.apply).lower()}"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
