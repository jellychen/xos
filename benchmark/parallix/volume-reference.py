"""Generate the volume fixture using one 8³ NanoVDB leaf per field on Warp 1.20.1 CPU."""

import argparse
from pathlib import Path
import runpy

import numpy as np
import warp as wp


@wp.kernel
def populate(volume: wp.uint64, data: wp.array[float]):
    i, j, k = wp.tid()
    wp.volume_store_f(volume, i, j, k, data[(i * 8 + j) * 8 + k])


@wp.kernel
def populate_extra(
    integers: wp.uint64, vectors: wp.uint64, labels: wp.array[int], velocity: wp.array[wp.vec3],
):
    i, j, k = wp.tid()
    index = (i * 8 + j) * 8 + k
    wp.volume_store_i(integers, i, j, k, labels[index])
    wp.volume_store_v(vectors, i, j, k, velocity[index])


@wp.kernel
def probe(
    volume: wp.uint64,
    integers: wp.uint64,
    vectors: wp.uint64,
    coords: wp.array[wp.vec3],
    modes: wp.array[int],
    attributes: wp.array[float],
    out: wp.array2d[float],
):
    lane = wp.tid()
    p = coords[lane]
    i = int(wp.floor(p[0]))
    j = int(wp.floor(p[1]))
    k = int(wp.floor(p[2]))
    mode = modes[lane]
    out[lane, 0] = wp.volume_lookup_f(volume, i, j, k)
    out[lane, 1] = wp.volume_lookup(volume, i, j, k, dtype=wp.float32)
    out[lane, 2] = float(wp.volume_lookup_index(volume, i, j, k))
    out[lane, 3] = float(wp.volume_voxel_count(volume))
    out[lane, 4] = wp.volume_sample_f(volume, p, mode)
    out[lane, 5] = wp.volume_sample(volume, p, mode, dtype=wp.float32)
    out[lane, 6] = wp.volume_sample_index(volume, p, mode, attributes, 6.5)
    grad_f = wp.vec3()
    grad = wp.vec3()
    grad_index = wp.vec3()
    out[lane, 7] = wp.volume_sample_grad_f(volume, p, mode, grad_f)
    out[lane, 11] = wp.volume_sample_grad(volume, p, mode, grad, dtype=wp.float32)
    out[lane, 15] = wp.volume_sample_grad_index(volume, p, mode, attributes, 6.5, grad_index)
    world = wp.volume_index_to_world(volume, p)
    index = wp.volume_world_to_index(volume, p)
    world_dir = wp.volume_index_to_world_dir(volume, p)
    index_dir = wp.volume_world_to_index_dir(volume, p)
    out[lane, 31] = float(wp.volume_lookup_i(integers, i, j, k))
    out[lane, 32] = float(wp.volume_sample_i(integers, p))
    lookup_v = wp.volume_lookup_v(vectors, i, j, k)
    sampled_v = wp.volume_sample_v(vectors, p, mode)
    for axis in range(3):
        out[lane, 8 + axis] = grad_f[axis]
        out[lane, 12 + axis] = grad[axis]
        out[lane, 16 + axis] = grad_index[axis]
        out[lane, 19 + axis] = world[axis]
        out[lane, 22 + axis] = index[axis]
        out[lane, 25 + axis] = world_dir[axis]
        out[lane, 28 + axis] = index_dir[axis]
        out[lane, 33 + axis] = lookup_v[axis]
        out[lane, 36 + axis] = sampled_v[axis]


@wp.kernel
def update(volume: wp.uint64, integers: wp.uint64, vectors: wp.uint64):
    lane = wp.tid()
    k = lane - 1
    x = float(lane)
    wp.volume_store(volume, 1, 2, k, x + 0.25)
    wp.volume_store_f(volume, 2, 3, k, x * 2.0 - 3.5)
    wp.volume_store_i(integers, 1, 2, k, lane - 4)
    wp.volume_store_v(vectors, 1, 2, k, wp.vec3(x, -x, x + 0.5))


@wp.kernel
def read_back(volume: wp.uint64, integers: wp.uint64, vectors: wp.uint64, out: wp.array2d[float]):
    lane = wp.tid()
    k = lane - 1
    out[lane, 0] = wp.volume_lookup_f(volume, 1, 2, k)
    out[lane, 1] = wp.volume_lookup_f(volume, 2, 3, k)
    out[lane, 2] = float(wp.volume_lookup_i(integers, 1, 2, k))
    v = wp.volume_lookup_v(vectors, 1, 2, k)
    for axis in range(3):
        out[lane, 3 + axis] = v[axis]
    out[lane, 6] = wp.volume_sample_f(volume, wp.vec3(1.0, 2.0, float(lane) - 0.5), wp.Volume.LINEAR)


def generate():
    """Use dyadic inputs so the exact outputs are insensitive to contraction."""
    points = np.array([
        (0, 0, 0), (1.5, 2.25, 3.75), (7, 7, 7), (4, 6, 2), (-0.5, 1, 1),
        (-0.25, 4, 5), (3, -0.75, 1.5), (4, 0.75, -0.5), (7.5, 2.5, 3),
        (6.25, 7.125, 5.75), (4.5, 3.25, 7.875), (7.75, 7.25, 7.5),
        (-2, -1, -3), (9.5, 3, 1.5), (0.5, 0.5, 0.5),
    ], dtype=np.float32)
    coords = np.vstack([points, points, np.array([(2, 1, 5), (-1, 8, 0)], dtype=np.float32)])
    modes = np.repeat(np.arange(3, dtype=np.int32), [len(points), len(points), 2])
    tile = wp.array([[0, 0, 0]], dtype=wp.int32)
    integers = wp.Volume.allocate_by_tiles(tile, voxel_size=1.0, bg_value=wp.int32(-123))
    vectors = wp.Volume.allocate_by_tiles(tile, voxel_size=1.0, bg_value=wp.vec3(-1, 4, -7))
    volume = wp.Volume.allocate_by_tiles(
        tile, bg_value=-7.25,
        transform=[[0, -2, 0], [1, 0, 0], [0.5, 0, 4]], translation=[2, -1, 5],
    )
    # One complete leaf has precisely the dense xyz order tested here.
    indices = np.indices((8, 8, 8)).reshape(3, -1).T
    np.testing.assert_array_equal(volume.get_voxels().numpy(), indices)
    x, y, z = indices.T
    data = (x * y * z + 2 * x - 3 * y + 5 * z + 0.25).astype(np.float32)
    attributes = (3 * x * y - 5 * x * z + y + 2 * z - 0.5).astype(np.float32)
    wp.launch(populate, dim=(8, 8, 8), inputs=[volume.id, wp.array(data)])
    labels = (13 * x - 11 * y + 3 * z - 23).astype(np.int32)
    velocity = np.column_stack([data, attributes, x + 3 * z - 7 * y]).astype(np.float32)
    wp.launch(populate_extra, dim=(8, 8, 8), inputs=[
        integers.id, vectors.id, wp.array(labels), wp.array(velocity, dtype=wp.vec3),
    ])
    out = wp.zeros((len(coords), 39), dtype=float)
    wp.launch(probe, dim=len(coords), inputs=[
        volume.id, integers.id, vectors.id, wp.array(coords, dtype=wp.vec3),
        wp.array(modes), wp.array(attributes), out,
    ])
    stored = wp.zeros((10, 7), dtype=float)
    wp.launch(update, dim=10, inputs=[volume.id, integers.id, vectors.id])
    wp.launch(read_back, dim=10, inputs=[volume.id, integers.id, vectors.id, stored])
    return np.column_stack([coords, modes, out.numpy()]), stored.numpy()


def write(root):
    """Preserve the storage checks separately from the read-only probes."""
    rows, stored = generate()
    np.savetxt(root / "volume-reference.txt", rows, fmt="%.9g")
    np.savetxt(root / "volume-store-reference.txt", stored, fmt="%.9g")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, default=Path(__file__).resolve().parent)
    parser.add_argument("--check-overloads", action="store_true")
    args = parser.parse_args()
    if wp.__version__ != "1.20.1":
        raise RuntimeError("Expected Warp 1.20.1")
    args.output.mkdir(parents=True, exist_ok=True)
    with wp.ScopedDevice("cpu"):
        if args.check_overloads:
            verify = runpy.run_path(str(Path(__file__).with_name("registration-check.py")))["verify"]
            verify(write, args.output, ("volume_", "volume-store"), 22)
        else:
            write(args.output)
