"""Distinguish Warp's rank-3/4 Fabric declarations from native CPU implementations."""

import argparse
from pathlib import Path
import re
import subprocess
import sys

import warp as wp


OPS = (wp.atomic_add, wp.atomic_sub, wp.atomic_min, wp.atomic_max, wp.atomic_and,
       wp.atomic_or, wp.atomic_xor, wp.atomic_exch, wp.atomic_cas)


def compile_case(rank, indexed):
    """Compile only. Warp cannot represent these ranks with a physical Fabric descriptor."""
    from warp._src.codegen import Adjoint
    from warp._src.context import builtin_functions

    kind = wp.indexedfabricarray if indexed else wp.fabricarray
    expected = (46 if indexed else 34) + rank - 3
    selected = set()
    code = Adjoint.resolve_func.__code__

    def trace(frame, event, value):
        if event == "return" and frame.f_code is code and value and value.key.startswith("atomic_"):
            selected.add((value.key, builtin_functions[value.key].overloads.index(value)))

    @wp.kernel(enable_backward=False, module="unique")
    def check(a: kind(dtype=wp.uint32, ndim=rank)):
        for s in range(wp.static(len(OPS))):
            if wp.static(rank == 3):
                if wp.static(s == 8):
                    wp.atomic_cas(a, 0, 0, 0, wp.uint32(0), wp.uint32(1))
                else:
                    wp.static(OPS[s])(a, 0, 0, 0, wp.uint32(1))
            else:
                if wp.static(s == 8):
                    wp.atomic_cas(a, 0, 0, 0, 0, wp.uint32(0), wp.uint32(1))
                else:
                    wp.static(OPS[s])(a, 0, 0, 0, 0, wp.uint32(1))

    wp.config.cache_kernels = False
    previous = sys.getprofile()
    try:
        sys.setprofile(trace)
        wp.load_module(module=check.module, device="cpu")
    except Exception as error:
        if "CPU kernel build failed" not in str(error):
            raise
    else:
        raise RuntimeError("Native compilation succeeded, recheck the available ranks")
    finally:
        sys.setprofile(previous)
    if selected != {(op.key, expected) for op in OPS}:
        raise RuntimeError(f"Unexpected Warp resolution {selected}")
    print(f"Confirmed ordinal {expected}")


def main():
    if wp.__version__ != "1.20.1":
        raise RuntimeError("Use warp-lang 1.20.1 for the reference")
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--case", nargs=2, type=int, help=argparse.SUPPRESS)
    args = parser.parse_args()
    if args.case:
        wp.init()
        compile_case(*args.case)
        return

    # Native compiler diagnostics go to file descriptor 2 outside Python's stderr stream.
    for indexed, prefix in enumerate(("", "indexed")):
        for rank in (3, 4):
            case = subprocess.run([sys.executable, "-I", str(Path(__file__).resolve()), "--case",
                                   str(rank), str(indexed)], capture_output=True, text=True)
            ordinal = (46 if indexed else 34) + rank - 3
            messages = case.stderr + case.stdout
            blocks = re.split(r"error: no matching function for call to 'index'", messages)[1:]
            names = set()
            for block in blocks:
                match = re.search(r"'wp::(atomic_\w+)<wp::" + prefix + r"fabricarray_t,", block)
                if match:
                    names.add(match[1])
            if (case.returncode or f"Confirmed ordinal {ordinal}" not in messages
                    or names != {op.key for op in OPS}):
                print(messages, file=sys.stderr)
                raise RuntimeError("Unrecognized Warp diagnostic, inspect this compiler separately")
            print(f"{prefix}fabricarray rank {rank} ordinal {ordinal} missing native index() "
                  + " ".join(sorted(names)), flush=True)


if __name__ == "__main__":
    main()

