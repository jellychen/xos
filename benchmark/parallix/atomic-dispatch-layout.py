"""Bind explicit Warp atomic overloads to independent per-program observations."""

from functools import cache
from hashlib import sha256
from pathlib import Path
import runpy

HERE = Path(__file__).resolve().parent
VERIFY = runpy.run_path(str(HERE / "program-trace.py"))["verify_programs"]
OPS = ("atomic_add", "atomic_sub", "atomic_min", "atomic_max", "atomic_and",
       "atomic_or", "atomic_xor", "atomic_exch", "atomic_cas")
INDICES = ("int16", "int32", "int64", "int8", "uint16", "uint32", "uint64", "uint8")
FAMILIES = ("array", "indexedarray", "fabricarray", "indexedfabricarray", "fixedarray")
ORDINALS = (8, 20, 32, 44, *range(48, 60))
SEED, LANES = 1588409279, 37


def programs():
    """Each group has nine integer operations and independently seeded floating reductions."""
    for ordinal in ORDINALS:
        family = FAMILIES[ordinal // 12]
        rank = max(1, ordinal - 55)
        dtype = INDICES[ordinal - 48] if 48 <= ordinal < 56 else "int32"
        label = f"{family}.{ordinal}"
        yield label + ".words", ordinal, family, rank, dtype, None
        # The native extrema adjoints do not compile on indexed or segmented storage.
        for op in OPS[:4 if family in ("fixedarray", "array") else 2]:
            yield label + "." + op, ordinal, family, rank, dtype, op


def sizes(case):
    """Return the input and output word counts for a single program."""
    _, _, family, rank, _, op = case
    fixed = family == "fixedarray"
    slots = 0 if fixed else LANES * (3 if "fabric" in family else 1)
    if not op:
        cells = (3 << (rank - 1)) * LANES if fixed else slots
        return 10 * LANES + slots, 18 * LANES + cells
    return LANES + 2 * (LANES if fixed else slots), 4 * LANES + (LANES if fixed else slots)


def decode(data, seed):
    """Validate ordered raw fixtures, live controls and independently seeded contributions."""
    rows = []
    for desc, line in zip(programs(), data.decode("ascii").splitlines(), strict=True):
        label, ordinal, family, rank, dtype, op = desc
        name, run, *values = line.split()
        inputs, outputs = sizes(desc)
        if (name != label or run != str(seed) or len(values) != inputs + outputs
                or not all(v.isdecimal() and int(v) < 2**32 for v in values)):
            raise ValueError(f"Malformed explicit atomic fixture {label}")
        if op:
            weights, isolated, mixed = (values[-i * LANES:-(i - 1) * LANES or None] for i in (3, 2, 1))
            active = sum(int(word) != 0 for word in isolated)
            if (any(int(w) == 0 for w in weights) or any(a == b for a, b in zip(isolated, mixed))
                    or (family in FAMILIES[1:4] and active != 0)
                    or (family in ("array", "fixedarray") and
                        (active == 0 or (op in OPS[2:4] and active == LANES)))):
                raise ValueError(f"Missing gradient control for {label}")
        rows.append(",".join([name, run, *values[inputs:]]))
    if len(rows) != 74:
        raise ValueError("Incomplete explicit atomic programs")
    return rows


@cache
def reference():
    """Allow only pinned CPU fixture bytes into the coverage inventory."""
    data = (HERE / "atomic-dispatch-reference.txt").read_bytes()
    if sha256(data).hexdigest() != "8e2f54c03acc3df739032095145162b44a1a4e741bd4acbe9d74060bf49f3490":
        raise ValueError("Changed explicit Warp atomic fixture")
    return decode(data, SEED)


def verify(path, required, backends, *, cases=None):
    """Require every expected word, the CPU anchor and the same adapters for each program."""
    return VERIFY(path, required, backends, "atomic dispatch", "PARALLIX_ATOMIC_DISPATCH",
                  "Atomic dispatch checks passed", reference() if cases is None else cases)


def attach(signatures, evidence, bits):
    """Count explicit selections independently of public automatic dispatch."""
    forward, reverse = set(), set()
    for label, ordinal, family, rank, dtype, op in programs():
        index = dtype if 48 <= ordinal < 56 else "warp._src.types.Int"
        array = "fixedarray(shape=(0,), dtype=Any)" if family == "fixedarray" else f"{family}(ndim=1, dtype=Any)"
        for name in [op] if op else OPS:
            key = ("kernel", "warp." + name, ordinal)
            args = {"arr": array, **{axis: index for axis in "ijkl"[:rank]}}
            if name == "atomic_cas":
                args["compare"] = "Any"
            args["value"] = "Any"
            expected = "(" + ", ".join(args) + ")", ", ".join(f"{k}={v}" for k, v in args.items())
            if signatures.get(key) != expected:
                raise ValueError(f"Changed explicit atomic signature {key}")
            sample = f"sampled atomic-dispatch.{label} (explicit Warp overload {ordinal}"
            if op is None:
                if key in evidence or key in forward:
                    raise ValueError(f"Repeated explicit atomic registration {key}")
                column = 2 * OPS.index(name)
                result = f"{sample}, u32 old/new columns {column}/{column+1}, full storage)"
                evidence[key] = [result, "unverified", "unverified", bits, "unverified"]
                forward.add(key)
            else:
                if key not in forward or key in reverse or evidence[key][2] != "unverified":
                    raise ValueError(f"Unexpected explicit atomic gradient {key}")
                mode = "Tape" if family in ("array", "fixedarray") else "typed CPU adjoint"
                evidence[key][0] += f" | {sample}, f32 old and final)"
                evidence[key][2] = f"{sample}, {mode}, {LANES} isolated and {LANES} mixed gradients)"
                reverse.add(key)
    if len(forward) != 144 or len(reverse) != 58:
        raise ValueError("Missing explicit atomic evidence")
