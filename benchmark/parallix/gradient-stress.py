"""Replay distinct eight-operation programs and their gradients against NVIDIA Warp CPU."""

import argparse
import hashlib
import runpy
import os
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory

import numpy as np
import warp as wp


HERE = Path(__file__).resolve().parent


def program(dtype):
    """Use Warp's actual branch execution and the native adjoint for every selected operation."""

    @wp.kernel
    def run(x: wp.array[wp.float32], y: wp.array[wp.float32], z: wp.array[wp.float32],
            code: wp.array[wp.uint32], out: wp.array[wp.float32]):
        i = wp.tid()
        a = dtype(x[i])
        b = dtype(y[i])
        c = dtype(z[i])
        for j in range(8):
            op = (code[i] >> wp.uint32(3 * j)) & wp.uint32(7)
            if op == wp.uint32(0):
                a = a + b
            elif op == wp.uint32(1):
                a = a - b
            elif op == wp.uint32(2):
                a = a * c
            elif op == wp.uint32(3):
                a = a / c
            elif op == wp.uint32(4):
                a = wp.min(a, b)
            elif op == wp.uint32(5):
                a = wp.max(a, b)
            elif op == wp.uint32(6):
                a = wp.abs(a)
            else:
                a = -a
        out[i] = wp.float32(a)

    return run


def generate(path, count, seed):
    """Preserve the exact 24-bit program numbers and the four result columns per precision."""
    rng = np.random.default_rng(seed)
    codes = rng.choice(1 << 24, count, replace=False).astype("<u4")
    if np.unique(codes).size != count:
        raise ValueError("Random programs must be distinct")
    # Each program uses the same opcodes in both precisions. Count only
    # windows inside one row, before narrowing any numerical operands.
    coverage = runpy.run_path(str(HERE / "program-coverage.py"))["Transitions"](8)
    for start in range(0, count, 65536):
        chunk = codes[start:start + 65536, None]
        coverage.observe(((chunk >> (3 * np.arange(8, dtype="<u4"))) & 7).astype("u1"))
    coverage.report("gradient", count, 8, count == 1_000_000)
    if count == 1_000_000 and not coverage.quads.all():
        raise ValueError("Missing ordered quadruples for gradient programs")
    inputs = [rng.uniform(low, high, count).astype("<f4")
              for low, high in ((-2, 2), (-1, 1), (0.625, 1.375), (-2, 2))]
    inputs[0][::17] = inputs[1][::17]
    inputs[0][::31] = -0.
    inputs[1][::31] = 0.
    kernels = [program(dtype) for dtype in (wp.float16, wp.bfloat16)]
    with path.open("wb") as stream:
        stream.write(b"WP1201G1")
        stream.write(np.array([count, seed], dtype="<u4").tobytes())
        for data in [*inputs, codes.astype("<f4")]:
            stream.write(data.tobytes())
        for kernel in kernels:
            leaves = [wp.array(data, requires_grad=True) for data in inputs[:3]]
            out = wp.empty(count, dtype=wp.float32, requires_grad=True)
            with wp.Tape() as tape:
                wp.launch(kernel, dim=count, inputs=[*leaves, wp.array(codes)], outputs=[out])
            tape.backward(grads={out: wp.array(inputs[3])})
            for column in [out, *(x.grad for x in leaves)]:
                data = column.numpy()
                if not np.isfinite(data).all():
                    raise ValueError("Unexpected nonfinite value in the bounded program")
                stream.write(data.astype("<f4", copy=False).tobytes())
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for chunk in iter(lambda: stream.read(1 << 20), b""):
            digest.update(chunk)
    print(f"PARALLIX_FIXTURE,{path.stat().st_size},{digest.hexdigest()}")
    print(f"Warp {wp.__version__} seed {seed}, {count} distinct programs per precision", flush=True)


def main():
    """Build and run the independent gradient probe in the clean test workspace."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--lanes", type=int, default=1_000_000)
    parser.add_argument("--seed", type=int, default=738199357)
    parser.add_argument("--all", action="store_true", help="Also compare all available general devices")
    parser.add_argument("config", nargs=argparse.REMAINDER, help="xmake options after --")
    args = parser.parse_args()
    if wp.__version__ != "1.20.1" or sys.byteorder != "little":
        parser.error("Use warp-lang 1.20.1 on a little-endian test host")
    if not 1 <= args.lanes <= 1_000_000 or not 0 <= args.seed < 2**32:
        parser.error("Use 1 to 1000000 lanes and a uint32 seed")
    parent = os.environ.get("NXR_TEST_RUN_DIR")
    if not parent:
        options = args.config[1:] if args.config[:1] == ["--"] else args.config
        command = [sys.executable, "-I", HERE.parent / "run-clean.py", "--parallix_only=y", *options,
                   "--", sys.executable, "-I", Path(__file__).resolve(),
                   "--lanes", str(args.lanes), "--seed", str(args.seed)]
        return subprocess.call(command + (["--all"] if args.all else []))
    with TemporaryDirectory(dir=parent) as directory:
        path = Path(directory) / "gradients.bin"
        os.environ.setdefault("WARP_CACHE_PATH", str(Path(directory) / "warp"))
        with wp.ScopedDevice("cpu"):
            generate(path, args.lanes, args.seed)
        subprocess.run(["xmake", "build", "parallix_gradient_stress"], check=True)
        subprocess.run(["xmake", "run", "parallix_gradient_stress", path,
                        "all" if args.all else "cpu"], check=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
