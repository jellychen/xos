"""Validate typed 64-lane tile observations without initializing any compute device."""

import csv
from functools import cache
from hashlib import sha256
from pathlib import Path
import runpy

HERE = Path(__file__).resolve().parent
VERIFY = runpy.run_path(str(HERE / "program-trace.py"))["verify_programs"]
TARGETS = {
    "copy": ("tile_load:1", "tile_store:1"),
    "sum": ("tile_sum:1",),
    "dot": ("tile_dot:0",),
    "broadcast": ("tile_broadcast:0",),
    "axpy": ("tile_axpy:0", "tile_extract:0"),
    "square": ("tile_map:0",),
    "mul": ("tile_map:1",),
    "triple": ("tile_map:2",),
    "transpose": ("tile_load:0", "tile_transpose:0", "tile_store:0"),
    "product": ("tile_matmul:1",),
    "accumulate": ("tile_matmul:0",),
    "compose": (),
    "eight": (),
    "dynamic": (),
    "shared_add": ("add:71",),
    "shared_sub": ("sub:71",),
    "shared_mul": ("mul:176",),
    "post_mul": ("mul:177",),
    "pre_mul": ("mul:178",),
    "shared_div": ("div:121",),
    "post_div": ("div:122",),
    "pre_div": ("div:123",),
    "shared_neg": ("neg:67",),
    "transfer": ("tile:0", "untile:0"),
    "extract2": ("tile_extract:1",),
    "extract3": ("tile_extract:2",),
    "extract4": ("tile_extract:3",),
    "reshape": ("tile_reshape:0", "tile_squeeze:0"),
    "assign": ("tile_assign:0",),
    "overlap": (),
    "axis": ("tile_sum:0",),
    "columns": (),
    "astype": ("tile_astype:0",),
    "indexed": ("tile_slice_indexed:0",),
    "indexed_load": ("tile_load_indexed:0",),
    "indexed_store": ("tile_store_indexed:0",),
    "scatter_add1": ("tile_scatter_add:0",),
    "scatter_add2": ("tile_scatter_add:1",),
    "scatter_add3": ("tile_scatter_add:2",),
    "scatter_add4": ("tile_scatter_add:3",),
    "scatter_masked1": ("tile_scatter_masked:0",),
    "scatter_masked2": ("tile_scatter_masked:1",),
    "scatter_masked3": ("tile_scatter_masked:2",),
    "scatter_masked4": ("tile_scatter_masked:3",),
    "scan": ("tile_scan_inclusive:0",),
    "exclusive": ("tile_scan_exclusive:0",),
    "scan_min": ("tile_scan_min_inclusive:0",),
    "scan_max": ("tile_scan_max_inclusive:0",),
    "minimum": ("tile_min:0",),
    "maximum": ("tile_max:0",),
    "argmin": ("tile_argmin:0",),
    "argmax": ("tile_argmax:0",),
    "sort": ("tile_sort:0",),
    "diagonal": ("tile_diag_add:0",),
    "range": ("tile_arange:0",),
    "ones": ("tile_ones:1",),
    "zeros": ("tile_zeros:1",),
    "full": ("tile_full:1",),
    "ones_tuple": ("tile_ones:0",),
    "zeros_tuple": ("tile_zeros:0",),
    "full_tuple": ("tile_full:0",),
    "bits_and": ("bit_and:35",),
    "bits_or": ("bit_or:35",),
    "bits_xor": ("bit_xor:35",),
    "empty_int": ("tile_empty:1",),
    "thread_tuple": ("tile_from_thread:0",),
    "thread_int": ("tile_from_thread:1",),
}
CASES = tuple(TARGETS)
GRAD = CASES[:CASES.index("scan")]
SEED = 2915847923
GROUPS = 5


@cache
def manifest():
    """Pin the exact target, signature and derivative flag of each credited program."""
    source = (HERE / "tile-adjoint-samples.csv").read_bytes()
    if sha256(source).hexdigest() != "394b04f673fa380095ff198a2c5b37fa5325f32d0151356f2527a51e57a146b4":
        raise ValueError("Changed tile adjoint manifest")
    rows = list(csv.DictReader(source.decode("ascii").splitlines()))
    targets = [(case, key) for case in CASES for key in TARGETS[case]]
    for entry, (case, key) in zip(rows, targets, strict=True):
        name, ordinal = key.split(":")
        if (entry["program"], entry["symbol"], entry["ordinal"], entry["gradient"]) != (
                case, "warp." + name, ordinal, str(int(case in GRAD))):
            raise ValueError(f"Invalid tile adjoint registration for {case}")
    if len({(r["symbol"], r["ordinal"]) for r in rows}) != 68:
        raise ValueError("Changed tile program count")
    return rows


@cache
def reference():
    """Require interleaved primals and all three gradients in lane order for fixed evidence."""
    data = (HERE / "tile-adjoint-reference.txt").read_bytes()
    if sha256(data).hexdigest() != "048f1be59180cea55628467fe45147ead10df96dc310870176d57c267803eed4":
        raise ValueError("Changed tile adjoint reference")
    stream = iter(data.decode("ascii").splitlines())
    cases = []
    for case in CASES:
        width = 4 if case in GRAD else 2 if case == "sort" else 1
        if next(stream, None) != f"{case} {GROUPS} {SEED} {width}":
            raise ValueError(f"Unexpected tile adjoint header for {case}")
        output = []
        for _ in range(GROUPS * 64):
            words = next(stream, "").split()
            if len(words) != width + 4 or any(not 0 <= int(w) < 2**32 for w in words):
                raise ValueError("Unexpected tile adjoint row")
            output.extend(words[4:])
        cases.append((case, width, ",".join(output)))
    if next(stream, None) is not None:
        raise ValueError("Trailing tile adjoint data")
    return cases


def attach(signatures, evidence, bits):
    """Augment only tested registrations and preserve older shared-view observations."""
    for row in manifest():
        key = ("kernel", row["symbol"], int(row["ordinal"]))
        if signatures.get(key) != (row["signature"], row["inputs"]):
            raise ValueError(f"Changed tile adjoint registration {key}")
        record = evidence.setdefault(key, ["unverified", "unverified", "unverified", bits, "unverified"])
        sample = f'sampled tile-adjoint.{row["program"]}'
        forward = f"{sample} ({GROUPS} groups of 64, f32 output)"
        record[0] = forward if record[0] == "unverified" else record[0] + " | " + forward
        if row["gradient"] == "1":
            if record[2] != "unverified":
                raise ValueError(f"Duplicate tile adjoint evidence for {key}")
            record[2] = f"{sample} (Warp CPU Tape, all three input arrays, 320 lanes)"


def verify(path, required, backends, *, groups=GROUPS, seed=SEED):
    """Only a complete fixed raw run can be used as inventory evidence."""
    if not 0 < groups <= 4096 or not 0 <= seed < 2**32:
        raise ValueError("Invalid tile group count or seed")
    raw = (groups, seed) == (GROUPS, SEED)
    expected = [f"{case},{groups},{seed},{width},0,0" + ("," + words if raw else "")
                for case, width, words in reference()]
    return VERIFY(path, required, backends, "tile adjoint", "PARALLIX_TILE_ADJOINT",
                  "Tile adjoint checks passed", expected)

