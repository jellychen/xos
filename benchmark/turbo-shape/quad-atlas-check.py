"""Compare two independent organic remeshers by ordered indices, oriented cells and positions."""

import argparse
import collections
from concurrent.futures import ProcessPoolExecutor
import csv
import hashlib
import math
from pathlib import Path
import random
import runpy
import struct
import subprocess
import tempfile


ORGANIC = runpy.run_path(str(Path(__file__).with_name("quad-organic.py")))
COLUMNS = ("id", "kind", "seed", "uneven", "jitter", "input_sha256", "triangles", "request",
           "status", "ref_vertices", "ts_vertices", "ref_faces", "ts_faces", "iso_equal",
           "ordered", "oriented", "missing", "extra", "max_distance", "rms", "within",
           "float32_equal", "float64_equal", "byte_equal", "ref_valid", "ts_valid", "prepass")


def sample(index, source, seed):
    """Write a deterministic fixture. The reproduction key is independent of worker ordering."""
    kind = ORGANIC["FAMILIES"][index % 8]
    rng = random.Random(seed + 104729 * index)
    uneven = bool(index // 8 % 2)
    jitter = bool(index // 16 % 2)
    points, tris = ORGANIC["surface"](kind, rng, uneven)
    if jitter:
        links = [set() for p in points]
        for a, b, c in tris:
            for u, v in ((a, b), (b, c), (c, a)):
                links[u-1].add(v-1)
                links[v-1].add(u-1)
        moved = []
        for i, p in enumerate(points):
            q = points[rng.choice(sorted(links[i]))]
            t = rng.uniform(.02, .21)
            moved.append(tuple(a + t * (b - a) for a, b in zip(p, q)))
        points = moved
        rng.shuffle(tris)
    with source.open("x") as stream:
        stream.writelines("v %.9g %.9g %.9g\n" % v for v in points)
        stream.writelines("f %d %d %d\n" % row for row in tris)
    return kind, uneven, jitter, len(tris)


def read(path):
    """Parse all vertices and polygon corners without rounding or triangulating them."""
    positions, faces = [], []
    for line in path.read_bytes().splitlines():
        if line.startswith(b"v "):
            p = tuple(map(float, line.split()[1:]))
            if len(p) != 3 or not all(map(math.isfinite, p)):
                raise ValueError("nonfinite")
            positions.append(p)
        elif line.startswith(b"f "):
            row = tuple(map(int, line.split()[1:]))
            if len(row) < 3 or min(row) < 1 or max(row) > len(positions):
                raise ValueError("invalid_index")
            faces.append(row)
    if not faces or not positions:
        raise ValueError("empty")
    return positions, faces


def oriented(row):
    """Allow a rotated first corner but preserve winding, repeated faces and every index."""
    return min(row[i:] + row[:i] for i in range(len(row)))


def compare(ref, ts, tolerance):
    """Require equal vertex indexing and compare the exact oriented polygon multisets."""
    a, b = ref / "layout.obj", ts / "layout.obj"
    p, f = read(a)
    q, g = read(b)
    ordered = f == g
    missing = extra = 0
    if not ordered:
        left, right = (collections.Counter(map(oriented, rows)) for rows in (f, g))
        missing, extra = (left-right).total(), (right-left).total()
    same = not missing and not extra and len(p) == len(q)
    iso = [tuple(line.split() for line in (d / "iso.obj").read_bytes().splitlines()
                 if line.startswith(b"f ")) for d in (ref, ts)]
    result = dict(ref_vertices=len(p), ts_vertices=len(q), ref_faces=len(f), ts_faces=len(g),
                  iso_equal=int(iso[0] == iso[1]), ordered=int(ordered), oriented=int(same),
                  missing=missing, extra=extra, byte_equal=int(a.read_bytes() == b.read_bytes()),
                  within=0, float32_equal=0, float64_equal=0)
    if same:
        distances = [math.dist(x, y) for x, y in zip(p, q)]
        result.update(max_distance=max(distances),
                      rms=math.sqrt(math.fsum(d*d for d in distances)/len(p)),
                      within=int(max(distances) <= tolerance))
        for field, fmt in (("float32_equal", "<fff"), ("float64_equal", "<ddd")):
            result[field] = int(all(struct.pack(fmt, *x) == struct.pack(fmt, *y)
                                    for x, y in zip(p, q)))
    return result


def checkpoints(args, root, source, request, row):
    """Check two builds of the kernel, including partial diagnostics on a rejected island."""
    outputs = []
    for name, program in (("ref", args.reference), ("ts", args.engine)):
        folder = root / name
        folder.mkdir()
        proc = subprocess.run([program, source, str(request), str(folder)],
                              capture_output=True, timeout=60)
        row[name + "_exit"] = proc.returncode
        outputs.append((proc.returncode, proc.stdout))
    for key, name in (("iso_equal", "iso.obj"), ("uv_equal", "uv.txt"),
                      ("byte_equal", "layout.obj")):
        a, b = (root / program / name for program in ("ref", "ts"))
        row[key] = int(a.read_bytes() == b.read_bytes())
    equal = all(row[k] for k in ("iso_equal", "uv_equal", "byte_equal"))
    if not equal or outputs[0] != outputs[1]:
        return "changed"
    if outputs[0][0] == 3:
        return "same_rejection"
    if outputs[0][0] != 0 or not (root / "ts" / "layout.obj").stat().st_size:
        return "failed"
    return "identical"


def check(item):
    """Keep exceptions, empty output and timeouts in the denominator of the run."""
    args, index = item
    row = dict(id=index, seed=args.seed)
    with tempfile.TemporaryDirectory(prefix="quad-atlas-") as temp:
        root = Path(temp)
        source = root / "input.obj"
        kind, uneven, jitter, count = sample(index, source, args.seed)
        divisor = args.divisor or (3, 5, 7, 10, 14)[index // 32 % 5]
        request = (count + divisor - 1) // divisor
        row.update(kind=kind, uneven=int(uneven), jitter=int(jitter), triangles=count,
                   request=request, input_sha256=hashlib.sha256(source.read_bytes()).hexdigest())
        try:
            if args.checkpoints:
                row["status"] = checkpoints(args, root, source, request, row)
                return row
            for name, program in (("ref", args.reference), ("ts", args.engine)):
                folder = root / name
                folder.mkdir()
                proc = subprocess.run([program, source, str(request), str(folder) + "/"],
                                      capture_output=True, timeout=60)
                if name == "ref":
                    row["prepass"] = int(b"Mesh simplifier: RAN" in proc.stderr)
                if proc.returncode:
                    row["status"] = name + "_exit_" + str(proc.returncode)
                    return row
            row.update(compare(root / "ref", root / "ts", args.tolerance))
            row["status"] = "compared"
            if args.evaluate:
                for name in ("ref", "ts"):
                    proc = subprocess.run([args.evaluate, source, root / name / "layout.obj"],
                                          capture_output=True, text=True, timeout=60)
                    fields = dict(s.split("=", 1) for s in proc.stdout.split() if "=" in s)
                    row[name + "_valid"] = fields.get("valid", "error")
        except (ValueError, OSError, subprocess.TimeoutExpired) as error:
            row["status"] = type(error).__name__
    return row


def main():
    """Take explicitly separate command-line producers. No external code is linked to the kernel."""
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("reference", type=Path)
    p.add_argument("engine", type=Path)
    p.add_argument("output", type=Path)
    p.add_argument("--evaluate", type=Path)
    p.add_argument("--seed", type=int, default=20261219)
    p.add_argument("--count", type=int, default=240)
    p.add_argument("--first", type=int, default=0)
    p.add_argument("--divisor", type=int, default=0)
    p.add_argument("--workers", type=int, default=4)
    p.add_argument("--tolerance", type=float, default=1.e-8)
    p.add_argument("--checkpoints", action="store_true",
                   help="Compare every exported file and return status of two kernel builds")
    args = p.parse_args()
    if args.checkpoints and args.evaluate:
        p.error("Checkpoints compare binary outputs. Run geometric evaluation separately.")
    if args.count < 1 or args.first < 0 or args.workers < 1 or args.divisor < 0:
        p.error("Invalid case range or process count")
    if not math.isfinite(args.tolerance) or args.tolerance < 0:
        p.error("Tolerance must be finite and nonnegative")
    for field in ("reference", "engine", "evaluate"):
        path = getattr(args, field)
        if path:
            if not path.is_file():
                p.error(f"Missing executable {path}")
            setattr(args, field, path.resolve())
    if args.reference.samefile(args.engine):
        p.error("The two producers must be distinct")
    totals = collections.Counter()
    with args.output.open("x", newline="") as stream, ProcessPoolExecutor(args.workers) as pool:
        fields = COLUMNS
        if args.checkpoints:
            fields = COLUMNS[:9] + ("ref_exit", "ts_exit", "iso_equal", "uv_equal", "byte_equal")
        writer = csv.DictWriter(stream, fieldnames=fields)
        writer.writeheader()
        inputs = ((args, i) for i in range(args.first, args.first + args.count))
        for n, row in enumerate(pool.map(check, inputs, chunksize=3), 1):
            writer.writerow(row)
            totals[row["status"]] += 1
            for key in ("iso_equal", "ordered", "oriented", "within", "float32_equal",
                        "float64_equal", "byte_equal", "prepass", "uv_equal"):
                if key in row:
                    totals[key] += row[key]
            if n % 100 == 0 or n == args.count:
                stream.flush()
                print(n, dict(totals), flush=True)
    if args.checkpoints:
        matched = totals["identical"] + totals["same_rejection"]
        return 0 if matched == args.count and totals["identical"] else 1
    return 0 if totals["within"] == args.count else 1


if __name__ == "__main__":
    raise SystemExit(main())
