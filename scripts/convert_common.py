"""Generic map/path helpers shared by the Exile II and Exile III converters."""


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
