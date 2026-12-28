"""Replay Warp coordinates and static lengths independently of physical workgroup width."""

from functools import cache
from hashlib import sha256
from math import prod
from pathlib import Path
import runpy

HERE = Path(__file__).resolve().parent
VERIFY = runpy.run_path(str(HERE / "program-trace.py"))["verify_programs"]
DOMAINS = ((67,), (13, 5), (3, 1, 23), (2, 3, 4, 5), (1, 7, 3, 3), (5, 4, 2, 4))
LENGTHS = (1, 3, 5, 6)
WIDTH_LANES = 259
WIDTHS = (0, -7, 1, 3, 7, 16, 32, 64, 127, 128, 256, 512, 1024)


@cache
def width_records():
    """Pin Warp width, lane index and block index for both CPU policies."""
    data = (HERE / "launch-widths-reference.txt").read_bytes().replace(b"\r\n", b"\n")
    if sha256(data).hexdigest() != "fdfe4a707f28276862e4a513b339c5224bc89fc1073e9ca81d54e58b852e3bd5":
        raise ValueError("Changed Warp block width fixture")
    rows = iter(data.splitlines())
    regular, wide = [], []
    for mode in (0, 1):
        for request in WIDTHS:
            width = (request if request > 0 else 256) if mode else 1
            words = [v for i in range(WIDTH_LANES) for v in (width, i % width, i // width)]
            if list(map(int, next(rows).split())) != [mode, request, *words]:
                raise ValueError("Changed grouping reference")
            label = ("enabled-" if mode else "disabled-") + str(request)
            target = wide if width > 256 else regular
            target.append(f"{label},{WIDTH_LANES},{width},0," + ",".join(map(str, words)))
    if next(rows, None) is not None:
        raise ValueError("Trailing block widths")
    return regular, wide


@cache
def reference():
    """Compare both modes to actual Warp output while checking all padding sentinels."""
    data = (HERE / "launch-reference.txt").read_bytes().replace(b"\r\n", b"\n")
    if sha256(data).hexdigest() != "90c3f280a15ee7a54a197e63972fc78f7857595cd90a14d6e59ce34d8faed218":
        raise ValueError("Changed Warp launch fixture")
    blocks = (HERE / "launch-blocks-reference.txt").read_bytes().replace(b"\r\n", b"\n")
    if sha256(blocks).hexdigest() != "27f4315d19daa7df7da3f170235f1d8b81221fc947aa51a63a1523001e2355e7":
        raise ValueError("Changed Warp cooperative launch fixture")
    rows = iter(data.splitlines())
    cooperative = iter(blocks.splitlines())
    cases, groups = [], []
    for index, shape in enumerate(DOMAINS):
        count = prod(shape)
        words, grouped = [], []
        for lane in range(count):
            values = list(map(int, next(rows).split()))
            axes = [(lane // prod(shape[i + 1:])) % n for i, n in enumerate(shape)]
            prefix = [value for k in range(1, len(axes) + 1) for value in axes[:k]]
            if values != prefix + [-1] * (10 - len(prefix)) + [4, 7, 3, 3, 1]:
                raise ValueError(f"Unexpected Warp launch row {shape} {lane}")
            block = list(map(int, next(cooperative).split()))
            if block != values[:-1] + [64]:
                raise ValueError(f"Unexpected cooperative launch row {shape} {lane}")
            words.extend(value & 0xffffffff for value in values)
            grouped.extend(value & 0xffffffff for value in block)
        cases.append(f"default-{index},{count},1,0," + ",".join(map(str, words)))
        groups.append(f"block-{index},{count},64,0," + ",".join(map(str, grouped)))
    if next(rows, None) is not None or next(cooperative, None) is not None:
        raise ValueError("Extra Warp launch rows")
    return cases + groups + width_records()[0]


def verify(path, required, backends):
    """Check both policies on all adapters and require every CPU entry for the two largest widths."""
    devices = VERIFY(path, required, backends, "launch", "PARALLIX_LAUNCH",
                     "Launch checks passed", reference())
    hosts = tuple(d for d in devices if d[0] in {"CPU", "CPU JIT", "cpp-jit-llvm"})
    if VERIFY(path, hosts, backends, "wide", "PARALLIX_WIDE",
              "Wide checks passed", width_records()[1]) != hosts:
        raise ValueError("Changed wide launch roster")
    return devices


def attach(signatures, evidence, bits):
    """Count four coordinate arities, four lengths and the independently observed block width."""
    start = 0
    for ordinal in range(4):
        key = ("kernel", "warp.tid", ordinal)
        if signatures.get(key) != ("()", "") or key in evidence:
            raise ValueError(f"Changed thread coordinate signature {key}")
        rows = sum(prod(shape) for shape in DOMAINS if len(shape) > ordinal)
        cols = " ".join(map(str, range(start, start + ordinal + 1)))
        label = f"sampled launch.tid {cols} ({rows} rows, explicit {ordinal+1}-axis unpacking)"
        evidence[key] = [label, "unverified", "unverified", bits, "unverified"]
        start += ordinal + 1
    kinds = ("quat(dtype=warp._src.types.Float)", "transform(dtype=warp._src.types.Float)",
             "tile(shape=tuple[int, ...], dtype=Any)", "builtins.tuple")
    for col, (ordinal, kind) in enumerate(zip(LENGTHS, kinds, strict=True), 10):
        key = ("kernel", "warp.len", ordinal)
        if signatures.get(key) != ("(a)", f"a={kind}") or key in evidence:
            raise ValueError(f"Changed length signature {key}")
        label = f"sampled launch.len {col} ({sum(map(prod, DOMAINS))} rows, {kind})"
        evidence[key] = [label, "unverified", "unverified", bits, "unverified"]
    key = ("kernel", "warp.block_dim", 0)
    if signatures.get(key) != ("()", "") or key in evidence:
        raise ValueError("Unexpected block_dim evidence")

    label = f"sampled launch.block_dim 14 ({sum(map(prod, DOMAINS))} rows per mode, default 1 and cooperative 64)"
    evidence[key] = [label, "unverified", "unverified", bits, "unverified"]
