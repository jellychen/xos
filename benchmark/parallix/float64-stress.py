"""Compare full-range binary64 arithmetic and conversions to Warp CPU word for word."""

import argparse
import hashlib
import os
import runpy
from pathlib import Path
import struct
import subprocess
import sys
from tempfile import TemporaryDirectory

import numpy as np
import warp as wp


HERE = Path(__file__).resolve().parent


@wp.kernel(enable_backward=False)
def operations(data: wp.array2d[wp.float64], words: wp.array2d[wp.uint32],
               results: wp.array2d[wp.float64]):
    i = wp.tid()
    x = data[i, 0]
    y = data[i, 1]
    bits = wp.cast(x, wp.uint64)
    results[i, 0] = x + y
    results[i, 1] = x - y
    results[i, 2] = x * y
    results[i, 3] = x / y
    results[i, 4] = x % y
    results[i, 5] = wp.sqrt(x)
    results[i, 6] = wp.float64(wp.float32(x))
    results[i, 7] = wp.float64(wp.cast(words[i, 0], wp.float32))
    results[i, 8] = wp.float64(bits)
    results[i, 9] = wp.float64(wp.cast(bits, wp.int64))
    results[i, 10] = wp.rint(x)
    results[i, 11] = wp.round(x)
    # Warp's matrix contraction has one fused update per inner index.
    # Use the second update to exercise cancellation and exceptional triples.
    z = data[i, 2]
    one = wp.float64(1.0)
    zero = wp.float64(0.0)
    left = wp.mat22d(z, x, zero, zero)
    right = wp.mat22d(one, zero, y, zero)
    results[i, 12] = (left * right)[0, 0]


STEPS = 24
Transitions = runpy.run_path(str(HERE / "program-coverage.py"))["Transitions"]


@wp.kernel(enable_backward=False)
def chains(seed: int, steps: int, codes: wp.array2d[wp.uint8], trace: wp.array2d[wp.float64]):
    i = wp.tid()
    state = wp.rand_init(seed, i)
    x = wp.float64(0.625)
    for step in range(steps):
        code = int(wp.randu(state) & wp.uint32(15))
        codes[i, step] = wp.uint8(code)
        low = wp.randu(state) ^ wp.uint32(wp.cast(x, wp.uint64))
        high = (wp.randu(state) & wp.uint32(0x801fffff)) | wp.uint32(0x3fe00000)
        y = wp.cast((wp.uint64(high) << wp.uint64(32)) | wp.uint64(low), wp.float64)
        if code == 0:
            x = x + y
        elif code == 1:
            x = x - y
        elif code == 2:
            x = x * y
        elif code == 3:
            x = x / y
        elif code == 4:
            x = x % y
        elif code == 5:
            x = wp.sqrt(wp.abs(x))
        elif code == 6:
            x = wp.min(x, y)
        elif code == 7:
            x = wp.max(x, y)
        elif code == 8:
            x = wp.rint(x + y)
        elif code == 9:
            x = wp.round(x - y)
        elif code == 10:
            x = wp.copysign(x, y)
        elif code == 11:
            x = wp.frac(x)
        elif code == 12:
            x = wp.ceil(x)
        elif code == 13:
            x = wp.floor(x)
        elif code == 14:
            x = -x
        else:
            x = x * y + y
        trace[i, step] = x


def generate(path, lanes, seed):
    """Exercise random raw triples, related operands, signed ties and restricted exponent bands."""
    rng = np.random.default_rng(seed)
    raw = rng.bit_generator.random_raw((lanes, 2))
    pairs = raw.view("<f8")
    sub = np.uint64(0x000fffffffffffff)
    sign = np.uint64(0x8000000000000000)
    raw[1::16] &= sub | sign
    raw[2::16, 1] &= sub | sign
    raw[3::16, 1] = raw[3::16, 0] ^ sign
    raw[4::16, 1] = raw[4::16, 0] + np.uint64(1)
    for offset, bias in ((5, 1023), (6, 511), (7, 1535), (8, 896), (9, 1150), (10, 873)):
        block = raw[offset::16]
        exp = rng.integers(bias - 3, bias + 4, block.shape, dtype="<u8")
        block[:] = (block & (sign | sub)) | (exp << 52)
    ties = pairs[11::16, 0]
    ties[:] = rng.integers(-(2**51), 2**51, len(ties)) + 0.5
    raw[12::16, 0] |= np.uint64(0x7ff0000000000000)
    raw[13::16, 1] &= sign
    raw[14::16, 1] = (raw[14::16, 1] & sign) | np.uint64(0x7ff0000000000000)
    raw[:8, 0] = [0, sign, 1, 2**52 - 1, 2**52, 2**53 + 1, 2**63 - 1, 2**64 - 1]
    raw[:8, 1] = [sign, 0, 2**52, 1, 1, 2**53, 2**63, 1]
    addends = rng.bit_generator.random_raw(lanes)
    with np.errstate(over="ignore", under="ignore", invalid="ignore"):
        products = -pairs[:, 0] * pairs[:, 1]
        addends.view("<f8")[::3] = products[::3]
        addends.view("<f8")[1::3] = np.nextafter(products[1::3], np.inf)
    triples = np.column_stack((raw, addends))
    inf = 0x7ff0000000000000
    quiet = 0x7ff8000000000042
    # Preserve the first eight signed, subnormal and integer conversion cases.
    triples[8::256] = [inf, 0, quiet]
    triples[9::256] = [inf + 1, quiet + 7, quiet + 9]
    triples[10::256] = [quiet + 3, inf + 12, quiet + 9]
    triples[11::256] = [quiet, quiet + 8, quiet + 5]
    triples[12::256] = [0x3ff0000000000001, 0x3fefffffffffffff, 0xbff0000000000000]
    triples[13::256] = [0x7fefffffffffffff, 0x3ff0000000000001, 0xffefffffffffffff]
    output = wp.empty((lanes, 13), dtype=wp.float64)
    wp.launch(operations, dim=lanes, inputs=[wp.array(triples.view("<f8")), wp.array(triples.view("<u4"))],
              outputs=[output])
    codes = wp.empty((lanes, STEPS), dtype=wp.uint8)
    trace = wp.empty((lanes, STEPS), dtype=wp.float64)
    signed = seed if seed < 2**31 else seed - 2**32
    wp.launch(chains, dim=lanes, inputs=[signed, STEPS], outputs=[codes, trace])
    transitions = Transitions(16)
    for batch in range(0, lanes, 16384):
        transitions.observe(codes.numpy()[batch:batch + 16384])
    transitions.report("float64", lanes, STEPS, lanes == 1_000_000)
    if lanes == 1_000_000 and not transitions.quads.all():
        raise ValueError("Missing ordered quadruple in binary64 chains")
    distinct = np.unique(codes.numpy().view("V24")).size
    print(f"Distinct binary64 programs {distinct}/{lanes}", flush=True)
    if distinct != lanes or not np.isfinite(trace.numpy()).all():
        raise ValueError("Repeated program or nonfinite binary64 chain")
    with path.open("wb") as stream:
        stream.write(struct.pack("<8s4I", b"WP1201D3", seed, lanes, 13, STEPS))
        stream.write(triples.tobytes())
        stream.write(output.numpy().tobytes())
        trace.numpy().tofile(stream)
    with path.open("rb") as stream:
        digest = hashlib.file_digest(stream, "sha256").hexdigest()
    print(f"PARALLIX_FIXTURE,{path.stat().st_size},{digest}", flush=True)


def main():
    """Compare full-range triples and dependent chains in a disposable test workspace."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--lanes", type=int, default=1_000_000)
    parser.add_argument("--seed", type=int, default=3781286492)
    parser.add_argument("--all", action="store_true", help="Compare every available general adapter")
    parser.add_argument("config", nargs=argparse.REMAINDER, help="xmake options after --")
    args = parser.parse_args()
    if wp.__version__ != "1.20.1" or sys.byteorder != "little":
        parser.error("Use warp-lang 1.20.1 on a little-endian test host")
    if not 8 <= args.lanes <= 1_000_000 or not 0 <= args.seed < 2**32:
        parser.error("Use 8 to 1_000_000 lanes and a uint32 seed")
    parent = os.environ.get("NXR_TEST_RUN_DIR")
    if not parent:
        options = args.config[1:] if args.config[:1] == ["--"] else args.config
        command = [sys.executable, "-I", HERE.parent / "run-clean.py", "--parallix_only=y", *options,
                   "--", sys.executable, "-I", Path(__file__).resolve(),
                   "--lanes", str(args.lanes), "--seed", str(args.seed)]
        return subprocess.call(command + (["--all"] if args.all else []))
    with TemporaryDirectory(dir=parent) as directory:
        path = Path(directory) / "float64.bin"
        os.environ.setdefault("WARP_CACHE_PATH", str(Path(directory) / "warp"))
        with wp.ScopedDevice("cpu"):
            generate(path, args.lanes, args.seed)
        subprocess.run(["xmake", "build", "parallix_float64_stress"], check=True)
        subprocess.run(["xmake", "run", "parallix_float64_stress", path,
                        "all" if args.all else "cpu"], check=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

