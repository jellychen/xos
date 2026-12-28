"""Reproduce the independent SMLib and SolidCraft variable-fillet comparisons."""

import argparse
import csv
import os
import struct
import subprocess
import tempfile
from collections import Counter, defaultdict
from math import dist, isfinite
from pathlib import Path
from random import Random

SOURCE = Path(__file__).resolve().parent
SOLIDCRAFT = "2e34587e1c246dbce92b509ae07a7022344798c8"


def generate():
    """Cover knot hits, both traversal directions and every directed edge of a box."""
    rng = Random(0x1126)
    for i in range(6000):
        degree = 1 + i % 3
        count = degree + 1 + rng.randrange(8)
        interior = sorted(rng.random() for _ in range(count - degree - 1))
        knots = [0.] * (degree + 1) + interior + [1.] * (degree + 1)
        radii = [rng.uniform(.25, 6.) for _ in range(count)]
        if i % 17 == 0:
            radii[(i // 17) % 2 - 1] = 0.
        lo, hi = rng.uniform(-12., 0.), rng.uniform(.1, 31.)
        a, b = (0., 1.) if i % 5 == 0 else (rng.uniform(0., .4), rng.uniform(.55, 1.))
        t = [lo, hi, .5 * (lo + hi), rng.uniform(lo, hi)][i % 4]
        if i % 13 == 0:
            lo, hi, a, b, t = 0., 1., 0., 1., knots[count // 2 + 1]
        yield ["J", degree, count, *radii, *knots, lo, hi, a, b, t, (i // 3) % 2]

    for i in range(1200):
        degrees = 15 + (i % 11) * 15
        yield ["A", degrees, rng.uniform(.05, 12.)]

    for i in range(576):
        slot = (i // 24) % 6
        degree = [1, 2, 3, 1, 1, 3][slot]
        size = [rng.randint(16, 48) for _ in range(3)]
        radii = [rng.uniform(.8, 3.5) for _ in range(degree + 1)]
        if slot == 3:
            radii[i % 2] = 0.
        inner = []
        if slot == 4:
            radii.insert(1, rng.uniform(.8, 3.5))
            inner = [.375]
        if slot == 5:
            radii = [1., 2., 2.5, 3., 3.5, 3., 2.]
            inner = [.5, .5, .5]
        knots = [0.] * (degree + 1) + inner + [1.] * (degree + 1)
        yield ["B", degree, len(radii), *radii, *knots, *size, (i // 8) % 3, (i // 2) % 4, i % 2]

    for i in range(32):
        degree = 1 + i % 3
        radii = [rng.uniform(.9, 3.1) for _ in range(degree + 1)]
        if i % 5 == 0:
            radii[0] = 0.
        knots = [0.] * (degree + 1) + [1.] * (degree + 1)
        for kind in (["C", "D"] if i < 4 else ["C"]):
            yield [kind, degree, len(radii), *radii, *knots, (i // 3) % 2]


def editor():
    """Exercise interpolation, endpoint handling, sorting, deduplication and edits."""
    rng = Random(0x1632)
    for i in range(1024):
        n = 2 + i % 9
        points = [(j / (n - 1), rng.uniform(.8, 4.8)) for j in range(n)]
        if i % 3 == 0:
            points.append(points[0])
        if i % 11 == 0:
            points.pop(n - 1)
        if i % 7 == 0:
            points[0] = (0., 0.)
        rng.shuffle(points)
        yield [i % 2, *(v for pair in points for v in pair)]


def pinned(root, path):
    """Read immutable objects without changing a checkout."""
    return subprocess.check_output(
        ["git", "-C", root, "show", f"{SOLIDCRAFT}:{path}"], text=True
    ).splitlines(keepends=True)


def reference_editor(root, rustc, data):
    """Compile just the pinned scalar editor and its local basis table."""
    api = pinned(root, "crates/kernel-api/src/op_values.rs")
    base = "solidcore/crates/solidcore-nurbs/src/"
    lib = pinned(root, base + "lib.rs")
    basis = pinned(root, base + "basis.rs")
    # Exclude derive(serde), unrelated derivative routines, tests and application dependencies.
    with tempfile.TemporaryDirectory(prefix="ts-variable-rust-") as tmp:
        tmp = Path(tmp)
        module = tmp / "original.rs"
        module.write_text(
            "#[allow(dead_code, unused_imports)]\nmod solidcore_nurbs {\n" + lib[55] + lib[67] +
            "pub mod basis {\n" + "".join(basis[3:27] + basis[84:146]) +
            "}\n}\n" + "".join(api[377:519])
        )
        target = tmp / "editor"
        subprocess.run(
            [rustc, "--edition=2024", "-O", SOURCE / "variable-editor.rs", "-o", target],
            check=True, env=dict(os.environ, VARIABLE_SOURCE=str(module)),
        )
        return stream([target], data)


def stream(command, data):
    """Read a complete stream with one output line per request."""
    result = subprocess.check_output(command, input=data, text=True, timeout=360)
    rows = [line.split() for line in result.splitlines()]
    if len(rows) != data.count("\n"):
        raise ValueError(("incomplete stream", command, len(rows)))
    return rows


def value(bits):
    """Interpret a decimal uint64 as an IEEE-754 binary64 payload."""
    return struct.unpack(">d", int(bits).to_bytes(8, "big"))[0]


def nvidia_insert(source):
    """Require the exact N_CrvRefine left-weight order only on the affected controls."""
    result = source.copy()
    offset = 0
    target = None
    for op in ("reverse", "insert", "remove", "source"):
        degree = int(source[offset])
        if not degree:
            offset += 1
            continue
        count = int(source[offset + 1])
        begin = offset + 2
        poles = begin + count + degree + 1
        if op == "insert":
            target = poles
        elif op == "source":
            knots = list(map(value, source[begin:poles]))
            radii = list(map(value, source[poles:poles+count]))
        offset = poles + 2*count
    if offset != len(source):
        raise ValueError("unexpected editor layout")
    if target is None:
        return source
    u = .359417
    span = max(i for i, knot in enumerate(knots) if knot <= u)
    for j in range(span-degree+1, span+1):
        left = (knots[j+degree]-u)/(knots[j+degree]-knots[j])
        ordinate = left*radii[j-1] + (1.-left)*radii[j]
        result[target+j] = str(struct.unpack(">Q", struct.pack(">d", ordinate))[0])
    return result


def check_editor(local, source, rustc):
    """Compare discrete edits exactly and measure the distinct evaluation conventions."""
    data = "".join(" ".join(map(str, row)) + "\n" for row in editor())
    actual = stream([local, "--editor"], data)
    expected = reference_editor(source, rustc, data)
    refused = changed = different = inserted = 0
    worst = 0.
    for i, (a, b) in enumerate(zip(actual, expected, strict=True)):
        if a == ["0"] or b == ["0"]:
            if a != b:
                raise ValueError(("editor status", i, a, b))
            refused += 1
            continue
        if a[:-21] != nvidia_insert(b[:-21]):
            raise ValueError(("editor controls", i))
        inserted += a[:-21] != b[:-21]
        changed += a[-21:] != b[-21:]
        for p, q in zip(a[-21:], b[-21:], strict=True):
            different += p != q
            worst = max(worst, abs(value(p) - value(q)))
    print("editor", len(actual), "refused", refused, "insert differences vs Rust", inserted,
          "evaluation rows differing",
          changed, "samples differing", different, "max error", worst)
    if refused != 94 or different:
        raise ValueError(("editor sample drift", refused, different, worst))


def solid(fields):
    """Validate topology counts and every finite mass and position field."""
    if fields[0] != "ok":
        return None
    counts = tuple(map(int, fields[1:4]))
    area, volume, *xyz = map(float, fields[4:])
    if (len(xyz) != 3 * counts[0] or counts[0] - counts[1] + counts[2] != 2 or
            not all(map(isfinite, [area, volume, *xyz])) or min(area, volume) <= 0):
        raise ValueError(("bad body", fields))
    return counts, area, volume, [xyz[i:i + 3] for i in range(0, len(xyz), 3)]


def inspect(i, case, current, reference):
    """Keep the original status separate from shape or mass discrepancies."""
    left, right = solid(current), solid(reference)
    result = dict(id=i, operation=case[0], degree=case[1], controls=case[2],
                  local=current[0], native=reference[0], input=" ".join(map(str, case)))
    for name, row in (("local", left), ("native", right)):
        if row:
            result[f"{name}_vef"] = "/".join(map(str, row[0]))
            result[f"{name}_area"] = row[1]
            result[f"{name}_volume"] = row[2]
    if left is None:
        result["result"] = "local_refused"
    elif right is None:
        result["native"] = " ".join(reference)
        result["result"] = "native_" + reference[0]
    elif left[0] != right[0]:
        result["result"] = "topology"
    else:
        remaining = right[3].copy()
        error = 0.
        for p in left[3]:
            match = min(range(len(remaining)), key=lambda k: dist(p, remaining[k]))
            error = max(error, dist(p, remaining.pop(match)))
        result.update(max_vertex=error, area_error=abs(left[1] - right[1]),
                      volume_error=abs(left[2] - right[2]))
        if error > 1.e-8:
            result["result"] = "position"
        elif max(result["area_error"], result["volume_error"]) > 1.e-7:
            result["result"] = "mass"
        else:
            result["result"] = "within_tolerance"
    return result


def grid(fields, shape=(17, 9)):
    """Separate optional surface samples and reject partial or non-finite lattices."""
    if "grid" not in fields:
        return fields, []
    i = fields.index("grid")
    values = list(map(float, fields[i + 1:]))
    if len(values) != shape[0] * shape[1] * 3 or not all(map(isfinite, values)):
        raise ValueError(("invalid lattice", fields[:3]))
    return fields[:i], [values[j:j + 3] for j in range(0, len(values), 3)]


def fitted(record, case, local, reference, samples, shape=(17, 9)):
    """Compare the two complete surfaces, allowing a single reversal of the section direction."""
    if int(local[0]) != record["id"]:
        raise ValueError(("traced identity", local[0]))
    fields, points = grid(local[1:], shape)
    result = inspect(record["id"], case, fields, reference)
    for key in ("result", "local_vef", "local_area", "local_volume",
                "max_vertex", "area_error", "volume_error"):
        record["trace_" + key] = result.get(key, "")
    record["trace_local"] = fields[0] if points else " ".join(fields)
    if fields[0] == "ok" and not points:
        raise ValueError(("missing local lattice", record["id"]))
    if points and samples:
        nu, nv = shape
        record["trace_grid"] = min(
            max(dist(samples[i * nv + j], points[i * nv + (nv - 1 - j if reverse else j)])
                for i in range(nu) for j in range(nv))
            for reverse in (False, True)
        )
    elif points and reference[0] == "ok" and reference[1:4] == fields[1:4]:
        raise ValueError(("missing reference lattice", record["id"]))


def chain_grid(fields, shape):
    """Require both halves of each successful chain, in order of increasing axial position."""
    markers = [i for i, token in enumerate(fields) if token == "grid"]
    if fields[0] != "ok" and not markers:
        return fields, []
    if len(markers) != 2 or fields[0] != "ok":
        raise ValueError(("invalid chain lattice count", fields[:4], markers))
    a, b = markers
    return fields[:a], [grid(fields[a:b], shape)[1], grid(fields[b:], shape)[1]]


def section_gap(first, second):
    """Allow one orientation change across an entire pair of sections."""
    return min(max(dist(x, y) for x, y in zip(first, order, strict=True))
               for order in (second, reversed(second)))


def chain_record(i, case, local, native, shape):
    """Check each rail and the full strips separately from the join and the solid."""
    if int(local[0]) != i or int(native[0]) != i:
        raise ValueError(("chain identity", i, local[0], native[0]))
    fields, points = chain_grid(local[1:], shape)
    reference, samples = chain_grid(native[1:], shape)
    result = inspect(i, case, fields, reference)
    radii = case[3:3 + case[2]]
    expected = "11/17/8" if 0. in (radii[0], radii[-1]) else "12/18/8"
    if not points or result["local_vef"] != expected:
        raise ValueError(("chain topology", i, fields[:4]))
    row = {"id": i, "trace_local": fields[0]}
    for key in ("result", "local_vef", "local_area", "local_volume",
                "max_vertex", "area_error", "volume_error"):
        row["trace_" + key] = result.get(key, "")
    nu, nv = shape
    row["trace_seam"] = section_gap(points[0][-nv:], points[1][:nv])
    if row["trace_seam"] != 0.:
        raise ValueError(("discontinuous join", i, row))
    if i in (7777, 7779, 7781, 7783, 7804):
        if reference != ["refused", "1001"]:
            raise ValueError(("native rejection changed", i, reference[:4]))
        return row
    if not samples or result["result"] not in ("mass", "within_tolerance"):
        raise ValueError(("chain geometry", i, result))
    row["native_seam"] = section_gap(samples[0][-nv:], samples[1][:nv])
    rails = []
    for name, strip, other in zip(("trace_first", "trace_second"), points, samples, strict=True):
        def residual(reverse):
            errors = [dist(strip[u * nv + v], other[u * nv + (nv - 1 - v if reverse else v)])
                      for u in range(nu) for v in range(nv)]
            return max(errors), max(max(errors[::nv]), max(errors[nv - 1::nv]))
        row[name], rail = min(residual(False), residual(True))
        rails.append(rail)
    row["trace_rail"] = max(rails)
    row["trace_grid"] = max(row["trace_first"], row["trace_second"])
    if row["trace_rail"] > 1.e-7:
        raise ValueError(("chain rail drift", i, row))
    return row


def dense_chains(args):
    """Use the same native section density for both sides of all 36 joins."""
    cases = [(i, case) for i, case in enumerate(generate()) if case[0] in ("C", "D")]
    data = "".join(" ".join(map(str, (i, *case))) + "\n" for i, case in cases)
    reference = stream([args.smlib, "--dense"], data)
    current = stream([args.local, "--dense"], data)
    rows = [chain_record(i, case, a, b, (129, 17))
            for (i, case), a, b in zip(cases, current, reference, strict=True)]
    sampled = [row for row in rows if "trace_grid" in row]
    if len(rows) != 36 or len(sampled) != 31:
        raise ValueError("missing chain cases")
    with args.chain_csv.open("w", newline="") as file:
        writer = csv.DictWriter(file, fieldnames=rows[0], lineterminator="\n")
        writer.writeheader()
        writer.writerows(rows)
    print("chain dense", len(sampled), "/", len(rows), "points", len(sampled) * 2 * 129 * 17,
          "grid <= 1e-7", sum(r["trace_grid"] <= 1.e-7 for r in sampled),
          "native seam > 1e-7", sum(r["native_seam"] > 1.e-7 for r in sampled))
    for name in ("trace_rail", "trace_grid", "trace_seam", "native_seam"):
        peak = max(sampled, key=lambda row: row[name])
        print("chain peak", name, peak["id"], peak[name])
    return all(row.get("trace_grid", float("inf")) <= 1.e-7 for row in rows)


def per_edge_arcs(args, data):
    """Repeat the native circular sections with the independent per-edge tolerance."""
    arcs = "".join(line.replace(" A ", " P ") + "\n" for line in data.splitlines()
                   if line.split()[1] == "A")
    current = stream([args.local, "--compare"], arcs)
    reference = stream([args.smlib], arcs)
    controls = 0
    for line, a, b in zip(arcs.splitlines(), current, reference, strict=True):
        if a != b or a[0] != line.split()[0] or len(a) != 2 + 3 * int(a[1]):
            raise ValueError(("per-edge arc mismatch", line))
        controls += int(a[1])
    if (len(current), controls) != (1200, 6435):
        raise ValueError(("missing per-edge controls", len(current), controls))
    print("per-edge arcs", len(current), "section controls", controls)


def check_trace(row):
    """Reject changes to known refusals, topology, vertices or band sampling."""
    failures = {7298, 7446, 7449, 7592, 7742, 7745}
    intersections = {7301, 7316, 7453, 7456, 7751}
    i = row["id"]
    expected = "refused 1" if i in failures else "refused 4" if i in intersections else "ok"
    if row["trace_local"] != expected:
        raise ValueError(("changed trace status", i, row["trace_local"], expected))
    if expected == "ok" and (row["trace_result"] not in ("mass", "within_tolerance") or
                             row.get("trace_grid", float("inf")) > 1.e-7):
        raise ValueError(("traced band drift", row))


def dense(args):
    """Bound memory while comparing each local point directly with the native band."""
    boxes = [(i, case) for i, case in enumerate(generate()) if case[0] == "B"]
    rows = []
    for first in range(0, len(boxes), 24):
        batch = boxes[first:first + 24]
        data = "".join(" ".join(map(str, (i, *case))) + "\n" for i, case in batch)
        reference = stream([args.smlib, "--dense"], data)
        current = stream([args.local, "--dense"], data)
        for (i, case), local, native in zip(batch, current, reference, strict=True):
            if int(native[0]) != i:
                raise ValueError(("native identity", i, native[0]))
            fields, samples = grid(native[1:], (129, 17))
            row = {"id": i}
            fitted(row, case, local, fields, samples, (129, 17))
            rows.append(row)
    if len(rows) != 576:
        raise ValueError("missing dense cases")
    with args.dense_csv.open("w", newline="") as file:
        writer = csv.DictWriter(file, fieldnames=rows[0], lineterminator="\n")
        writer.writeheader()
        writer.writerows(rows)
    sampled = [row for row in rows if "trace_grid" in row]
    peak = max(sampled, key=lambda row: row["trace_grid"])
    print("dense", len(sampled), "/", len(rows), "points", len(sampled) * 129 * 17,
          "peak", peak["id"], peak["trace_grid"])
    for row in rows:
        check_trace(row)


def ledges(args):
    """Run the original swept supports and the normalized local fit on the same pinned laws."""
    with (SOURCE / "results/release/taper.csv").open(newline="") as file:
        source = list(csv.DictReader(file))
    if len(source) != 64:
        raise ValueError("missing ledge inputs")
    laws, rows = [], []
    knots = [max(0., min(1., (j - 3) / 8)) for j in range(15)]
    for i, row in enumerate(source, 1):
        radii = [row[f"r{j}"] for j in range(11)]
        laws.append(" ".join([row["width"], row["radius"], row["start"], *radii]))
        reverse = int(float(row["start"]) == 40.)
        rows.append(" ".join(map(str, (i, "L", 3, 11, *radii, *knots, row["width"], reverse))))
    original = stream([args.taper_smlib], "\n".join(laws) + "\n")
    traced = stream([args.local, "--traced"], "\n".join(rows) + "\n")
    records = []
    for i, (row, native, current) in enumerate(zip(source, original, traced, strict=True), 1):
        if (int(current[0]) != i or list(map(float, native[:3])) != list(map(float, laws[i-1].split()[:3]))
                or native[3:8] != ["in", "closed", "16", "24", "10"]
                or native[12:17] != ["out", "closed", "18", "27", "11"]):
            raise ValueError(("ledge identity or native topology", i, native))
        fields, points = grid(current[1:])
        data = solid(fields)
        area, volume = map(float, native[17:19])
        if area != float(row["smlib_area"]) or volume != float(row["smlib_volume"]):
            raise ValueError(("native drift", i, area, volume))
        entry = dict(id=i, width=row["width"], requested=row["radius"], native_area=area,
                     native_volume=volume, analytic_area=row["area"], analytic_volume=row["volume"],
                     result="local_refused", local=" ".join(fields) if not data else "ok")
        if entry["local"] != ("refused 4" if i in (26, 32) else "ok"):
            raise ValueError(("changed ledge status", entry))
        if data:
            if not points or data[0] != (18, 27, 11):
                raise ValueError(("ledge topology", i))
            da, dv = abs(data[1] - area), abs(data[2] - volume)
            entry.update(trace_area=data[1], trace_volume=data[2], area_error=da, volume_error=dv,
                         result="mass" if max(da, dv) > 1.e-7 else "within_tolerance")
        records.append(entry)
    if args.ledge_csv:
        with args.ledge_csv.open("w", newline="") as file:
            columns = ("id", "width", "requested", "native_area", "native_volume",
                       "analytic_area", "analytic_volume", "result", "local",
                       "trace_area", "trace_volume", "area_error", "volume_error")
            writer = csv.DictWriter(file, fieldnames=columns, lineterminator="\n")
            writer.writeheader()
            writer.writerows(records)
    print("ledge trace", Counter(r["result"] for r in records))
    return all(r["result"] == "within_tolerance" for r in records)


def compare(args):
    """Exercise both executables on the identical serialized inputs."""
    cases = list(generate())
    data = "".join(" ".join(map(str, (i, *case))) + "\n" for i, case in enumerate(cases))
    current = stream([args.local, "--compare"], data)
    reference = stream([args.smlib, "--grid"], data)
    per_edge_arcs(args, data)
    boxes = "".join(line + "\n" for line in data.splitlines() if line.split()[1] in ("B", "C", "D"))
    traced = iter(stream([args.local, "--traced"], boxes))
    counts = Counter()
    records = []
    errors = defaultdict(list)
    controls = 0
    for i, (case, left, right) in enumerate(zip(cases, current, reference, strict=True)):
        if left[0] != str(i) or right[0] != str(i):
            raise ValueError(("identity", i, left[0], right[0]))
        if case[0] in ("J", "A"):
            if left != right or len(left) != (4 if case[0] == "J" else 2 + 3 * int(left[1])):
                raise ValueError(("binary64 mismatch", i, case, left, right))
            counts[case[0]] += 1
            if case[0] == "A":
                controls += int(left[1])
            continue
        if case[0] == "B":
            native, samples = grid(right[1:])
        else:
            native = right[1:right.index("grid")] if "grid" in right else right[1:]
        record = inspect(i, case, left[1:], native)
        if case[0] == "B":
            fitted(record, case, next(traced), native, samples)
            check_trace(record)
        else:
            record.update(chain_record(i, case, next(traced), right, (17, 9)))
        counts[(case[0], record["result"])] += 1
        records.append(record)
        if "max_vertex" in record:
            errors[tuple(case[:3])].append(
                (record["max_vertex"], record["area_error"], record["volume_error"])
            )
    print("counts", dict(counts), "section controls", controls)
    for key, group in sorted(errors.items()):
        print(key, len(group), "max vertex, area, volume", *map(max, zip(*group)))
    print("trace", Counter(r["trace_result"] for r in records),
          "grid <= 1e-7", sum(r.get("trace_grid", float("inf")) <= 1.e-7 for r in records))
    if args.csv:
        with args.csv.open("w", newline="") as file:
            columns = ("id", "operation", "degree", "controls", "result", "local", "native",
                       "local_vef", "native_vef", "local_area", "native_area", "local_volume",
                       "native_volume", "max_vertex", "area_error", "volume_error", "input",
                       "trace_result", "trace_local", "trace_local_vef", "trace_local_area",
                       "trace_local_volume", "trace_max_vertex", "trace_area_error",
                       "trace_volume_error", "trace_grid", "trace_first", "trace_second",
                       "trace_rail", "trace_seam", "native_seam")
            writer = csv.DictWriter(file, fieldnames=columns, lineterminator="\n")
            writer.writeheader()
            writer.writerows(records)
    if any(r["local"] != "ok" for r in records):
        raise ValueError("local construction failed")
    ledges_ok = ledges(args) if args.taper_smlib else True
    if args.dense_csv:
        dense(args)
    chains_ok = dense_chains(args) if args.chain_csv else True
    if args.strict and (not chains_ok or not ledges_ok or any(
            r["result"] != "within_tolerance" or r["trace_result"] != "within_tolerance" or
            r.get("trace_grid", float("inf")) > 1.e-7 for r in records)):
        raise SystemExit("full solids differ from SMLib")


def main():
    """Run local invariants first and leave the original reference libraries independent."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("local", type=Path)
    parser.add_argument("--smlib", required=True, type=Path)
    parser.add_argument("--solidcraft", required=True, type=Path)
    parser.add_argument("--rustc", default="rustc")
    parser.add_argument("--csv", type=Path)
    parser.add_argument("--taper-smlib", type=Path, help="Native ledge reference")
    parser.add_argument("--ledge-csv", type=Path)
    parser.add_argument("--dense-csv", type=Path, help="Also sample 129 by 17 points per band")
    parser.add_argument("--chain-csv", type=Path, help="Compare both chain bands at 129 by 17")
    parser.add_argument("--strict", action="store_true", help="Fail for any solid mismatch")
    args = parser.parse_args()
    if args.ledge_csv and not args.taper_smlib:
        parser.error("--ledge-csv requires --taper-smlib")
    subprocess.run([args.local], check=True)
    check_editor(args.local, args.solidcraft, args.rustc)
    compare(args)


if __name__ == "__main__":
    main()
