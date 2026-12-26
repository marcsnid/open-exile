"""Generic map/path helpers shared by the Exile II and Exile III converters."""

import copy
from pathlib import Path
from xml.etree import ElementTree as ET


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
