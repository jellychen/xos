"""Verify oriented planar triangles and exchange real Part 21 bodies across two kernels."""

import argparse
import hashlib
import json
import math
from pathlib import Path
import random
import statistics
import subprocess
import tempfile

from prisms import compare, generate, rectangle


def difficult(stream, count):
    """Create longer concave paths, aligned holes, circular ties and collinear runs."""
    rng = random.Random(20261220)
    for i in range(count):
        sides = rng.randrange(15, 95)
        kind = i % 5
        if kind == 0:
            # Horizontal and vertical stacks with many points exactly on one line.
            outer = [(x, 0) for x in range(sides)] + [(sides, 0), (sides, 20), (0, 20)]
            rings = [outer]
        elif kind == 1:
            # Deep teeth force a sequence of diagonal exchanges.
            outer = [(0, 0), (4 * sides, 0), (4 * sides, 80)]
            for k in reversed(range(sides)):
                x = 4 * k
                y = rng.uniform(1., 30.)
                outer += [(x + 3, 80), (x + 3, y), (x + 1, y), (x + 1, 80)]
            rings = [outer + [(0, 80)]]
        elif kind == 2:
            width = rng.randrange(2, 9)
            rings = [rectangle(0, 0, 100, 100)[::-1]]
            for j in range(width ** 2):
                x, y = j % width, j // width
                rings.append(rectangle(1 + x * 12, 1 + y * 12, rng.uniform(1, 10), 9))
        else:
            outer = []
            for k in range(sides):
                r = 10.0 if kind == 3 else rng.uniform(8., 50.)
                a = math.tau * k / sides
                outer.append((r * math.cos(a), r * math.sin(a)))
            rings = [outer, rectangle(-1, -1, 2, 2)]
        row = [i, 3, 0, 0, 0, 1, 0, 0, 0, 1, 0, len(rings) - 1]
        for ring in rings:
            row.append(len(ring))
            for x, y in ring:
                row.extend((x, y))
        print(*row, file=stream)


def run(command, source, output):
    """Collect only time inside the operation, leaving input and evidence files untimed."""
    with source.open("rb") as rows, output.open("wb") as report:
        task = subprocess.run(command, stdin=rows, stdout=report, stderr=subprocess.PIPE)
    if task.returncode:
        raise RuntimeError(task.stderr.decode())
    result = {}
    for line in task.stderr.decode().splitlines():
        name, value = line.split()
        if not name.endswith("_ns") or name in result:
            raise ValueError(line)
        result[name] = int(value)
    return result


def fills(folder, source, reference, candidate, count):
    """Require triangle identity on every run, including cyclic orientation and original IDs."""
    rust = folder / "rust.fill"
    cpp = folder / "cpp.fill"
    results = {"rust": [], "cpp": []}
    sequence = [(reference, rust, "rust"), (candidate, cpp, "cpp")]
    digest = None
    for _ in range(5):
        for executable, path, key in sequence:
            time = run([executable, "--fill"], source, path)
            results[key].append(time)
            signature = hashlib.sha256(path.read_bytes()).hexdigest()
            if digest is None:
                digest = signature
            if signature != digest:
                with rust.open() as left, cpp.open() as right:
                    for i, (a, b) in enumerate(zip(left, right)):
                        if a != b:
                            raise ValueError(f"Triangle mismatch in case {i}: {a} / {b}")
                raise ValueError("Missing results or non-deterministic output")
        sequence.reverse()
    triangles = 0
    rows = 0
    with rust.open() as stream:
        for row in stream:
            fields = row.split()
            if fields[0] != str(rows) or len(fields) < 4 or (len(fields) - 1) % 3:
                raise ValueError(f"Missing triangles at {rows}")
            triangles += (len(fields) - 1) // 3
            rows += 1
    if rows != count:
        raise ValueError("Missing test rows")
    times = {key: statistics.median(t["fill_ns"] for t in values)
             for key, values in results.items()}
    prepare = statistics.median(t["prepare_ns"] for t in results["cpp"])
    return {"cases": count, "oriented_triangles": triangles, "sha256": digest,
            "median_fill_ns": times, "median_validation_ns": prepare, "runs": results}


def exchange(folder, source, reference, candidate, count):
    """Check advanced and faceted input, then pass the C++ product to SolidCore."""
    subset = folder / "profiles"
    with source.open() as rows, subset.open("w") as output:
        for _ in range(count):
            output.write(next(rows))
    rust_files, cpp_files = folder / "rust.bin", folder / "cpp.bin"
    baseline, decoded, imported = folder / "source", folder / "roundtrip", folder / "import"
    export = run([reference, "--write-step", rust_files], subset, baseline)
    rust_gaps, cpp_gaps = folder / "rust.gaps", folder / "cpp.gaps"
    transfer = run([candidate, "--step", rust_files, cpp_files, cpp_gaps], subset, decoded)
    read = run([reference, "--read-step", cpp_files, rust_gaps], subset, imported)
    largest = {"solidcore_mm": 0., "cpp_mm": 0., "difference_mm": 0.}
    with rust_gaps.open() as left, cpp_gaps.open() as right:
        for i in range(count):
            a, x = left.readline().split()
            b, y = right.readline().split()
            x, y = float(x), float(y)
            if a != str(i) or b != a or not (0 <= x <= 1e-9 and 0 <= y <= 1e-9):
                raise ValueError(f"Gap in case {i}: {a} {x} / {b} {y}")
            largest["solidcore_mm"] = max(largest["solidcore_mm"], x)
            largest["cpp_mm"] = max(largest["cpp_mm"], y)
            largest["difference_mm"] = max(largest["difference_mm"], abs(x - y))
        if left.read() or right.read():
            raise ValueError("Extra gap measurements")
    return {"maximum_gap": largest, "solidcore_to_cpp": {"advanced": count, "faceted": count},
            "cpp_roundtrip_vs_solidcore_sweep": compare(baseline, decoded, count),
            "cpp_to_solidcore_vs_solidcore_sweep": compare(baseline, imported, count),
            "solidcore_export": export, "cpp": transfer, "solidcore_import": read,
            "advanced_bytes": cpp_files.stat().st_size - 4 * count}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("reference", type=Path)
    parser.add_argument("candidate", type=Path)
    parser.add_argument("report", type=Path)
    parser.add_argument("--count", type=int, default=100000)
    parser.add_argument("--cross", type=int, default=5000)
    parser.add_argument("--stress", type=int, default=2500)
    args = parser.parse_args()
    if not 1 <= args.cross <= args.count <= 100000 or not 1 <= args.stress <= 10000:
        parser.error("Require 1 <= cross <= count <= 100000 and 1 <= stress <= 10000")
    reference = args.reference.resolve()
    candidate = args.candidate.resolve()
    result = {"solidcore": "2e34587e1c246dbce92b509ae07a7022344798c8"}
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        source = root / "normal"
        stress = root / "difficult"
        with source.open("w") as rows:
            generate(rows, args.count)
        with stress.open("w") as rows:
            difficult(rows, args.stress)
        result["planar"] = fills(root, source, reference, candidate, args.count)
        result["difficult"] = fills(root, stress, reference, candidate, args.stress)
        result["step"] = exchange(root, source, reference, candidate, args.cross)
        local = root / "local"
        result["local"] = run([candidate, "--step-self"], source, local)
        with local.open() as stream:
            for i in range(args.count):
                fields = stream.readline().split()
                if len(fields) != 9 or fields[0] != str(i) or not all(
                        math.isfinite(float(n)) for n in fields[1:]):
                    raise ValueError(f"Invalid local result at {i}")
            if stream.read():
                raise ValueError("Excess local rows")
        result["local"]["cases"] = args.count
    args.report.write_text(json.dumps(result, indent=2) + "\n")
    for name, report in result["step"].items():
        if isinstance(report, dict) and report.get("first_failure"):
            raise ValueError(f"{name} {report['first_failure']}")
    print(args.count, "local STEP reads,", args.cross, "bilateral bodies,",
          args.count + args.stress, "oriented fills matched")


if __name__ == "__main__":
    main()
