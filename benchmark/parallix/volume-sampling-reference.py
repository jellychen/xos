"""Record independent Warp CPU pullbacks for dense scalar, vector and indexed sampling."""

import argparse
from hashlib import sha256
from pathlib import Path
import runpy
import sys

import numpy as np
import warp as wp
from warp._src.codegen import Adjoint
from warp._src.context import builtin_functions


@wp.kernel
def fill(scalar: wp.uint64, vector: wp.uint64, data: wp.array[wp.vec3]):
    x, y, z = wp.tid()
    v = data[(x * 8 + y) * 8 + z]
    wp.volume_store_f(scalar, x, y, z, v[0])
    wp.volume_store_v(vector, x, y, z, v)


def build(name):
    """Resolve the actual public builtin, including its output parameter when present."""
    @wp.kernel(module="unique")
    def run(grid: wp.uint64, point: wp.array[wp.vec3], mode: wp.array[int],
            data: wp.array[float], bg: wp.array[float], result: wp.array2d[float]):
        i = wp.tid()
        p = point[i]
        m = mode[i]
        g = wp.vec3()
        if wp.static(name == "volume_sample_v"):
            v = wp.volume_sample_v(grid, p, m)
            for j in range(3):
                result[i, j] = v[j]
        else:
            if wp.static(name == "volume_sample"):
                f = wp.volume_sample(grid, p, m, dtype=wp.float32)
            elif wp.static(name == "volume_sample_f"):
                f = wp.volume_sample_f(grid, p, m)
            elif wp.static(name == "volume_sample_grad"):
                f = wp.volume_sample_grad(grid, p, m, g, dtype=wp.float32)
            elif wp.static(name == "volume_sample_grad_f"):
                f = wp.volume_sample_grad_f(grid, p, m, g)
            elif wp.static(name == "volume_sample_index"):
                f = wp.volume_sample_index(grid, p, m, data, bg[i])
            else:
                f = wp.volume_sample_grad_index(grid, p, m, data, bg[i], g)
            result[i, 0] = f
            if wp.static("grad" in name):
                for j in range(3):
                    result[i, j + 1] = g[j]
    return run


def resolve(name):
    """Reject any missing, extra or unexpected volume overload."""
    selected = set()

    def trace(frame, event, resolved):
        if event == "return" and frame.f_code is Adjoint.resolve_func.__code__ and resolved is not None:
            if resolved.key.startswith("volume_"):
                selected.add((resolved.key, builtin_functions[resolved.key].overloads.index(resolved)))

    previous = sys.getprofile()
    try:
        sys.setprofile(trace)
        kernel = build(name)
        wp.load_module(module=kernel.module, device="cpu")
    finally:
        sys.setprofile(previous)
    if selected != {(name, 0)}:
        raise ValueError(f"Expected {name}#0, resolved {selected}")
    return kernel


def check_collisions(coords, modes, seeds):
    """Bound all partial sums for every possible order of atomic updates."""
    if not (np.equal(coords * 8, np.rint(coords * 8)).all()
            and np.equal(seeds * 8, np.rint(seeds * 8)).all() and np.max(abs(seeds)) <= 2):
        raise ValueError("Indexed sampling requires bounded multiples of one eighth")
    linear = modes == 1
    rounded = np.sign(coords) * np.floor(abs(coords) + 0.5)
    corners = np.indices((2, 2, 2)).reshape(3, -1).T
    taps = np.floor(coords[linear, None, :]) + corners
    taps = np.vstack([rounded[~linear], taps.reshape(-1, 3)])
    valid = taps[((taps >= 0) & (taps < 8)).all(axis=1)].astype(int)
    counts = np.bincount(np.ravel_multi_index(valid.T, (8, 8, 8)), minlength=512)
    # At most four terms of magnitude two in each update, all multiples of 2^-12.
    if int(counts.max()) * 8 * 4096 > 2**24:
        raise ValueError("Unordered voxel updates may round differently")


def generate(stream, lanes, seed):
    """Sample outside, at and inside the leaf, including ties, corners and invalid modes."""
    tile = wp.array([[0, 0, 0]], dtype=wp.int32)
    scalar = wp.Volume.allocate_by_tiles(tile, voxel_size=1.0, bg_value=-7.25)
    vector = wp.Volume.allocate_by_tiles(tile, voxel_size=1.0, bg_value=wp.vec3(-1, 4, -7))
    np.testing.assert_array_equal(scalar.get_voxels().numpy(), np.indices((8, 8, 8)).reshape(3, -1).T)
    rng = np.random.default_rng(seed)
    field = rng.uniform(-15, 15, (512, 3)).astype(np.float32)
    wp.launch(fill, (8, 8, 8), inputs=[scalar.id, vector.id, wp.array(field, dtype=wp.vec3)])
    print(lanes, seed, file=stream)
    np.savetxt(stream, field.view(np.uint32), fmt="%u")
    edges = [[0, 0, 0], [7, 7, 7], [-0.5, 1, 1], [7.5, 2, 3], [0.5, 2.5, 4.5],
             [-0.25, 4, 5], [7.75, 7.25, 7.5], [-2, -1, -3], [1.5, 2.25, 3.75], [3, 6, 2]]
    for name, width in layout["cases"]():
        indexed = name.endswith("index")
        coords = rng.uniform(-1.25, 8.25, (lanes, 3)).astype(np.float32)
        seeds = rng.uniform(-2, 2, (lanes, width)).astype(np.float32)
        if indexed:
            # All concurrent voxel contributions are multiples of 2^-12.
            coords = np.round(coords * 8) / 8
            seeds = np.round(seeds * 8) / 8
        modes = rng.choice([0, 1], lanes, p=[0.2, 0.8]).astype(np.int32)
        coords[:30] = edges * 3
        modes[:30] = np.repeat([0, 1, 2], 10)
        if width == 4:
            seeds[30:34] = np.eye(4)
            modes[30:34] = 1
            coords[30:34] = [3.625, 5.25, 2.125]
        if indexed:
            check_collisions(coords, modes, seeds)
        background = rng.uniform(-9, 9, lanes).astype(np.float32)
        grid = vector if name.endswith("_v") else scalar
        points = wp.array(coords, dtype=wp.vec3, requires_grad=True)
        bg = wp.array(background, requires_grad=True)
        data = wp.array(field[:, 1].copy(), requires_grad=True)
        result = wp.zeros((lanes, width), dtype=wp.float32, requires_grad=True)
        program = resolve(name)
        with wp.Tape() as tape:
            wp.launch(program, lanes, inputs=[grid.id, points, wp.array(modes), data, bg], outputs=[result])
        tape.backward(grads={result: wp.array(seeds)})
        if not points.grad.numpy().any() or indexed and not (bg.grad.numpy().any() and data.grad.numpy().any()):
            raise ValueError(f"Missing sampling pullback for {name}")
        values = [coords, modes.view(np.float32), background, seeds, result.numpy(), points.grad.numpy()]
        if indexed:
            values.append(bg.grad.numpy())
        print(name, width, file=stream)
        np.savetxt(stream, np.column_stack(values).view(np.uint32), fmt="%u")
        if indexed:
            np.savetxt(stream, data.grad.numpy().view(np.uint32), fmt="%u")
        print("Confirmed", name, lanes)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, default=Path(__file__).with_suffix(".txt"))
    parser.add_argument("--stress", action="store_true")
    args = parser.parse_args()
    if wp.__version__ != "1.20.1" or sys.byteorder != "little":
        raise RuntimeError("Expected little-endian Warp 1.20.1")
    if args.stress and args.output.resolve() == Path(__file__).with_suffix(".txt").resolve():
        parser.error("Use a separate --output for stress inputs")
    layout = runpy.run_path(str(Path(__file__).with_name("volume-sampling-layout.py")))
    wp.config.cache_kernels = False
    with wp.ScopedDevice("cpu"), args.output.open("w", encoding="ascii", newline="") as stream:
        generate(stream, 4097 if args.stress else 67, 3816832701 if args.stress else 237914051)
    if sha256(args.output.read_bytes()).hexdigest() != layout["STRESS" if args.stress else "FIXED"]:
        raise ValueError("Unexpected Warp sampling inputs, values or gradients")
