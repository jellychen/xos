"""Replay a branched, two-kernel FP32 tile tape in Warp 1.20.1 on CPU."""

import argparse
from pathlib import Path

import numpy as np
import warp as wp


@wp.kernel
def product(x: wp.array3d(dtype=float), y: wp.array3d(dtype=float), p: wp.array3d(dtype=float)):
    g = wp.tid()
    a = wp.tile_load(x[g], shape=(8, 8))
    b = wp.tile_load(y[g], shape=(8, 8))
    wp.tile_store(p[g], wp.tile_transpose(a * b))


@wp.kernel
def branch(p: wp.array3d(dtype=float), x: wp.array3d(dtype=float), out: wp.array3d(dtype=float)):
    g = wp.tid()
    a = wp.tile_load(p[g], shape=(8, 8))
    b = wp.tile_load(x[g], shape=(8, 8))
    wp.tile_store(out[g], a * a + b)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--groups", type=int, default=5)
    parser.add_argument("--seed", type=int, default=29186572)
    args = parser.parse_args()
    if wp.__version__ != "1.20.1" or not 1 <= args.groups <= 4096 or not 0 <= args.seed < 2**32:
        raise ValueError("Expected Warp 1.20.1, 1..4096 groups and a uint32 seed")
    wp.init()
    wp.set_device("cpu")
    rng = np.random.default_rng(args.seed)
    data = rng.uniform(-3, 3, (3, args.groups, 8, 8)).astype("f")
    x, y = (wp.array(v, requires_grad=True) for v in data[:2])
    weights = wp.array(data[2])
    p = wp.zeros_like(x, requires_grad=True)
    out = wp.zeros_like(x, requires_grad=True)
    with wp.Tape() as tape:
        wp.launch_tiled(product, dim=args.groups, inputs=[x, y], outputs=[p], block_dim=64)
        wp.launch_tiled(branch, dim=args.groups, inputs=[p, x], outputs=[out], block_dim=64)
    tape.backward(grads={out: weights})
    # Warp consumes the intermediate adjoint at the first tile_store.
    # A requested derivative with respect to p is the second kernel's VJP.
    if np.any(p.grad.numpy().view("u4")):
        raise ValueError("Warp changed the lifetime of intermediate tile adjoints")
    leaf = wp.array(p.numpy(), requires_grad=True)
    constant = wp.array(data[0])
    isolated = wp.zeros_like(out, requires_grad=True)
    with wp.Tape() as local:
        wp.launch_tiled(branch, dim=args.groups, inputs=[leaf, constant], outputs=[isolated], block_dim=64)
    local.backward(grads={isolated: wp.array(data[2])})
    values = [x, y, weights, p, out, x.grad, y.grad, leaf.grad]
    columns = [v.numpy().ravel().view("u4") for v in values]
    with args.output.open("x", encoding="ascii") as stream:
        stream.write(f"{args.groups} {args.seed}\n")
        np.savetxt(stream, np.column_stack(columns), fmt="%u")


if __name__ == "__main__":
    main()
