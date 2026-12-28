"""Compare independently marched terminal caps with the original accepted stations."""

import argparse
from collections import Counter
from concurrent.futures import ThreadPoolExecutor
import csv
import math
import os
from pathlib import Path
import runpy
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2] / "components/turbo-shape"
TRACE = runpy.run_path(str(HERE / "intersection-trace.py"))
SWEEPS = TRACE["SWEEPS"]


def build(args, folder):
    """Record accepted stations in the real cap operation before curve assembly."""
    blend = ROOT / "solid/blend"
    code = (blend / "variable-cap.cc").read_text()
    driver = (HERE.parent / "solid-variable-compare.cc").read_text()
    marker = "return IntersectionTrace::Build(samples, kVariableApproximation);"
    tag = "std::cout << row.id_;\n        if (row.kind_ == 'A'"
    if code.count(marker) != 1 or driver.count(tag) != 1:
        raise ValueError("Review observation sites")
    probe = r"""
            std::fprintf(stderr, "cap %d %zu\n", int(upper), samples.size());
            for (const auto& p : samples) {
                std::fprintf(stderr, "%.17g %.17g %.17g %.17g %.17g %.17g %.17g %.17g %.17g %.17g\n",
                             p.parameter_, p.point_.x, p.point_.y, p.point_.z,
                             p.tangent_.x, p.tangent_.y, p.tangent_.z,
                             p.uv_[0].y, p.velocity_[0].y, p.deviation_);
            }
            """
    (folder / "cap.cc").write_text("#include <cstdio>\n" + code.replace(marker, probe + marker))
    driver = driver.replace(tag, r'std::cerr << "id " << row.id_ << "\n";' + tag)
    (folder / "local.cc").write_text(driver)
    subprocess.run([os.environ.get("CXX", "clang++"), "-std=c++20", "-O3", "-DNDEBUG",
                    "-DGLM_ENABLE_EXPERIMENTAL", "-DTS_SERIAL=1", "-I", ROOT, "-I", blend,
                    "-I", HERE.parent, "-isystem", args.glm, folder / "local.cc", folder / "cap.cc",
                    args.kernel, "-o", folder / "probe"], check=True)


def measure(args, folder, seed):
    cases = list(enumerate(SWEEPS["generate"](seed)))

    def batch(i):
        data = SWEEPS["encode"](cases[i:i + 16]).encode()
        result = subprocess.run([folder / "probe", "--caps"], input=data, capture_output=True,
                                check=True, timeout=240)
        if result.stdout != subprocess.check_output([args.local, "--caps"], input=data, timeout=240):
            raise ValueError(("Local observer changed output", seed, i))
        return [line.split()[:2] for line in result.stdout.decode().splitlines()], result.stderr.decode()

    with ThreadPoolExecutor(args.jobs) as pool:
        statuses, logs = zip(*pool.map(batch, range(0, len(cases), 16)), strict=True)
    return [row for group in statuses for row in group], "".join(logs)


def stations(log, native):
    result = {}
    lines = iter(log.splitlines())
    for line in lines:
        fields = line.split()
        if fields[0] == "id":
            index = int(fields[1])
            if index != len(result):
                raise ValueError("Unexpected input order")
            result[index] = {}
            continue
        if fields[0] != ("input" if native else "cap"):
            raise ValueError(line)
        points = [list(map(float, next(lines).split())) for _ in range(int(fields[1 if native else 2]))]
        if native:
            top = int(points[0][3] > 10.)
            # The local band V runs from the opposite contact. The native
            # band U is untrimmed and has a different origin and scale.
            points = [p[:7] + [1. - p[8], -p[10], p[15]] for p in points]
            if next(lines).split()[0] != "output":
                raise ValueError("Missing native curves")
            for _ in range(3):
                next(lines)
        else:
            top = int(fields[1])
        if top in result[index] or not points or any(len(p) != 10 or not all(map(math.isfinite, p))
                                                     for p in points):
            raise ValueError(("Bad station record", index, top))
        result[index][top] = points
    if len(result) != 1024:
        raise ValueError("Incomplete station batch")
    return result


def compare(seed, reference, local):
    status, native_log = reference
    statuses, local_log = local
    a, b = stations(native_log, True), stations(local_log, False)
    for i, line, (index, outcome) in zip(range(1024), status.splitlines(), statuses, strict=True):
        key, original = line.split()[:2]
        if key != index or int(key) != i:
            raise ValueError("Out-of-order measurements")
        base = [f"0x{seed:X}", i, original, outcome]
        if original != "ok" or outcome != "ok":
            yield base + ["", "unpaired"] + [""] * 8
            continue
        if not a[i] or a[i].keys() != b[i].keys():
            raise ValueError(("Different terminal sets", seed, i))
        for top in sorted(a[i]):
            left, right = a[i][top], b[i][top]
            row = base + ["top" if top else "bottom"]
            if len(left) != len(right):
                yield row + ["count", len(left), len(right)] + [""] * 6
                continue
            diffs = [[abs(x - y) for x, y in zip(p, q, strict=True)]
                     for p, q in zip(left, right, strict=True)]
            peak = [max(col) for col in zip(*diffs, strict=True)]
            values = [peak[0], max(peak[1:4]), max(peak[4:7]), *peak[7:]]
            yield row + ["within" if max(values) <= 1.e-7 else "different",
                         len(left), len(right), *values]


def report(output, rows):
    with output.open("w", newline="") as stream:
        writer = csv.writer(stream, lineterminator="\n")
        writer.writerow(["seed", "id", "native", "local", "cap", "result", "native_count",
                         "local_count", "parameter", "position", "tangent", "v", "dv", "deviation"])
        writer.writerows(rows)
    print(Counter(row[5] for row in rows))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("local", "smlib", "source", "archive", "glm", "kernel", "output"):
        parser.add_argument(name, type=Path)
    parser.add_argument("--jobs", type=int, default=4)
    parser.add_argument("--strict", action="store_true")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="ts-march-") as tmp:
        folder = Path(tmp)
        TRACE["build"](args, folder)
        build(args, folder)
        rows = []
        for seed in (0x5EED031, 0x5EED032):
            reference = TRACE["collect"](args, folder, seed)
            rows.extend(compare(seed, reference, measure(args, folder, seed)))
        report(args.output, rows)
        if args.strict and any(row[5] != "within" for row in rows):
            raise SystemExit("Cap station differences or unpaired laws")

