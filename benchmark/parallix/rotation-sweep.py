"""Generate a million independent FP32 angles and compare whole rotations and angle gradients."""

import argparse
import os
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory

import numpy as np
import warp as wp

HERE = Path(__file__).resolve().parent
TARGET = "parallix_quaternion_angle"
COUNT = 1_000_000


@wp.kernel
def rotate(angles: wp.array[wp.float32], output: wp.array[wp.quatf]):
    i = wp.tid()
    output[i] = wp.quat_from_axis_angle(wp.vec3f(1.0, 0.0, 0.0), angles[i])


def generate(path, seed):
    """Use separate upstream gradients for each component. Sample both signs through one full turn."""
    if wp.__version__ != "1.20.1" or sys.byteorder != "little":
        raise ValueError("Expected little-endian Warp 1.20.1")
    rng = np.random.default_rng(seed)
    x = rng.uniform(-2 * np.pi, 2 * np.pi, COUNT).astype("f")
    weights = rng.uniform(-2, 2, (COUNT, 4)).astype("f")
    with wp.ScopedDevice("cpu"):
        angles = wp.array(x, requires_grad=True)
        result = wp.empty(COUNT, dtype=wp.quatf, requires_grad=True)
        with wp.Tape() as tape:
            wp.launch(rotate, COUNT, inputs=[angles], outputs=[result])
        tape.backward(grads={result: wp.array(weights, dtype=wp.quatf)})
        with path.open("xb") as stream:
            np.column_stack([x, weights]).tofile(stream)
            np.column_stack([result.numpy(), angles.grad.numpy()]).tofile(stream)


def main():
    """Keep the full binary fixture inside the clean test workspace."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--seed", type=int, default=1835137289)
    parser.add_argument("config", nargs=argparse.REMAINDER)
    args = parser.parse_args()
    parent = os.environ.get("NXR_TEST_RUN_DIR")
    if not parent:
        flags = args.config[1:] if args.config[:1] == ["--"] else args.config
        return subprocess.call([sys.executable, "-I", HERE.parent / "run-clean.py", "--parallix_only=y",
                                *flags, "--", sys.executable, "-I", Path(__file__).resolve(),
                                "--seed", str(args.seed)])
    with TemporaryDirectory(dir=parent) as temp:
        path = Path(temp) / "axis.bin"
        wp.config.kernel_cache_dir = str(Path(temp) / "warp")
        print(f"Rotation sweep, {COUNT} lanes, seed {args.seed}", flush=True)
        generate(path, args.seed)
        subprocess.run(["xmake", "build", TARGET], check=True)
        return subprocess.call(["xmake", "run", TARGET, "sweep", path])


if __name__ == "__main__":
    raise SystemExit(main())
