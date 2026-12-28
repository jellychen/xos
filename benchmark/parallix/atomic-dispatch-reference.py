"""Compare direct selection of registered Warp 1.20.1 atomic functions with public dispatch."""

import argparse
from pathlib import Path
import runpy
import sys

import numpy as np
import warp as wp
from warp._src.codegen import Adjoint
from warp._src.context import builtin_functions, pack_arg

HERE = Path(__file__).resolve().parent
LAYOUT = runpy.run_path(str(HERE / "atomic-dispatch-layout.py"))
FABRIC = runpy.run_path(str(HERE / "fabric-reference.py"))
OPS, LANES = LAYOUT["OPS"], LAYOUT["LANES"]


def functions(ordinal, public):
    """Use actual Function objects. Never change the registry or mutate its overload lists."""
    result = []
    for name in OPS:
        group = builtin_functions[name]
        chosen = group if public else group.overloads[ordinal]
        if not public and (len(chosen.overloads) != 1 or chosen.overloads[0] is not chosen):
            raise RuntimeError("Expected an individually callable Warp overload")
        result.append(chosen)
    return tuple(result)


def integer_kernel(case, public):
    """Record all nine old/new pairs plus every private element or physical backing word."""
    label, ordinal, family, rank, dtype, _ = case
    local = family == "fixedarray"
    view = wp.array if local else getattr(wp, family)
    cast_coord = getattr(wp, dtype)
    signed = dtype.startswith("int")
    cells = 3 << (rank - 1)
    ops = functions(ordinal, public)

    @wp.kernel(module="unique", enable_backward=False)
    def update(src: wp.array2d[wp.uint32], dest: view(dtype=wp.uint32), out: wp.array2d[wp.uint32]):
        t = wp.tid()
        if wp.static(local):
            if wp.static(rank == 1):
                a = wp.zeros(shape=3, dtype=wp.uint32)
            elif wp.static(rank == 2):
                a = wp.zeros(shape=(3, 2), dtype=wp.uint32)
            elif wp.static(rank == 3):
                a = wp.zeros(shape=(3, 2, 2), dtype=wp.uint32)
            else:
                a = wp.zeros(shape=(3, 2, 2, 2), dtype=wp.uint32)
            i = cast_coord(t % 3)
            if wp.static(signed):
                if t % 2 == 1:
                    i = cast_coord(t % 3 - 3)
        else:
            a = dest
            i = cast_coord(t)
        j = cast_coord(t % 2)
        k = cast_coord((t // 2) % 2)
        l = cast_coord((t // 4) % 2)
        init = src[t, 0] ^ wp.uint32(wp.static(ordinal))
        if wp.static(rank == 1):
            a[i] = init
        elif wp.static(rank == 2):
            a[i, j] = init
        elif wp.static(rank == 3):
            a[i, j, k] = init
        else:
            a[i, j, k, l] = init
        match = src[t, 8] ^ wp.uint32(t % 2)
        for s in range(wp.static(len(ops))):
            v = src[t, s + 1]
            if wp.static(rank == 1):
                if wp.static(s == 8):
                    out[t, s * 2] = wp.static(ops[s])(a, i, match, v)
                else:
                    out[t, s * 2] = wp.static(ops[s])(a, i, v)
                out[t, s * 2 + 1] = a[i]
            elif wp.static(rank == 2):
                if wp.static(s == 8):
                    out[t, s * 2] = wp.static(ops[s])(a, i, j, match, v)
                else:
                    out[t, s * 2] = wp.static(ops[s])(a, i, j, v)
                out[t, s * 2 + 1] = a[i, j]
            elif wp.static(rank == 3):
                if wp.static(s == 8):
                    out[t, s * 2] = wp.static(ops[s])(a, i, j, k, match, v)
                else:
                    out[t, s * 2] = wp.static(ops[s])(a, i, j, k, v)
                out[t, s * 2 + 1] = a[i, j, k]
            else:
                if wp.static(s == 8):
                    out[t, s * 2] = wp.static(ops[s])(a, i, j, k, l, match, v)
                else:
                    out[t, s * 2] = wp.static(ops[s])(a, i, j, k, l, v)
                out[t, s * 2 + 1] = a[i, j, k, l]
        if wp.static(local):
            for p in range(wp.static(cells)):
                if wp.static(rank == 1):
                    out[t, 18 + p] = a[p]
                elif wp.static(rank == 2):
                    out[t, 18 + p] = a[p // 2, p % 2]
                elif wp.static(rank == 3):
                    out[t, 18 + p] = a[p // 4, (p // 2) % 2, p % 2]
                else:
                    out[t, 18 + p] = a[p // 8, (p // 4) % 2, (p // 2) % 2, p % 2]

    return update


def floating_kernel(case, public):
    """The old value has a distinct seed. A separate live branch controls the mixed sweep."""
    label, ordinal, family, rank, dtype, name = case
    local = family == "fixedarray"
    view = wp.array if local else getattr(wp, family)
    cast_coord = getattr(wp, dtype)
    signed = dtype.startswith("int")
    fn = functions(ordinal, public)[OPS.index(name)]

    @wp.kernel(module="unique")
    def update(x: wp.array[float], dest: view(dtype=wp.float32), initial: wp.array[float],
               old: wp.array[float], after: wp.array[float], control: wp.array[float]):
        t = wp.tid()
        v = x[t] * 2.0
        if wp.static(local):
            if wp.static(rank == 1):
                a = wp.zeros(shape=3, dtype=wp.float32)
            elif wp.static(rank == 2):
                a = wp.zeros(shape=(3, 2), dtype=wp.float32)
            elif wp.static(rank == 3):
                a = wp.zeros(shape=(3, 2, 2), dtype=wp.float32)
            else:
                a = wp.zeros(shape=(3, 2, 2, 2), dtype=wp.float32)
            i = cast_coord(t % 3)
            if wp.static(signed):
                if t % 2 == 1:
                    i = cast_coord(t % 3 - 3)
            j = cast_coord(t % 2)
            k = cast_coord((t // 2) % 2)
            l = cast_coord((t // 4) % 2)
            if wp.static(rank == 1):
                a[i] = initial[t]
                old[t] = wp.static(fn)(a, i, v)
                after[t] = a[i]
            elif wp.static(rank == 2):
                a[i, j] = initial[t]
                old[t] = wp.static(fn)(a, i, j, v)
                after[t] = a[i, j]
            elif wp.static(rank == 3):
                a[i, j, k] = initial[t]
                old[t] = wp.static(fn)(a, i, j, k, v)
                after[t] = a[i, j, k]
            else:
                a[i, j, k, l] = initial[t]
                old[t] = wp.static(fn)(a, i, j, k, l, v)
                after[t] = a[i, j, k, l]
        else:
            old[t] = wp.static(fn)(dest, cast_coord(t), v)
        control[t] = x[t] * wp.static(float(ordinal + 1))

    return update


def compile_case(case, public):
    """Trace actual resolution, including overload identity, before allowing a CPU launch."""
    label, ordinal, family, rank, dtype, op = case
    selections = []

    def capture(frame, event, result):
        if event == "return" and frame.f_code is Adjoint.resolve_func.__code__ and result and result.key in OPS:
            position = builtin_functions[result.key].overloads.index(result)
            if result is not builtin_functions[result.key].overloads[position]:
                raise ValueError("Unexpected Warp function identity")
            selections.append((result.key, position))

    previous = sys.getprofile()
    try:
        sys.setprofile(capture)
        kernel = floating_kernel(case, public) if op else integer_kernel(case, public)
        wp.load_module(module=kernel.module, device="cpu")
    finally:
        sys.setprofile(previous)

    # A normal call with fixedarray binds its array parent. The Int fallback
    # in each rank-one family loses to the concrete scalar index.
    natural = ordinal - 7 if ordinal < 48 else ordinal - 48 if ordinal != 56 else 1
    expected = [(name, natural if public else ordinal) for name in ([op] if op else OPS)]
    if selections not in (expected, expected * 2):
        raise ValueError(f"{label} resolutions {selections}, expected {expected}")
    print("Verified", label, *[f"{key}:{slot}" for key, slot in expected], flush=True)
    return kernel


def as_view(data, family):
    """Retain all owners of the permuted or segmented physical allocation."""
    if family in ("fixedarray", "array"):
        return data, [data]
    order = wp.array((np.arange(LANES, dtype=np.int32) * 17 + 9) % LANES)
    if family == "indexedarray":
        return wp.indexedarray(data, [order]), [data, order]
    view, owners = FABRIC["fabric"](data, False)
    if family == "fabricarray":
        return view, owners
    return wp.indexedfabricarray(view, order), [view, order, *owners]


def words(case, kernel, rng, size):
    """Alternate CAS hits and misses, including full unsigned arithmetic and wraparound."""
    _, ordinal, family, rank, _, _ = case
    src = rng.integers(0, 2**32, (LANES, 10), dtype="u4")
    src[0, :3] = [0xffffffff ^ ordinal, 1, 1]
    src[1, :3] = [ordinal, 0xffffffff, 0xffffffff]
    initial = rng.integers(0, 2**32, size, dtype="u4")
    storage = wp.array(initial.copy())
    dest, owners = as_view(storage, family)
    cells = 3 << (rank - 1) if family == "fixedarray" else 0
    output = wp.empty((LANES, 18 + cells), dtype=wp.uint32)
    wp.launch(kernel, dim=LANES, inputs=[wp.array(src), dest], outputs=[output])
    trace = output.numpy()
    np.testing.assert_array_equal(trace[:, 16], src[:, 8])
    np.testing.assert_array_equal(trace[::2, 17], src[::2, 9])
    np.testing.assert_array_equal(trace[1::2, 17], src[1::2, 8])
    return [src, trace] if cells else [src, initial, trace, storage.numpy()]


def floating(case, kernel, rng, size):
    """Supply actual nonzero cotangents at both shared and local destination addresses."""
    _, ordinal, family, rank, _, op = case
    local = family == "fixedarray"
    taped = family in ("array", "fixedarray")
    values = rng.integers(-32, 33, LANES).astype("f") / 8
    values[:6] = [0., -0., -2., 2., 1., -1.]
    initial = rng.integers(-64, 65, size).astype("f") / 8
    initial[:6] = [1., -1., 1., -1., 2., -2.]
    seeds = (rng.integers(-31, 32, size) * 2 + 1).astype("f") / 16
    x = wp.array(values, requires_grad=True)
    storage = wp.array(initial.copy(), requires_grad=family == "array")
    dest, owners = as_view(storage, family)
    old, after, control = (wp.zeros_like(x) for _ in range(3))
    inputs = [x, dest, wp.array(initial.copy())]
    outputs = [old, after, control]
    if taped:
        with wp.Tape() as tape:
            wp.launch(kernel, dim=LANES, inputs=inputs, outputs=outputs)
    else:
        wp.launch(kernel, dim=LANES, inputs=inputs, outputs=outputs)
    result = after.numpy().copy() if local else storage.numpy().copy()
    np.testing.assert_array_equal(control.numpy(), values * (ordinal + 1))
    echo = seeds.copy()
    if not taped:
        # Public Tape cannot bind a view adjoint. Use the exact descriptor
        # type with separate storage, and observe its data with a zero update.
        weights = wp.array(seeds.copy())
        view, keep = as_view(weights, family)
        observed = wp.zeros_like(x)
        wp.launch(kernel, dim=LANES, inputs=[wp.zeros_like(x), view, inputs[2]],
                  outputs=[observed, wp.zeros_like(x), wp.zeros_like(x)])
        echo = observed.numpy().copy()
        annotation = kernel.adj.args[1].type
        typed = pack_arg(kernel, annotation, "dest", view, "cpu")
        empty = pack_arg(kernel, annotation, "dest", None, "cpu", adjoint=True)
        if type(typed) is not type(empty) or type(typed) is not type(dest.__ctype__()):
            raise ValueError("Unexpected descriptor for the explicit atomic reverse launch")

    gradients = []
    for live in (False, True):
        old_seed = wp.array(echo * (-5. if live else 7.))
        control_seed = wp.array(echo.copy()) if live else wp.zeros_like(x)
        if taped:
            tape.zero()
            tape.backward(grads={old: old_seed, control: control_seed,
                                 after if local else storage: wp.array(seeds.copy())})
            dx = x.grad
        else:
            dx = wp.zeros_like(x)
            cmd = wp.launch(kernel, dim=LANES, inputs=inputs, outputs=outputs, adjoint=True,
                            adj_inputs=[dx, None, None], adj_outputs=[old_seed, None, control_seed],
                            record_cmd=True)
            cmd.set_param_at_index_from_ctype(1, typed, adjoint=True)
            cmd.launch()
            np.testing.assert_array_equal(weights.numpy(), seeds)
        gradients.append(dx.numpy().copy())
        np.testing.assert_array_equal(after.numpy() if local else storage.numpy(), result)
    np.testing.assert_array_equal(gradients[1] - gradients[0], echo * (ordinal + 1))
    if not taped:
        np.testing.assert_array_equal(gradients[0], 0.)
    elif op in OPS[2:4]:
        # Mutable stores are skipped when Warp reconstructs local arrays.
        winner = values * 2 == (0. if local else result)
        np.testing.assert_array_equal(gradients[0], np.where(winner, 2 * seeds, 0.))
    else:
        np.testing.assert_array_equal(gradients[0], seeds * (2 if op == OPS[0] else -2))
    return [values, initial, seeds, old.numpy(), result, echo, *gradients]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    parser.add_argument("--seed", type=int, default=LAYOUT["SEED"])
    parser.add_argument("--public", action="store_true", help="Independently trace normal overload resolution")
    args = parser.parse_args()
    if wp.__version__ != "1.20.1" or sys.byteorder != "little" or not 0 <= args.seed < 2**32:
        parser.error("Requires little-endian Warp 1.20.1 and a uint32 seed")
    wp.config.cache_kernels = False
    with wp.ScopedDevice("cpu"), args.output.open("x", encoding="ascii") as stream:
        for case in LAYOUT["programs"]():
            label, _, family, _, _, op = case
            kernel = compile_case(case, args.public)
            rng = np.random.default_rng([args.seed, *label.encode("ascii")])
            size = LANES * (3 if "fabric" in family else 1)
            blocks = (floating if op else words)(case, kernel, rng, size)
            row = np.concatenate([x.ravel().view("<u4") for x in blocks])
            if len(row) != sum(LAYOUT["sizes"](case)):
                raise ValueError(f"Changed fixture shape for {label}")
            print(label, args.seed, *row, file=stream)
    LAYOUT["decode"](args.output.read_bytes(), args.seed)


if __name__ == "__main__":
    main()
