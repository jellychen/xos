"""Generate an eight-step particle and reverse-mode reference using Warp 1.20.1 CPU."""

import argparse
import runpy
from pathlib import Path
import struct

import numpy as np
import warp as wp


binary_output = runpy.run_path(str(Path(__file__).with_name("reference-output.py")))["binary_output"]


@wp.kernel
def simulate(position: wp.array[float], velocity: wp.array[float], drive: wp.array[float],
             result: wp.array2d[float]):
    """Integrate a damped spring with a reflecting wall, then evaluate energy."""
    t = wp.tid()
    x = position[t]
    v = velocity[t]
    a = drive[t]
    for _ in range(8):
        force = a - x * 0.375
        speed = v * 0.96875 + force * 0.125
        trial = x + speed * 0.125
        hit = trial < 0.0
        x = wp.where(hit, -trial, trial)
        v = wp.where(hit, speed * -0.5, speed)
    result[t, 0] = x
    result[t, 1] = v
    result[t, 2] = x * x * 0.375 + v * v


def generate(seed):
    """Keep all lanes independent so the same output can be split across launch sizes."""
    # Test both neighbors of each boundary, including a one-lane final workgroup.
    sizes = [0, 1, 2, 3]
    for edge in (8, 16, 32, 64, 128, 256, 512, 1024, 4096, 65536):
        sizes.extend((edge - 1, edge, edge + 1))
    sizes += [65, 64, 63, 1, 0]
    lanes = sum(sizes)
    rng = np.random.default_rng(seed)
    data = rng.uniform(-4.0, 4.0, (lanes, 3)).astype(np.float32)
    # Include a grazing contact, signed zeros, multiple bounces and first-step
    # positions one float apart. The strict comparison includes all gradients.
    data[::13, :] = [0.0, -0.0, 0.0]
    data[1::13, :] = [0.125, -1.0, -0.203125]
    data[2::13, :] = [np.nextafter(np.float32(0.125), np.float32(0)), -1.0, -0.203125]
    data[3::13, :] = [np.nextafter(np.float32(0.125), np.float32(1)), -1.0, -0.203125]
    data[4::13, :] = [0.0, -0.25, -1.5]
    inputs = [wp.array(column.copy(), dtype=wp.float32, requires_grad=True) for column in data.T]
    output = wp.zeros((lanes, 3), dtype=wp.float32, requires_grad=True)
    with wp.Tape() as tape:
        wp.launch(simulate, dim=lanes, inputs=inputs, outputs=[output])
    seed_values = np.zeros((lanes, 3), dtype=np.float32)
    seed_values[:, 2] = 1
    tape.backward(grads={output: wp.array(seed_values, dtype=wp.float32)})
    rows = np.column_stack([data, output.numpy(), *(source.grad.numpy() for source in inputs)])
    if rows.shape != (lanes, 9) or not np.isfinite(rows).all():
        raise ValueError("Invalid particle result")
    return sizes, rows


def main():
    """Write the complete little-endian workload and independent Warp answers."""
    parser = argparse.ArgumentParser(description=__doc__)
    output = parser.add_mutually_exclusive_group(required=True)
    output.add_argument("--output", type=Path)
    output.add_argument("--output-fd", type=int, dest="output", help=argparse.SUPPRESS)
    parser.add_argument("--seed", type=int, default=190721)
    args = parser.parse_args()
    if not 0 <= args.seed < 2**32:
        parser.error("--seed must fit in a uint32")
    if wp.__version__ != "1.20.1":
        raise RuntimeError("Use warp-lang 1.20.1 for the reference")
    with wp.ScopedDevice("cpu"):
        sizes, rows = generate(args.seed)
    with binary_output(args.output) as target:
        target.write(struct.pack("<8sIII", b"WP1201P1", args.seed, len(rows), len(sizes)))
        for size in sizes:
            target.write(struct.pack("<I", size))
        target.write(rows.astype("<f4", copy=False).tobytes())
    print(f"{len(sizes)} launches, {len(rows)} particles, {len(rows) * 6} reference words")


if __name__ == "__main__":
    main()
