"""Generate seeded Warp volume transform results for both coordinate precisions."""

import argparse
from hashlib import sha256
from pathlib import Path
import runpy
import sys

import numpy as np
import warp as wp
from warp._src.codegen import Adjoint
from warp._src.context import builtin_functions


def build(op, dtype):
    """Compile a single ordinary call and leave the overload choice to Warp."""
    @wp.kernel(module="unique")
    def run(volume: wp.uint64, points: wp.array[dtype], result: wp.array[dtype]):
        i = wp.tid()
        result[i] = wp.static(op)(volume, points[i])
    return run


def generate(stream, lanes, seed):
    """Use a non-symmetric map to distinguish an adjoint from its transpose."""
    volume = wp.Volume.allocate_by_tiles(
        wp.array([[0, 0, 0]], dtype=wp.int32), bg_value=-7.25,
        transform=[[0, -2, 0], [1, 0, 0], [0.5, 0, 4]], translation=[2, -1, 5])
    for ordinal, (dtype, scalar) in enumerate(((wp.vec3f, np.float32), (wp.vec3d, np.float64))):
        rng = np.random.default_rng([seed, ordinal])
        data = rng.uniform(-12, 12, (lanes, 3)).astype(scalar)
        data[:5] = [[0, -0., 0], [2, -1, 5], [1, -1, 2], [0, 1, 0], [-3, 2, 8]]
        weight = rng.uniform(-3, 3, (lanes, 3)).astype(scalar)
        weight[:3] = np.eye(3)
        for suffix in ("index_to_world", "world_to_index", "index_to_world_dir", "world_to_index_dir"):
            name = "volume_" + suffix
            op = builtin_functions[name]
            chosen = set()

            def trace(frame, event, resolved):
                if event == "return" and frame.f_code is Adjoint.resolve_func.__code__ and resolved is not None:
                    if resolved.key == name:
                        chosen.add(op.overloads.index(resolved))

            previous = sys.getprofile()
            try:
                sys.setprofile(trace)
                program = build(op, dtype)
                wp.load_module(module=program.module, device="cpu")
            finally:
                sys.setprofile(previous)
            if chosen != {ordinal}:
                raise ValueError(f"Expected {name}#{ordinal}, resolved {chosen}")
            points = wp.array(data, dtype=dtype, requires_grad=True)
            result = wp.empty(lanes, dtype=dtype, requires_grad=True)
            with wp.Tape() as tape:
                wp.launch(program, lanes, inputs=[volume.id, points], outputs=[result])
            tape.backward(grads={result: wp.array(weight, dtype=dtype)})
            print(name, ordinal, lanes, seed, file=stream)
            words = np.column_stack([data, weight, result.numpy(), points.grad.numpy()]).view(np.uint32)
            np.savetxt(stream, words, fmt="%u")
            print("Confirmed", name, ordinal, lanes)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, default=Path(__file__).with_suffix(".txt"))
    parser.add_argument("--stress", action="store_true")
    args = parser.parse_args()
    if wp.__version__ != "1.20.1" or sys.byteorder != "little":
        raise RuntimeError("Expected little-endian Warp 1.20.1")
    if args.stress and args.output.resolve() == Path(__file__).with_suffix(".txt").resolve():
        parser.error("Use a separate --output for stress inputs")
    wp.config.cache_kernels = False
    with wp.ScopedDevice("cpu"), args.output.open("w", encoding="ascii", newline="") as stream:
        generate(stream, 4097 if args.stress else 67, 3169705629 if args.stress else 907347531)
    layout = runpy.run_path(str(Path(__file__).with_name("volume-affine-layout.py")))
    if sha256(args.output.read_bytes()).hexdigest() != layout["STRESS" if args.stress else "FIXED"]:
        raise ValueError("Unexpected Warp volume inputs, return values or gradients")
