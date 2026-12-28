"""Validate binary64 CPU operator dispatch and raw Tape results."""

import hashlib
import struct

NAMES = ("acos asin atan atan2 cbrt cos cosh erf erfc erfcinv erfinv exp log log10 log2 pow "
         "sin sinh tan tanh").split()
LANES, SEED = 8193, 1807354091
DIGESTS = {
    (LANES, SEED): "56603537fa0f7526d6f05ffbdd11cab86f195e20354dcb227608cb54de2a624e",
    (1_000_000, 2797060021): "8f16faefc2198969f7899ed68b79d16b39c39d8ad1703be55dd4ae0aecba070b",
}
# Digest of only the fixed Warp CPU result section, excluding header and input table.
OUTPUT = "00b0e8ae59381f5937ecb2dd8c12855e1e7519d71651d54312f03c8c865fa7ef"
HOSTS = ("CPU", "CPU JIT", "cpp-jit-llvm")
ROW = struct.Struct(f"<{6 * len(NAMES)}I")


def markers(lanes=LANES, seed=SEED):
    """Select only normal Warp kernel calls compiled for the expected overloads."""
    return [*(f"PARALLIX_DOUBLE_OPERATOR,{name},3,float64" for name in NAMES),
            f"PARALLIX_DOUBLE_FIXTURE,{seed},{lanes},{DIGESTS[lanes, seed]}"]


def verify(path, required, *, lanes=LANES, seed=SEED):
    """Rehash every fixed row, then check per-function counters and adapter identities."""
    prefix = iter(markers(lanes, seed))
    pending = next(prefix)
    digest = hashlib.sha256()
    devices = set()
    device = None
    lane = op = 0
    done = False
    with path.open(encoding="utf-8") as stream:
        for line in stream:
            line = line.rstrip("\n")
            if line.startswith(("Double mismatch", "Double math mismatch", "Traceback (most recent call last)")):
                raise ValueError("Failed double math run")
            if line == "Double math checks passed":
                if done or pending or device or not devices:
                    raise ValueError("Invalid double math completion")
                done = True
                continue
            if not line.startswith("PARALLIX_DOUBLE"):
                continue
            if done:
                raise ValueError("Trailing double math evidence")
            if pending:
                if pending != line:
                    raise ValueError("Incorrect double math registration or fixture")
                pending = next(prefix, None)
                continue
            fields = line.split(",")
            if len(fields) < 4 or fields[1] not in HOSTS or fields[2] != "0":
                raise ValueError("Invalid double math adapter")
            current = fields[1], 0
            if current in devices or (device and device != current) or (not devices and current != ("CPU", 0)):
                raise ValueError("Unexpected double math adapter")
            device = current
            if fields[0] == "PARALLIX_DOUBLE_WORDS":
                if (lanes != LANES or op or lane >= LANES or fields[3] != str(lane)
                        or len(fields) != 4 + 6 * len(NAMES)):
                    raise ValueError("Invalid double math row")
                try:
                    digest.update(ROW.pack(*map(int, fields[4:])))
                except struct.error as error:
                    raise ValueError("Invalid double math word") from error
                lane += 1
            elif fields[0] == "PARALLIX_DOUBLE_COUNTS":
                if lanes == LANES and (lane != LANES or digest.hexdigest() != OUTPUT):
                    raise ValueError("Warp binary64 output mismatch")
                if fields[3:] != [str(seed), str(lanes), NAMES[op], "0", "0", "0"]:
                    raise ValueError("Invalid double math summary")
                op += 1
                if op == len(NAMES):
                    devices.add(device)
                    device = None
                    lane = op = 0
                    digest = hashlib.sha256()
            else:
                raise ValueError("Unknown double math record")
    if not done or not all(item in devices for item in required if item[0] in HOSTS):
        raise ValueError("Incomplete double math evidence")
    return devices


def attach(signatures, evidence, devices):
    """Credit only the checked CPU family, with separate value and derivative word pairs."""
    adapters = ", ".join(f"{name}[{index}]" for name, index in sorted(devices))
    for i, name in enumerate(NAMES):
        key = "kernel", "warp." + name, 3
        args = {"pow": ("x", "y"), "atan2": ("y", "x")}.get(name, ("x",))
        signature = "(" + ", ".join(args) + ")"
        inputs = ", ".join(f"{arg}=float64" for arg in args)
        if signatures.get(key) != (signature, inputs):
            raise ValueError(f"Changed binary64 math signature {key}")
        record = evidence.setdefault(key, ["unverified"] * 5)
        base = 6 * i
        observations = {0: f"{base} {base + 1}", 2: " ".join(str(base + j) for j in range(2, 6))}
        if len(devices) > 1:
            observations[3] = adapters
        for index, text in observations.items():
            sample = f"sampled double-math.host {text} (8193 rows, float64)"
            record[index] = sample if record[index] == "unverified" else f"{record[index]} | {sample}"
