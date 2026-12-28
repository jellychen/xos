"""Audit Warp declarations and compare raw Parallix results across test hosts."""

import argparse
from collections import Counter
from functools import cache
from hashlib import sha256
from itertools import groupby
import csv
from pathlib import Path
import re
import runpy
import struct

BACKENDS = {"CPU", "CPU JIT", "cpp-jit-llvm", "Metal", "WebGPU (Dawn)", "Vulkan",
            "OpenCL", "HIP", "Level Zero", "DirectX 12", "CUDA"}
TENSOR_BACKENDS = {"Core ML", "MPSGraph", "BNNS", "OpenVINO"}
# Pin the full per-device trace. A common truncated prefix cannot certify a run.
EXPECTED_WORDS = 937619
# Each decomposition program writes one lane-major block, including both bases.
FACTORS = {"svd2": (22, 10), "svd3": (32, 21), "qr3": (53, 18), "eig3": (71, 12)}
# Only full passing sweep labels count. Compare all six in angle-sweep-reference.py.
VOLUME_WIDTHS = {
    "volume_lookup_f": 4, "volume_sample_f": 3, "volume_sample_grad_f": 4, "volume_sample_grad": 4,
    "volume_sample_grad_index": 4, "volume_index_to_world": 3, "volume_world_to_index": 3,
    "volume_index_to_world_dir": 3, "volume_world_to_index_dir": 3, "volume_lookup_i": 2,
    "volume_lookup_v": 6,
}
ANGLE_SWEEPS = {"atan2.axes": 64, "asin.sweep": 65, "tanh.sweep": 65}
# Inputs and approximate forward erfc values stay out of the exact count.
MATRIX_BLOCKS = {"transform_from_matrix": (1, 16, 7), "transform_decompose": (3, 16, 10),
                 "quat_from_matrix": (5, 9, 4)}
GAUSSIAN_BLOCKS = {"erf": 13, "erfc": 13, "erfinv": 10, "erfcinv": 10}
# Only the four-column ray blocks in these mixed traces are compared here.
# File, first row, first observation, ray count.
RAY_BLOCKS = {"spatial": ("reference.txt", 16, 112, 4),
              "views": ("view-reference.txt", 4, 8, 257)}
# Pinned inputs, forward columns and Tape VJPs per row. Each block has nine lanes.
LINEAR_SHAPES = {
    "linear.vec2": (4, 35, 6), "linear.vec3": (6, 62, 15), "linear.vec4": (8, 57, 12),
    "linear.vec5": (10, 68, 15), "linear.vec6": (12, 79, 18),
    "linear.mat13": (3, 14, 3), "linear.mat23": (6, 24, 6), "linear.mat32": (6, 29, 6),
    "linear.mat22": (4, 31, 12), "linear.mat33": (9, 59, 27), "linear.mat44": (16, 97, 48),
}
RIGID_SHAPES = {
    "rigid.quaternion": (9, 51, 85), "rigid.rotation": (7, 15, 18),
    "rigid.transform": (18, 76, 128),
}
INTEGER_SHAPES = {
    f"integer.{kind}{bits}": (0, 68 if bits == 64 else 36, 0)
    for bits in (8, 16, 32, 64) for kind in ("int", "uint")
}
ATOMIC_SHAPES = {
    **{f"atomic.{kind}": (0, 56, 0)
       for kind in ("int16", "int32", "int64", "int8", "uint16", "uint32", "uint64", "uint8")},
    **{f"atomic.rank{rank}": (0, 54 + 2**rank, 0) for rank in (2, 3, 4)},
    "atomic.float": (2, 18, 0),
}
FABRIC_SHAPES = {
    **{f"fabric.{kind}": (0, 42, 0)
       for kind in ("int16", "int32", "int64", "int8", "uint16", "uint32", "uint64", "uint8", "rows")},
    "fabric.float": (0, 14, 0),
}
INTEGER_VECTOR_SHAPES = {
    f"vec{width}.{kind}{bits}": (5 * width * words, ((21 + int(width == 3)) * width + 6) * words, 0)
    for bits in (8, 16, 32, 64) for kind in ("int", "uint")
    for width in (2, 3, 4) for words in (1 + int(bits == 64),)
}
FLOAT64_SHAPES = {
    f"scalar64.{key}": (8, 2, 6 if key in
        "add sub mul div mod neg pos abs clamp copysign degrees lerp max min radians smoothstep sqrt value".split() else 0)
    for key in ("add sub mul div floordiv mod neg pos abs ceil clamp copysign degrees floor "
                "frac lerp max min nonzero radians rint round sign smoothstep sqrt step trunc value isfinite isinf isnan").split()
}
FLOAT16_SHAPES = {f"scalar16.{kind}": (5, 51, 114) for kind in ("float16", "bfloat16")}
FLOAT_VECTOR_SHAPES = {
    f"floatvec.{kind}.{w}": (3 * w, (17 + int(w == 3)) * w + 10 + (2 + int(w == 3)) * w * w
                            if kind == "float16" else 7 * w + 3, 0)
    for kind in ("float16", "float32") for w in (2, 3, 4, 6)
}
FLOAT32_SHAPES = {"scalar.float32": (9, 31, 0)}
HALF_MATRIX_SHAPES = dict(runpy.run_path(str(Path(__file__).with_name("matrix-half-layout.py")))["shapes"]())
SHAPED = dict(runpy.run_path(str(Path(__file__).with_name("shaped-layout.py")))["shapes"]())
RIGID = runpy.run_path(str(Path(__file__).with_name("rigid-precision-layout.py")))
TEXTURE = runpy.run_path(str(Path(__file__).with_name("texture-adjoint-layout.py")))
SAMPLING = runpy.run_path(str(Path(__file__).with_name("volume-sampling-layout.py")))
AFFINE = runpy.run_path(str(Path(__file__).with_name("volume-affine-layout.py")))
AGGREGATE = runpy.run_path(str(Path(__file__).with_name("aggregate-layout.py")))
GENERIC = runpy.run_path(str(Path(__file__).with_name("generic-layout.py")))
QUATERNION = runpy.run_path(str(Path(__file__).with_name("quaternion-angle-layout.py")))
FACTOR = runpy.run_path(str(Path(__file__).with_name("factor-layout.py")))
ROTATION = runpy.run_path(str(Path(__file__).with_name("rotation-layout.py")))
DOUBLES = runpy.run_path(str(Path(__file__).with_name("double-math-layout.py")))
SCALARS = runpy.run_path(str(Path(__file__).with_name("scalar-adjoint-layout.py")))
RAYS = runpy.run_path(str(Path(__file__).with_name("ray-layout.py")))
ATOMIC_DISPATCH = runpy.run_path(str(Path(__file__).with_name("atomic-dispatch-layout.py")))
FIELDS = runpy.run_path(str(Path(__file__).with_name("field-layout.py")))
PRINT = runpy.run_path(str(Path(__file__).with_name("print-layout.py")))
LAUNCH = runpy.run_path(str(Path(__file__).with_name("launch-layout.py")))
NEAR = runpy.run_path(str(Path(__file__).with_name("near-layout.py")))
REJECTIONS = runpy.run_path(str(Path(__file__).with_name("atomic-rejection-layout.py")))
CONTACT = runpy.run_path(str(Path(__file__).with_name("contact-layout.py")))
TILE_STATE = runpy.run_path(str(Path(__file__).with_name("tile-state-layout.py")))
TRIANGULAR = runpy.run_path(str(Path(__file__).with_name("triangular-layout.py")))
PIVOT = runpy.run_path(str(Path(__file__).with_name("pivot-layout.py")))
SPECTRUM = runpy.run_path(str(Path(__file__).with_name("spectrum-layout.py")))
ELEMENTS = runpy.run_path(str(Path(__file__).with_name("elements-layout.py")))
TILE_ATOMIC = runpy.run_path(str(Path(__file__).with_name("tile-atomic-layout.py")))
PRESENCE = runpy.run_path(str(Path(__file__).with_name("presence-layout.py")))
GEMM = runpy.run_path(str(Path(__file__).with_name("gemm-layout.py")))
CURSOR = runpy.run_path(str(Path(__file__).with_name("cursor-layout.py")))
POINT = runpy.run_path(str(Path(__file__).with_name("mesh-point-layout.py")))
GRID = runpy.run_path(str(Path(__file__).with_name("grid-precision-layout.py")))
SEARCH = runpy.run_path(str(Path(__file__).with_name("search-layout.py")))
TILE_ADJOINTS = runpy.run_path(str(Path(__file__).with_name("tile-adjoint-layout.py")))
ATOMIC_VIEWS = runpy.run_path(str(Path(__file__).with_name("atomic-view-layout.py")))
ATOMIC_ADJOINTS = runpy.run_path(str(Path(__file__).with_name("atomic-adjoint-layout.py")))
INTEGER_ADJOINTS = runpy.run_path(str(Path(__file__).with_name("integer-adjoint-layout.py")))
INTEGER_ADJOINT_SHAPES = dict(INTEGER_ADJOINTS["shapes"]())
RAW_SHAPES = (INTEGER_ADJOINT_SHAPES | FLOAT64_SHAPES | SHAPED | HALF_MATRIX_SHAPES | FLOAT32_SHAPES | FLOAT_VECTOR_SHAPES | FLOAT16_SHAPES | RIGID_SHAPES |
              INTEGER_SHAPES | ATOMIC_SHAPES | FABRIC_SHAPES | INTEGER_VECTOR_SHAPES)
SHAPES = LINEAR_SHAPES | RAW_SHAPES
GEOMETRY_SETS = ("aabb", "sphere", "ray", "capsule", "group-box", "mesh-box", "mesh-sphere",
                 "group-ray", "group-closest", "group-any", "group-count")
GEOMETRY_COUNTS = {label: 24 if label in ("mesh-box", "mesh-sphere") else 12 for label in GEOMETRY_SETS}
GEOMETRY_COUNTS.update({"triangle-contact": 208, "pseudonormal": 12, "winding": 12, "signed-distance": 24})
STRESS_WIDTHS = {
    "particles": 6, "combo": 16, "feedback": 64, "atomic": 64, "float16": 78,
    # Equal lane counts per type. Six single-word and two dual-word traces.
    "integer": sum(f for _, f, _ in INTEGER_SHAPES.values()) // len(INTEGER_SHAPES),
    "rigid": sum(f + g for _, f, g in RIGID_SHAPES.values()),
    **dict.fromkeys(("uniform", "adversarial", "grid"), sum(f + g for _, f, g in LINEAR_SHAPES.values())),
}
INDEX = Path(__file__).resolve().parents[2] / "components/parallix/warp-api.csv"


def gaps(path):
    """Validate a single completed coverage run and report missing names by domain."""
    with INDEX.open(encoding="utf-8") as source:
        groups = {row["symbol"].removeprefix("warp."): row["group"] for row in csv.DictReader(source)
                  if row["scope"] == "kernel"}
    lines = path.read_text(encoding="utf-8").splitlines()
    if lines.count("Parallix checks passed") != 1 or "Parallix bit comparison failed" in lines:
        raise ValueError("Expected one successful PARALLIX_COVERAGE=1 run")
    missing = [line.removeprefix("Missing ") for line in lines if line.startswith("Missing ")]
    if len(missing) != len(set(missing)) or set(missing).difference(groups):
        raise ValueError("Repeated or unknown name in the missing set")
    removed = [match[1] for line in lines if (match := re.fullmatch(r"Removed (\w+)", line))]
    if removed != ["select"] or set(removed).intersection(missing):
        raise ValueError("Missing or invalid Warp removal diagnostics")
    diagnostics = Counter(groups[key] for key in removed)
    totals = Counter(groups.values())
    counts = Counter(groups[key] for key in missing)
    seen = set()
    for line in lines:
        if not line.startswith("Coverage "):
            continue
        group, single, other, rejected, absent = line.removeprefix("Coverage ").split(" | ")
        values = tuple(map(int, (single, other, rejected, absent)))
        if (group in seen or group not in totals or min(values) < 0 or
                sum(values) != totals[group] or values[2] != diagnostics[group] or values[-1] != counts[group]):
            raise ValueError(f"Inconsistent counts for {group}")
        seen.add(group)
    covered = len(groups) - len(missing) - len(removed)
    summary = f"Warp names with sampled overloads: {covered}/{len(groups)} (removed: {len(removed)}, remaining names: {len(missing)})"
    if seen != set(totals) or lines.count(summary) != 1:
        raise ValueError("Incomplete coverage report. Re-run with PARALLIX_COVERAGE=1")
    print(summary)
    for group, count in counts.most_common():
        names = sorted(key for key in missing if groups[key] == group)
        print(f"{group} {count}/{totals[group]} missing", ", ".join(names))
    return set(missing)


def missing_filtered_sample(row, *, omit_host=False, omit_explicit=False):
    """Retain independent samples for each required direction of one active signature."""
    def available(field):
        for part in row[field].split(" | "):
            if not part.startswith("sampled "):
                continue
            label = part.split(" ", 2)[1]
            if omit_host and label in {"scalar-adjoint.host", "generic-tape.host",
                                       "field.angular.host", "double-math.host", "quaternion-angle.host", "rotation.host"}:
                continue
            if omit_explicit and (label.startswith(("aggregate.explicit.", "generic.explicit.",
                                                    "atomic-dispatch."))
                                  or label == "generic-tape.host" or "explicit Warp overload" in part):
                continue
            return True
        return False

    return not available("forward") or (row["warp_differentiable"] == "True" and not available("gradient"))


def coverage_report(inventory, output, missing=None):
    """Distinguish sampled overloads, unverified overloads and removed signatures."""
    with INDEX.open(encoding="utf-8") as source:
        groups = {r["symbol"]: r["group"] for r in csv.DictReader(source) if r["scope"] == "kernel"}
    counts = {key: Counter() for key in groups}
    with inventory.open(encoding="utf-8") as source:
        rows = [row for row in csv.DictReader(source) if row["scope"] == "kernel"]
    if len(rows) != 2934 or {r["symbol"] for r in rows} != groups.keys():
        raise ValueError("Incomplete Warp kernel inventory")
    if len({(r["symbol"], int(r["ordinal"])) for r in rows}) != len(rows):
        raise ValueError("Duplicate Warp kernel registration")
    worklist = []
    for row in rows:
        item = counts[row["symbol"]]
        item["registered"] += 1
        if row["symbol"] == "warp.select":
            item["removed"] += 1
            continue
        item["active"] += 1
        item["missing_without_host"] += missing_filtered_sample(row, omit_host=True)
        item["missing_without_explicit"] += missing_filtered_sample(row, omit_explicit=True)
        item["missing_without_both"] += missing_filtered_sample(row, omit_host=True, omit_explicit=True)
        # One signature may be missing both the primal and its derivative.
        # Count it once in the worklist and never require gradients of a
        # registration that Warp marks as non-differentiable.
        forward = row["forward"].startswith("sampled ")
        differentiable = row["warp_differentiable"] == "True"
        gradient = row["gradient"].startswith("sampled ")
        needs_gradient = differentiable and not gradient
        if not forward or needs_gradient:
            item["missing_either_sample"] += 1
            reason = "gradient" if forward else "both" if needs_gradient else "forward"
            worklist.append((groups[row["symbol"]], row["symbol"], row["ordinal"],
                             row["signature"], row["inputs"], row["warp_differentiable"], reason))
        if not forward and needs_gradient:
            item["missing_both_samples"] += 1
        if forward:
            item["forward_samples"] += 1
        else:
            item["no_forward_sample"] += 1
        if differentiable:
            item["marked_differentiable"] += 1
            if gradient:
                item["gradient_samples"] += 1
            else:
                item["no_gradient_sample"] += 1

    def totals(keys):
        return sum((counts[symbol] for symbol in keys), Counter())

    fields = ("registered", "removed", "active", "forward_samples", "no_forward_sample",
              "marked_differentiable", "gradient_samples", "no_gradient_sample",
              "missing_both_samples", "missing_either_sample",
              "missing_without_host", "missing_without_explicit", "missing_without_both")
    total = totals(groups)
    with output.open("w", encoding="utf-8", newline="") as stream:
        writer = csv.writer(stream)
        writer.writerow(("level", "group", "symbol", *fields))
        writer.writerow(("all", "", "", *(total[key] for key in fields)))
        for group in sorted(set(groups.values())):
            members = sorted(key for key, value in groups.items() if value == group)
            current = totals(members)
            writer.writerow(("group", group, "", *(current[key] for key in fields)))
            for symbol in members:
                writer.writerow(("symbol", group, symbol, *(counts[symbol][key] for key in fields)))
    if missing is not None:
        with missing.open("w", encoding="utf-8", newline="") as stream:
            writer = csv.writer(stream)
            writer.writerow(("group", "symbol", "ordinal", "signature", "inputs",
                             "warp_differentiable", "missing"))
            writer.writerows(sorted(worklist, key=lambda row: (row[0], row[1], int(row[2]))))
    print(f"Active kernel registrations: {total['active']}, no forward samples: "
          f"{total['no_forward_sample']}, no gradient samples among marked differentiable: "
          f"{total['no_gradient_sample']}")
    print(f"Distinct registrations missing forward or applicable gradient samples "
          f"{total['missing_either_sample']} (missing both {total['missing_both_samples']})")
    print(f"Gaps excluding host-only samples {total['missing_without_host']}, "
          f"excluding explicit selections {total['missing_without_explicit']}, "
          f"excluding both {total['missing_without_both']}")
    return total


def registry(path, missing_names=None, sample_logs=(), atomic_logs=(), ray_logs=(), scalar_host_log=None,
             rigid_logs=(), view_logs=(), tile_logs=(), search_logs=(), dispatch_logs=(), field_logs=(),
             near_logs=(), atomic_rejections=None, launch_logs=(), generic_logs=(), scalar_generic_log=None,
             double_host_log=None, aggregate_logs=(), affine_logs=(), sampling_logs=(), texture_logs=(),
             quaternion_host_log=None, quaternion_logs=(), rotation_host_log=None, rotation_logs=(), factor_logs=(), grid_logs=(), point_logs=(), cursor_logs=(), contact_logs=(), state_logs=(), triangular_logs=(), pivot_logs=(), spectrum_logs=(), gemm_logs=(), elements_logs=(), tile_atomic_logs=(), presence_logs=(), generic_search_logs=(), print_logs=()):
    """Expand runtime registrations. A sampled name never closes an overload."""
    import warp
    from warp._src import context, types

    if warp.__version__ != "1.20.1":
        raise ValueError("Expected a fresh Warp 1.20.1 interpreter")
    with INDEX.open(encoding="utf-8") as source:
        items = list(csv.DictReader(source))
    names = {row["symbol"].removeprefix("warp.") for row in items if row["scope"] == "kernel"}
    api = [row for row in items if row["scope"] == "api"]
    if len(names) != 304 or len(api) != 2225 or len(items) != 2529:
        raise ValueError("Unexpected documentation inventory")
    if len({(row["scope"], row["symbol"]) for row in items}) != len(items):
        raise ValueError("Duplicate inventory entry")
    missing = names.difference(context.builtin_functions)
    if missing:
        raise ValueError(f"Unregistered documented names {sorted(missing)}")
    rows = []
    for key, function in sorted(context.builtin_functions.items()):
        scope = "kernel" if key in names else "additional"
        for i, op in enumerate(getattr(function, "overloads", [function])):
            inputs = ", ".join(f"{k}={types.type_repr(v)}" for k, v in op.input_types.items())
            signature = re.sub(r" at 0x[0-9a-fA-F]+", "", str(op.signature))
            rows.append((scope, f"warp.{key}", i, signature, inputs, op.is_differentiable, op.hidden, op.variadic))
    counts = Counter(row[0] for row in rows)
    print(f"Warp {warp.__version__}, {len(names)} documented kernel names, {len(context.builtin_functions)} registered")
    print(f"Registrations {dict(counts)}, host API entries {len(api)}")
    if counts != {"kernel": 2934, "additional": 540} or len(context.builtin_functions) != 359:
        raise ValueError("Runtime registration drift. Review the added or missing signatures.")
    if missing_names is not None:
        unbound = sum(scope == "kernel" and symbol.removeprefix("warp.") in missing_names
                      for scope, symbol, *_ in rows)
        print(f"{unbound} registrations belong to the {len(missing_names)} missing names")
    evidence = samples(sample_logs, rows, atomic_logs, ray_logs, scalar_host_log, rigid_logs,
                       view_logs, tile_logs, search_logs, dispatch_logs, field_logs, near_logs, launch_logs,
                       generic_logs, scalar_generic_log, double_host_log, aggregate_logs, affine_logs, sampling_logs, texture_logs,
                       quaternion_host_log, quaternion_logs, rotation_host_log, rotation_logs, factor_logs, grid_logs, point_logs, cursor_logs, contact_logs, state_logs, triangular_logs, pivot_logs, spectrum_logs, gemm_logs, elements_logs, tile_atomic_logs, presence_logs, generic_search_logs, print_logs) if sample_logs else {}
    if atomic_rejections:
        REJECTIONS["verify"](atomic_rejections)
        REJECTIONS["attach"]({row[:3]: row[3:5] for row in rows}, evidence)
        print("100 reproduced atomic restrictions recorded as errors only")
    rows.extend(("api", row["symbol"], "", row["kind"], "", "", "", "") for row in api)
    with path.open("w", newline="", encoding="utf-8") as out:
        writer = csv.writer(out)
        writer.writerow(["scope", "symbol", "ordinal", "signature", "inputs", "warp_differentiable",
                         "hidden", "variadic", "forward", "boundaries", "gradient", "backend_bits", "errors"])
        for row in rows:
            writer.writerow([*row, *evidence.get(row[:3], ["unverified"] * 5)])


def streams(path):
    """Reject incomplete runs, even if the collected prefix happens to match."""
    devices = []
    complete = False
    for line in path.read_text(encoding="utf-8").splitlines():
        if line.startswith("PARALLIX_DEVICE,"):
            _, name, ordinal = line.split(",")
            if complete or name not in BACKENDS or int(ordinal) < 0:
                raise ValueError(f"Unexpected device in {path}")
            devices.append((name, ordinal, []))
        elif line.startswith("PARALLIX_WORD,"):
            _, label, raw = line.split(",")
            if complete or not devices or not label or not 0 <= int(raw) < 2**32:
                raise ValueError(f"Malformed result in {path}")
            devices[-1][2].append((label, int(raw)))
        elif line in ("Parallix checks passed", "Parallix bit comparison failed"):
            if complete:
                raise ValueError(f"Multiple runs in {path}. Supply one file per run.")
            complete = line
    if not complete or not devices or devices[0][:2] != ("CPU", "0"):
        raise ValueError(f"No complete CPU-anchored comparison stream in {path}")
    for name, ordinal, words in devices:
        if len(words) != EXPECTED_WORDS:
            raise ValueError(f"{path} {name}[{ordinal}] has {len(words)} of {EXPECTED_WORDS} observations")
    if len({(name, int(index)) for name, index, _ in devices}) != len(devices):
        raise ValueError(f"Repeated adapter in {path}")
    return devices, complete == "Parallix checks passed"


def cpu_words(path):
    """Read the portable CPU reference as ordered label and hexadecimal word pairs."""
    lines = path.read_text(encoding="ascii").splitlines()
    if not lines or lines[0] != f"Parallix CPU v1 Warp 1.20.1 {EXPECTED_WORDS}":
        raise ValueError(f"Invalid CPU reference header in {path}")
    result = []
    for line in lines[1:]:
        fields = line.split()
        if not 2 <= len(fields) <= 13 or any(not re.fullmatch("[0-9a-f]{8}", x) for x in fields[1:]):
            raise ValueError(f"Invalid CPU reference row at word {len(result)}")
        result.extend((fields[0], int(x, 16)) for x in fields[1:])
    if len(result) != EXPECTED_WORDS:
        raise ValueError(f"Incomplete CPU reference, {len(result)} of {EXPECTED_WORDS} words")
    return result


def check_cpu(words, reference=None):
    """Report the first unequal word before accounting for any other device."""
    source = Path(__file__).with_name("cpu-reference.txt") if reference is None else reference
    expected = cpu_words(source)
    if len(words) != len(expected):
        raise ValueError(f"Incomplete CPU log, {len(words)} of {len(expected)} words")
    position = Counter()
    for index, ((label, target), (other, bits)) in enumerate(zip(expected, words)):
        if label != other:
            raise ValueError(f"CPU trace order at word {index}: expected {label}, found {other}")
        if bits != target:
            raise ValueError(f"CPU mismatch at {label}[{position[label]}] word {index}: "
                             f"reference 0x{target:08x}, local 0x{bits:08x}")
        position[label] += 1
    print(f"Portable CPU reference: 0/{len(expected)} unequal across {len(position)} labels")


def export_cpu(logs, output):
    """Export only after two complete runs agree with Warp samples and each other."""
    if len({path.resolve() for path in logs}) < 2:
        raise ValueError("Supply two distinct successful logs for CPU export")
    reference = None
    for path in logs:
        gaps(path)
        producers(path)
        devices, passed = streams(path)
        if not passed:
            raise ValueError(f"Failed comparison in {path}")
        if reference is None:
            reference = devices[0][2]
            verify_reference(reference)
        if any(words != reference for _, _, words in devices):
            raise ValueError(f"CPU export requires bit-identical traces in {path}")
    # Never replace the checked-in reference as a side effect of running tests.
    with output.open("x", encoding="ascii", newline="\n") as stream:
        print(f"Parallix CPU v1 Warp 1.20.1 {len(reference)}", file=stream)
        for label, group in groupby(reference, key=lambda item: item[0]):
            values = [f"{word:08x}" for _, word in group]
            for start in range(0, len(values), 12):
                print(label, *values[start:start + 12], file=stream)


def producers(path, output=None):
    """Verify the actual named calls, group boundaries and word counts on every adapter."""
    with INDEX.open(encoding="utf-8") as source:
        documented = {row["symbol"][5:]: row["group"] for row in csv.DictReader(source)
                      if row["scope"] == "kernel"}
    required = documented.keys() - {"select"}
    if len(required) != 303 or "select" not in documented:
        raise ValueError("Unexpected Warp operator index")
    reference = None
    groups = {}
    count = 0
    device = None

    def finish():
        nonlocal reference
        # This is a workload association, not a claim that each operator
        # produced every word or that the device implements every overload.
        if device is None:
            return
        found = {name for _, size, names in groups.values() if size for name in names}
        if found != required:
            raise ValueError(f"{device} producer operator difference {sorted(required ^ found)}")
        if count != EXPECTED_WORDS or sum(size for _, size, _ in groups.values()) != count:
            raise ValueError(f"Incomplete producer trace on {device}")
        if reference is None:
            reference = groups.copy()
        elif reference != groups:
            raise ValueError(f"Different named producer workloads on {device}")

    for line in path.read_text(encoding="utf-8").splitlines():
        if line.startswith("PARALLIX_DEVICE,"):
            finish()
            device = line.split(",", 1)[1]
            count = 0
            groups.clear()
        elif line.startswith("PARALLIX_WORD,"):
            count += 1
        elif line.startswith("PARALLIX_PRODUCER,"):
            _, group, start, length, *names = line.split(",")
            start, length = int(start), int(length)
            if (not device or not group or group in groups or names != sorted(set(names))
                    or not set(names) <= required or length < 0 or start + length != count
                    or start != sum(size for _, size, _ in groups.values())):
                raise ValueError(f"Invalid producer range for {group}")
            groups[group] = (start, length, names)
    finish()
    if not reference:
        raise ValueError("Missing producer records")
    if output:
        with output.open("w", newline="", encoding="utf-8") as stream:
            writer = csv.writer(stream)
            writer.writerow(["symbol", "domain", "workload", "workload_start", "workload_words", "evidence"])
            for name, domain in sorted(documented.items()):
                if name == "select":
                    writer.writerow(["warp.select", domain, "", "", 0, "removed diagnostic"])
                    continue
                for group, (start, size, names) in reference.items():
                    if name in names:
                        scope = "debug trap or rejection" if name == "breakpoint" else "sampled workload"
                        writer.writerow(["warp." + name, domain, group, start, size, scope])
    print(f"{len(required)} sampled names in {len(reference)} workloads, {count} input words")
    return reference


@cache
def dense_words():
    """Load Warp kernel output for the small general run and the larger tensor run."""
    rows = Path(__file__).with_name("dense-reference.txt").read_text(encoding="utf-8").splitlines()
    if len(rows) != 147 or any(len(row.split()) != (3 if i < 51 else 256)
                               for i, row in enumerate(rows)):
        raise ValueError("Unexpected shape of Warp dense data")
    return tuple(struct.unpack("<I", struct.pack("<f", float(x)))[0] for row in rows for x in row.split())


@cache
def reference_columns():
    """Read Warp CPU fixtures in the same per-label order as the device traces."""
    root = Path(__file__).resolve().parent

    def floats(line):
        # Reference files print enough digits for binary32 round trips.
        return [struct.unpack("<f", struct.pack("<f", float(x)))[0] for x in line.split()]

    expected = {"dense": [[struct.unpack("<f", struct.pack("<I", bits))[0]
                           for bits in dense_words()[:153]]]}
    for line in (root / "angle-sweep-reference.txt").read_text(encoding="ascii").splitlines():
        label, *words = line.split()
        if label in ANGLE_SWEEPS:
            if (label in expected or len(words) != ANGLE_SWEEPS[label]
                    or any(not re.fullmatch("[0-9a-f]{8}", word) for word in words)):
                raise ValueError(f"Invalid angle sweep for {label}")
            expected[label] = [[int(word, 16) for word in words]]
    if not ANGLE_SWEEPS.keys() <= expected.keys():
        raise ValueError("Incomplete angle sweeps")
    algebra = (root / "algebra-reference.txt").read_text(encoding="ascii").splitlines()
    for label, (count, inputs, outputs) in MATRIX_BLOCKS.items():
        block = [line.split() for line in algebra if line.startswith(label + " ")]
        if len(block) != count or any(len(row) != inputs + outputs + 3 or int(row[1]) != inputs
                                      or int(row[2 + inputs]) != outputs for row in block):
            raise ValueError(f"Unexpected matrix conversion block {label}")
        expected[label] = [[float(value) for row in block for value in row[-outputs:]]]
    for label, count in GAUSSIAN_BLOCKS.items():
        block = [line.split() for line in algebra if line.startswith(label + " ")]
        if len(block) != count or any(len(row) != 6 or row[1] != "1" or row[3] != "2" for row in block):
            raise ValueError(f"Unexpected Gaussian reference block {label}")
        start = 5 if label == "erfc" else 4
        expected[label] = [[float(value) for row in block for value in row[start:]]]
    for label, (filename, start, offset, count) in RAY_BLOCKS.items():
        lines = (root / filename).read_text(encoding="ascii").splitlines()
        if label == "spatial":
            # Sixteen stream and sphere rows precede the four ray records.
            draws = [floats(line) for line in lines[:start]]
            if len(draws) != 16 or any(len(row) != 7 for row in draws):
                raise ValueError("Unexpected spatial sampler reference shape")
            expected["spatial.samples"] = [[x for row in draws for x in row]]
        block = [floats(line) for line in lines[start:start + count]]
        if (len(block) != count or any(len(row) != 4 for row in block)
                or sum(len(row.split()) for row in lines[:start]) != offset):
            raise ValueError(f"Unexpected ray block in {filename}")
        expected[label] = list(zip(*block))
    for label, name, lanes, count in [("fixed.array", "array", 133, 6), ("tile.view", "tile-view", 192, 11)]:
        data = floats((root / f"{name}-reference.txt").read_text(encoding="utf-8"))
        if len(data) != lanes * (1 + count):
            raise ValueError(f"Unexpected shape of {name} sample data")
        expected[label] = [data[i:i + lanes] for i in range(lanes, len(data), lanes)]

    # Only count query responses. Exclude vertices, groups, radii, ray
    # limits and sample coordinates. The second mesh pass uses a device BVH.
    lines = (root / "geometry-reference.txt").read_text(encoding="ascii").splitlines()
    if len(lines) != 137 or lines[0] != "8 12 104 12":
        raise ValueError("Unexpected geometry reference header")
    geometry = [floats(row) for row in lines[1:]]
    if list(map(len, geometry)) != [10] * 8 + [20] * 116 + [7] * 12:
        raise ValueError("Unexpected geometry sample width")
    for j, label in enumerate(GEOMETRY_SETS):
        expected[label] = [[row[9 + j] for row in geometry[8:20]] * (GEOMETRY_COUNTS[label] // 12)]
    tiled = (root / "tiled-queries-reference.txt").read_bytes()
    if sha256(tiled).hexdigest() != "46deeaf06b49493a21d65fd95cd956783e74f4dd1158db63616d36a672d60773":
        raise ValueError("Changed Warp tiled query counts")
    expected["tiled.visits"] = [list(map(int, row.split())) for row in tiled.splitlines()]
    if len(expected["tiled.visits"]) != 6 or any(len(row) != 266 for row in expected["tiled.visits"]):
        raise ValueError("Invalid tiled query reference shape")
    expected["triangle-contact"] = [[row[j] for j in (18, 19) for row in geometry[20:124]]]
    for j, label in enumerate(("pseudonormal", "winding")):
        expected[label] = [[row[3 + j] for row in geometry[124:]]]
    expected["signed-distance"] = [[row[j] for j in (5, 6) for row in geometry[124:]]]

    # Keep all component columns, including cases that exercise the same
    # generic signature at different widths. Never reuse an input as an output.
    lines = (root / "linear-reference.txt").read_text(encoding="utf-8").splitlines()
    if len(lines) != 9 * len(LINEAR_SHAPES):
        raise ValueError("Unexpected number of linear samples")
    for group, (label, (stride, width, gradients)) in enumerate(LINEAR_SHAPES.items()):
        block = [floats(row) for row in lines[group * 9:group * 9 + 9]]
        if any(len(row) != stride + width + gradients for row in block):
            raise ValueError(f"Unexpected linear sample width for {label}")
        expected[label] = list(zip(*(row[stride:] for row in block)))

    for family, layout in (("rigid", RIGID_SHAPES), ("integer", INTEGER_SHAPES),
                           ("fabric", FABRIC_SHAPES), ("atomic", ATOMIC_SHAPES), ("vector-integer", INTEGER_VECTOR_SHAPES),
                           ("float64", FLOAT64_SHAPES), ("float16", FLOAT16_SHAPES), ("vector-float", FLOAT_VECTOR_SHAPES),
                           ("float32", FLOAT32_SHAPES), ("matrix-half", HALF_MATRIX_SHAPES),
                           ("shaped", SHAPED), ("integer-adjoint", INTEGER_ADJOINT_SHAPES)):
        lines = (root / f"{family}-reference.txt").read_text(encoding="ascii").splitlines()
        if len(lines) != 37 * len(layout):
            raise ValueError(f"Unexpected number of {family} samples")
        for group, (label, (stride, width, gradients)) in enumerate(layout.items()):
            block = [[int(x) for x in line.split()] for line in lines[group * 37:(group + 1) * 37]]
            if any(len(row) != stride + width + gradients or any(not 0 <= x < 2**32 for x in row)
                   for row in block):
                raise ValueError(f"Unexpected {family} sample layout for {label}")
            expected[label] = list(zip(*(row[stride:] for row in block)))

    # The random kernel interleaves each lane's outputs. The first
    # nine columns are words, followed by one input rate and eleven
    # floating outputs. Never credit the input as an observation.
    rows = (root / "random-extra-reference.txt").read_text(encoding="ascii").splitlines()
    if len(rows) != 131 or any(len(row.split()) != 21 for row in rows):
        raise ValueError("Unexpected random stream reference shape")
    words = [list(map(int, row.split()[:9])) for row in rows]
    if any(not 0 <= word < 2**32 for lane in words for word in lane):
        raise ValueError("Invalid random word")
    expected["random.stream"] = list(zip(*words))
    expected["random.field"] = list(zip(*(floats(row)[10:] for row in rows)))

    # These are unsigned words, including NaNs that would lose their
    # payload if parsed as decimal floating point values.
    rows = (root / "extrema-reference.txt").read_text(encoding="utf-8").splitlines()
    values = [[int(x) for x in line.split()] for line in rows]
    if len(values) != 144 or any(len(row) != 8 or any(not 0 <= x < 2**32 for x in row)
                                 for row in values):
        raise ValueError("Unexpected extrema samples")
    expected["scalar.extrema"] = list(zip(*(row[2:] for row in values)))

    # Texture cases alternate one packed mip chain and one output per
    # channel. Scalar cases also emit du, dv, dw and the LOD derivative.
    lines = (root / "texture-reference.txt").read_text(encoding="utf-8").splitlines()
    pos = 1
    expected["texture.channel"] = []
    expected["texture.gradient"] = []
    for channels in (1, 2, 1, 4, 1, 1, 2, 1, 4, 1, 1, 1):
        pos += 1
        for j in range(channels + (4 if channels == 1 else 0)):
            if pos >= len(lines) or len(lines[pos].split()) != 67:
                raise ValueError("Unexpected texture sample dimensions")
            label = "texture.channel" if j < channels else "texture.gradient"
            expected[label].append(floats(lines[pos]))
            pos += 1
    if pos != len(lines):
        raise ValueError("Unexpected extra texture data")

    spectra = [floats(line) for line in (root / "tile-fft-reference.txt").read_text(encoding="ascii").splitlines()]
    if len(spectra) != 256 or any(len(row) != 8 for row in spectra):
        raise ValueError("Changed complex transform fixture")
    for name, start in (("tile_fft", 2), ("tile_ifft", 4), ("fft.roundtrip", 6)):
        expected[name] = [[x for row in spectra for x in row[start:start + 2]]]

    factors = [floats(line) for line in (root / "decompose-reference.txt").read_text(encoding="ascii").splitlines()]
    if len(factors) != 32 or any(len(row) != 83 for row in factors):
        raise ValueError("Changed matrix decomposition fixture")
    for label, (offset, count) in FACTORS.items():
        expected[label] = [[row[j] for row in factors] for j in range(offset, offset + count)]

    # The last two unary replays share a primal and have distinct seeds.
    tape = (root / "device-tape-reference.txt").read_text(encoding="ascii").splitlines()
    if len(tape) != 3104 or any(not re.fullmatch("[0-9a-f]{8}", w) for w in tape):
        raise ValueError("Invalid resident tape reference")
    digest = sha256(("\n".join(tape) + "\n").encode("ascii")).hexdigest()
    if digest != "c590114ae701d003fa104f93cef2a3acd428afe4c850e4e682daf5040799f458":
        raise ValueError("Changed Warp tape reference")
    if tape[-20:-15] != tape[-10:-5]:
        raise ValueError("Changing the tape seed changed the Warp primal")
    for label, offset in (("tape.forward", 0), ("tape.backward", 5), ("tape.seed", 15)):
        expected[label] = [[int(word, 16) for word in tape[-20:][offset:offset + 5]]]

    # Ordinary probes are column-major in the log, with several Warp
    # calls sharing one launch label. Store observations are lane-major.
    for name, count, skip, groups in (("volume", 32, 4, VOLUME_WIDTHS),
                                      ("volume-store", 10, 0, {"volume-store": 7})):
        rows = [floats(line) for line in (root / f"{name}-reference.txt").read_text(encoding="ascii").splitlines()]
        if len(rows) != count or any(len(row) != skip + sum(groups.values()) for row in rows):
            raise ValueError(f"Malformed {name} reference")
        for label, width in groups.items():
            expected[label] = [[row[i] for row in rows] for i in range(skip, skip + width)]
            skip += width

    transcript = (root / "diagnostic-reference.txt").read_bytes().replace(b"\\r\\n", b"\\n")
    padded = transcript + bytes(-len(transcript) % 4)
    expected["diagnostic.bytes"] = [[value for (value,) in struct.iter_unpack("<I", padded)]]
    return expected


def verify_reference(reference):
    """Require exact Warp CPU words for every mapped result, with no tolerance path."""
    expected = reference_columns()
    actual = {label: [] for label in expected}
    for label, word in reference:
        if label in actual:
            actual[label].append(word)
    required = {"dense": 153, "fixed.array": 1862, "tile.view": 3264, "texture.channel": 1340,
                "texture.gradient": 2144, "diagnostic.bytes": 79, "scalar.extrema": 864,
                "random.stream": 1179, "random.field": 1441}
    required.update({"tape.forward": 5, "tape.backward": 5, "tape.seed": 5})
    required.update({label: 32 * width for label, width in VOLUME_WIDTHS.items()})
    required["volume-store"] = 70
    required.update({"tile_fft": 512, "tile_ifft": 512, "fft.roundtrip": 512})
    required.update({label: 32 * width for label, (_, width) in FACTORS.items()})
    # Each traversal logs the two populated groups followed by an empty-tree
    # check. Only the populated groups have a Warp reference. Neither lane
    # assignments nor round counts are compared across traversal strategies.
    visits = actual["tiled.visits"]
    if len(visits) != 6 * 532:
        raise ValueError("Probe label counts differ for tiled.visits")
    if any(word for i, word in enumerate(visits) if i % 532 >= 266):
        raise ValueError("Unexpected empty-tree hits in tiled.visits")
    actual["tiled.visits"] = [word for i, word in enumerate(visits) if i % 532 < 266]
    required["tiled.visits"] = 6 * 266
    required.update(GEOMETRY_COUNTS)
    required.update(ANGLE_SWEEPS)
    required.update({label: count * outputs for label, (count, _, outputs) in MATRIX_BLOCKS.items()})
    for label, count in GAUSSIAN_BLOCKS.items():
        if len(actual[label]) != 2 * count:
            raise ValueError(f"Incomplete Gaussian trace {label}")
        if label == "erfc":
            actual[label] = actual[label][1::2]
        required[label] = len(expected[label][0])
    for label, (_, _, offset, count) in RAY_BLOCKS.items():
        if label == "spatial":
            required["spatial.samples"] = 112
            actual["spatial.samples"] = actual[label][:offset]
        required[label] = count * 4
        actual[label] = actual[label][offset:offset + count * 4]
    required.update({label: 9 * (width + gradients)
                     for label, (_, width, gradients) in LINEAR_SHAPES.items()})
    required.update({label: 37 * (width + gradients)
                     for label, (_, width, gradients) in RAW_SHAPES.items()})
    if {label: len(values) for label, values in actual.items()} != required:
        raise ValueError("Probe label counts differ from the sample manifest")

    def check(label, columns, *, gradient=False):
        indices = [int(x) for x in columns.split()]
        if not indices or len(set(indices)) != len(indices):
            raise ValueError(f"Missing or repeated columns for {label}")
        for index in indices:
            if not 0 <= index < len(expected[label]):
                raise ValueError(f"Unknown sample column {label}[{index}]")
            if label in SHAPES or label == "scalar.extrema":
                width = 2 if label == "scalar.extrema" else SHAPES[label][1]
                if (index >= width) != gradient:
                    raise ValueError(f"Wrong forward or gradient column for {label}")
            column = expected[label][index]
            for lane, target in enumerate(column):
                if label in RAY_BLOCKS or label in FACTORS or label in ("random.stream", "random.field", "volume-store"):
                    bits = actual[label][lane * len(expected[label]) + index]
                else:
                    bits = actual[label][index * len(column) + lane]
                raw = (label in ("diagnostic.bytes", "scalar.extrema", "random.stream", "tiled.visits")
                       or label.startswith("tape.") or label in RAW_SHAPES or label in ANGLE_SWEEPS)
                reference_bits = target if raw else struct.unpack("<I", struct.pack("<f", target))[0]
                if bits != reference_bits:
                    raise ValueError(f"Warp reference mismatch at {label}[{index}] lane {lane}, "
                                     f"Warp 0x{reference_bits:08x}, device 0x{bits:08x}")

    # Check every numerical observation even when the registration
    # manifest only lists one specialization for a generic signature.
    for label, columns in expected.items():
        width = SHAPES[label][1] if label in SHAPES else len(columns)
        if label == "scalar.extrema":
            width = 2
        check(label, " ".join(map(str, range(width))))
        if width < len(columns):
            check(label, " ".join(map(str, range(width, len(columns)))), gradient=True)

    return expected, check


def samples(paths, rows, atomic_logs=(), ray_logs=(), scalar_host_log=None, rigid_logs=(),
            view_logs=(), tile_logs=(), search_logs=(), dispatch_logs=(), field_logs=(), near_logs=(), launch_logs=(),
            generic_logs=(), scalar_generic_log=None,
            double_host_log=None, aggregate_logs=(), affine_logs=(), sampling_logs=(), texture_logs=(),
            quaternion_host_log=None, quaternion_logs=(), rotation_host_log=None, rotation_logs=(), factor_logs=(), grid_logs=(), point_logs=(), cursor_logs=(), contact_logs=(), state_logs=(), triangular_logs=(), pivot_logs=(), spectrum_logs=(), gemm_logs=(), elements_logs=(), tile_atomic_logs=(), presence_logs=(), generic_search_logs=(), print_logs=()):
    """Attach only partial evidence, keyed by a pinned registration and actual output columns."""
    reference = None
    targets = []
    adapters = set()
    aggregate_targets = []
    aggregate_devices = set()
    if aggregate_logs and len(aggregate_logs) != len(paths):
        raise ValueError("Require one aggregate log per sample log")
    affine_targets = []
    affine_devices = set()
    if affine_logs and len(affine_logs) != len(paths):
        raise ValueError("Require one affine log per sample log")
    sampling_targets = []
    sampling_devices = set()
    if sampling_logs and len(sampling_logs) != len(paths):
        raise ValueError("Require one sampling log per sample log")
    quaternion_devices = set()
    if quaternion_logs and len(quaternion_logs) != len(paths):
        raise ValueError("Require one portable quaternion log per sample log")
    contact_devices = set()
    if contact_logs and len(contact_logs) != len(paths):
        raise ValueError("Require one contact log per sample log")
    state_devices = set()
    if state_logs and len(state_logs) != len(paths):
        raise ValueError("Require one tile-state log per sample log")
    triangular_devices = set()
    if triangular_logs and len(triangular_logs) != len(paths):
        raise ValueError("Require one triangular log per sample log")
    pivot_devices = set()
    if pivot_logs and len(pivot_logs) != len(paths):
        raise ValueError("Require one pivot log per sample log")
    spectrum_devices = set()
    if spectrum_logs and len(spectrum_logs) != len(paths):
        raise ValueError("Require one spectrum log per sample log")
    elements_devices = set()
    if elements_logs and len(elements_logs) != len(paths):
        raise ValueError("Require one elements log per sample log")
    tile_atomic_devices = set()
    if tile_atomic_logs and len(tile_atomic_logs) != len(paths):
        raise ValueError("Require one tile-atomic log per sample log")
    presence_devices = set()
    if presence_logs and len(presence_logs) != len(paths):
        raise ValueError("Require one presence log per sample log")
    gemm_devices = set()
    if gemm_logs and len(gemm_logs) != len(paths):
        raise ValueError("Require one gemm log per sample log")
    cursor_devices = set()
    if cursor_logs and len(cursor_logs) != len(paths):
        raise ValueError("Require one cursor log per sample log")
    point_devices = set()
    if point_logs and len(point_logs) != len(paths):
        raise ValueError("Require one point log per sample log")
    grid_devices = set()
    if grid_logs and len(grid_logs) != len(paths):
        raise ValueError("Require one grid log per sample log")
    factor_devices = set()
    if factor_logs and len(factor_logs) != len(paths):
        raise ValueError("Require one factor log per sample log")
    rotation_devices = set()
    if rotation_logs and len(rotation_logs) != len(paths):
        raise ValueError("Require one portable rotation log per sample log")
    texture_targets = []
    texture_devices = set()
    if texture_logs and len(texture_logs) != len(paths):
        raise ValueError("Require one texture log per sample log")
    generic_targets = []
    generic_devices = set()
    if generic_logs and len(generic_logs) != len(paths):
        raise ValueError("Require one generic log per sample log")
    print_targets = []
    print_devices = set()
    if print_logs and len(print_logs) != len(paths):
        raise ValueError("Require one print log per sample log")
    if launch_logs and len(launch_logs) != len(paths):
        raise ValueError("Require one launch log per sample log")
    if near_logs and len(near_logs) != len(paths):
        raise ValueError("Require one near log per sample log")
    if field_logs and len(field_logs) != len(paths):
        raise ValueError("Require one field log per sample log")
    if dispatch_logs and len(dispatch_logs) != len(paths):
        raise ValueError("Require one atomic dispatch log per sample log")
    generic_search_devices = set()
    if generic_search_logs and len(generic_search_logs) != len(paths):
        raise ValueError("Require one generic search log per sample log")
    if search_logs and len(search_logs) != len(paths):
        raise ValueError("Require one typed search log per sample log")
    if tile_logs and len(tile_logs) != len(paths):
        raise ValueError("Require one tile adjoint log per sample log")
    if view_logs and len(view_logs) != len(paths):
        raise ValueError("Require one atomic view log per sample log")
    if rigid_logs and len(rigid_logs) != len(paths):
        raise ValueError("Require one rigid log per sample log")
    if atomic_logs and len(atomic_logs) != len(paths):
        raise ValueError("Require one atomic adjoint log per sample log")
    if ray_logs and len(ray_logs) != len(paths):
        raise ValueError("Require one ray log per sample log")
    for i, path in enumerate(paths):
        devices, passed = streams(path)
        required = {(name, int(index)) for name, index, _ in devices}
        if aggregate_logs:
            roster = AGGREGATE["verify"](aggregate_logs[i], required, BACKENDS)
            aggregate_devices.update(roster)
            aggregate_targets.extend(f"{aggregate_logs[i].name}/{name}[{j}]" for name, j in roster)
        if affine_logs:
            roster = AFFINE["verify"](affine_logs[i], required, BACKENDS)
            affine_devices.update(roster)
            affine_targets.extend(f"{affine_logs[i].name}/{name}[{j}]" for name, j in roster)
        if sampling_logs:
            roster = SAMPLING["verify"](sampling_logs[i], required, BACKENDS)
            sampling_devices.update(roster)
            sampling_targets.extend(f"{sampling_logs[i].name}/{name}[{j}]" for name, j in roster)
        if quaternion_logs:
            roster = QUATERNION["verify_portable"](quaternion_logs[i], required, BACKENDS)
            quaternion_devices.update(roster)
        if contact_logs:
            contact_devices.update(CONTACT["verify"](contact_logs[i], required, BACKENDS))
        if state_logs:
            state_devices.update(TILE_STATE["verify"](state_logs[i], required, BACKENDS))
        if triangular_logs:
            triangular_devices.update(TRIANGULAR["verify"](triangular_logs[i], required, BACKENDS))
        if pivot_logs:
            pivot_devices.update(PIVOT["verify"](pivot_logs[i], required, BACKENDS))
        if spectrum_logs:
            spectrum_devices.update(SPECTRUM["verify"](spectrum_logs[i], required, BACKENDS))
        if elements_logs:
            elements_devices.update(ELEMENTS["verify"](elements_logs[i], required, BACKENDS))
        if tile_atomic_logs:
            tile_atomic_devices.update(TILE_ATOMIC["verify"](tile_atomic_logs[i], required, BACKENDS))
        if presence_logs:
            presence_devices.update(PRESENCE["verify"](presence_logs[i], required, BACKENDS))
        if gemm_logs:
            gemm_devices.update(GEMM["verify"](gemm_logs[i], required, BACKENDS))
        if cursor_logs:
            cursor_devices.update(CURSOR["verify"](cursor_logs[i], required, BACKENDS))
        if point_logs:
            point_devices.update(POINT["verify"](point_logs[i], required, BACKENDS))
        if grid_logs:
            grid_devices.update(GRID["verify"](grid_logs[i], required, BACKENDS))
        if factor_logs:
            roster = FACTOR["verify"](factor_logs[i], required, BACKENDS)
            factor_devices.update(roster)
        if rotation_logs:
            roster = ROTATION["verify_portable"](rotation_logs[i], required, BACKENDS)
            rotation_devices.update(roster)
        if texture_logs:
            roster = TEXTURE["verify"](texture_logs[i], required, BACKENDS)
            texture_devices.update(roster)
            texture_targets.extend(f"{texture_logs[i].name}/{name}[{j}]" for name, j in roster)
        if generic_logs:
            roster = GENERIC["verify"](generic_logs[i], required, BACKENDS)
            generic_devices.update(roster)
            generic_targets.extend(f"{generic_logs[i].name}/{name}[{j}]" for name, j in roster)
        if print_logs:
            roster = PRINT["verify"](print_logs[i], required, BACKENDS)
            print_devices.update(roster)
            print_targets.extend(f"{print_logs[i].name}/{name}[{j}]" for name, j in roster)
        if launch_logs:
            LAUNCH["verify"](launch_logs[i], required, BACKENDS)
        if near_logs:
            NEAR["verify"](near_logs[i], required, BACKENDS)
        if field_logs:
            FIELDS["verify"](field_logs[i], required, BACKENDS)
        if dispatch_logs:
            ATOMIC_DISPATCH["verify"](dispatch_logs[i], required, BACKENDS)
        if generic_search_logs:
            generic_search_devices.update(SEARCH["verify"](generic_search_logs[i], required, BACKENDS, generic=True))
        if search_logs:
            SEARCH["verify"](search_logs[i], required, BACKENDS)
        if tile_logs:
            TILE_ADJOINTS["verify"](tile_logs[i], required, BACKENDS)
        if view_logs:
            ATOMIC_VIEWS["verify"](view_logs[i], required, BACKENDS)
        if rigid_logs:
            RIGID["verify"](rigid_logs[i], required, BACKENDS)
        if ray_logs:
            RAYS["verify"](ray_logs[i], required, BACKENDS)
        if atomic_logs:
            ATOMIC_ADJOINTS["verify"](atomic_logs[i], required, BACKENDS)
        if not passed:
            raise ValueError(f"Cannot attach evidence from a failed run: {path}")
        for name, ordinal, words in devices:
            if reference is None:
                reference = words
            if words != reference:
                raise ValueError(f"Nonidentical trace for {name}[{ordinal}] in {path}")
            adapters.add((name, int(ordinal)))
            targets.append(f"{path.name}/{name}[{ordinal}]")
    if not reference:
        raise ValueError("Missing sample observations")

    expected, check = verify_reference(reference)
    signatures = {row[:3]: row[3:5] for row in rows}
    evidence = {}
    with Path(__file__).with_name("warp-samples.csv").open(encoding="utf-8") as source:
        base = list(csv.DictReader(source))
        for entry in base:
            key = ("kernel", entry["symbol"], int(entry["ordinal"]))
            if signatures.get(key) != (entry["signature"], entry["inputs"]) or key in evidence:
                raise ValueError(f"Duplicate or changed Warp signature {key}")
            label = entry["label"]
            if label not in expected or label == "texture.gradient" or not entry["case"]:
                raise ValueError(f"Invalid sample description {key}")
            check(label, entry["columns"])
            gradient = "unverified"
            if entry["gradient_columns"]:
                if label not in ("texture.channel", "scalar.extrema") and label not in SHAPES:
                    raise ValueError(f"Invalid gradient family {key}")
                target = "texture.gradient" if label == "texture.channel" else label
                check(target, entry["gradient_columns"], gradient=True)
                gradient = f"sampled {target} " + entry["gradient_columns"]
            forward = f"sampled {label} {entry['columns']} ({entry['case']})"
            bits = "sampled " + ", ".join(targets) if len(adapters) > 1 else "unverified"
            evidence[key] = [forward, "unverified", gradient, bits, "unverified"]
    tiled = Path(__file__).with_name("tiled-queries-samples.csv").read_bytes()
    if sha256(tiled).hexdigest() != "64707d39c5ad00a90badb5a39b86259699278d114c67b968b542cafac5514760":
        raise ValueError("Changed Warp tiled query dispatch")
    for entry in csv.DictReader(tiled.decode("ascii").splitlines()):
        key = ("kernel", entry["symbol"], int(entry["ordinal"]))
        if signatures.get(key) != (entry["signature"], entry["inputs"]) or key in evidence:
            raise ValueError(f"Duplicate or changed Warp signature {key}")
        check("tiled.visits", entry["columns"])
        forward = f"sampled tiled.visits {entry['columns']} (133 primitive counts at widths 64 and 3)"
        bits = "sampled " + ", ".join(targets) if len(adapters) > 1 else "unverified"
        evidence[key] = [forward, "unverified", "unverified", bits, "unverified"]
    # Only count calls having an independently seeded Tape comparison of
    # every operand. The repeated uint32 condition retains both observations.
    discrete = set()
    for label, name, fields, forward, gradients in INTEGER_ADJOINTS["columns"]():
        entry = INTEGER_ADJOINTS["registration"](base, label, name, fields)
        key = ("kernel", entry["symbol"], int(entry["ordinal"]))
        if key in discrete or key not in evidence:
            raise ValueError(f"Duplicate or unverified integer adjoint {key}")
        discrete.add(key)
        primal = " ".join(map(str, forward))
        slopes = " ".join(map(str, gradients))
        check(label, primal)
        check(label, slopes, gradient=True)
        evidence[key][0] += f" | sampled {label} {primal} (37 lanes, integer array inputs)"
        prior = evidence[key][2]
        derivative = f"sampled {label} {slopes} (integer array accumulation, independent seed)"
        evidence[key][2] = derivative if prior == "unverified" else f"{prior} | {derivative}"
    if len(discrete) != 512:
        raise ValueError("Incomplete integer adjoint registration manifest")

    if ray_logs:
        bits = "sampled " + ", ".join(targets) if len(adapters) > 1 else "unverified"
        RAYS["attach"](signatures, evidence, bits)

    if view_logs:
        ATOMIC_VIEWS["attach"](signatures, evidence)
    if atomic_logs:
        for (label, op), ordinal in ATOMIC_ADJOINTS["registrations"]().items():
            key = ("kernel", "warp." + op, ordinal)
            if key not in evidence or evidence[key][2] != "unverified":
                raise ValueError(f"Unexpected atomic adjoint registration {key}")
            sample = f"sampled atomic-adjoint.{label}.{op}"
            evidence[key][0] += f" | {sample} (16 uncontended old values and complete final array)"
            evidence[key][2] = f"{sample} (37 operand gradients, ordinary float32 array)"

    # Every shaped fixture has exactly one target operation. Several precisions
    # can resolve to the same generic signature. Preserve the previous evidence
    # and attach all independent Tape gradients without counting aliases twice.
    seen = set()
    with Path(__file__).with_name("shaped-samples.csv").open(encoding="utf-8") as source:
        for entry in csv.DictReader(source):
            key = ("kernel", entry["symbol"], int(entry["ordinal"]))
            label = entry["label"]
            if signatures.get(key) != (entry["signature"], entry["inputs"]):
                raise ValueError(f"Missing or changed Warp signature {key}")
            if label not in SHAPED or label in seen or label.split(".")[-2] != key[1][5:]:
                raise ValueError(f"Invalid shaped sample {label} for {key}")
            seen.add(label)
            _, width, gradients = SHAPED[label]
            columns = " ".join(map(str, range(width)))
            check(label, columns)
            bits = "sampled " + ", ".join(targets) if len(adapters) > 1 else "unverified"
            record = evidence.setdefault(key, ["unverified", "unverified", "unverified", bits, "unverified"])
            forward = f"sampled {label} {columns} (37 lanes, all output components)"
            record[0] = forward if record[0] == "unverified" else f"{record[0]} | {forward}"
            if gradients:
                columns = " ".join(map(str, range(width, width + gradients)))
                check(label, columns, gradient=True)
                slope = f"sampled {label} {columns}"
                record[2] = slope if record[2] == "unverified" else f"{record[2]} | {slope}"
    if seen != set(SHAPED):
        raise ValueError("Incomplete shaped registration manifest")
    if generic_logs:
        bits = "sampled " + ", ".join(generic_targets) if len(generic_devices) > 1 else "unverified"
        GENERIC["attach"](signatures, evidence, bits)
    if print_logs:
        bits = "sampled " + ", ".join(print_targets) if len(print_devices) > 1 else "unverified"
        PRINT["attach"](signatures, evidence, bits)
    if launch_logs:
        bits = "sampled " + ", ".join(targets) if len(adapters) > 1 else "unverified"
        LAUNCH["attach"](signatures, evidence, bits)
    if near_logs:
        bits = "sampled " + ", ".join(targets) if len(adapters) > 1 else "unverified"
        NEAR["attach"](signatures, evidence, bits)
    if field_logs:
        bits = "sampled " + ", ".join(targets) if len(adapters) > 1 else "unverified"
        hosts = sorted(device for device in adapters if device[0] in FIELDS["HOSTS"])
        host_bits = ("sampled WARP_CPU " + ", ".join(f"{name}[{i}]" for name, i in hosts)
                     if len(hosts) > 1 else "unverified")
        FIELDS["attach"](signatures, evidence, bits, host_bits)
    if dispatch_logs:
        bits = "sampled " + ", ".join(targets) if len(adapters) > 1 else "unverified"
        ATOMIC_DISPATCH["attach"](signatures, evidence, bits)
    if generic_search_logs:
        SEARCH["attach_generic"](signatures, evidence, sorted(generic_search_devices))
    if search_logs:
        bits = "sampled " + ", ".join(targets) if len(adapters) > 1 else "unverified"
        SEARCH["attach"](signatures, evidence, bits)
    if tile_logs:
        bits = "sampled " + ", ".join(targets) if len(adapters) > 1 else "unverified"
        TILE_ADJOINTS["attach"](signatures, evidence, bits)
    if rigid_logs:
        bits = "sampled " + ", ".join(targets) if len(adapters) > 1 else "unverified"
        RIGID["attach"](signatures, evidence, bits)
    if quaternion_logs:
        QUATERNION["attach"](signatures, evidence, sorted(quaternion_devices), portable=True)
    if quaternion_host_log:
        hosts = QUATERNION["verify"](quaternion_host_log, adapters)
        QUATERNION["attach"](signatures, evidence, hosts)
    if contact_logs:
        CONTACT["attach"](signatures, evidence, sorted(contact_devices))
    if state_logs:
        TILE_STATE["attach"](signatures, evidence, sorted(state_devices))
    if triangular_logs:
        TRIANGULAR["attach"](signatures, evidence, sorted(triangular_devices))
    if pivot_logs:
        PIVOT["attach"](signatures, evidence, sorted(pivot_devices))
    if spectrum_logs:
        SPECTRUM["attach"](signatures, evidence, sorted(spectrum_devices))
    if elements_logs:
        ELEMENTS["attach"](signatures, evidence, sorted(elements_devices))
    if tile_atomic_logs:
        TILE_ATOMIC["attach"](signatures, evidence, sorted(tile_atomic_devices))
    if presence_logs:
        PRESENCE["attach"](signatures, evidence, sorted(presence_devices))
    if gemm_logs:
        GEMM["attach"](signatures, evidence, sorted(gemm_devices))
    if cursor_logs:
        CURSOR["attach"](signatures, evidence, sorted(cursor_devices))
    if point_logs:
        POINT["attach"](signatures, evidence, sorted(point_devices))
    if grid_logs:
        GRID["attach"](signatures, evidence, sorted(grid_devices))
    if factor_logs:
        FACTOR["attach"](signatures, evidence, sorted(factor_devices))
    if rotation_logs:
        ROTATION["attach"](signatures, evidence, sorted(rotation_devices), portable=True)
    if rotation_host_log:
        hosts = ROTATION["verify"](rotation_host_log, adapters)
        ROTATION["attach"](signatures, evidence, hosts)
    if double_host_log:
        hosts = DOUBLES["verify"](double_host_log, adapters)
        DOUBLES["attach"](signatures, evidence, hosts)
    if scalar_generic_log:
        hosts = SCALARS["verify_generic"](scalar_generic_log, adapters)
        SCALARS["attach"](signatures, evidence, hosts, generic=True)
    if scalar_host_log:
        hosts = SCALARS["verify"](scalar_host_log, adapters)
        SCALARS["attach"](signatures, evidence, hosts)
    if aggregate_logs:
        bits = ("sampled " + ", ".join(aggregate_targets)
                if len(aggregate_devices) > 1 else "unverified")
        AGGREGATE["attach"](signatures, evidence, bits)
    if affine_logs:
        bits = ("sampled " + ", ".join(affine_targets)
                if len(affine_devices) > 1 else "unverified")
        AFFINE["attach"](signatures, evidence, bits)
    if sampling_logs:
        bits = ("sampled " + ", ".join(sampling_targets)
                if len(sampling_devices) > 1 else "unverified")
        SAMPLING["attach"](signatures, evidence, bits)
    if texture_logs:
        bits = ("sampled " + ", ".join(texture_targets)
                if len(texture_devices) > 1 else "unverified")
        TEXTURE["attach"](signatures, evidence, bits)
    print(f"{len(evidence)} registrations linked to partial samples, no signature certified complete")
    return evidence


@cache
def tensor_reference():
    """Generate exact dense dot products independently of Parallix and the inference SDKs."""
    width, rows = 256, 32
    x = [[(r * (width + 1) + j) % 7 - 3 for j in range(width)] for r in range(rows)]
    w = [[(i * (width + 1) + j) % 5 - 2 for j in range(width)] for i in range(width)]
    b = [i % 3 - 1 for i in range(width)]
    result = []
    for step in range(3):
        if step == 1:
            x[0][0] += 1
        if step == 2:
            w[0][0] += 3
            b[0] = 18
        for row in x:
            for bias, weights in zip(b, w, strict=True):
                value = max(0, bias + sum(a * v for a, v in zip(row, weights, strict=True)))
                result.append(struct.unpack("<I", struct.pack("<f", value))[0])
    reference = dense_words()[153:]
    if tuple(result) != reference:
        raise ValueError("Warp dense reference differs from the exact integer calculation")
    return reference


def tensor_streams(path):
    """Reject wrong device IDs, partial tensors and wrong results, including common errors."""
    seen = set()
    current = None
    index = 0
    finished = False
    for line in path.read_text(encoding="utf-8").splitlines():
        if line in ("Parallix checks passed", "Parallix bit comparison failed"):
            finished = True
        if not line.startswith("PARALLIX_TENSOR"):
            continue
        if finished:
            raise ValueError(f"Unexpected results after termination in {path}")
        if line.startswith("PARALLIX_TENSOR_DEVICE,"):
            _, name, ordinal, plugin = line.split(",")
            if current or name not in TENSOR_BACKENDS or int(ordinal) < 0:
                raise ValueError(f"Invalid tensor adapter in {path}")
            if name == "OpenVINO":
                if not re.fullmatch(r"(NPU|CPU|GPU)(?:[.][0-9]+)*", plugin):
                    raise ValueError(f"Invalid OpenVINO target in {path}")
            elif name != plugin:
                raise ValueError(f"Wrong tensor plugin for {name}")
            current = (name, ordinal, plugin)
            if any(item[:2] == current[:2] for item in seen):
                raise ValueError(f"Repeated tensor device in {path}")
            index = 0
        elif line.startswith("PARALLIX_TENSOR_WORD,"):
            expected = tensor_reference()
            _, raw = line.split(",")
            if not current or index >= len(expected) or int(raw) != expected[index]:
                raise ValueError(f"Dense reference mismatch at {index} in {path}")
            index += 1
        elif line.startswith("PARALLIX_TENSOR,"):
            _, name, ordinal, size = line.split(",")
            if (not current or current[:2] != (name, ordinal) or index != int(size)
                    or index != len(tensor_reference())):
                raise ValueError(f"Incomplete tensor trace in {path}")
            seen.add(current)
            current = None
        else:
            raise ValueError(f"Unknown tensor record in {path}")
    if current or (seen and not finished):
        raise ValueError(f"Unfinished tensor trace in {path}")
    return seen


def stress_samples(paths, configuration=None):
    """Check the requested or first observed seed, lane count and workload on every adapter."""
    observed = set()
    for path in paths:
        completed = False
        devices = set()
        for line in path.read_text(encoding="utf-8").splitlines():
            if line.startswith("PARALLIX_WARP_STRESS,"):
                _, name, ordinal, seed, lanes, count, mismatches, distribution = line.split(",")
                if distribution not in STRESS_WIDTHS:
                    raise ValueError(f"Unknown stress distribution in {path}")
                key = (name, int(ordinal))
                if completed or key in devices or name not in BACKENDS or key[1] < 0:
                    raise ValueError(f"Unexpected stress adapter in {path}")
                if not devices and key != ("CPU", 0):
                    raise ValueError(f"Missing stress CPU anchor in {path}")
                config = int(seed), int(lanes), distribution
                if configuration is None:
                    configuration = config
                valid_size = {"particles": config[1] == 215215, "combo": 1 <= config[1] <= 1_000_000,
                              "feedback": 1 <= config[1] <= 1_000_000,
                              "float16": 1 <= config[1] <= 1_000_000,
                              "atomic": 4 <= config[1] <= 1_000_000 and config[1] % 4 == 0,
                              "integer": 8 <= config[1] <= 1_000_000 and config[1] % 8 == 0,
                              "rigid": 9 <= config[1] <= 65536}.get(distribution, 9 < config[1] <= 65536)
                if configuration != config or not 0 <= config[0] < 2**32 or not valid_size:
                    raise ValueError(f"Different stress workloads in {path}")
                width = STRESS_WIDTHS[distribution]
                if int(count) != config[1] * width or int(mismatches) != 0:
                    raise ValueError(f"Incomplete or mismatched Warp stress results for {key}")
                devices.add(key)
                observed.add(key)
                print(f"{path.name} {name}[{ordinal}] seed {seed} {distribution} Warp stress 0/{count} unequal")
            elif line.startswith("Warp stress mismatched words "):
                if completed or not devices or line != "Warp stress mismatched words 0":
                    raise ValueError(f"Failed Warp stress run in {path}")
                completed = True
        if not devices or not completed:
            raise ValueError(f"Unfinished Warp stress run in {path}")
    return observed


def compare(paths, details, tensors_only=False, require_npu=False, warp_only=False):
    """Require identical observation order and equal raw words across every backend."""
    reference = None
    seen = set()
    failed = False
    tensor_names = set()
    npu = False
    for path in paths:
        devices, passed = streams(path)
        failed |= not passed
        for name, ordinal, plugin in sorted(tensor_streams(path)):
            tensor_names.add(name)
            npu |= name == "OpenVINO" and plugin.split(".")[0] == "NPU"
            print(f"{path.name} {name}[{ordinal}] {plugin} 0/{len(tensor_reference())} unequal to Warp and exact dense references")
        if tensors_only:
            continue
        check_cpu(devices[0][2])
        for name, ordinal, words in devices:
            columns, _ = verify_reference(words)
            count = sum(len(column) for group in columns.values() for column in group)
            print(f"{path.name} {name}[{ordinal}] 0/{count} unequal to Warp reference words")
            seen.add(name)
            if reference is None:
                reference = words
            differences = Counter()
            for index, ((label, expected), (other, actual)) in enumerate(zip(reference, words, strict=True)):
                if label != other:
                    raise ValueError(f"Different observation order at {index}, {label} vs {other}")
                if expected != actual:
                    differences[label] += 1
                    if details:
                        print(f"{name}[{ordinal}] {index} {label} CPU 0x{expected:08x} device 0x{actual:08x}")
            print(f"{path.name} {name}[{ordinal}] {sum(differences.values())}/{len(words)} unequal {dict(differences)}")
            failed |= bool(differences)
    if warp_only:
        return int(failed or not seen)
    missing = TENSOR_BACKENDS.difference(tensor_names)
    if not tensors_only:
        missing |= BACKENDS.difference(seen)
    if require_npu and not npu:
        missing.add("OpenVINO NPU")
    if missing:
        print("Missing backends", sorted(missing))
    return int(failed or bool(missing))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--warp-only", action="store_true",
                        help="Require exact Warp and CPU words for just the general devices present")
    parser.add_argument("--stress-log", type=Path, action="append", default=[],
                        help="Check one finished stress run per file with the same seed and lane count")
    parser.add_argument("--export-cpu", type=Path,
                        help="Create a new portable CPU reference from two complete successful logs")
    parser.add_argument("--registration-gaps", type=Path,
                        help="Summarize unverified kernel overloads by domain and name with --inventory")
    parser.add_argument("--missing-samples", type=Path,
                        help="List each signature missing a forward or gradient sample once with --registration-gaps")
    parser.add_argument("--inventory", type=Path, help="Export the Warp runtime and API checklist")
    parser.add_argument("--sample-log", type=Path, action="append", default=[],
                        help="Attach checked samples to --inventory, repeat for multiple complete bit logs")
    parser.add_argument("--rigid-log", type=Path, action="append", default=[],
                        help="Verify all 141 typed rigid programs, one fixed log per --sample-log")
    parser.add_argument("--aggregate-log", type=Path, action="append", default=[],
                        help="Verify generic FP32 operands and seeded gradients, one trace per sample log")
    parser.add_argument("--affine-log", type=Path, action="append", default=[],
                        help="Verify FP32 and FP64 volume transforms and seeded gradients, one trace per sample log")
    parser.add_argument("--sampling-log", type=Path, action="append", default=[],
                        help="Verify volume samples and seeded gradients, one trace per sample log")
    parser.add_argument("--texture-log", type=Path, action="append", default=[],
                        help="Verify packed UV and UVW samples and seeded gradients, one trace per sample log")
    parser.add_argument("--generic-log", type=Path, action="append", default=[],
                        help="One signed, unsigned, rounding and classification trace per sample log")
    parser.add_argument("--quaternion-log", type=Path, action="append", default=[],
                        help="Verify portable FP16 and FP32 rotation programs on the sampled devices")
    parser.add_argument("--quaternion-host-log", type=Path,
                        help="Compare all typed rotation and interpolation values and gradients on CPU hosts")
    parser.add_argument("--contact-log", type=Path, action="append", default=[],
                        help="Verify three contact programs and endpoint adjoints, one fixed log per --sample-log")
    parser.add_argument("--tile-state-log", type=Path, action="append", default=[],
                        help="Verify typed stacks and shaped draws, one fixed log per --sample-log")
    parser.add_argument("--triangular-log", type=Path, action="append", default=[],
                        help="Verify triangular solves and Cholesky gradients, one fixed log per --sample-log")
    parser.add_argument("--pivot-log", type=Path, action="append", default=[],
                        help="Verify pivot factors, swaps, info and gradients, one fixed log per --sample-log")
    parser.add_argument("--spectrum-log", type=Path, action="append", default=[],
                        help="Verify complex transforms and gradients, one fixed log per --sample-log")
    parser.add_argument("--elements-log", type=Path, action="append", default=[],
                        help="Verify multidimensional element gathers and gradients, one fixed log per --sample-log")
    parser.add_argument("--tile-atomic-log", type=Path, action="append", default=[],
                        help="Verify cooperative atomic updates and gradients, one fixed log per --sample-log")
    parser.add_argument("--presence-log", type=Path, action="append", default=[],
                        help="Verify array conditions and gradients, one fixed log per --sample-log")
    parser.add_argument("--gemm-log", type=Path, action="append", default=[],
                        help="Verify rectangular tile products and complex errors, one fixed log per --sample-log")
    parser.add_argument("--cursor-log", type=Path, action="append", default=[],
                        help="Verify 45 cursor walks, one fixed log per --sample-log")
    parser.add_argument("--point-log", type=Path, action="append", default=[],
                        help="Verify 12 mesh point queries with gradients, one fixed log per --sample-log")
    parser.add_argument("--grid-log", type=Path, action="append", default=[],
                        help="Verify 12 ordered hash grid runs, one fixed log per --sample-log")
    parser.add_argument("--factor-log", type=Path, action="append", default=[],
                        help="Verify typed SVD, QR and symmetric eigenvalue decompositions with adjoints")
    parser.add_argument("--rotation-log", type=Path, action="append", default=[],
                        help="Verify Euler, twist and decomposition programs on the sampled devices")
    parser.add_argument("--rotation-host-log", type=Path,
                        help="Compare Euler, twist and decomposition values and gradients on CPU hosts")
    parser.add_argument("--double-host-log", type=Path,
                        help="Warp binary64 selections, raw host values and two input derivatives")
    parser.add_argument("--scalar-generic-log", type=Path,
                        help="Explicit Warp f32 generic selections and host-only scalar values and gradients")
    parser.add_argument("--scalar-host-log", type=Path,
                        help="Include raw CPU-only Warp math observations for the 38 f32 scalar calls")
    parser.add_argument("--ray-log", type=Path, action="append", default=[],
                        help="Verify both indexed ray paths, one 4097-lane log per --sample-log")
    parser.add_argument("--print-log", type=Path, action="append", default=[],
                        help="Verify resident print replay and adjoints, one log per --sample-log")
    parser.add_argument("--launch-log", type=Path, action="append", default=[],
                        help="Verify launch coordinates and lengths, one log per --sample-log")
    parser.add_argument("--near-log", type=Path, action="append", default=[],
                        help="Verify 35 complete typed diagnostic programs, one fixed log per --sample-log")
    parser.add_argument("--atomic-rejections", type=Path,
                        help="Record graph and Warp atomic rejection logs as errors, with no numerical credit")
    parser.add_argument("--field-log", type=Path, action="append", default=[],
                        help="Check 27 random and field overloads, one fixed log per --sample-log")
    parser.add_argument("--atomic-dispatch-log", type=Path, action="append", default=[],
                        help="Include explicitly selected Warp atomic overloads, one fixed log per --sample-log")
    parser.add_argument("--generic-search-log", type=Path, action="append", default=[],
                        help="Verify both explicit generic searches on all 12 scalar types, one log per --sample-log")
    parser.add_argument("--search-log", type=Path, action="append", default=[],
                        help="Verify all 12 typed search programs, one fixed log per --sample-log")
    parser.add_argument("--tile-adjoint-log", type=Path, action="append", default=[],
                        help="Check the fixed 64-lane tile programs and Tape, one log per --sample-log")
    parser.add_argument("--atomic-view-log", type=Path, action="append", default=[],
                        help="Check explicit indexed and Fabric ADD/SUB adjoints, one log per --sample-log")
    parser.add_argument("--atomic-adjoint-log", type=Path, action="append", default=[],
                        help="Add direct atomic VJPs, one complete log per --sample-log in the same order")
    parser.add_argument("--gaps", type=Path, help="Inspect a successful PARALLIX_COVERAGE=1 log")
    parser.add_argument("--tensors-only", action="store_true", help="Require all specialized tensor traces only")
    parser.add_argument("--require-npu", action="store_true", help="Also require a direct OpenVINO NPU trace")
    parser.add_argument("--details", action="store_true", help="Print each differing word in hexadecimal")
    parser.add_argument("logs", nargs="*", type=Path, help="Complete PARALLIX_BITS=1 test logs")
    args = parser.parse_args()
    if args.warp_only and (not args.logs or args.tensors_only or args.require_npu):
        parser.error("--warp-only requires general bit logs and no tensor-only selection")
    if (args.tensors_only or args.require_npu) and not args.logs:
        parser.error("Tensor comparison requires complete bit logs")
    if args.registration_gaps and (not args.inventory or args.registration_gaps.resolve() == args.inventory.resolve()):
        parser.error("--registration-gaps requires a separate --inventory path")
    if args.missing_samples and (not args.registration_gaps or args.missing_samples.resolve() in
                                 {args.inventory.resolve(), args.registration_gaps.resolve()}):
        parser.error("--missing-samples requires --registration-gaps and three distinct output paths")
    if args.sample_log and not args.inventory:
        parser.error("--sample-log requires --inventory")
    if args.aggregate_log and len(args.aggregate_log) != len(args.sample_log):
        parser.error("Supply one --aggregate-log per --sample-log")
    if args.affine_log and len(args.affine_log) != len(args.sample_log):
        parser.error("Supply one --affine-log per --sample-log")
    if args.sampling_log and len(args.sampling_log) != len(args.sample_log):
        parser.error("Supply one --sampling-log per --sample-log")
    if args.texture_log and len(args.texture_log) != len(args.sample_log):
        parser.error("Supply one --texture-log per --sample-log")
    if args.generic_log and len(args.generic_log) != len(args.sample_log):
        parser.error("Supply one --generic-log per --sample-log")
    if args.quaternion_log and len(args.quaternion_log) != len(args.sample_log):
        parser.error("Supply one --quaternion-log per --sample-log")
    if args.quaternion_host_log and not args.sample_log:
        parser.error("--quaternion-host-log requires --sample-log")
    if args.contact_log and len(args.contact_log) != len(args.sample_log):
        parser.error("Supply one --contact-log per --sample-log")
    if args.tile_state_log and len(args.tile_state_log) != len(args.sample_log):
        parser.error("Supply one --tile-state-log per --sample-log")
    if args.triangular_log and len(args.triangular_log) != len(args.sample_log):
        parser.error("Supply one --triangular-log per --sample-log")
    if args.pivot_log and len(args.pivot_log) != len(args.sample_log):
        parser.error("Supply one --pivot-log per --sample-log")
    if args.spectrum_log and len(args.spectrum_log) != len(args.sample_log):
        parser.error("Supply one --spectrum-log per --sample-log")
    if args.elements_log and len(args.elements_log) != len(args.sample_log):
        parser.error("Supply one --elements-log per --sample-log")
    if args.tile_atomic_log and len(args.tile_atomic_log) != len(args.sample_log):
        parser.error("Supply one --tile-atomic-log per --sample-log")
    if args.presence_log and len(args.presence_log) != len(args.sample_log):
        parser.error("Supply one --presence-log per --sample-log")
    if args.gemm_log and len(args.gemm_log) != len(args.sample_log):
        parser.error("Supply one --gemm-log per --sample-log")
    if args.cursor_log and len(args.cursor_log) != len(args.sample_log):
        parser.error("Supply one --cursor-log per --sample-log")
    if args.point_log and len(args.point_log) != len(args.sample_log):
        parser.error("Supply one --point-log per --sample-log")
    if args.grid_log and len(args.grid_log) != len(args.sample_log):
        parser.error("Supply one --grid-log per --sample-log")
    if args.factor_log and len(args.factor_log) != len(args.sample_log):
        parser.error("Supply one --factor-log per --sample-log")
    if args.rotation_log and len(args.rotation_log) != len(args.sample_log):
        parser.error("Supply one --rotation-log per --sample-log")
    if args.rotation_host_log and not args.sample_log:
        parser.error("--rotation-host-log requires --sample-log")
    if args.double_host_log and not args.sample_log:
        parser.error("--double-host-log requires --sample-log")
    if args.scalar_generic_log and not args.sample_log:
        parser.error("--scalar-generic-log requires --sample-log")
    if args.scalar_host_log and not args.sample_log:
        parser.error("--scalar-host-log requires --sample-log")
    if args.rigid_log and len(args.rigid_log) != len(args.sample_log):
        parser.error("Supply one --rigid-log per --sample-log")
    if args.ray_log and len(args.ray_log) != len(args.sample_log):
        parser.error("Supply one --ray-log per --sample-log")
    if args.atomic_rejections and not args.inventory:
        parser.error("--atomic-rejections requires --inventory")
    if args.print_log and len(args.print_log) != len(args.sample_log):
        parser.error("Supply one --print-log per --sample-log")
    if args.launch_log and len(args.launch_log) != len(args.sample_log):
        parser.error("Supply one --launch-log per --sample-log")
    if args.near_log and len(args.near_log) != len(args.sample_log):
        parser.error("Supply one --near-log per --sample-log")
    if args.field_log and len(args.field_log) != len(args.sample_log):
        parser.error("Supply one --field-log per --sample-log")
    if args.atomic_dispatch_log and len(args.atomic_dispatch_log) != len(args.sample_log):
        parser.error("Supply one --atomic-dispatch-log per --sample-log")
    if args.generic_search_log and len(args.generic_search_log) != len(args.sample_log):
        parser.error("Supply one --generic-search-log per --sample-log")
    if args.search_log and len(args.search_log) != len(args.sample_log):
        parser.error("Supply one --search-log per --sample-log")
    if args.tile_adjoint_log and len(args.tile_adjoint_log) != len(args.sample_log):
        parser.error("Supply one --tile-adjoint-log per --sample-log")
    if args.atomic_view_log and len(args.atomic_view_log) != len(args.sample_log):
        parser.error("Supply one --atomic-view-log per --sample-log")
    if args.atomic_adjoint_log and len(args.atomic_adjoint_log) != len(args.sample_log):
        parser.error("Supply one --atomic-adjoint-log per --sample-log")
    try:
        if args.export_cpu:
            if not args.logs or args.inventory or args.stress_log or args.gaps or args.tensors_only or args.require_npu:
                parser.error("--export-cpu requires complete bit logs alone")
            export_cpu(args.logs, args.export_cpu)
            raise SystemExit(0)
        if args.stress_log:
            stress_samples(args.stress_log)
        missing_names = gaps(args.gaps) if args.gaps else None
        if args.inventory:
            registry(args.inventory, missing_names, args.sample_log, args.atomic_adjoint_log, args.ray_log,
                     args.scalar_host_log, args.rigid_log, args.atomic_view_log, args.tile_adjoint_log,
                     args.search_log, args.atomic_dispatch_log, args.field_log, args.near_log, args.atomic_rejections,
                     args.launch_log, args.generic_log, args.scalar_generic_log, args.double_host_log,
                     args.aggregate_log, args.affine_log, args.sampling_log, args.texture_log,
                     args.quaternion_host_log, args.quaternion_log, args.rotation_host_log, args.rotation_log, args.factor_log, args.grid_log, args.point_log, args.cursor_log, args.contact_log, args.tile_state_log, args.triangular_log, args.pivot_log, args.spectrum_log, args.gemm_log, args.elements_log, args.tile_atomic_log, args.presence_log, args.generic_search_log, args.print_log)
            if args.registration_gaps:
                coverage_report(args.inventory, args.registration_gaps, args.missing_samples)
        if args.logs:
            raise SystemExit(compare(args.logs, args.details, args.tensors_only, args.require_npu, args.warp_only))
    except (ValueError, OSError, OverflowError, KeyError) as error:
        parser.error(str(error))
    if not (args.inventory or args.gaps or args.stress_log):
        parser.error("Provide logs, --stress-log, --gaps or --inventory")
