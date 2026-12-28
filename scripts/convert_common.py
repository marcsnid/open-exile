"""Generic helpers shared by the Exile I, II, and III converters.

Special-node conditions and writes are plain dictionaries so they can be
loaded directly from extracted JSON tables. Conditions use one of these forms:

    {"sdf_eq": {"row": R, "col": C, "value": N, "not": bool}}
    {"sdf_cmp": {"row": R, "col": C, "op": "<", "value": N}}
    {"dialog_result": {"op": "==", "value": N}}
    {"event_word": {"index": N, "op": "==", "value": N}}
    {"time": N}
    {"and": [conds]}
    {"or": [conds]}

The sdf_cmp op may also be ">", "<=", ">=", or "==". Writes use one of:

    {"set_sdf": {"row": R, "col": C, "value": N}}
    {"inc_sdf": {"row": R, "col": C, "delta": N}}
    {"gold": N}
    {"food": N}

Gold and food amounts are signed deltas. Condition nodes are allocated by a
zero-argument callable; an integer first id is also accepted for convenience.
"""

import copy
from collections.abc import Callable
from pathlib import Path
from xml.etree import ElementTree as ET


def serialize_special_node(
    opcode: str,
    node_id: int,
    ex1: tuple[int, int, int] = (-1, -1, -1),
    ex2: tuple[int, int, int] = (-1, -1, -1),
    msg: tuple[int, int, int] = (-1, -1, -1),
    jump: int = -1,
    sdf: tuple[int, int] = (-1, -1),
) -> str:
    """Serialise one node in the format used by the scenario converters."""
    return (
        f"@{opcode} = {node_id}\n"
        f"\tsdf {sdf[0]}, {sdf[1]}\n"
        f"\tmsg {msg[0]}, {msg[1]}, {msg[2]}\n"
        "\tpic 0, 4\n"
        f"\tex1 {ex1[0]}, {ex1[1]}, {ex1[2]}\n"
        f"\tex2 {ex2[0]}, {ex2[1]}, {ex2[2]}\n"
        f"\tgoto {jump}\n"
    )


def _condition_id_allocator(
    alloc_id: Callable[[], int] | int,
) -> Callable[[], int]:
    if callable(alloc_id):
        return alloc_id
    next_id = alloc_id

    def allocate() -> int:
        nonlocal next_id
        node_id = next_id
        next_id += 1
        return node_id

    return allocate


def _lower_condition(
    cond: dict,
    true_id: int,
    false_id: int,
    alloc_id: Callable[[], int],
    node_id: int,
) -> list[str]:
    if len(cond) != 1:
        raise ValueError("a condition must contain exactly one operation")

    if "and" in cond or "or" in cond:
        key = "and" if "and" in cond else "or"
        parts = cond[key]
        if not parts:
            raise ValueError(f"{key} condition must not be empty")
        if len(parts) == 1:
            return _lower_condition(
                parts[0], true_id, false_id, alloc_id, node_id
            )

        # AND tries the remaining conditions only after a true first branch;
        # OR tries them only after a false first branch.
        rest_id = alloc_id()
        rest_nodes = _lower_condition(
            {key: parts[1:]}, true_id, false_id, alloc_id, rest_id
        )
        if key == "and":
            first_true, first_false = rest_id, false_id
        else:
            first_true, first_false = true_id, rest_id
        first_nodes = _lower_condition(
            parts[0], first_true, first_false, alloc_id, node_id
        )
        return first_nodes + rest_nodes

    if "sdf_eq" in cond:
        fields = cond["sdf_eq"]
        if fields.get("not", False):
            true_id, false_id = false_id, true_id
        return [
            serialize_special_node(
                "if-sdf-eq",
                node_id,
                ex1=(fields["value"], true_id, -1),
                jump=false_id,
                sdf=(fields["row"], fields["col"]),
            )
        ]

    if "sdf_cmp" in cond:
        # IF_SDF_COMPARE compares two SDF cells, not a cell and a number.
        fields = cond["sdf_cmp"]
        op = fields["op"]
        value = fields["value"]
        sdf = (fields["row"], fields["col"])
        if op == "==":
            return [
                serialize_special_node(
                    "if-sdf-eq",
                    node_id,
                    ex1=(value, true_id, -1),
                    jump=false_id,
                    sdf=sdf,
                )
            ]
        if op not in ("<", ">", "<=", ">="):
            raise ValueError(f"unsupported SDF comparison: {op}")

        # IF_SDF uses ex1 for >= and ex2 for <.  Both branches are explicit,
        # so the goto field remains the engine's default of -1.
        threshold = value + 1 if op in (">", "<=") else value
        if op in (">", ">="):
            ex1 = (threshold, true_id, -1)
            ex2 = (threshold, false_id, -1)
        else:
            ex1 = (threshold, false_id, -1)
            ex2 = (threshold, true_id, -1)
        return [
            serialize_special_node(
                "if-sdf", node_id, ex1=ex1, ex2=ex2, sdf=sdf
            )
        ]

    if "dialog_result" in cond:
        fields = cond["dialog_result"]
        op = fields["op"]
        value = fields["value"]
        if op == "!=":
            true_id, false_id = false_id, true_id
            op = "=="
        if op == "==":
            # Equality needs separate lower and upper bound nodes.
            equal_id = alloc_id()
            return [
                serialize_special_node(
                    "if-dialog-result",
                    node_id,
                    ex1=(value, equal_id, -1),
                    jump=false_id,
                ),
                serialize_special_node(
                    "if-dialog-result",
                    equal_id,
                    ex2=(value + 1, true_id, -1),
                    jump=false_id,
                ),
            ]
        if op in (">", ">="):
            threshold = value + 1 if op == ">" else value
            return [
                serialize_special_node(
                    "if-dialog-result",
                    node_id,
                    ex1=(threshold, true_id, -1),
                    ex2=(0, false_id, -1),
                    jump=false_id,
                )
            ]
        if op in ("<", "<="):
            threshold = value + 1 if op == "<=" else value
            return [
                serialize_special_node(
                    "if-dialog-result",
                    node_id,
                    ex2=(threshold, true_id, -1),
                    jump=false_id,
                )
            ]
        raise ValueError(f"unsupported dialog result comparison: {op}")

    if "event_word" in cond:
        fields = cond["event_word"]
        op = fields["op"]
        if op in ("==", "!="):
            return _lower_condition(
                {
                    "sdf_eq": {
                        "row": 342,
                        "col": fields["index"],
                        "value": fields["value"],
                        "not": op == "!=",
                    }
                },
                true_id,
                false_id,
                alloc_id,
                node_id,
            )
        return _lower_condition(
            {
                "sdf_cmp": {
                    "row": 342,
                    "col": fields["index"],
                    "op": op,
                    "value": fields["value"],
                }
            },
            true_id,
            false_id,
            alloc_id,
            node_id,
        )

    if "time" in cond:
        return [
            serialize_special_node(
                "if-time",
                node_id,
                ex1=(cond["time"], true_id, -1),
                jump=false_id,
            )
        ]

    raise ValueError(f"unsupported condition: {next(iter(cond))}")


def lower_condition(
    cond: dict,
    true_id: int,
    false_id: int,
    alloc_id: Callable[[], int] | int,
) -> list[str]:
    """Lower a condition to conditional nodes branching to true_id/false_id.

    Event word index N maps to SDF row 342, column N. Equality and
    inequality use the sdf_eq lowering; relational operators use sdf_cmp.

    alloc_id is normally a zero-argument callable returning a fresh node id.
    An integer is treated as the first id in a consecutive sequence.
    """
    allocate = _condition_id_allocator(alloc_id)
    return _lower_condition(cond, true_id, false_id, allocate, allocate())


def emit_writes(writes: list[dict], start_id: int) -> list[str]:
    """Emit writes as a consecutive chain, stopping after the last write."""
    nodes = []
    for offset, write in enumerate(writes):
        if len(write) != 1:
            raise ValueError("a write must contain exactly one operation")
        key, fields = next(iter(write.items()))
        node_id = start_id + offset
        jump = start_id + offset + 1 if offset + 1 < len(writes) else -1

        if key == "set_sdf":
            nodes.append(
                serialize_special_node(
                    "set-sdf",
                    node_id,
                    ex1=(fields["value"], -1, -1),
                    jump=jump,
                    sdf=(fields["row"], fields["col"]),
                )
            )
        elif key == "inc_sdf":
            delta = fields["delta"]
            # ex1b selects subtraction; ex1a is the magnitude.
            nodes.append(
                serialize_special_node(
                    "inc-sdf",
                    node_id,
                    ex1=(abs(delta), int(delta < 0), -1),
                    jump=jump,
                    sdf=(fields["row"], fields["col"]),
                )
            )
        elif key in ("gold", "food"):
            amount = fields
            # As with inc-sdf, negative deltas use the take mode.
            nodes.append(
                serialize_special_node(
                    key,
                    node_id,
                    ex1=(abs(amount), int(amount < 0), -1),
                    jump=jump,
                )
            )
        else:
            raise ValueError(f"unsupported write: {key}")
    return nodes


def apply_road_states(
    terrain, dim, underlay_map: dict[int, int]
) -> set[tuple[int, int]]:
    cells: set[tuple[int, int]] = set()
    for x in range(dim):
        for y in range(dim):
            underlay = underlay_map.get(terrain[x][y])
            if underlay is None:
                continue
            terrain[x][y] = underlay
            cells.add((x, y))
    return cells


def make_start_locs_walkable(
    terrain, start_locs, dim, walkable: set[int]
) -> None:
    for i, (sx, sy) in enumerate(start_locs):
        if not (0 <= sx < dim and 0 <= sy < dim):
            continue
        if terrain[sx][sy] in walkable:
            continue
        candidates = [
            (abs(x - sx) + abs(y - sy), x, y)
            for x in range(dim)
            for y in range(dim)
            if terrain[x][y] in walkable
        ]
        if candidates:
            _, x, y = min(candidates)
            start_locs[i] = (x, y)


def format_map_grid(
    terrain, dim, features: dict[tuple[int, int], list[str]]
) -> str:
    lines = []
    for y in range(dim):
        cells = []
        for x in range(dim):
            value = str(terrain[x][y]) + "".join(features.get((x, y), []))
            cells.append(value)
        lines.append(",".join(cells))
    return "\n".join(lines) + "\n"


def normalize_name(name: str) -> str:
    out = []
    for ch in name.lower():
        if ch.isalnum():
            out.append(ch)
        else:
            out.append(" ")
    return " ".join("".join(out).split())


ITEM_MATERIAL_PREFIXES = ("stone ", "bronze ", "iron ", "steel ", "magic ")


def _item_match_key(name: str) -> str:
    key = normalize_name(name)
    for prefix in ITEM_MATERIAL_PREFIXES:
        if key.startswith(prefix):
            key = key[len(prefix):]
            break
    return key


def build_item_xml(
    template_path: Path,
    out_path: Path,
    exile_names: list[str],
) -> None:
    """Write a scenario items.xml using Exile item names and ids.

    The template's item blocks supply the stats.  We match by name, stripping
    the material prefix (Stone/Bronze/Iron/Steel/Magic) so "Stone Short Sword"
    uses BoE's "Short Sword" block.  Unmatched items fall back to the first
    template item rather than being dropped, because the node scripts and
    preset items reference the Exile ids directly.
    """
    tree = ET.parse(template_path)
    root = tree.getroot()
    by_name: dict[str, ET.Element] = {}
    for elem in root.findall("item"):
        name = (elem.findtext("name") or "").strip()
        by_name.setdefault(normalize_name(name), elem)
    fallback = next(iter(by_name.values()), None)
    if fallback is None:
        raise ValueError(f"{template_path}: no item blocks")

    new_root = ET.Element(root.tag, root.attrib)
    for item_id, name in enumerate(exile_names):
        key = _item_match_key(name)
        source = by_name.get(key)
        if source is None:
            # Try the longest BoE name that is a suffix of the Exile name.
            candidates = [
                (len(boe_name), elem)
                for boe_name, elem in by_name.items()
                if boe_name and key.endswith(boe_name)
            ]
            if candidates:
                source = max(candidates, key=lambda pair: pair[0])[1]
        if source is None:
            source = fallback
        block = copy.deepcopy(source)
        block.set("id", str(item_id))
        name_elem = block.find("name")
        if name_elem is None:
            name_elem = ET.SubElement(block, "name")
        name_elem.text = name or f"Item {item_id}"
        full_elem = block.find("full-name")
        if full_elem is None:
            full_elem = ET.SubElement(block, "full-name")
        full_elem.text = name or f"Item {item_id}"
        new_root.append(block)

    ET.indent(new_root, space="    ")
    out_path.write_bytes(
        b'<?xml version="1.0" encoding="UTF-8" standalone="no" ?>\n'
        + ET.tostring(new_root, encoding="utf-8")
        + b"\n"
    )


# Exile-only names that need a close BoE equivalent.  The rest of the 183
# Exile monsters match BoE's template by exact name.
MONSTER_NAME_ALIASES = {
    "ogre": "ogre mage",
    "cave rat": "giant rat",
    "vahnatai blademaster": "vahnatai master",
    "rentar ihrno": "vahnatai lord",
    "athron": "dragon",
    "sulfras": "dragon",
    "khoth": "dragon",
    "erika": "witch",
    "chevyn": "townsperson",
    "solberg": "townsperson",
    "prazak": "townsperson",
    "gunston": "townsperson",
    "carol": "townsperson",
    "jordan": "townsperson",
    "elhioc": "townsperson",
    "siobahn": "townsperson",
    "eurydice": "townsperson",
}


def build_monster_map(
    exile_names: list[str], boe_names: list[tuple[int, str]]
) -> tuple[list[int], list[str]]:
    """Map Exile monster ids onto BoE monster ids by name.

    Exile's ids and BoE's ids are completely different after the first few
    entries, so raw ids are never safe.  The names, however, are almost
    identical.  Anything without a name match falls back to a Townsperson and
    is reported, rather than silently spawning an unrelated monster.
    """
    by_name: dict[str, list[int]] = {}
    for tid, name in boe_names:
        by_name.setdefault(normalize_name(name), []).append(tid)

    mapping: list[int] = []
    missing: list[str] = []
    fallback = by_name.get(normalize_name("Townsperson"), [1])[0]
    for name in exile_names:
        key = normalize_name(name)
        candidates = by_name.get(key)
        if not candidates:
            alias = MONSTER_NAME_ALIASES.get(key)
            if alias is not None:
                candidates = by_name.get(normalize_name(alias))
        if candidates:
            mapping.append(candidates[0])
        else:
            mapping.append(fallback)
            missing.append(name)
    return mapping, missing
