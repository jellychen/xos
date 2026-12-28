"""Validate typed search fixtures and bind their exact Warp overloads."""

from functools import cache
from hashlib import sha256
from pathlib import Path
import runpy

HERE = Path(__file__).resolve().parent
VERIFY = runpy.run_path(str(HERE / "program-trace.py"))["verify_programs"]
TYPES = ("bfloat16", "float16", "float32", "float64", "int16", "int32", "int64", "int8",
         "uint16", "uint32", "uint64", "uint8")
COUNT, LANES, SEED = 73, 257, 393482651


def targets(name, generic=False):
    """Full and bounded searches and three shared array operations execute on every launch."""
    k = 12 if generic else TYPES.index(name)
    return (("lower_bound", k), ("lower_bound", k + 13), ("len", 4), ("empty", 1), ("zeros", 0))

STRESS_LANES, STRESS_SEED = 87383, 3004240411
GENERIC_SEED, GENERIC_STRESS_SEED = 2143581077, 2641857301
GENERIC_DIGEST = "265c295955a19753225beeaebee09ed583ea98d1bc739ad5b170c0bb7ab77c6c"
GENERIC_STRESS_DIGEST = "8538b9a94c9f3b274ed2870a295a33835ff2bab571269a6f252589672de0d1ce"


def count(lanes):
    """Exercise multi-level searches on a table that does not fit in a workgroup."""
    return 65539 if lanes >= 65543 else min(lanes - 4, COUNT)


@cache
def reference(generic=False):
    """Only the exact fixed CPU fixture may be linked to a registration."""
    seed_id = GENERIC_SEED if generic else SEED
    data = (HERE / ("search-generic-reference.txt" if generic else "search-reference.txt")).read_bytes()
    digest = GENERIC_DIGEST if generic else "447f1da07cd2cd7898c94a28603cdb7056c36b2c59d8ad330d0f1ae954a0854e"
    if sha256(data).hexdigest() != digest:
        raise ValueError("Changed typed search fixture")
    rows = []
    for name, line in zip(TYPES, data.decode("ascii").splitlines(), strict=True):
        width = 2 if name.endswith("64") else 1
        inputs = width * (COUNT + LANES) + 2 * LANES
        outputs = (4 + 3 * width) * LANES
        key, lanes, seed, *words = line.split()
        if ((key, lanes, seed) != (name, str(LANES), str(seed_id)) or len(words) != inputs + outputs
                or any(not 0 <= int(v) <= 0xffffffff for v in words)):
            raise ValueError("Malformed typed search record")
        rows.append((name, outputs, ",".join(words[inputs:])))
    return rows


def verify(path, required, backends, *, lanes=LANES, seed=None, generic=False):
    """Validate raw fixed output, or check counters for an expanded run separately."""
    fixed = GENERIC_SEED if generic else SEED
    if seed is None:
        seed = fixed
    if generic and (lanes, seed) not in ((LANES, fixed), (STRESS_LANES, GENERIC_STRESS_SEED)):
        raise ValueError("Invalid generic search batch")
    if not 128 <= lanes <= 1048576 or not 0 <= seed < 2**32:
        raise ValueError("Invalid search dimensions")
    raw = (lanes, seed) == (LANES, fixed)
    expected = [f"{name},{lanes},{seed},{lanes * (width // LANES)},0" + ("," + words if raw else "")
                for name, width, words in reference(generic)]
    return VERIFY(path, required, backends, "search", "PARALLIX_SEARCH", "Search checks passed", expected)


def verify_atomics(path, required, backends, seed=2983216147, *, dual=True):
    """All six atomic16 programs must report old, final and gradient counts in device order."""
    expected = [f"{kind},{op},{seed},327680,0,0,0"
                for kind in ("f16", "bf16") for op in ("add", "sub", "min", "max")
                if kind == "bf16" or op in ("add", "sub")]
    def verify(prefix):
        return VERIFY(path, required, backends, "atomic16", prefix,
                      "Atomic16 checks passed", expected, key_fields=2)

    roster = verify("PARALLIX_ATOMIC16")
    if dual:
        for prefix in ("PARALLIX_RAW_ATOMIC16", "PARALLIX_IR_ATOMIC16", "PARALLIX_RAW_IR_ATOMIC16"):
            if verify(prefix) != roster:
                raise ValueError("Mismatched atomic16 variant devices")
    return roster


def attach(signatures, evidence, bits):
    """Link the observed concrete searches and three shared fixed-array observations."""
    records = {
        ("empty", 1): ("(shape, dtype)", "shape=int32, dtype=Any", "private slot and payload"),
        ("zeros", 0): ("(shape, dtype)", "shape=tuple(int, Ellipsis), dtype=Any", "zero and stored payloads"),
        ("len", 4): ("(a)", "a=array(ndim=1, dtype=Any)", "leading extent"),
    }
    for k, name in enumerate(TYPES):
        desc = "arr=array(ndim=1, dtype=warp._src.types.Scalar), "
        records["lower_bound", k] = ("(arr, value)", desc + "value=" + name, name + " full")
        records["lower_bound", k + 13] = ("(arr, arr_begin, arr_end, value)",
                                           desc + "arr_begin=int32, arr_end=int32, value=" + name,
                                           name + " subrange")
    if set(records) != {key for name in TYPES for key in targets(name)}:
        raise ValueError("Changed search targets")
    for (name, ordinal), (signature, inputs, label) in records.items():
        key = ("kernel", "warp." + name, ordinal)
        if signatures.get(key) != (signature, inputs) or key in evidence:
            raise ValueError(f"Changed or duplicate search registration {key}")
        sample = f"sampled search.{name} ({label}, {LANES} probes per type)"
        evidence[key] = [sample, "unverified", "unverified", bits, "unverified"]



def attach_generic(signatures, evidence, devices):
    """Keep explicitly resolved calls separate from ordinary overload resolution."""
    scalar = "warp._src.types.Scalar"
    for ordinal, bounds, label in ((12, "", "full and private"), (25, "arr_begin, arr_end, ", "subrange")):
        key = ("kernel", "warp.lower_bound", ordinal)
        signature = f"(arr, {bounds}value)"
        limits = "arr_begin=int32, arr_end=int32, " if bounds else ""
        inputs = f"arr=array(ndim=1, dtype={scalar}), {limits}value={scalar}"
        if signatures.get(key) != (signature, inputs) or key in evidence:
            raise ValueError(f"Changed or duplicate generic search registration {key}")
        detail = f"explicit Warp overload, {label}, {len(TYPES)} types, {LANES} probes per type"
        sample = f"sampled search-generic.lower_bound ({detail})"
        bits = "sampled " + ", ".join(f"{name}[{i}]" for name, i in devices) if len(devices) > 1 else "unverified"
        evidence[key] = [sample, "unverified", "unverified", bits, "unverified"]
