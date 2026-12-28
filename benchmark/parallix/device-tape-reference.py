"""Generate resident forward and reverse results with Warp CPU 1.20.1."""

from pathlib import Path

import numpy as np
import warp as wp


@wp.kernel
def product(x: wp.array(dtype=float), y: wp.array(dtype=float), z: wp.array(dtype=float)):
    i = wp.tid()
    z[i] = x[i] * y[i] + 0.125


@wp.kernel
def square(x: wp.array(dtype=float), z: wp.array(dtype=float)):
    i = wp.tid()
    v = x[i]
    z[i] = v * v


@wp.kernel
def branch(x: wp.array(dtype=float), y: wp.array(dtype=float), z: wp.array(dtype=float)):
    i = wp.tid()
    z[i] = x[i] * 0.375 - y[i]


@wp.kernel
def join(x: wp.array(dtype=float), y: wp.array(dtype=float), z: wp.array(dtype=float)):
    i = wp.tid()
    a = x[i]
    b = y[i]
    z[i] = (a + b) * b


@wp.kernel
def first(x: wp.array(dtype=float), z: wp.array(dtype=float)):
    i = wp.tid()
    v = x[i]
    z[i] = v * v + wp.sin(v)


@wp.kernel
def second(x: wp.array(dtype=float), z: wp.array(dtype=float)):
    i = wp.tid()
    v = x[i]
    z[i] = v * v + 0.5 * v


def generate():
    if wp.__version__ != "1.20.1":
        raise RuntimeError("Expected Warp 1.20.1")
    with wp.ScopedDevice("cpu"):
        count = 257
        lanes = np.arange(count)
        data = ((lanes * 37 % 263 - 131) / 59).astype(np.float32)
        scale = ((lanes * 19 % 251 - 125) / 43).astype(np.float32)
        weights = ((lanes * 13 % 79 - 39) / 17).astype(np.float32)
        for seed in (weights, np.ones_like(weights)):
            x = wp.array(data, requires_grad=True)
            y = wp.array(scale, requires_grad=True)
            p, q, r, out = [wp.zeros_like(x) for _ in range(4)]
            with wp.Tape() as tape:
                wp.launch(product, count, inputs=[x, y], outputs=[p])
                wp.launch(square, count, inputs=[p], outputs=[q])
                wp.launch(branch, count, inputs=[p, y], outputs=[r])
                wp.launch(join, count, inputs=[q, r], outputs=[out])
            tape.backward(grads={out: wp.array(seed)})
            # Warp consumes the adjoint of an intermediate store. Run the
            # suffix separately with p as an independent differentiable input.
            leaf = wp.array(p.numpy().copy(), requires_grad=True)
            other = wp.array(scale, requires_grad=True)
            left, right, result = [wp.zeros_like(leaf) for _ in range(3)]
            with wp.Tape() as suffix:
                wp.launch(square, count, inputs=[leaf], outputs=[left])
                wp.launch(branch, count, inputs=[leaf, other], outputs=[right])
                wp.launch(join, count, inputs=[left, right], outputs=[result])
            suffix.backward(grads={result: wp.array(seed)})
            if not np.array_equal(result.numpy().view(np.uint32), out.numpy().view(np.uint32)):
                raise RuntimeError("Separate suffix changed a primal")
            for array in (out, x.grad, y.grad, leaf.grad):
                yield from array.numpy().view(np.uint32)

        # The terminal output contributes to two seeded intermediates.
        # Initialize all three before replaying their shared ancestor once.
        for seeds in ((data, scale, weights), (np.ones_like(weights),) * 3):
            x = wp.array(data, requires_grad=True)
            y = wp.array(scale, requires_grad=True)
            p, q, r, out = [wp.zeros_like(x) for _ in range(4)]
            with wp.Tape() as tape:
                wp.launch(product, count, inputs=[x, y], outputs=[p])
                wp.launch(square, count, inputs=[p], outputs=[q])
                wp.launch(branch, count, inputs=[p, y], outputs=[r])
                wp.launch(join, count, inputs=[q, r], outputs=[out])
            tape.backward(grads={q: wp.array(seeds[0].copy()), r: wp.array(seeds[1].copy()),
                                 out: wp.array(seeds[2].copy())})
            for array in (x.grad, y.grad):
                yield from array.numpy().view(np.uint32)

        for seed in ([1.0] * 5, [0.0, 1.0, 2.0, 3.0, -1.0]):
            x = wp.array([-1.5, -0.25, 0.0, 0.5, 1.25], dtype=float, requires_grad=True)
            y, out = wp.zeros_like(x), wp.zeros_like(x)
            with wp.Tape() as tape:
                wp.launch(first, 5, inputs=[x], outputs=[y])
                wp.launch(second, 5, inputs=[y], outputs=[out])
            tape.backward(grads={out: wp.array(seed, dtype=float)})
            for array in (out, x.grad):
                yield from array.numpy().view(np.uint32)


if __name__ == "__main__":
    words = list(generate())
    if len(words) != 3104:
        raise RuntimeError("Unexpected reference length")
    Path(__file__).with_suffix(".txt").write_text(
        "".join(f"{int(word):08x}\n" for word in words), encoding="ascii"
    )
