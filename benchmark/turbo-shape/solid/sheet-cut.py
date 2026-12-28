"""Compare raw sheet loops and bounded region selections against independent native builds."""

import argparse
from collections import Counter
import hashlib
import json
import math
from pathlib import Path
import random
from statistics import median
import struct
import subprocess


def rect(a, b, c, d):
    return [(a, b), (c, b), (c, d), (a, d)]


def fixture(i, rng, mode):
    """Use translated, permuted and reversed support frames. All inputs are world points."""
    x, y, z = (rng.randint(-128, 128) / 8 for _ in range(3))
    w, h, d = (rng.randint(lo, hi) / 8 for lo, hi in ((96, 183), (72, 143), (12, 40)))
    axis = (i // 4 + i // 17) % 3

    def point(a, b, c=0):
        p = (a + x, b + y, c + z)
        return p[axis:] + p[:axis]

    cases = ["rectangle", "comb", "open-hole", "keep-hole", "short", "miss", "tool-hole",
             "touch", "one-arm", "trapezoid", "exact-width", "diagonal", "three-arms",
             "two-holes", "slit", "notched-tool", "vertex", "triangle"]
    kind = cases[i % len(cases)]
    if mode == "mutual":
        kind = {4: "short", 5: "overwide", 6: "second-tie"}.get(i % 10, "exact-width")
    cut = h / 2
    shape = [rect(0, 0, w, h)]
    tool = [rect(-1, -d, w + 1, d)]
    if kind in ("comb", "one-arm"):
        shape = [[(0, 0), (w, 0), (w, h), (w-3, h), (w-3, 2), (3, 2), (3, h), (0, h)]]
        if kind == "one-arm":
            tool = [rect(-1, -d, 5, d)]
    elif kind in ("open-hole", "keep-hole"):
        shape.append(rect(3, 1, w-3, h-1 if kind == "open-hole" else 3)[::-1])
    elif kind == "three-arms":
        shape = [[(0,0), (w,0), (w,h), (w-2,h), (w-2,2), (7,2), (7,h),
                  (5,h), (5,2), (2,2), (2,h), (0,h)]]
    elif kind == "two-holes":
        shape.extend([rect(2,1,4,h-1)[::-1], rect(w-5,1,w-2,h-1)[::-1]])
    elif kind == "slit":
        shape.append(rect(3,1,w-3,h-1)[::-1])
        tool = [rect(-1,-d,w/2,d)]
    elif kind == "notched-tool":
        tool = [[(-1,-d), (w+1,-d), (w+1,d), (w-3,d), (w-3,-1), (3,-1), (3,d), (-1,d)]]
    elif kind == "vertex":
        shape = [[(0,cut), (w/2,0), (w,cut), (w/2,h)]]
    elif kind == "triangle":
        shape = [[(0,0), (w,0), (w/2,h)]]
    elif kind == "short":
        tool = [rect(-1, -d, w-1, d)]
    elif kind == "tool-hole":
        tool.append(rect(3, -1, w-3, 1)[::-1])
    elif kind == "miss":
        cut = h + 2
    elif kind == "touch":
        cut = h
    elif kind == "trapezoid":
        shape[0][2] = (w - 2.5, h)
        cut = h * 0.375 + 0.071
    elif kind in ("exact-width", "second-tie"):
        tool = [rect(0, -d, w, d)]
    elif kind == "diagonal":
        tool = [rect(-1, -d, w + 1, d)]
    if (i // len(cases)) % 2:
        tool = [ring[::-1] for ring in tool]
    if (i // (len(cases)*2)) % 2:
        shape = [ring[::-1] for ring in shape]
    body = [[point(a, b) for a, b in ring] for ring in shape]
    blade = [[point(a, cut + (0.0625*a if kind == "diagonal" else 0), b)
              for a, b in ring] for ring in tool]
    points = []
    if mode == "trim":
        points = [[point(1, h-1, d)], [point(1, 1)], [point(1, cut)],
                  [point(1, h-1), point(w-1, h-1)], [point(1, 1)]*2,
                  [point(-1, h+1, -d)], [point(1, cut+5.e-6)],
                  [point(1, cut-2.e-5)]][(i//len(cases))%8]
    if mode == "mutual":
        points = [point(1, 1 if i%2 else h-1), point(1, cut, 0 if kind == "second-tie" else (d/2 if i%3 else -d/2))]
    fields = []
    for face in (body, blade):
        fields.append(len(face))
        for ring in face:
            fields.append(len(ring))
            for p in ring:
                fields.extend(p)
    if mode:
        fields.append(len(points))
        for p in points:
            fields.extend(p)
    return kind, " ".join(map(str, fields))


def read(line):
    """Leave raw binary64 fields intact, including the sign of zero."""
    fields = iter(map(int, line.split()))
    ns, ok, count = next(fields), next(fields), next(fields)
    parts = []
    for _ in range(count):
        rings = []
        for _ in range(next(fields)):
            ring = tuple(tuple(next(fields) for _ in range(3)) for _ in range(next(fields)))
            rings.append(ring)
        parts.append(tuple(rings))
    assert next(fields, None) is None
    return ns, (ok, tuple(parts))


def value(bits):
    return struct.unpack("d", struct.pack("Q", bits))[0]


def canonical(data):
    """Allow cyclic shifts and permutations but never reverse a loop or discard vertices."""
    result = []
    for face in data[1]:
        loops = []
        for ring in face:
            loops.append(min(ring[j:]+ring[:j] for j in range(len(ring))))
        result.append(tuple(sorted(loops)))
    return data[0], sorted(result)


def ordered_gap(a, b):
    """Keep face, loop and start-edge order fixed even on a tolerance comparison."""
    if a[0] != b[0] or len(a[1]) != len(b[1]):
        return math.inf
    worst = 0.
    for first, second in zip(a[1], b[1]):
        if len(first) != len(second):
            return math.inf
        for left, right in zip(first, second):
            if len(left) != len(right):
                return math.inf
            for p, q in zip(left, right):
                for u, v in zip(p, q):
                    error = abs(value(u) - value(v))
                    if not math.isfinite(error):
                        return math.inf
                    worst = max(worst, error)
    return worst


def verdict(a, b, imprint):
    if a == b:
        return "ordered_bits" if a[0] and a[1] else ("no_cut" if a[0] else "both_refused")
    if imprint and a[0] and len(a[1]) == 1 and b == (1, ()):
        return "unsplit_imprint"
    if canonical(a) == canonical(b):
        return "loop_start_or_order"
    if ordered_gap(a, b) <= 1.e-10:
        return "ordered_within_tolerance"
    return "different"


def run(args, mode, size):
    rng = random.Random(431791)
    commands = {"serial": args.serial, "tbb": args.tbb, "solidcore": args.solidcore}
    commands["smlib"] = args.smlib
    digests = {name: hashlib.sha256() for name in ["inputs", *commands]}
    stats = {name: Counter() for name in commands}
    by_shape, examples, times = {}, {}, {name: [] for name in commands}
    errors = Counter()
    gaps = Counter()
    for start in range(0, size, 256):
        rows = [fixture(i, rng, mode) for i in range(start, min(start+256, size))]
        inputs = "".join(row+"\n" for _, row in rows).encode()
        digests["inputs"].update(inputs)
        output = {}
        for name, cmd in commands.items():
            proc = subprocess.run([cmd]+(["--"+mode] if mode else []), input=inputs,
                                  stdout=subprocess.PIPE, stderr=subprocess.PIPE, check=True)
            if name == "solidcore":
                errors.update(proc.stderr.decode().splitlines())
            data = [read(row) for row in proc.stdout.splitlines()]
            assert len(data) == len(rows)
            output[name] = data
            for _, result in data:
                digests[name].update((repr(result)+"\n").encode())
        for j, (kind, row) in enumerate(rows):
            actual = output["serial"][j][1]
            assert actual == output["tbb"][j][1]
            if actual[0]:
                label = "retained" if mode else "split"
                stats["serial"][label if actual[1] else "no_cut"] += 1
            else:
                stats["serial"]["refused"] += 1
            for name in commands:
                if name == "serial":
                    continue
                ref = output[name][j][1]
                match = verdict(ref, actual, name=="smlib" and not mode)
                if match == "ordered_within_tolerance":
                    gaps[name] = max(gaps[name], ordered_gap(ref, actual))
                stats[name][match] += 1
                if name == "tbb":
                    continue
                by_shape.setdefault(name, {}).setdefault(kind, Counter())[match] += 1
                if match not in ("ordered_bits", "no_cut", "both_refused"):
                    key = f"{name}/{kind}/{match}"
                    if key not in examples:
                        examples[key] = dict(index=start+j, input=row, reference=ref, local=actual)
            if all(verdict(output[k][j][1], actual, k=="smlib") == "ordered_bits" for k in commands):
                for name in commands:
                    times[name].append(output[name][j][0])
    return dict(samples=size, counts=stats, by_shape=by_shape, max_ordered_abs_error=gaps,
                digests={k: v.hexdigest() for k,v in digests.items()},
                solidcore_diagnostics=errors, timed_ordered=len(times["serial"]),
                median_ns={k: median(v) for k,v in times.items() if v}, examples=examples)


def main():
    parser = argparse.ArgumentParser()
    for name in ("serial", "tbb", "smlib", "solidcore", "report"):
        parser.add_argument(name, type=Path)
    parser.add_argument("--count", type=int, default=10080)
    args = parser.parse_args()
    report = {}
    if args.count < 1:
        parser.error("--count must be positive")
    for mode in ("", "trim", "mutual"):
        data = run(args, mode, args.count)
        report[mode or "split"] = data
        print(mode or "split", data["counts"], data["median_ns"], flush=True)
    args.report.write_text(json.dumps(report, indent=2, sort_keys=True)+"\n")
    for mode, data in report.items():
        for name in ("smlib", "solidcore", "tbb"):
            counts = data["counts"][name]
            if counts["different"] or counts["loop_start_or_order"]:
                raise SystemExit(f"{mode} and {name} disagree, see {args.report}")


if __name__ == "__main__":
    main()
