"""Measure each angle sweep against Warp CPU, including the Tape seed of one."""
import argparse
from pathlib import Path
import numpy as np
import warp as wp


@wp.kernel
def sine(x: wp.array[wp.float32], y: wp.array[wp.float32]):
    i = wp.tid()
    y[i] = wp.sin(x[i])


@wp.kernel(enable_backward=False)
def axes(x: wp.array[wp.float32], out: wp.array[wp.float32]):
    i = wp.tid()
    out[i] = wp.atan2(x[i % 8], x[i // 8])


@wp.kernel(enable_backward=False)
def unit(x: wp.array[wp.float32], out: wp.array2d[wp.float32]):
    i = wp.tid()
    out[i, 0] = wp.asin(x[i])
    out[i, 1] = wp.acos(x[i])
    out[i, 2] = wp.tanh(x[i] * 10.0)


def sweep():
    """Match the single precision inputs in the Parallix angle regression."""
    base = np.arange(-32, 33, dtype=np.float32) * (np.float32(np.pi) * np.float32(0.25))
    adjacent = np.stack([np.nextafter(base, np.float32(delta)) for delta in [-1e4, 1e4]])
    samples = np.stack([adjacent[0], base, adjacent[1]], axis=1).ravel()
    x = wp.array(np.concatenate((np.array([-0., 0., -8192., 8192.], dtype=np.float32), samples)),
                 requires_grad=True)
    y = wp.empty_like(x, requires_grad=True)
    with wp.Tape() as tape:
        wp.launch(sine, dim=len(x), inputs=[x], outputs=[y])
    tape.backward(grads={y: wp.ones_like(y)})
    grid = wp.array(np.array([-np.inf, -2., -1., -0., 0., 1., 2., np.inf], dtype=np.float32))
    polar = wp.empty(64, dtype=wp.float32)
    wp.launch(axes, dim=64, inputs=[grid], outputs=[polar])
    out = wp.empty((65, 3), dtype=wp.float32)
    wp.launch(unit, dim=65, inputs=[wp.array(np.arange(-32, 33, dtype=np.float32) / 32)], outputs=[out])
    return {"sin.sweep": y.numpy(), "sin.grad": x.grad.numpy(), "atan2.axes": polar.numpy(),
            "asin.sweep": out.numpy()[:, 0], "acos.sweep": out.numpy()[:, 1], "tanh.sweep": out.numpy()[:, 2]}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("files", nargs="*", type=Path, help="Compare Parallix CPU reference files")
    parser.add_argument("--output", type=Path, help="Write every Warp reference word")
    args = parser.parse_args()
    if wp.__version__ != "1.20.1":
        raise ValueError("Requires Warp 1.20.1")
    if not args.files and not args.output:
        parser.error("Specify --output or a CPU reference file")
    wp.set_device("cpu")
    expected = sweep()
    if args.output:
        with args.output.open("x", encoding="ascii") as stream:
            for name, values in expected.items():
                print(name, *(f"{word:08x}" for word in values.view("<u4")), file=stream)
    unequal = 0
    for file in args.files:
        rows = {name: [] for name in expected}
        with file.open() as stream:
            for line in stream:
                name, *words = line.split()
                if name in rows:
                    rows[name].extend(int(word, 16) for word in words)
        for name, original in expected.items():
            count = sum(x != y for x, y in zip(rows[name], original.view("<u4"), strict=True))
            print(file.name, name, count, "/", len(original), "unequal")
            unequal += count
    return int(unequal != 0)


if __name__ == "__main__":
    raise SystemExit(main())
