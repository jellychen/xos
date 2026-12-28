"""Validate complete Warp CPU random and field programs against raw per-adapter words."""

from functools import cache
from hashlib import sha256
from pathlib import Path
import struct

HERE = Path(__file__).resolve().parent
SEED, LANES = 3243781781, 67
CDF = (0., .125, .125, .25, .5, .75, .9375, 1.)
STREAM = (("rand_init", 0, 1), ("rand_init", 1, 1), ("randu", 1, 2), ("randf", 0, 2),
          ("randf", 1, 2), ("sample_cdf", 0, 2), ("sample_triangle", 0, 3),
          ("sample_unit_square", 0, 3), ("sample_unit_cube", 0, 4))
ANGULAR = (("randn", 0, 2), ("sample_unit_ring", 0, 3), ("sample_unit_disk", 0, 3),
           ("sample_unit_sphere_surface", 0, 4), ("sample_unit_sphere", 0, 4),
           ("sample_unit_hemisphere_surface", 0, 4), ("sample_unit_hemisphere", 0, 4))


def programs():
    """Each field returns the primal, coordinate derivatives, then the fixed controls."""
    yield "stream", "stream", 0, 20
    for n in range(1, 5):
        yield f"noise.{n}", "noise", n, 2 + n
        yield f"pnoise.{n}", "pnoise", n, 2 + 2*n
        if n > 1:
            yield f"curlnoise.{n}", "curlnoise", n, min(n, 3) + n + 4
    yield "angular", "angular", 0, 24



HOSTS = frozenset(("CPU", "CPU JIT", "cpp-jit-llvm"))
STRESS = (8193, 2383407293)
# Warp includes every input and output. Portable only pins the independent
# Parallix CPU angular stream, which must never count as a Warp result.
DIGESTS = {
    LANES: ("ea0ee322c51720f04af21dae0e779a5d05f2f76d70dd2c9f8edce39bccf8e8bf",
            "396d466a3e2784543e7e2fc00ab5836bae0219a8dd933efed134fb9dbdb81cde"),
    STRESS[0]: ("2f130a2409e68e24febeb9667d0829d9a0c61112ace7b14a415f40a8729ae202",
                "1ca6b571a1676deea0e26abd59469c7ab24848d1cdb3d604c4a7a0f5b288c5d6"),
}


def validate(data, lanes, seed):
    """Pin the exact Warp 1.20.1 byte stream including the generated inputs."""
    if (len(data) != 12 + 4 * lanes * (16 + sum(p[3] for p in programs()))
            or struct.unpack_from("<3I", data) != (0x50465831, lanes, seed)
            or sha256(data).hexdigest() != DIGESTS[lanes][0]):
        raise ValueError("Changed Warp field fixture")


def decode(data, lanes, seed, portable):
    """Recompute counters from the two distinct, independently pinned word streams."""
    validate(data, lanes, seed)
    if sha256(portable.encode("ascii")).hexdigest() != DIGESTS[lanes][1]:
        raise ValueError("Changed portable CPU angular words")
    offset = 12 + 16 * 4 * lanes
    cases = {}
    for label, name, n, width in programs():
        words = struct.unpack_from(f"<{lanes * width}I", data, offset)
        offset += len(words) * 4
        if name == "angular":
            label = "angular.host"
        row = [label, lanes, seed, width, 0, 0] + [0] * width
        cases[label] = ",".join(map(str, [*row, *words]))
        if name == "angular":
            counts = [0] * width
            for j, (cpu, warp) in enumerate(zip(portable.split(","), words, strict=True)):
                counts[j % width] += int(cpu) != warp
            if any(counts[i] for i in (1, 4, 7, 11, 15, 19, 23)):
                raise ValueError("Changed angular sampler state")
            tag = "angular.portable"
            parts = [tag, lanes, seed, width, sum(counts), 0, *counts, portable]
            cases[tag] = ",".join(map(str, parts))
    return cases


@cache
def reference():
    """Reconstruct the little-endian Warp fixture and separate portable CPU baseline."""
    raw = bytes.fromhex((HERE / "field-reference.txt").read_text(encoding="ascii"))
    portable = ",".join((HERE / "field-portable.txt").read_text(encoding="ascii").split())
    return decode(raw, LANES, SEED, portable)


def stress_reference(path, data):
    """Match the full stress stream to the recorded Warp and portable CPU digests."""
    with path.open(encoding="utf-8") as src:
        for line in src:
            if line.startswith("PARALLIX_FIELD,CPU,0,angular.portable,"):
                return decode(data, *STRESS, line.rstrip("\n").split(",", 33)[-1])
    raise ValueError("Missing stress CPU anchor")


def verify(path, required, backends, *, cases=None):
    """Require program order, every device, host-only math and a single completion."""
    cases = reference() if cases is None else cases
    devices, actual = [], []
    passed = False
    with path.open(encoding="utf-8") as source:
        for line in source:
            line = line.rstrip("\n")
            if line.startswith(("Field mismatch", "Field comparison failed", "Traceback (most recent call last)")):
                raise ValueError("Failed field run")
            if line == "Field checks passed":
                if passed:
                    raise ValueError("Repeated field completion")
                passed = True
            if not line.startswith("PARALLIX_FIELD"):
                continue
            fields = line.split(",", 3)
            if (passed or len(fields) != 4 or fields[0] != "PARALLIX_FIELD" or fields[1] not in backends
                    or not fields[2].isdecimal() or fields[2] != str(int(fields[2]))):
                raise ValueError("Unexpected field record")
            device = (fields[1], int(fields[2]))
            label = fields[3].partition(",")[0]
            if fields[3] != cases.get(label):
                raise ValueError(f"Field word or counter mismatch at {label}")
            if label == "stream":
                if device in devices or (device[0] in HOSTS and device[1]):
                    raise ValueError("Duplicate or unexpected field device")
                devices.append(device)
            actual.append((device, label))
    if not passed or not devices or devices[0] != ("CPU", 0) or not set(required) <= set(devices):
        raise ValueError("Missing field results")
    expected = [(device, label) for label in cases for device in devices
                if label != "angular.host" or device[0] in HOSTS]
    if actual != expected:
        raise ValueError("Changed field device or program order")
    return tuple(devices)


def signatures_for_draws():
    """Keep both integer and float bounds distinct, and include state after each draw."""
    for label, ops in (("stream", STREAM), ("angular.host", ANGULAR)):
        begin = 0
        for name, index, width in ops:
            args = {"state": "uint32"}
            if name == "rand_init":
                args = {"seed": "int32"}
                if index:
                    args["offset"] = "int32"
            elif name == "sample_cdf":
                args["cdf"] = "array(ndim=1, dtype=float32)"
            elif index:
                args["low"] = args["high"] = "uint32" if name == "randu" else "float32"
            signature = "(" + ", ".join(args) + ")"
            yield label, name, index, signature, args, range(begin, begin + width), ()
            begin += width


def signatures_for_fields():
    """Pin shaped coordinates, integer periods and all controls including defaults."""
    for label, name, n, width in programs():
        if not n:
            continue
        coord = "xyzt"[:n]
        args = {"state": "uint32", coord: "float32" if n == 1 else f"vec{n}f"}
        if name == "pnoise":
            args.update({"p" + axis: "int32" for axis in coord})
        sig = ", ".join(args)
        outputs = 1
        if name == "curlnoise":
            sig += ", octaves=uint32(1), lacunarity=2.0, gain=0.5"
            args.update(octaves="uint32", lacunarity="float32", gain="float32")
            outputs = min(n, 3)
        index = n - (2 if name == "curlnoise" else 1)
        yield label, name, index, f"({sig})", args, range(outputs), range(outputs, width)


def attach(signatures, evidence, bits, host_bits):
    """Credit strict angular observations only to hosts that actually ran them."""
    seen = set()
    for label, name, index, sig, args, result, grad in (*signatures_for_draws(), *signatures_for_fields()):
        key = ("kernel", f"warp.{name}", index)
        expected = (sig, ", ".join(f"{k}={v}" for k, v in args.items()))
        if signatures.get(key) != expected or key in seen:
            raise ValueError(f"Changed or repeated field registration {key}")
        seen.add(key)
        prefix = f"sampled field.{label} "
        sample = prefix + " ".join(map(str, result)) + f" ({LANES} lanes)"
        slope = prefix + " ".join(map(str, grad)) + " (Tape)" if grad else "unverified"
        if key in evidence:
            if not grad or not evidence[key][0].startswith("sampled random.field ") or evidence[key][2] != "unverified":
                raise ValueError(f"Unexpected duplicate field sample {key}")
            sample = evidence[key][0] + " | " + sample
        devices = host_bits if label == "angular.host" else bits
        evidence[key] = [sample, "unverified", slope, devices, "unverified"]
    if len(seen) != 27:
        raise ValueError("Incomplete field manifest")

