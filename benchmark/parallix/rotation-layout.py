"""Audit Warp user functions for Euler orders, swing-twist decomposition and affine matrices."""

from functools import cache
from hashlib import sha256
from pathlib import Path
import runpy

HERE = Path(__file__).resolve().parent
VERIFY = runpy.run_path(str(HERE / "program-trace.py"))["verify_programs"]


def cases():
    """Yield operation, precision, number of float inputs, number of axes and output count."""
    yield "quat_from_euler", 32, 3, 3, 4
    yield "quat_to_euler", 32, 4, 3, 3
    yield "quat_to_rpy", 32, 4, 0, 3
    yield "quat_twist", 32, 7, 0, 4
    yield "quat_twist_angle", 32, 7, 0, 1
    yield "quat_twist_angle_signed", 32, 7, 0, 1
    for bits in (16, 32, 64):
        yield "transform_decompose", bits, 16, 0, 10


HOSTS = ("CPU", "CPU JIT", "cpp-jit-llvm")
FIXED = "9ae0515271e9a2c84a7afe8eb30c452d2543c582f77632827b7657a405136aaf"
STRESS = "52a5d1dbc9c47e8e495223d79018174b40c879313cf972b382687e37434bb9e7"
CPU_ONLY = ("quat_from_euler", "quat_to_euler", "quat_to_rpy")


@cache
def reference(stress=False):
    """Read all raw words for the pinned inputs, or derive the large run's exact dimensions."""
    data = (HERE / "rotation-reference.txt").read_bytes()
    if sha256(data).hexdigest() != FIXED:
        raise ValueError("Changed rotation reference")
    lines = iter(data.decode("ascii").splitlines())
    if next(lines) != "96 1103515245":
        raise ValueError("Wrong rotation seed")
    lanes, seed = (6144, 3073836711) if stress else (96, 1103515245)
    rows = []
    for name, bits, width, axes, count in cases():
        if next(lines, "") != f"{name} {bits} {width} {axes} {count}":
            raise ValueError("Wrong rotation declaration")
        stride = (width + count) * (2 if bits == 64 else 1) + axes
        fields = [name, str(bits), str(lanes), str(seed), str(lanes * stride), "0", "0"]
        for _ in range(96):
            row = next(lines, "").split()
            if len(row) != stride * 2:
                raise ValueError("Incomplete rotation input")
            if not stress:
                fields.extend(row[stride:])
        rows.append(",".join(fields))
    if next(lines, None) is not None:
        raise ValueError("Extra rotation input")
    return tuple(rows)


def verify(path, required, stress=False):
    """Check the direct Warp comparisons for all reported host devices."""
    hosts = [device for device in required if device[0] in HOSTS]
    return VERIFY(path, hosts, HOSTS, "rotation", "PARALLIX_HOST_ROTATION",
                  "Host rotation checks passed", reference(stress), key_fields=2)


def signature(name):
    """Match the inventory declaration, which lists only mat44f for the decomposition helper."""
    if name == "transform_decompose":
        return "(m)", "m=mat44f"
    if name == "quat_from_euler":
        return "(e, i, j, k)", "e=vec3f, i=int, j=int, k=int"
    if name == "quat_to_euler":
        return "(q, i, j, k)", "q=quatf, i=int, j=int, k=int"
    if name == "quat_to_rpy":
        return "(q)", "q=quatf"
    return "(axis, q)", "axis=vec3f, q=quatf"


def attach(signatures, evidence, devices, *, portable=False):
    """Credit only direct Warp comparisons and count each inventory entry once."""
    adapters = ", ".join(f"{name}[{i}]" for name, i in devices)
    label = "rotation.portable" if portable else "rotation.host"
    for name, bits, width, axes, count in cases():
        if bits != 32 or (portable and name in CPU_ONLY):
            continue
        key = "kernel", "warp." + name, 0
        if signatures.get(key) != signature(name):
            raise ValueError(f"Changed rotation signature {key}")
        entry = evidence.setdefault(key, ["unverified"] * 5)
        columns = {0: range(count), 2: range(count, count + width + axes)}
        observations = {i: " ".join(map(str, values)) for i, values in columns.items()}
        if len(devices) > 1:
            observations[3] = adapters
        for pos, text in observations.items():
            record = f"sampled {label} {text} ({name}#0, float32, 96 lanes, independent Tape seeds)"
            entry[pos] = record if entry[pos] == "unverified" else entry[pos] + " | " + record

# These digests pin the portable CPU words separately. They never count as a Warp sample.
PORTABLE = (
    "c64893ecc5ee4431f5a81716fe58036f2f502af6ec77a4120b2a9536656c5e75",
    "e83115eac5112c02a370d00db58902803ec5b5b042aba1bff0e2208e7527aaad",
)


def verify_portable(path, required, backends, stress=False):
    """Require every device to match CPU, and report rather than credit the three angular gaps."""
    lines = path.read_text(encoding="utf-8").splitlines()
    raw = [line.split(",", 3)[3] for line in lines if line.startswith("PARALLIX_ROTATION,CPU,0,")
           and line.split(",", 4)[3] in CPU_ONLY]
    if sha256(("\n".join(raw) + "\n").encode("ascii")).hexdigest() != PORTABLE[stress]:
        raise ValueError("Changed portable rotation CPU words")
    counts = ((666, 152), (54, 0), (99, 0)) if stress else ((8, 4), (1, 0), (0, 0))
    summaries = [f"Portable vs Warp,{name},{forward},{slopes},{row.split(',', 5)[4]}"
                 for name, (forward, slopes), row in zip(CPU_ONLY, counts, raw)]
    if [line for line in lines if line.startswith("Portable vs Warp")] != summaries:
        raise ValueError("Missing or changed rotation differences")
    expected = [*raw, *reference(stress)[len(raw):]]
    return VERIFY(path, required, backends, "rotation", "PARALLIX_ROTATION",
                  "Rotation device checks passed", expected, key_fields=2)
