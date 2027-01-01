"""Generic helpers shared by the Exile I, II, and III converters.

Special-node conditions and writes are plain dictionaries so they can be
loaded directly from extracted JSON tables. Conditions use one of these forms:

    {"sdf_eq": {"row": R, "col": C, "value": N, "not": bool}}
    {"sdf_cmp": {"row": R, "col": C, "op": "<", "value": N}}
    {"sdf_compare": {"a": {"row": R, "col": C}, "b": {"row": R, "col": C}, "op": "<"}}
    {"dialog_result": {"op": "==", "value": N}}
    {"random": {"percent": N}}
    {"item_give_result": {"op": "=="|"!=", "value": 0|1}}
    {"event_word": {"index": N, "op": "==", "value": N}}
    {"event_word_sum": {"indices": [N, ...], "op": "<", "value": N}}
    {"pc_select": {"op": "<"|"!=", "value": 6}}
    {"pc_stat": {"pc": "selected", "stat": "item_lore", "op": "<", "value": N}}
    {"flag": {"bank": "town"|"global", "index": N, "want": 0|1}}
    {"skill": {"stat": "mage_lore", "op": ">=", "value": N}}
    {"food": {"op": ">", "value": N}}
    {"gold": {"op": "<"|">"|"<="|">="|"=="|"!=", "value": N}}
    {"ter_equals": {"x": X, "y": Y, "ter": N, "not"?: true}}
    {"have_item": {"class": N, "op": "==", "value": 1}}
    {"text_response": {"op": "!=", "value": "text"}}
    {"time": N}
    {"time": N, "negate": bool}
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
import html
from collections.abc import Callable
from pathlib import Path
from xml.etree import ElementTree as ET


def xml_safe(text: str) -> str:
    """Drop characters that XML 1.0 cannot represent."""
    return "".join(
        ch
        for ch in text
        if ch in "\t\n\r"
        or "\x20" <= ch <= "\ud7ff"
        or "\ue000" <= ch <= "\ufffd"
        or "\U00010000" <= ch <= "\U0010ffff"
    )


# Converter state mappings use rows 340..344. Row 339 is scratch space for
# aggregate event-word conditions.
EVENT_WORD_SUM_SCRATCH = (339, 0)


SKILL_IDS = {
    "strength": 0,
    "dexterity": 1,
    "intelligence": 2,
    "edged_weapons": 3,
    "bashing_weapons": 4,
    "pole_weapons": 5,
    "thrown_missiles": 6,
    "archery": 7,
    "defense": 8,
    "mage_spells": 9,
    "priest_spells": 10,
    "mage_lore": 11,
    "alchemy": 12,
    "item_lore": 13,
    "disarm_traps": 14,
    "lockpicking": 15,
    "assassination": 16,
    "poison": 17,
    "luck": 18,
    "max_hp": 19,
    "max_sp": 20,
    "cur_hp": 100,
    "cur_sp": 101,
    "cur_xp": 102,
    "cur_skill": 103,
    "cur_level": 104,
}


def serialize_special_node(
    opcode: str,
    node_id: int,
    ex1: tuple[int, int, int] = (-1, -1, -1),
    ex2: tuple[int, int, int] = (-1, -1, -1),
    msg: tuple[int, int, int] = (-1, -1, -1),
    jump: int = -1,
    sdf: tuple[int, int] = (-1, -1),
    pic: tuple[int, int] = (0, 4),
) -> str:
    """Serialise one node in the format used by the scenario converters."""
    return (
        f"@{opcode} = {node_id}\n"
        f"\tsdf {sdf[0]}, {sdf[1]}\n"
        f"\tmsg {msg[0]}, {msg[1]}, {msg[2]}\n"
        f"\tpic {pic[0]}, {pic[1]}\n"
        f"\tex1 {ex1[0]}, {ex1[1]}, {ex1[2]}\n"
        f"\tex2 {ex2[0]}, {ex2[1]}, {ex2[2]}\n"
        f"\tgoto {jump}\n"
    )


def intern_scenario_string(strings: list[str], text: str) -> int:
    """Return the id for text, appending it to a scenario string table."""
    try:
        return strings.index(text)
    except ValueError:
        strings.append(text)
        return len(strings) - 1


def write_scenario_strings(path: Path, strings: list[str]) -> None:
    """Insert scenario-level strings into an existing scenario XML file."""
    if not strings:
        return
    text = path.read_text(encoding="utf-8")
    insert_at = text.rfind("</game>")
    if insert_at < 0:
        raise ValueError(f"{path}: scenario XML has no <game> element")
    close_line_start = text.rfind("\n", 0, insert_at) + 1
    previous_line_end = close_line_start - 1
    previous_line_start = text.rfind("\n", 0, previous_line_end) + 1
    previous_line = text[previous_line_start:previous_line_end]
    child_indent = previous_line[
        : len(previous_line) - len(previous_line.lstrip(" \t"))
    ]
    entries = "".join(
        f'{child_indent}<string id="{i}">{html.escape(xml_safe(value), quote=False)}</string>\n'
        for i, value in enumerate(strings)
    )
    path.write_text(
        text[:close_line_start] + entries + text[close_line_start:],
        encoding="utf-8",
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


def _lower_at_least_condition(
    opcode: str,
    node_id: int,
    value: int,
    op: str,
    true_id: int,
    false_id: int,
    alloc_id: Callable[[], int],
    ex2: tuple[int, int, int],
) -> list[str]:
    """Lower a comparison using an opcode whose native test is >=."""
    if op == "=":
        op = "=="
    if op == "!=":
        true_id, false_id = false_id, true_id
        op = "=="
    if op == "==":
        equal_id = alloc_id()
        return [
            serialize_special_node(
                opcode,
                node_id,
                ex1=(value, equal_id, -1),
                ex2=ex2,
                jump=false_id,
            ),
            serialize_special_node(
                opcode,
                equal_id,
                ex1=(value + 1, false_id, -1),
                ex2=ex2,
                jump=true_id,
            ),
        ]
    if op in (">", ">="):
        threshold = value + 1 if op == ">" else value
        return [
            serialize_special_node(
                opcode,
                node_id,
                ex1=(threshold, true_id, -1),
                ex2=ex2,
                jump=false_id,
            )
        ]
    if op in ("<", "<="):
        threshold = value if op == "<" else value + 1
        return [
            serialize_special_node(
                opcode,
                node_id,
                ex1=(threshold, false_id, -1),
                ex2=ex2,
                jump=true_id,
            )
        ]
    raise ValueError(f"unsupported {opcode} comparison: {op}")


def _lower_condition(
    cond: dict,
    true_id: int,
    false_id: int,
    alloc_id: Callable[[], int],
    node_id: int,
    strings: list[str] | None = None,
    town: int | None = None,
) -> list[str]:
    # A top-level time is the first alternative of an OR condition.
    if set(cond) == {"time", "or"}:
        cond = {"or": [{"time": cond["time"]}, *cond["or"]]}
    if len(cond) != 1 and set(cond) != {"time", "negate"}:
        raise ValueError("a condition must contain exactly one operation")

    if "and" in cond or "or" in cond:
        key = "and" if "and" in cond else "or"
        parts = cond[key]
        if not parts:
            raise ValueError(f"{key} condition must not be empty")
        if len(parts) == 1:
            return _lower_condition(
                parts[0], true_id, false_id, alloc_id, node_id, strings, town=town
            )

        # AND tries the remaining conditions only after a true first branch;
        # OR tries them only after a false first branch.
        rest_id = alloc_id()
        rest_nodes = _lower_condition(
            {key: parts[1:]}, true_id, false_id, alloc_id, rest_id, strings,
            town=town,
        )
        if key == "and":
            first_true, first_false = rest_id, false_id
        else:
            first_true, first_false = true_id, rest_id
        first_nodes = _lower_condition(
            parts[0], first_true, first_false, alloc_id, node_id, strings,
            town=town,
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

    if "sdf_compare" in cond:
        fields = cond["sdf_compare"]
        if fields["op"] != "<":
            raise ValueError(f"unsupported SDF cell comparison: {fields['op']}")
        a = (fields["a"]["row"], fields["a"]["col"])
        b = (fields["b"]["row"], fields["b"]["col"])
        # IF_SDF_COMPARE tests ex1 < sd.  Put a in ex1 and b in sd so
        # the native test is a < b.  jumpto is the false branch.
        return [
            serialize_special_node(
                "if-sdf-compare",
                node_id,
                ex1=(a[0], a[1], -1),
                ex2=(-1, true_id, -1),
                jump=false_id,
                sdf=b,
            )
        ]

    if "sdf_cmp" in cond:
        # sdf_cmp compares one SDF cell with a constant.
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

    if "random" in cond:
        fields = cond["random"]
        return [
            serialize_special_node(
                "if-rand",
                node_id,
                ex1=(fields["percent"], true_id, -1),
                jump=false_id,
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

    if "item_give_result" in cond:
        fields = cond["item_give_result"]
        op = fields["op"]
        value = fields["value"]
        if op not in ("==", "!=") or value not in (0, 1):
            raise ValueError(f"unsupported item give result comparison: {op} {value}")
        # The native test is boolean, so value 0 or != reverses its direction.
        native_match = value == 1
        if op == "!=":
            native_match = not native_match
        match_target = true_id if native_match else false_id
        no_match_target = false_id if native_match else true_id
        return [
            serialize_special_node(
                "if-free-slot",
                node_id,
                ex1=(0, match_target, -1),
                jump=no_match_target,
            )
        ]

    if "pc_select" in cond:
        fields = cond["pc_select"]
        if fields.get("value") != 6 or fields.get("op") not in ("<", "!="):
            raise ValueError("pc_select only supports a valid-PC test against cancel value 6")
        # SELECT_TARGET follows goto on a successful pick and ex1b on cancel.
        return [
            serialize_special_node(
                "select-pc",
                node_id,
                ex1=(0, false_id, -1),
                jump=true_id,
            )
        ]

    if "pc_stat" in cond:
        fields = cond["pc_stat"]
        if fields.get("pc") != "selected":
            raise ValueError("pc_stat only supports the PC picked by select-pc")
        stat = fields["stat"]
        if stat not in SKILL_IDS:
            raise ValueError(f"unsupported selected-PC stat: {stat}")
        return _lower_at_least_condition(
            "if-statistic",
            node_id,
            fields["value"],
            fields["op"],
            true_id,
            false_id,
            alloc_id,
            (SKILL_IDS[stat], -1, -1),
        )

    if "event_word_sum" in cond:
        fields = cond["event_word_sum"]
        indices = fields["indices"]
        if not indices or any(not 0 <= index < 50 for index in indices):
            raise ValueError("event_word_sum indices must be in the range 0..49")
        nodes = []
        current_id = node_id
        for offset, index in enumerate(indices):
            next_id = alloc_id()
            if offset == 0:
                nodes.append(
                    serialize_special_node(
                        "copy-sdf",
                        current_id,
                        ex1=(342, index, -1),
                        jump=next_id,
                        sdf=EVENT_WORD_SUM_SCRATCH,
                    )
                )
            else:
                nodes.append(
                    serialize_special_node(
                        "sdf-add",
                        current_id,
                        ex1=(*EVENT_WORD_SUM_SCRATCH, -1),
                        ex2=(342, index, -1),
                        jump=next_id,
                        sdf=EVENT_WORD_SUM_SCRATCH,
                    )
                )
            current_id = next_id
        return nodes + _lower_condition(
            {
                "sdf_cmp": {
                    "row": EVENT_WORD_SUM_SCRATCH[0],
                    "col": EVENT_WORD_SUM_SCRATCH[1],
                    "op": fields["op"],
                    "value": fields["value"],
                }
            },
            true_id,
            false_id,
            alloc_id,
            current_id,
            strings,
            town=town,
        )

    if "skill" in cond:
        fields = cond["skill"]
        stat = fields["stat"]
        if stat not in SKILL_IDS:
            raise ValueError(f"unsupported skill stat: {stat}")
        return _lower_at_least_condition(
            "if-statistic",
            node_id,
            fields["value"],
            fields["op"],
            true_id,
            false_id,
            alloc_id,
            (SKILL_IDS[stat], 0, -1),
        )

    if "food" in cond:
        fields = cond["food"]
        return _lower_at_least_condition(
            "if-food",
            node_id,
            fields["value"],
            fields["op"],
            true_id,
            false_id,
            alloc_id,
            (0, -1, -1),
        )

    if "gold" in cond:
        fields = cond["gold"]
        return _lower_at_least_condition(
            "if-gold",
            node_id,
            fields["value"],
            fields["op"],
            true_id,
            false_id,
            alloc_id,
            (0, -1, -1),
        )

    if "have_item" in cond:
        fields = cond["have_item"]
        op = fields["op"]
        value = fields["value"]
        if op == "=":
            op = "=="
        if op not in ("==", "!=") or value not in (0, 1):
            raise ValueError(f"unsupported item class comparison: {op} {value}")
        # The native test is boolean, so value 0 reverses its direction.
        native_match = value == 1
        if op == "!=":
            native_match = not native_match
        match_target = true_id if native_match else false_id
        no_match_target = false_id if native_match else true_id
        return [
            serialize_special_node(
                "if-item-class",
                node_id,
                ex1=(fields["class"], match_target, -1),
                ex2=(0, -1, -1),
                jump=no_match_target,
            )
        ]

    if "text_response" in cond:
        fields = cond["text_response"]
        op = fields["op"]
        value = fields["value"]
        if op == "=":
            op = "=="
        if op not in ("==", "!="):
            raise ValueError(f"unsupported text response comparison: {op}")
        if strings is None:
            raise ValueError(
                "text_response conditions require a scenario string table"
            )
        if op == "!=":
            true_id, false_id = false_id, true_id
        prompt_id = intern_scenario_string(strings, "")
        answer_id = intern_scenario_string(strings, value)
        # A one-character comparison is needed for an empty answer: a zero
        # length comparison would match every response, including empty ones.
        compare_length = max(1, len(value))
        return [
            serialize_special_node(
                "if-response",
                node_id,
                ex1=(answer_id, true_id, -1),
                msg=(prompt_id, -1, -1),
                jump=false_id,
                pic=(compare_length, 4),
            )
        ]

    if "flag" in cond:
        fields = cond["flag"]
        bank = fields["bank"]
        index = fields["index"]
        want = fields["want"]
        if want not in (0, 1):
            raise ValueError(f"unsupported flag want value: {want}")
        if bank == "town":
            if town is None or not 0 <= town <= 129:
                raise ValueError("town flag conditions require a town id from 0 to 129")
            if not 0 <= index <= 47:
                raise ValueError(f"town flag index out of range: {index}")
            slot = town * 48 + index
            row = 200 + slot // 50
            col = slot % 50
        elif bank == "global":
            # The extracted table has no global flag entries; reserve row 341.
            # Row 342 holds event words and row 343 holds raw state.
            if not 0 <= index < 50:
                raise ValueError(f"global flag index out of range: {index}")
            row = 341
            col = index
        else:
            raise ValueError(f"unsupported flag bank: {bank}")
        return _lower_condition(
            {
                "sdf_eq": {
                    "row": row,
                    "col": col,
                    "value": 1,
                    "not": want == 0,
                }
            },
            true_id,
            false_id,
            alloc_id,
            node_id,
            strings,
            town=town,
        )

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
                strings,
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
            strings,
        )

    if "time" in cond:
        if cond.get("negate", False):
            true_id, false_id = false_id, true_id
        return [
            serialize_special_node(
                "if-time",
                node_id,
                ex1=(cond["time"], true_id, -1),
                jump=false_id,
            )
        ]

    if "party_size" in cond:
        fields = cond["party_size"]
        op = fields["op"]
        value = fields["value"]
        only = fields.get("only_living", True)
        if op == "==":
            return [
                serialize_special_node(
                    "if-party-size",
                    node_id,
                    ex1=(0 if only else 1, true_id, -1),
                    ex2=(0, value, -1),
                    jump=false_id,
                )
            ]
        if op in (">", ">="):
            threshold = value + 1 if op == ">" else value
            return [
                serialize_special_node(
                    "if-party-size",
                    node_id,
                    ex1=(0 if only else 1, true_id, -1),
                    ex2=(1, threshold, -1),
                    jump=false_id,
                )
            ]
        raise ValueError(f"unsupported party size comparison: {op}")

    if "sector_x" in cond or "sector_y" in cond:
        if "sector_x" in cond:
            fields = cond["sector_x"]
            x, y = fields["value"], -1
            op = fields["op"]
        else:
            fields = cond["sector_y"]
            x, y = -1, fields["value"]
            op = fields["op"]
        if op not in ("==", "!="):
            raise ValueError(f"unsupported sector comparison: {op}")
        if op == "!=":
            true_id, false_id = false_id, true_id
        return [
            serialize_special_node(
                "if-sector",
                node_id,
                ex1=(x, y, true_id),
                jump=false_id,
            )
        ]

    if "ter_equals" in cond:
        fields = cond["ter_equals"]
        if fields.get("not", False):
            true_id, false_id = false_id, true_id
        return [
            serialize_special_node(
                "if-ter",
                node_id,
                ex1=(fields["x"], fields["y"], -1),
                ex2=(fields["ter"], true_id, -1),
                jump=false_id,
            )
        ]

    if "ter_type" in cond:
        fields = cond["ter_type"]
        if fields["mask"] == 64:
            if fields["want"] == 0:
                true_id, false_id = false_id, true_id
            return [
                serialize_special_node(
                    "if-spot",
                    node_id,
                    ex1=(fields["x"], fields["y"], -1),
                    ex2=(-1, true_id, -1),
                    jump=false_id,
                )
            ]
        raise ValueError(
            "ter_type conditions are not lowered until an engine opcode exists"
        )
    raise ValueError(f"unsupported condition: {next(iter(cond))}")


def lower_condition(
    cond: dict,
    true_id: int,
    false_id: int,
    alloc_id: Callable[[], int] | int,
    strings: list[str] | None = None,
    town: int | None = None,
) -> list[str]:
    """Lower a condition to conditional nodes branching to true_id/false_id.

    Event word index N maps to SDF row 342, column N. Equality and
    inequality use the sdf_eq lowering; relational operators use sdf_cmp.
    sdf_compare lowers two cells with if-sdf-compare; its native test is
    ex1 < sd, so a is placed in ex1 and b in sd. Event-word sums use
    copy-sdf and sdf-add through row 339, column 0.
    PC selection uses the select-pc cancellation branch, and selected-PC
    statistics use if-statistic mode -1 after that selection.

    Town flag bit i (0..47) in town t (0..129) maps to SDF row
    200 + (t*48+i)//50, column (t*48+i)%50. A town id is required for
    this bank. Global flag bit i (0..49) uses row 341, column i; row 342
    is event words and row 343 is raw state. A top-level time next to or
    is the first OR alternative.

    Skill names map to eSkill ids: strength=0, dexterity=1, intelligence=2,
    edged_weapons=3, bashing_weapons=4, pole_weapons=5, thrown_missiles=6,
    archery=7, defense=8, mage_spells=9, priest_spells=10, mage_lore=11,
    alchemy=12, item_lore=13, disarm_traps=14, lockpicking=15,
    assassination=16, poison=17, luck=18, max_hp=19, max_sp=20, cur_hp=100,
    cur_sp=101, cur_xp=102, cur_skill=103, cur_level=104.

    Text response conditions intern their prompt and answer in the scenario
    string table.

    Time condition N branches when party age is at least N. With negate=true,
    it branches when party age is below N.

    Gold comparisons lower to if-gold nodes without taking gold. Terrain
    equality lowers to if-ter; not=true swaps the two branch targets.

    alloc_id is normally a zero-argument callable returning a fresh node id.
    An integer is treated as the first id in a consecutive sequence.
    """
    allocate = _condition_id_allocator(alloc_id)
    return _lower_condition(
        cond, true_id, false_id, allocate, allocate(), strings, town=town
    )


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
        elif key == "change_ter":
            nodes.append(
                serialize_special_node(
                    "change-ter",
                    node_id,
                    ex1=(fields["x"], fields["y"], -1),
                    ex2=(fields["ter"], -1, -1),
                    jump=jump,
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
    stat_overrides: dict[str, dict] | None = None,
    name_aliases: dict[str, str] | None = None,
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
    by_full: dict[str, ET.Element] = {}
    for elem in root.findall("item"):
        name = (elem.findtext("name") or "").strip()
        full = (elem.findtext("full-name") or "").strip()
        by_name.setdefault(normalize_name(name), elem)
        if full:
            by_full.setdefault(normalize_name(full), elem)
    fallback = next(iter(by_name.values()), None)
    if fallback is None:
        raise ValueError(f"{template_path}: no item blocks")
    alias_map = {
        normalize_name(alias): normalize_name(target)
        for alias, target in (name_aliases or {}).items()
    }

    new_root = ET.Element(root.tag, root.attrib)
    for item_id, name in enumerate(exile_names):
        key = _item_match_key(name)
        full_key = normalize_name(name)
        alias = alias_map.get(full_key)
        if alias:
            lookup_keys = [alias]
        elif name_aliases is not None:
            lookup_keys = [full_key, key]
        else:
            lookup_keys = [key]
        source = None
        for lookup in lookup_keys:
            source = by_full.get(lookup) or by_name.get(lookup)
            if source is not None:
                break
        if source is None:
            # Try the longest BoE name that is a suffix of the Exile name.
            candidates = []
            for boe_name, elem in list(by_full.items()) + list(by_name.items()):
                if boe_name and lookup_keys[0].endswith(boe_name):
                    candidates.append((len(boe_name), elem))
            if candidates:
                source = max(candidates, key=lambda pair: pair[0])[1]
        if source is None:
            source = fallback
        block = copy.deepcopy(source)
        block.set("id", str(item_id))
        name_elem = block.find("name")
        if name_elem is None:
            name_elem = ET.SubElement(block, "name")
        name_elem.text = xml_safe(name) or f"Item {item_id}"
        full_elem = block.find("full-name")
        if full_elem is None:
            full_elem = ET.SubElement(block, "full-name")
        full_elem.text = xml_safe(name) or f"Item {item_id}"
        override = (stat_overrides or {}).get(name.strip())
        if override:
            def set_text(tag: str, value) -> None:
                elem = block.find(tag)
                if elem is None:
                    elem = ET.SubElement(block, tag)
                elem.text = str(value)

            for tag in ("variety", "level", "awkward", "bonus", "protection", "value", "weight"):
                if tag in override:
                    set_text(tag, override[tag])
            if "weapon_type" in override and override["weapon_type"]:
                set_text("weapon-type", override["weapon_type"])
            charges = override.get("charges", 0)
            elem = block.find("charges")
            if charges:
                if elem is None:
                    elem = ET.Element("charges")
                    insert_at = next(
                        (i for i, c in enumerate(list(block))
                         if c.tag in ("pic", "name", "full-name", "treasure", "value")),
                        len(list(block)),
                    )
                    block.insert(insert_at, elem)
                elem.text = str(charges)
            elif elem is not None:
                block.remove(elem)
            if "ability" in override:
                elem = block.find("ability")
                if elem is not None:
                    block.remove(elem)
                ability = override["ability"]
                if ability:
                    elem = ET.Element("ability")
                    for tag, field in (
                        ("type", "type"), ("strength", "strength"),
                        ("data", "data"), ("use-flag", "use_flag"),
                    ):
                        if ability.get(field) is not None:
                            ET.SubElement(elem, tag).text = str(ability[field])
                    desc = block.find("description")
                    if desc is not None:
                        block.insert(list(block).index(desc), elem)
                    else:
                        block.append(elem)
            if "identified" in override or override.get("cursed") or override.get("magic"):
                props = block.find("properties")
                if props is None:
                    props = ET.SubElement(block, "properties")
                if "identified" in override:
                    ident = props.find("identified")
                    if override["identified"]:
                        if ident is None:
                            ET.SubElement(props, "identified").text = "true"
                    elif ident is not None:
                        props.remove(ident)
                if override.get("cursed"):
                    cursed = props.find("cursed")
                    if cursed is None:
                        ET.SubElement(props, "cursed").text = "true"
                if override.get("magic"):
                    if props.find("magic") is None:
                        ET.SubElement(props, "magic").text = "true"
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
    "merchant": "townsperson",
    "nephil chieftain": "nephil chief",
    "nephar": "nephil",
    "nephar warrior": "nephil warrior",
    "nephar archer": "nephil archer",
    "nephar shaman": "nephil shaman",
    "nephar chieftain": "nephil chief",
    "nephar chief": "nephil chief",
    "slith chieftain": "slith chief",
    "ogre zombie": "zombie",
    "soul crystal": "crystal soul",
    "aranea lord": "talking spider",
    "fire hydra": "pyrohydra",
    "ice hydra": "cryohydra",
    "poison fungus": "poison fungi",
    "lava bat": "bat",
    "eye beast": "eyebeast",
    "aranea": "giant spider",
    "elder aranea": "talking spider",
    "thug": "brigand",
    "slith high p": "slith high priest",
    "golem": "golem of blades",
    "royal guard": "guard",
    "royal mage": "mage",
    "rabid bat": "bat",
    "hawthorne": "townsperson",
    "spider lord": "talking spider",
    "anastasia": "townsperson",
    "motrax": "dragon",
    "pyrog": "dragon",
    "sss thsss": "slith chief",
    "adze haakai": "haakai",
    "grah hoth": "haakai",
    "triad mage": "mage",
    "king micah": "townsperson",
    "prince chevyn": "townsperson",
    "chasm drake": "drake",
    "garzahd": "lich",
    "micah": "spirit",
    "gaddika": "vahnatai lord",
    "delrin": "crystal soul",
    "limoncelli": "mage",
    "elderan": "mage",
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
        if not key or key == "null":
            mapping.append(fallback)
            continue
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


class ShopRegistry:
    """Collect scenario-level shops while converting dialogue nodes.

    BoE dialogue shop nodes reference a zero-based index into the scenario's
    ``<shop>`` list, so shops are created on demand and deduplicated by their
    contents.  Entries are emitted in the scenario XML outside the ``<game>``
    block.
    """

    def __init__(self) -> None:
        self.shops: list[dict] = []
        self._index: dict[tuple, int] = {}

    def _add(self, key: tuple, name: str, prompt: str, entries: list[tuple], shop_type: str = "live") -> int:
        key = (name,) + key
        if key in self._index:
            return self._index[key]
        index = len(self.shops)
        self._index[key] = index
        self.shops.append({
            "name": name,
            "type": shop_type,
            "prompt": prompt,
            "entries": list(entries),
        })
        return index

    def item_shop(self, name: str, item_ids: list[int], prompt: str = "shop", shop_type: str = "live") -> int:
        ids = tuple(sorted(set(item_ids)))
        return self._add(
            ("item", prompt, shop_type, ids),
            name,
            prompt,
            [("item", item_id) for item_id in ids],
            shop_type,
        )

    def spell_shop(self, name: str, school: str, spell_ids: list[int]) -> int:
        ids = tuple(sorted(set(spell_ids)))
        prompt = "mage" if school == "mage" else "priest"
        tag = "mage-spell" if school == "mage" else "priest-spell"
        return self._add(
            ("spell", school, ids),
            name,
            prompt,
            [(tag, spell_id) for spell_id in ids],
        )

    def recipe_shop(self, name: str, recipe_ids: list[int]) -> int:
        ids = tuple(sorted(set(recipe_ids)))
        return self._add(
            ("recipe", ids),
            name,
            "alch",
            [("recipe", recipe_id) for recipe_id in ids],
            "dead",
        )

    def heal_shop(self, name: str = "Healing") -> int:
        return self._add(
            ("heal",),
            name,
            "heal",
            [("heal", index) for index in range(10)],
        )

    def xml(self) -> str:
        parts: list[str] = []
        for shop in self.shops:
            parts.append("  <shop>\n")
            parts.append(f"    <name>{html.escape(xml_safe(shop['name']), quote=False)}</name>\n")
            parts.append(f"    <type>{shop['type']}</type>\n")
            parts.append(f"    <prompt>{shop['prompt']}</prompt>\n")
            parts.append("    <face>0</face>\n")
            parts.append("    <entries>\n")
            for tag, value in shop["entries"]:
                parts.append(f"      <{tag}>{value}</{tag}>\n")
            parts.append("    </entries>\n")
            parts.append("  </shop>\n")
        return "".join(parts)


def write_scenario_shops(path: Path, shops: ShopRegistry) -> None:
    """Insert collected shops into an already-written scenario XML file."""
    if not shops.shops:
        return
    text = path.read_text(encoding="utf-8")
    insert_at = text.rfind("</game>")
    if insert_at < 0:
        raise ValueError(f"{path}: scenario XML has no <game> element")
    close_line_start = text.rfind("\n", 0, insert_at) + 1
    path.write_text(
        text[:close_line_start] + shops.xml() + text[close_line_start:],
        encoding="utf-8",
    )
