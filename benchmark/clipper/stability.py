"""Check literal contour stability and repeated timings on complex polygons."""

import argparse
import csv
from pathlib import Path
import random
from statistics import median
import subprocess
import tempfile

from compare import OPS, box, build, pack, ring, unpack


def workloads():
    """Scale each family independently, keeping both inputs fixed across rounds."""
    rng = random.Random(0x5EED)
    for n in (64, 256, 1024):
        star = [ring(n, 500000, 310000)]
        nested = [box(-r, -r, 2*r, 2*r)[::(-1)**i]
                  for i in range(n//4) for r in [200000 - 500*i]]
        sets = [
            ("star-window", star, [box(0, 0, 600000, 600000)], 18000//n),
            ("star-star", star, [ring(n*5//8, 410000, 245000)], 18000//n),
            ("islands", nested, [box(-199750, -199750, 399500, 399500)], 18000//n),
            ("many-holes", [box(-10000, -10000, 20000, 20000)] +
             [box(-9000+1100*(j%16), -9000+1100*(j//16), 700, 730)[::-1]
              for j in range(n//4 - 1)], [box(-7500, -8000, 13200, 13500)], 8000//n),
        ]
        for family, a, b, count in sets:
            for op in range(5):
                if family == "star-star" and op == 4:
                    continue
                yield family, n, op, count, a, b if op != 4 else []
    for n in (32, 96, 256):
        path = [(rng.randrange(-50000, 50000), rng.randrange(-50000, 50000)) for _ in range(n)]
        mask = box(-27000, -21000, 52000, 38000)
        for op in range(5):
            yield "self-cross", n, op, max(1, 90000//(n*n)), [path], [mask] if op != 4 else []


def select(names, multiplier):
    """Use the same generator for an isolated replay, including its random draw order."""
    selected = []
    available = set()
    for family, n, op, count, a, b in workloads():
        key = f"{family}/{n}/{OPS[op]}"
        available.add(key)
        if not names or key in names:
            selected.append((family, n, op, count*multiplier, a, b))
    missing = set(names) - available
    if missing:
        raise ValueError(f"unknown cases {sorted(missing)}")
    return selected


def evaluate(binaries, rounds, report, cases):
    timing = [[] for _ in cases]
    previous = [None]*len(cases)
    stable = [True]*len(cases)
    exact = [True]*len(cases)
    for iteration in range(rounds):
        # Shuffle batches and alternate which executable runs first.
        order = list(range(len(cases)))
        random.Random(iteration).shuffle(order)
        data = []
        for i in order:
            _, _, op, count, a, b = cases[i]
            data.append(f"{op} {3 if op == 4 else 1} 3 0 {count} {pack(a)} {pack(b)} 0\n")
        results = {}
        for index in (range(2) if iteration%2 == 0 else (1, 0)):
            output = subprocess.run([binaries[index]], input="".join(data), text=True,
                                    capture_output=True, check=True, timeout=240)
            results[index] = output.stdout.splitlines()
        for i, ref, got in zip(order, results[0], results[1], strict=True):
            pair = unpack(ref), unpack(got)
            if None in pair:
                raise RuntimeError(f"Rejected input {cases[i][:3]}")
            exact[i] &= pair[0] == pair[1]
            stable[i] &= previous[i] is None or previous[i] == pair
            previous[i] = pair
            a, b = float(ref.split()[0]), float(got.split()[0])
            timing[i].append((a, b, a/b))
        print(f"round {iteration+1} exact {sum(exact)}/{len(cases)} stable {sum(stable)}", flush=True)
    passed = 0
    with report.open("w", newline="") as file:
        rows = csv.writer(file)
        rows.writerow(["family", "vertices", "operation", "iterations", "exact", "stable",
                       "reference_ns", "candidate_ns", "slowest_ns", "median_speedup",
                       "min_speedup", "max_speedup", "all_10x"] +
                      [f"{label}_{r+1}" for r in range(rounds) for label in ("reference_ns", "candidate_ns")])
        for i, (family, n, op, count, _, _) in enumerate(cases):
            a, b, ratio = zip(*timing[i])
            ok = stable[i] and exact[i] and min(ratio) >= 10
            passed += ok
            rows.writerow([family, n, OPS[op], count, exact[i], stable[i], median(a), median(b),
                           max(b), median(ratio), min(ratio), max(ratio), ok] +
                          [v for item in timing[i] for v in item[:2]])
            if not exact[i] or not stable[i]:
                print("mismatch", family, n, OPS[op])
    print(f"stable and exact at least 10x every round {passed}/{len(cases)}")
    return int(passed != len(cases))


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("source", type=Path)
    parser.add_argument("--rounds", type=int, default=5)
    parser.add_argument("--report", type=Path, required=True)
    parser.add_argument("--case", action="append", default=[],
                        help="restrict to a family/vertices/OPERATION value, may be repeated")
    parser.add_argument("--batch-multiplier", type=int, default=1,
                        help="increase repetitions in each of the seven timed batches")
    args = parser.parse_args()
    if args.rounds < 2:
        parser.error("at least two rounds are needed to check stability")
    if args.batch_multiplier < 1 or args.batch_multiplier > 10000:
        parser.error("batch multiplier must be between 1 and 10000")
    try:
        cases = select(args.case, args.batch_multiplier)
    except ValueError as error:
        parser.error(str(error))
    with tempfile.TemporaryDirectory() as work:
        binaries = [build(Path(work), args.source.resolve(), ref) for ref in (True, False)]
        return evaluate(binaries, args.rounds, args.report, cases)


if __name__ == "__main__":
    raise SystemExit(main())
