"""Regenerate indexed mesh corner and velocity samples using NVIDIA Warp 1.20.1."""

from pathlib import Path

import warp as wp


@wp.kernel
def attributes(mesh: wp.uint64, result: wp.array2d(dtype=float)):
    corner = wp.tid()
    face = corner // 3
    result[corner, 0] = float(wp.mesh_get_index(mesh, corner))
    position = wp.mesh_get_point(mesh, corner)
    velocity = wp.mesh_get_velocity(mesh, corner)
    interpolated = wp.mesh_eval_velocity(mesh, face, 0.25, 0.5)
    for axis in range(3):
        result[corner, 1 + axis] = position[axis]
        result[corner, 4 + axis] = velocity[axis]
        result[corner, 7 + axis] = interpolated[axis]


def generate():
    """Share vertices across two faces and change position and velocity between steps."""
    if wp.__version__ != "1.20.1":
        raise RuntimeError("Expected Warp 1.20.1")
    with wp.ScopedDevice("cpu"):
        corners = wp.array([2, 0, 1, 1, 3, 2], dtype=wp.int32)
        for step in range(3):
            points = wp.array(
                [(0, 0, 2), (2, 0, 2 + step), (0, 2, 2), (2, 2, 2)], dtype=wp.vec3
            )
            speeds = wp.array(
                [(1, 0, 2), (-1, 2, step), (3, 1, 0), (4, 2, -1)], dtype=wp.vec3
            )
            mesh = wp.Mesh(points, corners, velocities=speeds if step < 2 else None)
            out = wp.zeros((6, 10), dtype=float)
            wp.launch(attributes, dim=6, inputs=[mesh.id, out])
            yield from out.numpy()


if __name__ == "__main__":
    rows = [" ".join(format(float(v), ".9g") for v in row) for row in generate()]
    Path(__file__).with_suffix(".txt").write_text("\n".join(rows) + "\n", encoding="ascii")
