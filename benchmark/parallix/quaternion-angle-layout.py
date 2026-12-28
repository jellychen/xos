"""Audit direct Warp CPU rotation programs including packed FP16 and FP64 adjoints."""

import argparse
from functools import cache
from hashlib import sha256
from pathlib import Path
import runpy

HERE = Path(__file__).resolve().parent
VERIFY = runpy.run_path(str(HERE / "program-trace.py"))["verify_programs"]
HOSTS = ("CPU", "CPU JIT", "cpp-jit-llvm")
FIXED = "0913bb11a18ead39c09949085d700ce79712a67d1f6497e7f1ba26f78062f9f8"
STRESS = "9c66fb7697ed94199fca87ef0036d79d179fcac246ca0208a6a5253ec56378b1"


def cases():
    """Enumerate concrete signatures, explicit generic choices and the output-parameter form."""
    for name, count in (("quat_from_axis_angle", 4), ("quat_rpy", 3),
                        ("quat_to_axis_angle", 4), ("quat_slerp", 9)):
        for ordinal in range(5 if name == "quat_to_axis_angle" else 4):
            yield name, ordinal, (16, 32, 64, 32, 32)[ordinal], count


@cache
def reference(stress=False):
    """Validate the complete fixed corpus and derive the required stress summaries."""
    data = (HERE / "quaternion-angle-reference.txt").read_bytes()
    if sha256(data).hexdigest() != FIXED:
        raise ValueError("Changed quaternion reference")
    rows = iter(data.decode("ascii").splitlines())
    if next(rows) != "67 2143760951":
        raise ValueError("Invalid quaternion seed")
    records = []
    lanes, seed = (4097, 3085319759) if stress else (67, 2143760951)
    for name, ordinal, bits, width in cases():
        if next(rows, "") != f"{name} {ordinal} {bits} {width}":
            raise ValueError("Invalid quaternion signature")
        stride = (width + 4) * (2 if bits == 64 else 1)
        fields = [name, str(ordinal), str(lanes), str(seed), str(lanes * stride), "0", "0"]
        for _ in range(67):
            row = next(rows, "").split()
            if len(row) != 2 * stride:
                raise ValueError("Incomplete quaternion reference")
            if not stress:
                fields.extend(row[stride:])
        records.append(",".join(fields))
    if next(rows, None) is not None:
        raise ValueError("Extra quaternion data")
    return records


def verify(path, required, stress=False):
    """Require each reported CPU implementation to match every rotation program."""
    hosts = [device for device in required if device[0] in HOSTS]
    return VERIFY(path, hosts, HOSTS, "quaternion", "PARALLIX_QUATERNION",
                  "Quaternion angle checks passed", reference(stress), key_fields=2)


def verify_portable(path, required, backends, stress=False):
    """Verify all portable outputs against Warp and reject silent host/device substitutions."""
    expected = [row for row, case in zip(reference(stress), cases()) if case[2] != 64]
    words = sum(int(row.split(",", 5)[4]) for row in expected)
    summary = f"Portable CPU vs Warp 0/{words} unequal"
    lines = path.read_text(encoding="utf-8").splitlines()
    counts = [line for line in lines if line.startswith("Portable CPU vs Warp")]
    finished = [line for line in lines if line.startswith("Portable rotation checks passed")]
    if counts != [summary] or len(finished) != 1 or lines.index(summary) > lines.index(finished[0]):
        raise ValueError("Missing or unequal portable Warp results")
    if any(line.startswith(("Quaternion mismatch", "Quaternion comparison failed")) for line in lines):
        raise ValueError("Failed portable rotation")
    devices = VERIFY(path, required, backends, "portable rotation", "PARALLIX_PORTABLE_ROTATION",
                     finished[0], expected, key_fields=2)
    if finished[0] != f"Portable rotation checks passed on {len(devices)} devices":
        raise ValueError("Wrong portable rotation device count")
    return devices


def signature(name, ordinal, bits):
    """Describe the exact Warp declaration selected during reference generation."""
    generic = "warp._src.types.Float"
    suffix = {16: "h", 32: "f", 64: "d"}[bits]
    scalar = generic if ordinal >= 3 else f"float{bits}"
    quat = f"quat(dtype={generic})" if ordinal >= 3 else f"quat{suffix}"
    vec = f"vector(length=3, dtype={generic})" if ordinal >= 3 else f"vec3{suffix}"
    if name == "quat_rpy":
        return "(roll, pitch, yaw)", f"roll={scalar}, pitch={scalar}, yaw={scalar}"
    if name == "quat_slerp":
        return "(a, b, t)", f"a={quat}, b={quat}, t={scalar}"
    if name == "quat_from_axis_angle":
        return "(axis, angle)", f"axis={vec}, angle={scalar}"
    if ordinal == 4:
        return "(quat, axis, angle)", f"quat={quat}, axis={vec}, angle={scalar}"
    return "(quat)", f"quat={quat}"


def attach(signatures, evidence, devices, *, portable=False):
    """Keep explicit generic choices and host-only reductions visible to coverage filters."""
    adapters = ", ".join(f"{name}[{i}]" for name, i in devices)
    label = "quaternion-angle.portable" if portable else "quaternion-angle.host"
    for name, ordinal, bits, width in cases():
        if portable and bits == 64:
            continue
        key = "kernel", "warp." + name, ordinal
        if signatures.get(key) != signature(name, ordinal, bits):
            raise ValueError(f"Changed quaternion signature {key}")
        entry = evidence.setdefault(key, ["unverified"] * 5)
        mode = ", explicit Warp overload" if ordinal == 3 else ""
        stride = 2 if bits == 64 else 1
        columns = {0: range(4 * stride), 2: range(4 * stride, (4 + width) * stride)}
        observations = {i: " ".join(map(str, values)) for i, values in columns.items()}
        if len(devices) > 1:
            observations[3] = adapters
        for pos, text in observations.items():
            record = (f"sampled {label} {text} "
                      f"({name}#{ordinal}, float{bits}, 67 lanes, independent Tape seeds{mode})")
            entry[pos] = record if entry[pos] == "unverified" else entry[pos] + " | " + record


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("fixed", type=Path)
    parser.add_argument("--stress", type=Path)
    parser.add_argument("--portable", action="store_true", help="Check FP16/FP32 on general devices")
    parser.add_argument("--require", action="append", default=[])
    args = parser.parse_args()
    if args.portable:
        backends = runpy.run_path(str(HERE / "audit.py"))["BACKENDS"]

        def check(path, required, stress=False):
            return verify_portable(path, required, backends, stress)
    else:
        check = verify
    devices = check(args.fixed, ())
    missing = set(args.require) - {name for name, _ in devices}
    if missing:
        parser.error(f"Missing required devices {sorted(missing)}")
    if args.stress and check(args.stress, devices, True) != devices:
        parser.error("Changed quaternion device order")
    total = sum(int(row.split(",", 5)[4]) for stress in ([False, True] if args.stress else [False])
                for row, case in zip(reference(stress), cases()) if not args.portable or case[2] != 64)
    for name, index in devices:
        print(f"{name}[{index}] 0/{total} quaternion words unequal")
