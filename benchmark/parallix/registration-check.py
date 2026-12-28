"""Check pinned sample registrations against actual Warp 1.20.1 CPU overload resolution."""

import csv
from pathlib import Path
import sys

import warp as wp


def verify(generator, stream, labels, count):
    """Capture successful choices of the original compiler on an uncached fixed-sample run."""
    from warp._src.codegen import Adjoint
    from warp._src.context import builtin_functions

    with Path(__file__).with_name("warp-samples.csv").open(encoding="utf-8") as source:
        mapped = {(row["symbol"], int(row["ordinal"])) for row in csv.DictReader(source)
                  if row["label"].startswith(labels)}
    names = {name[5:] for name, _ in mapped}
    code = Adjoint.resolve_func.__code__
    resolved = set()

    def record(frame, event, value):
        if (event == "return" and frame.f_code is code and value is not None
                and value.key in names):
            overloads = builtin_functions[value.key].overloads
            parent = value.generic_parent if value.generic_parent is not None else value
            resolved.add((f"warp.{value.key}", overloads.index(parent)))

    # Do not credit a registration merely because its declared input
    # type matches. Earlier overloads may shadow it, including for fixed arrays.
    previous = sys.getprofile()
    cache = wp.config.cache_kernels
    try:
        wp.config.cache_kernels = False
        sys.setprofile(record)
        generator(stream)
    finally:
        sys.setprofile(previous)
        wp.config.cache_kernels = cache
    if len(resolved) != count or resolved != mapped:
        raise ValueError(f"Expected {count} registrations, got {len(resolved)}, "
                         f"difference {sorted(resolved ^ mapped)}")
    print(f"Confirmed {len(resolved)} Warp registrations for {labels}")

