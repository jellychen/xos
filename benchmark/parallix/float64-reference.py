"""Record raw binary64 results and independent input derivatives using NVIDIA Warp CPU."""

import argparse
from pathlib import Path
import runpy

import numpy as np
import warp as wp


LANES = 37
OPS = ("add sub mul div floordiv mod "
       "neg pos abs ceil clamp copysign "
       "degrees floor frac lerp max min "
       "nonzero radians rint round sign smoothstep "
       "sqrt step trunc value isfinite isinf "
       "isnan ").split()
GRAD = ("add sub mul div mod neg "
        "pos abs clamp copysign degrees lerp "
        "max min radians smoothstep sqrt value ").split()


@wp.kernel(enable_backward=False)
def forward(data: wp.array2d[wp.float64], out: wp.array2d[wp.float64]):
    i = wp.tid()
    x = data[i, 0]
    y = data[i, 1]
    t = data[i, 2]
    out[i, 0] = x + y
    out[i, 1] = x - y
    out[i, 2] = x * y
    out[i, 3] = x / y
    out[i, 4] = x // y
    out[i, 5] = x % y
    out[i, 6] = -x
    out[i, 7] = +x
    out[i, 8] = wp.abs(x)
    out[i, 9] = wp.ceil(x)
    out[i, 10] = wp.clamp(x, t, y)
    out[i, 11] = wp.copysign(x, y)
    out[i, 12] = wp.degrees(x)
    out[i, 13] = wp.floor(x)
    out[i, 14] = wp.frac(x)
    out[i, 15] = wp.lerp(x, y, t)
    out[i, 16] = wp.max(x, y)
    out[i, 17] = wp.min(x, y)
    out[i, 18] = wp.nonzero(x)
    out[i, 19] = wp.radians(x)
    out[i, 20] = wp.rint(x)
    out[i, 21] = wp.round(x)
    out[i, 22] = wp.sign(x)
    out[i, 23] = wp.smoothstep(t, y, x)
    out[i, 24] = wp.sqrt(x)
    out[i, 25] = wp.step(x)
    out[i, 26] = wp.trunc(x)
    out[i, 27] = wp.value(x)
    out[i, 28] = wp.float64(wp.isfinite(x))
    out[i, 29] = wp.float64(wp.isinf(x))
    out[i, 30] = wp.float64(wp.isnan(x))


@wp.kernel
def reverse(data: wp.array3d[wp.float64], out: wp.array2d[wp.float64]):
    i, j = wp.tid()
    x = data[i, j, 0]
    y = data[i, j, 1]
    t = data[i, j, 2]
    if j == 0:
        out[i, j] = x + y
    elif j == 1:
        out[i, j] = x - y
    elif j == 2:
        out[i, j] = x * y
    elif j == 3:
        out[i, j] = x / y
    elif j == 4:
        out[i, j] = x % y
    elif j == 5:
        out[i, j] = -x
    elif j == 6:
        out[i, j] = +x
    elif j == 7:
        out[i, j] = wp.abs(x)
    elif j == 8:
        out[i, j] = wp.clamp(x, t, y)
    elif j == 9:
        out[i, j] = wp.copysign(x, y)
    elif j == 10:
        out[i, j] = wp.degrees(x)
    elif j == 11:
        out[i, j] = wp.lerp(x, y, t)
    elif j == 12:
        out[i, j] = wp.max(x, y)
    elif j == 13:
        out[i, j] = wp.min(x, y)
    elif j == 14:
        out[i, j] = wp.radians(x)
    elif j == 15:
        out[i, j] = wp.smoothstep(t, y, x)
    elif j == 16:
        out[i, j] = wp.sqrt(x)
    elif j == 17:
        out[i, j] = wp.value(x)


def generate(stream):
    """Include exact ties, subnormal boundaries, cancellation and extreme exponent gaps."""
    rng = np.random.default_rng(4328462)
    data = rng.uniform([-3, 0.75, -1], [3, 3, 0.25], (LANES, 3)).astype("<f8")
    inf, top = np.inf, np.finfo("f8").max
    tiny = np.finfo("f8").tiny
    sub = np.nextafter(0., 1.)
    pairs = [(0., -0.), (-0., 0.), (-0., -2.), (1., -0.), (inf, inf), (-inf, inf),
             (1., -inf), (-inf, -3.), (sub, 2.), (-sub, sub), (tiny, -sub), (tiny, 3.),
             (tiny - sub, tiny), (top, sub), (-top, -top), (top, 2.), (0.5, 0.5),
             (-0.5, 0.25), (1.5, 1.5), (-2.5, 3.), (np.nextafter(0.5, 0.), 1.),
             (2.**52 - 0.5, 2.**52), (1., 2.**-53), (np.nextafter(1., 2.), 2.**-53)]
    data[:len(pairs), :2] = pairs
    data.view("<u8")[24:27, 0] = [0x7ff8000000000042, 0xfff0000000000001, 0x7ff0000000000043]
    data.view("<u8")[26:28, 1] = [0xfff800000000002a, 0x7ff000000000002b]
    data[28:32, 0] = [-0.25, 0.25, 0.5, 1.]
    data[28:32, 1] = 1.
    data[28:32, 2] = 0.25
    seed = rng.uniform(-1.5, 1.5, LANES).astype("<f8")
    output = wp.empty((LANES, len(OPS)), dtype=wp.float64)
    wp.launch(forward, dim=LANES, inputs=[wp.array(data)], outputs=[output])
    expected = output.numpy().view("<u8")
    leaves = wp.array(np.repeat(data[:, None, :], len(GRAD), axis=1), requires_grad=True)
    partials = wp.empty((LANES, len(GRAD)), dtype=wp.float64, requires_grad=True)
    with wp.Tape() as tape:
        wp.launch(reverse, dim=partials.shape, inputs=[leaves], outputs=[partials])
    tape.backward(grads={partials: wp.array(np.repeat(seed[:, None], len(GRAD), axis=1))})
    if not np.array_equal(expected[:, [OPS.index(key) for key in GRAD]], partials.numpy().view("<u8")):
        raise ValueError("Warp forward and derivative kernels disagree")
    gradients = leaves.grad.numpy().view("<u8")
    for i, name in enumerate(OPS):
        columns = [data.view("<u8"), seed.view("<u8"), expected[:, i]]
        if name in GRAD:
            columns.append(gradients[:, GRAD.index(name)])
        np.savetxt(stream, np.column_stack(columns).view("<u4"), fmt="%u")


def main():
    """Allow an independent rebuild without overwriting the checked-in samples."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check-overloads", action="store_true")
    parser.add_argument("--output", type=Path, default=Path(__file__).with_suffix(".txt"))
    args = parser.parse_args()
    if wp.__version__ != "1.20.1":
        raise RuntimeError("Use warp-lang 1.20.1 for the reference")
    with wp.ScopedDevice("cpu"), args.output.open("w", encoding="ascii") as stream:
        if args.check_overloads:
            verify = runpy.run_path(str(Path(__file__).with_name("registration-check.py")))["verify"]
            verify(generate, stream, "scalar64.", len(OPS))
        else:
            generate(stream)


if __name__ == "__main__":
    main()
