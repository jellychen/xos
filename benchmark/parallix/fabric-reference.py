"""Exercise real Warp Fabric buckets, indirect rows and physical storage on CPU."""

import argparse
import csv
from pathlib import Path
import sys

import numpy as np
import warp as wp


LANES = 37
INDICES = (wp.int16, wp.int32, wp.int64, wp.int8, wp.uint16, wp.uint32, wp.uint64, wp.uint8)
OPS = (wp.atomic_add, wp.atomic_sub, wp.atomic_min, wp.atomic_max, wp.atomic_and,
       wp.atomic_or, wp.atomic_xor, wp.atomic_exch, wp.atomic_cas)
BUCKETS = ((87, 1), (4, 3), (15, 0), (74, 10), (42, 4), (12, 18), (109, 1))


def probe(idx_type, rows, dtype):
    """Record old and new values separately for direct and permuted accesses."""
    rank = 2 if rows else 1

    @wp.kernel(enable_backward=False, module="unique")
    def execute(a: wp.fabricarray(dtype=dtype, ndim=rank),
                b: wp.indexedfabricarray(dtype=dtype, ndim=rank),
                result: wp.array2d[dtype]):
        t = wp.tid()
        i = idx_type(t)
        j = idx_type(t % 3)
        k = idx_type(((t * 17 + 9) % LANES) % 3)
        for s in range(wp.static(len(OPS))):
            v = dtype((t + 11) * (s + 3) * (1 - 2 * (s % 2)))
            match = dtype((t + 11) * -10 + t % 2)
            if wp.static(rows):
                if wp.static(s == 8):
                    result[t, 4 * s] = wp.atomic_cas(a, i, j, match, v)
                    result[t, 4 * s + 2] = wp.atomic_cas(b, i, k, match, v)
                else:
                    result[t, 4 * s] = wp.static(OPS[s])(a, i, j, v)
                    result[t, 4 * s + 2] = wp.static(OPS[s])(b, i, k, v)
                result[t, 4 * s + 1] = a[i, j]
                result[t, 4 * s + 3] = b[i, k]
            else:
                if wp.static(s == 8):
                    result[t, 4 * s] = wp.atomic_cas(a, i, match, v)
                    result[t, 4 * s + 2] = wp.atomic_cas(b, i, match, v)
                else:
                    result[t, 4 * s] = wp.static(OPS[s])(a, i, v)
                    result[t, 4 * s + 2] = wp.static(OPS[s])(b, i, v)
                result[t, 4 * s + 1] = a[i]
                result[t, 4 * s + 3] = b[i]

    return execute


def fabric(data, rows):
    """Keep owners alive while Warp dereferences the segmented pointer interface."""
    kind = "f4" if data.dtype == wp.float32 else "i4" if rows else "u4"
    attribute = {"type": (True, kind, 1, int(rows), ""), "access": 2,
                 "counts": [size for _, size in BUCKETS]}
    owners = [data]
    if rows:
        pointers = wp.array([data.ptr + 12 * (LANES - 1 - i) for i in range(LANES)], dtype=wp.uint64)
        lengths = wp.array([1 + i % 3 for i in range(LANES)], dtype=wp.uint64)
        owners.extend([pointers, lengths])
        starts = np.cumsum([0] + attribute["counts"][:-1]).tolist()
        attribute["pointers"] = [pointers.ptr + 8 * i for i in starts]
        attribute["array_lengths"] = [lengths.ptr + 8 * i for i in starts]
    else:
        attribute["pointers"] = [data.ptr + 4 * offset for offset, _ in BUCKETS]
    interface = {"version": 1, "device": "cpu", "attribs": {"v": attribute}, "_ref": owners}
    return wp.fabricarray(data=interface, attrib="v"), owners


@wp.kernel(enable_backward=False)
def update(a: wp.fabricarray[float], b: wp.indexedfabricarray[float], result: wp.array2d[float]):
    t = wp.tid()
    x = float(t - 19) * 0.125
    a[t] = a[t] + x
    result[t, 0] = a[t]
    result[t, 1] = wp.atomic_add(a, t, 0.25)
    result[t, 2] = wp.atomic_sub(a, t, 0.5)
    result[t, 3] = wp.atomic_min(a, t, -x)
    result[t, 4] = wp.atomic_max(a, t, x)
    result[t, 5] = wp.atomic_exch(a, t, -x)
    result[t, 6] = wp.atomic_cas(a, t, -x, x)
    result[t, 7] = a[t]
    # Only the final sum is deterministic for repeated indices.
    wp.atomic_add(b, t % 5, 0.125)


def fixed_words(stream, programs):
    """Report all storage including holes untouched by the kernel."""
    order = wp.array((np.arange(LANES, dtype=np.int32) * 17 + 9) % LANES)
    for g, kernel in enumerate(programs):
        rows = g == len(INDICES)
        words = np.arange(LANES * 3, dtype=np.int32 if rows else np.uint32)
        a, b = wp.array(words + 100), wp.array(words + 200)
        direct, keep_a = fabric(a, rows)
        source, keep_b = fabric(b, rows)
        indexed = wp.indexedfabricarray(source, order)
        output = wp.empty((LANES, 36), dtype=a.dtype)
        wp.launch(kernel, dim=LANES, inputs=[direct, indexed, output])
        raw = np.column_stack((output.numpy(), a.numpy().reshape(LANES, 3), b.numpy().reshape(LANES, 3)))
        np.savetxt(stream, raw.view(np.uint32), fmt="%u")

    values = np.arange(LANES * 3, dtype=np.float32) * 0.0625
    a, b = wp.array(values), wp.array(-values)
    direct, keep_a = fabric(a, False)
    source, keep_b = fabric(b, False)
    order = wp.array([0, 36, 4, 4, 1], dtype=wp.int32)
    output = wp.empty((LANES, 8), dtype=float)
    wp.launch(update, dim=LANES, inputs=[direct, wp.indexedfabricarray(source, order), output])
    raw = np.column_stack((output.numpy(), a.numpy().reshape(LANES, 3), b.numpy().reshape(LANES, 3)))
    np.savetxt(stream, raw.view(np.uint32), fmt="%u")


def programs():
    """Construct each program in its own module to isolate actual overload choices."""
    for kind in INDICES:
        yield probe(kind, False, wp.uint32)
    yield probe(wp.int32, True, wp.int32)


def verify(stream):
    """Require the exact operation, signature, and result pair for every typed program."""
    from warp._src.codegen import Adjoint
    from warp._src.context import builtin_functions

    with Path(__file__).with_name("warp-samples.csv").open(encoding="utf-8") as source:
        rows = [row for row in csv.DictReader(source) if row["label"].startswith("fabric.")]
    mapped = {(row["label"], row["columns"]): (row["symbol"][5:], int(row["ordinal"])) for row in rows}
    if len(mapped) != 162 or len(rows) != len(mapped) or len(set(mapped.values())) != len(mapped):
        raise ValueError("Invalid Fabric sample count or repeated registration")
    labels = [f"fabric.{index.__name__}" for index in INDICES] + ["fabric.rows"]
    code = Adjoint.resolve_func.__code__
    selected = []

    def record(frame, event, value):
        if event == "return" and frame.f_code is code and value and value.key.startswith("atomic_"):
            selected.append((value.key, builtin_functions[value.key].overloads.index(value)))

    def checked():
        for label, kernel in zip(labels, programs(), strict=True):
            selected.clear()
            yield kernel
            # Each operation occurs first at the direct and then at the mapped view.
            expected = [mapped[label, f"{i} {i + 1}"] for i in range(0, 36, 2)]
            if selected != expected:
                raise ValueError(f"{label} expected {expected}, selected {selected}")

    profile, cache = sys.getprofile(), wp.config.cache_kernels
    try:
        wp.config.cache_kernels = False
        sys.setprofile(record)
        fixed_words(stream, checked())
    finally:
        sys.setprofile(profile)
        wp.config.cache_kernels = cache
    print(f"Confirmed {len(mapped)} Warp registrations for Fabric arrays across {len(labels)} programs")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, default=Path(__file__).with_suffix(".txt"))
    parser.add_argument("--check-overloads", action="store_true")
    args = parser.parse_args()
    if wp.__version__ != "1.20.1":
        raise RuntimeError("Use warp-lang 1.20.1 for the reference")
    with wp.ScopedDevice("cpu"), args.output.open("w", encoding="ascii") as stream:
        if args.check_overloads:
            verify(stream)
        else:
            fixed_words(stream, programs())


if __name__ == "__main__":
    main()

