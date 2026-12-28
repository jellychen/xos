"""Cross-check generic shaped programs and their selection modes against the Warp catalog."""

import csv
from functools import cache
from hashlib import sha256
from math import prod
from pathlib import Path
import runpy

HERE = Path(__file__).resolve().parent
VERIFY = runpy.run_path(str(HERE / "program-trace.py"))["verify_programs"]
FIXED, SEED = 67, 3825571291
STRESS = (4097, 1984396113)
FIXTURE = "d999fff91945f807a9090f019f0077c0c1a60a6281fb59c144bbbe704b495259"
STRESS_FIXTURE = "6c6ded21472e12449409b227e34e7d2abdf9f4ddab36f52d1044b75ee6b7c0fc"
MANIFEST = "e12e7711cc668382f51352eaa12643457122286f50c612b25361fbefc38441bc"
SHAPES = {"s": (), "u": (2,), "v": (3,), "f": (5,), "x": (6,), "q": (4,), "t": (7,),
          "r": (2, 3), "c": (3, 2), "d": (2, 2), "m": (3, 3), "a": (4, 4), "g": (5, 5)}
# Each tuple names the expected ordinal, argument types and result. An asterisk
# means a concrete overload would shadow the requested generic declaration.
CASES = """
add 49 ff f
add 53* qq q
add 66 rr r
add 70* tt t
sub 49 ff f
sub 62 rr r
sub 66* qq q
sub 70* tt t
neg 49 f f
neg 53* q q
neg 66 r r
pos 49 f f
pos 53* q q
pos 66 r r
mul 49 fs f
mul 86 sf f
mul 90* qs q
mul 94* sq q
mul 98* qq q
mul 111 sr r
mul 124 rs r
mul 137 rv u
mul 150 ur v
mul 167* tt t
mul 171* st t
mul 175* ts t
div 49 fs f
div 86 sf f
div 99 rs r
div 112 sr r
div 116* qs q
div 120* sq q
lerp 17 ffs f
lerp 30 rrs r
lerp 34* qqs q
lerp 38* tts t
cross 11* vv v
cw_div 36 ff f
cw_div 49 rr r
cw_mul 36 ff f
cw_mul 49 rr r
ddot 12 rr s
determinant 3* d s
determinant 7* m s
determinant 11* a s
diag 12 f g
dot 40* qq s
get_diag 12 g f
identity 0 - g
inverse 3* d d
inverse 7* m m
inverse 11* a a
inverse_approx 0 d d
inverse_approx 1 m m
inverse_approx 2 a a
length 12 f s
length 16* q s
length_sq 36 f s
length_sq 40* q s
matrix 1 ssssss r
matrix_from_cols 0 vv c
matrix_from_rows 0 vv r
norm_huber 0 fs s
norm_l1 0 f s
norm_l2 0 f s
norm_pseudo_huber 0 fs s
normalize 16* q q
outer 12 uv r
skew 3* v m
smooth_normalize 0 fs f
trace 12 g s
transpose 12 r c
vector 0 sssss f
quat_from_matrix 3* m q
quat_from_matrix 7* a q
quat_identity 0 - q
quat_inverse 3* q q
quat_rotate 3* qv v
quat_rotate_inv 3* qv v
quat_to_matrix 3* q m
quaternion 0 - q
quaternion 1 ssss q
quaternion 2 vs q
quaternion 3 q q
spatial_bottom 3* x v
spatial_cross 3* xx x
spatial_cross_dual 3* xx x
spatial_dot 3* xx s
spatial_top 3* x v
transform_get_rotation 3* t q
transform_get_translation 3* t v
transform_inverse 3* t t
transform_multiply 3* tt t
transform_point 3* tv v
transform_point 7* av v
transform_set_rotation 3* tq t
transform_set_translation 3* tv t
transform_vector 3* tv v
transform_vector 7* av v
transformation 0 vq t
transformation 1 sssssss t
norm_huber 0 vs s
norm_pseudo_huber 0 vs s
smooth_normalize 0 vs v
"""


def cases():
    """Yield the execution order shared by Warp, the replay and the independent audit."""
    for line in CASES.strip().splitlines():
        name, index, args, result = line.split()
        yield name, int(index.rstrip("*")), index.endswith("*"), args.strip("-"), result


def widths(args, result):
    """Return operand, primal and gradient counts independently of any recorded log."""
    incoming = sum(prod(SHAPES[kind]) for kind in args)
    forward = prod(SHAPES[result])
    return incoming + (forward if args else 0), forward, incoming


def digest(path):
    """Hash canonical text lines on both LF and CRLF hosts."""
    hasher = sha256()
    with path.open("rb") as stream:
        for line in stream:
            hasher.update(line.replace(b"\r\n", b"\n"))
    return hasher.hexdigest()


@cache
def manifest():
    """Verify actual registration selection, input layouts and derivative destinations."""
    path = HERE / "aggregate-samples.csv"
    if digest(path) != MANIFEST:
        raise ValueError("Changed aggregate registration trace")
    rows = list(csv.DictReader(path.read_text(encoding="ascii").splitlines()))
    for entry, (name, ordinal, direct, args, result) in zip(rows, cases(), strict=True):
        expected = (name, str(ordinal), "explicit" if direct else "ordinary", args or "-", result)
        if tuple(entry[k] for k in ("name", "ordinal", "selection", "arguments", "result")) != expected:
            raise ValueError(f"Incorrect aggregate call {expected}")
    if len(rows) != 104 or len({(r["name"], r["ordinal"]) for r in rows}) != 101:
        raise ValueError("Unexpected aggregate case count")
    return rows


@cache
def reference(stress=False):
    """Collect every fixed result word or the full set of per-program stress expectations."""
    manifest()
    lanes, seed = STRESS if stress else (FIXED, SEED)
    records = []
    path = HERE / "aggregate-reference.txt"
    if digest(path) != FIXTURE:
        raise ValueError("Changed aggregate reference data")
    with path.open(encoding="ascii") as fixture:
        for name, ordinal, _, args, result in cases():
            label = f"{name}.{ordinal}"
            if fixture.readline().split() != [name, str(ordinal), args or "-", result, str(FIXED), str(SEED)]:
                raise ValueError(f"Incorrect aggregate header for {label}")
            inputs, forward, gradients = widths(args, result)
            fields = [label, args or "-", result, str(lanes), str(seed), str(forward), str(gradients), "0"]
            for _ in range(FIXED):
                words = fixture.readline().split()
                if len(words) != inputs + forward + gradients:
                    raise ValueError(f"Incorrect aggregate width for {label}")
                if not stress:
                    fields.extend(words[inputs:])
            records.append(",".join(fields))
        if fixture.read():
            raise ValueError("Trailing aggregate data")
    return records


def verify(path, required, backends, *, stress=False):
    """Require a CPU-first complete, ordered trace and exactly one consistent total."""
    devices = VERIFY(path, required, backends, "aggregate", "PARALLIX_AGGREGATE",
                     "Aggregate checks passed", reference(stress))
    lanes = STRESS[0] if stress else FIXED
    count = sum(sum(widths(args, result)[1:]) for _, _, _, args, result in cases())
    total = f"Compared aggregate words {len(devices) * count * lanes}"
    with path.open(encoding="utf-8") as stream:
        footer = [line.rstrip() for line in stream if line.startswith(("Compared aggregate", "Aggregate checks"))]
    if footer != [total, "Aggregate checks passed"]:
        raise ValueError("Invalid aggregate total or completion")
    return devices


def attach(signatures, evidence, bits):
    """Attach observed columns after verification, preserving previous independent samples."""
    for entry, (name, ordinal, direct, args, result) in zip(manifest(), cases(), strict=True):
        key = ("kernel", "warp." + name, ordinal)
        if signatures.get(key) != (entry["signature"], entry["inputs"]):
            raise ValueError(f"Changed aggregate signature {key}")
        record = evidence.setdefault(key, ["unverified", "unverified", "unverified", bits, "unverified"])
        _, forward, gradients = widths(args, result)
        mode = "explicit" if direct else "ordinary"
        label = f"aggregate.{mode}.{name}.{ordinal}.{args or '-'}"
        for index, offset, width in ((0, 0, forward), (2, forward, gradients)):
            if width:
                columns = " ".join(map(str, range(offset, offset + width)))
                sample = f"sampled {label} {columns} ({FIXED} f32 lanes)"
                record[index] = sample if record[index] == "unverified" else f"{record[index]} | {sample}"
        if bits != "unverified" and bits not in record[3]:
            record[3] = bits if record[3] == "unverified" else f"{record[3]} | {bits}"

