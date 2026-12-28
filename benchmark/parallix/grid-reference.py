"""Generate cell and neighbor reference sets with Warp 1.20.1 on CPU."""

from pathlib import Path

import warp as wp


@wp.kernel
def neighbors(
    grid: wp.uint64,
    points: wp.array(dtype=wp.vec3),
    radii: wp.array(dtype=wp.float32),
    output: wp.array2d(dtype=wp.int32),
):
    i = wp.tid()
    p = points[i]
    radius = radii[i]
    output[i, 0] = wp.hash_grid_point_id(grid, i)
    # Powers of two encode every matched point, including far hash collisions.
    candidates = int(0)
    cursor = wp.hash_grid_query(grid, p, radius)
    j = int(0)
    while wp.hash_grid_query_next(cursor, j):
        candidates += 1 << j
    output[i, 1] = candidates
    exact = int(0)
    for k in wp.hash_grid_query(grid, p, radius, -1):
        delta = points[k] - p
        if wp.dot(delta, delta) <= radius * radius:
            exact += 1 << k
    output[i, 2] = exact


def generate():
    if wp.__version__ != "1.20.1":
        raise RuntimeError("Expected Warp 1.20.1")
    with wp.ScopedDevice("cpu"):
        points = wp.array(
            [
                (-0.25, 0, 0), (0, 0, 0), (0.25, 0, 0), (0.5, 0, 0),
                (-0.25, 0, 0), (1.75, 0, 0), (0, -1.5, 0), (0, 0, 1),
                (-1, -1, -1), (1, 1, 1), (0, 0.25, 0), (-0.5, -0.5, -0.5),
            ],
            dtype=wp.vec3,
        )
        groups = wp.array([-1, 2, -1, 0, -1, 2, 0, -1, -1, 2, -1, 0], dtype=wp.int32)
        radii = wp.array([0, 0.25, 0.5, 1, 0.25, 0, 4, 0.5, 1, 10, 0.25, 0.75], dtype=wp.float32)
        grid = wp.HashGrid(4, 3, 2)
        result = wp.zeros((len(points), 3), dtype=wp.int32)
        for labels in (groups, None):
            grid.build(points, 0.5, groups=labels)
            wp.launch(neighbors, dim=len(points), inputs=[grid.id, points, radii, result])
            yield from result.numpy()


if __name__ == "__main__":
    rows = [" ".join(map(str, row)) for row in generate()]
    Path(__file__).with_suffix(".txt").write_text("\n".join(rows) + "\n", encoding="ascii")
