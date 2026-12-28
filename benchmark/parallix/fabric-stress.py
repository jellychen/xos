"""Replay random atomic chains on segmented and ragged Fabric storage against Warp CPU."""

import argparse
import hashlib
import os
from pathlib import Path
import runpy
import struct
import subprocess
import sys
from tempfile import TemporaryDirectory

import numpy as np
import warp as wp


HERE = Path(__file__).resolve().parent
Transitions = runpy.run_path(str(HERE / "program-coverage.py"))["Transitions"]
STEPS = 24
BATCH = 8192
MODES = ("flat", "indexed", "rows", "indexed-rows")
OPS = (wp.atomic_add, wp.atomic_sub, wp.atomic_min, wp.atomic_max, wp.atomic_and,
       wp.atomic_or, wp.atomic_xor, wp.atomic_exch, wp.atomic_cas)


def program(rows, indexed):
    """The previous atomic return value drives both the next operand and destination."""
    kind = wp.indexedfabricarray if indexed else wp.fabricarray
    rank = 2 if rows else 1

    @wp.kernel(enable_backward=False)
    def execute(cells: kind(dtype=wp.uint32, ndim=rank), start: int, seed: int, steps: int,
                codes: wp.array2d[wp.uint8], result: wp.array2d[wp.uint32]):
        i = wp.tid()
        state = wp.rand_init(seed, i + start)
        last = wp.randu(state)
        for step in range(steps):
            code = int(wp.randu(state) % wp.uint32(9))
            codes[i, step] = wp.uint8(code)
            bits = wp.randu(state) ^ last
            operand = wp.randu(state) ^ last
            if wp.static(rows):
                target = cells[i]
                slot = int(bits % wp.uint32(len(target)))
            else:
                target = cells
                slot = i * 2 + int(bits & wp.uint32(1))
            old = wp.uint32(0)
            for op in range(wp.static(len(OPS))):
                if code == op:
                    if wp.static(op == 8):
                        expected = target[slot]
                        if bits & wp.uint32(8) != wp.uint32(0):
                            expected = operand
                        old = wp.atomic_cas(target, slot, expected, operand)
                    else:
                        old = wp.static(OPS[op])(target, slot, operand)
            result[i, step * 2] = old
            result[i, step * 2 + 1] = target[slot]
            last = old

    return execute


def batch(rng, size, rows, indexed):
    """Use real disjoint pointers and intersperse empty buckets and unaddressed storage."""
    data = wp.array(rng.integers(2**32, size=size * 4, dtype="<u4"))
    attribute = {"type": (True, "u4", 1, int(rows), ""), "access": 2}
    owners = [data]
    if rows:
        offsets = rng.permutation(size).astype("<u4") * 4
        lengths = rng.integers(1, 5, size=size, dtype="<u4")
        pointers = wp.array(data.ptr + offsets.astype("<u8") * 4)
        sizes = wp.array(lengths.astype("<u8"))
        owners.extend([pointers, sizes])
        starts = np.arange(0, size, 31)
        attribute["counts"] = np.diff(np.append(starts, size)).tolist()
        attribute["pointers"] = [pointers.ptr + 8 * int(i) for i in starts]
        attribute["array_lengths"] = [sizes.ptr + 8 * int(i) for i in starts]
        outer = size
    else:
        outer = size * 2
        # Reserve two unused words per lane. Even a two-word gap after
        # each cut must fit in the physical allocation of the last batch.
        count = min(size, 1 + int(rng.integers(512)))
        cuts = np.sort(rng.integers(outer + 1, size=count))
        lengths = np.diff(np.r_[0, cuts, outer]).astype("<u4")
        gaps = rng.integers(0, 3, size=len(lengths), dtype="<u4")
        gaps[0] = 0
        sequence = rng.permutation(len(lengths))
        offsets = np.empty_like(lengths)
        offsets[sequence] = np.cumsum((lengths + gaps)[sequence]) - lengths[sequence]
        attribute["counts"] = lengths.tolist()
        attribute["pointers"] = [data.ptr + 4 * int(i) for i in offsets]
    if (offsets + lengths).max() > data.size:
        raise ValueError("Physical offset exceeds storage")
    raw = wp.fabricarray(data={"version": 1, "device": "cpu", "attribs": {"x": attribute}}, attrib="x")
    order = rng.permutation(outer).astype("<i4") if indexed else np.empty(0, "<i4")
    view = wp.indexedfabricarray(raw, wp.array(order)) if indexed else raw
    layout = np.column_stack((np.cumsum(lengths, dtype="<u4"), offsets))
    return data, owners, view, layout, order


def generate(path, lanes, seed):
    """Keep initial data, every atomic pair, and the complete final allocation."""
    rng = np.random.default_rng(seed)
    per_mode = lanes // len(MODES)
    signed = seed if seed < 2**31 else seed - 2**32
    prefixes = np.empty((lanes, STEPS), np.uint8)
    programs = [program(i >= 2, i % 2 == 1) for i in range(len(MODES))]
    with path.open("wb") as stream:
        stream.write(struct.pack("<8s3I", b"WP1201F1", seed, lanes, STEPS))
        for mode, name in enumerate(MODES):
            transitions = Transitions(len(OPS))
            for offset in range(0, per_mode, BATCH):
                size = min(BATCH, per_mode - offset)
                start = mode * per_mode + offset
                data, owners, view, layout, order = batch(rng, size, mode >= 2, mode % 2 == 1)
                stream.write(struct.pack("<I", len(layout)))
                for block in (layout, order, data.numpy()):
                    stream.write(block.tobytes())
                codes = wp.empty((size, STEPS), dtype=wp.uint8)
                result = wp.empty((size, STEPS * 2), dtype=wp.uint32)
                wp.launch(programs[mode], dim=size, inputs=[view, start, signed, STEPS, codes, result])
                prefixes[start:start + size] = codes.numpy()
                transitions.observe(codes.numpy())
                stream.write(result.numpy().tobytes())
                stream.write(data.numpy().tobytes())
            transitions.report(name, per_mode, STEPS, lanes == 1_000_000)
            if lanes == 1_000_000 and not transitions.quads.all():
                raise ValueError("Missing four-operation sequences")
    if len(np.unique(prefixes.view(f"V{STEPS}"))) != lanes:
        raise ValueError("Duplicate operation chain")
    with path.open("rb") as stream:
        digest = hashlib.file_digest(stream, "sha256").hexdigest()
    print(f"PARALLIX_FIXTURE,{path.stat().st_size},{digest}")
    print(f"Warp {wp.__version__} seed {seed}, {lanes} unique {STEPS}-step chains", flush=True)


def main():
    """Build and verify segmented arrays in a disposable test workspace."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--lanes", type=int, default=1_000_000)
    parser.add_argument("--seed", type=int, default=263921775)
    parser.add_argument("--all", action="store_true", help="Compare every available general adapter")
    parser.add_argument("config", nargs=argparse.REMAINDER, help="xmake options after --")
    args = parser.parse_args()
    if wp.__version__ != "1.20.1" or sys.byteorder != "little":
        parser.error("Use warp-lang 1.20.1 on a little-endian test host")
    if args.lanes % 4 or not 8 <= args.lanes <= 1_000_000 or not 0 <= args.seed < 2**32:
        parser.error("Use 8 to 1_000_000 lanes in multiples of four and a uint32 seed")
    parent = os.environ.get("NXR_TEST_RUN_DIR")
    if not parent:
        options = args.config[1:] if args.config[:1] == ["--"] else args.config
        command = [sys.executable, "-I", HERE.parent / "run-clean.py", "--parallix_only=y", *options,
                   "--", sys.executable, "-I", Path(__file__).resolve(),
                   "--lanes", str(args.lanes), "--seed", str(args.seed)]
        return subprocess.call(command + (["--all"] if args.all else []))
    with TemporaryDirectory(dir=parent) as directory:
        path = Path(directory) / "fabric.bin"
        os.environ.setdefault("WARP_CACHE_PATH", str(Path(directory) / "warp"))
        with wp.ScopedDevice("cpu"):
            generate(path, args.lanes, args.seed)
        subprocess.run(["xmake", "build", "parallix_fabric_stress"], check=True)
        subprocess.run(["xmake", "run", "parallix_fabric_stress", path,
                        "all" if args.all else "cpu"], check=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

