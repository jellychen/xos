"""Compare native section and path order directly with the uncapped SMLib curve sweep."""

import argparse
from collections import Counter
import hashlib
from itertools import islice
import json
import math
from pathlib import Path
import random
import runpy
from statistics import median
import subprocess


sweep = runpy.run_path(str(Path(__file__).with_name("revolved-sheet.py")))
bits, request, decode, compare = (sweep[k] for k in ("bits", "request", "decode", "compare"))
value = sweep["linear"]["value"]


def fixture(profile, axis, path):
    data = [len(path)]
    for p in path:
        data.extend(map(bits, p))
    return request(profile, axis, 0.).strip() + (" " + " ".join(map(str, data)) + "\n").encode()


def cases(count, follow):
    rng = random.Random(57481 + follow)
    for i in range(count):
        axis = i // 5 % 6
        k = i // 30
        def scalar():
            return rng.uniform(1., 7.) if k % 2 else rng.randint(8, 56)/8.

        x, y, w, h = (scalar() for _ in range(4))
        a, b, c, d = (x, y), (x+w, y), (x+w, y+h), (x, y+h)
        conic = (x+w*.375, y+h, rng.choice((.25, .5, 1.25, 1.5)))
        groups = {
            "line": [[a, b]],
            "corner": [[a, b], [b, c]],
            "closed": [[a, b], [b, c], [c, d], [d, a]],
            "conic": [[a, conic, b]],
            "cubic": [[a, (x+w*.25, y+h), (x+w*.75, y-h), b]],
        }
        family = list(groups)[i % 5]
        profile = groups[family]
        if k // 2 % 2:
            profile = [row[::-1] for row in profile[::-1]]
        path_kind = ("straight", "oblique", "quadratic", "rational", "cubic", "quintic")
        index = k // 4 % (2 if follow else len(path_kind))
        n = (2, 2, 3, 3, 4, 6)[index]
        depth = (k // (8 if follow else 24)) % 2
        height = scalar()
        path = []
        for j in range(n):
            local = [scalar(), scalar(), height] if index else [0., 0., height]
            xyz = [0.]*3
            for offset in range(3):
                xyz[(axis+offset)%3] = local[offset]
            weight = scalar()*.25 if index in (3, 5) and 0 < j < n-1 else 1.
            path.append([*xyz, weight])
            height += 2. + scalar()
        if depth:
            path.reverse()
        yield family+"_"+path_kind[index], fixture(profile, axis, path)


def straight_runs(count, follow):
    """Include long collinear runs before, after and between real corners."""
    rng = random.Random(193482 + follow)
    for i in range(count):
        axis = i % 6
        layers = 1 + i // 6 % 3
        points = [(rng.randint(2, 15)/8., rng.randint(2, 15)/8.)]
        for k in range(layers):
            for _ in range(2 + rng.randrange(6)):
                x, y = points[-1]
                length = rng.randint(4, 50)/8.
                points.append((x, y+length) if k == 1 else (x+length, y))
        if i // 18 % 2:
            points.reverse()
        profile = [[a, b] for a, b in zip(points, points[1:])]
        delta = [0., 0., 0., 1.]
        delta[(axis+2)%3] = (1. if i // 36 % 2 else -1.) * rng.randint(16, 88)/8.
        if i // 72 % 2:
            delta[axis%3] = 1.25
        yield str(layers)+"_runs", fixture(profile, axis, [(0., 0., 0., 1.), delta])


def run(binary, data, follow, pieces=False):
    option = "--follow" if follow else "--path"
    command = [binary, option] + (["--pieces"] if pieces else [])
    out = subprocess.check_output(command, input=data, timeout=180)
    return [line.rsplit(b" ", 1) for line in out.splitlines()]


def exceptions(args):
    """Keep raw native and SMLib outputs even for an empty, invalid or unsupported reference."""
    a, b, c, d = (1., 2.), (4., 2.), (4., 5.), (1., 5.)
    line = [[a, b]]
    z = [(0., 0., 0.), (0., 0., 6.)]
    tests = {
        "crossing": ([[a, c], [c, d], [d, b]], z, False),
        "overlap": ([[a, b], [b, a]], z, False),
        "contact": ([[a, b], [b, (2., 5.)], [(2., 5.), (2., 2.)]], z, False),
        "collapsed": (line, [z[0], (8., 0., 0.)], False),
        "stationary": (line, [z[0], z[0]], False),
        "returning": (line, [z[0], (2., 0., 7.), (0., 2., -1.)], False),
        "smooth_follow": (line, [z[0], (0., 0., 2.), (1., 0., 3.), (3., 1., 4.)], True),
        "collinear": ([[a, b], [b, (6., 2.)]], z, False),
        "mixed": ([[a, b], [b, (3., 4., .75), c]], z, False),
        "mixed_follow": ([[a, b], [b, (3., 4.), (3., 7.), c]], z, True),
        "weighted_follow": (line, [(1., 1., 2., .75), (1., 5., 10., .25)], True),
        "weighted_translate": (line, [(1., 1., 2., .75), (1., 5., 10., .25)], False),
    }
    records = {}
    for name, (rows, route, follow) in tests.items():
        data = fixture(rows, 0, [(*p, 1.)[:4] for p in route])
        record = {"input": data.decode().strip(), "follow": follow}
        for mode in ("serial", "parallel", "smlib"):
            [(line, _)] = run(getattr(args, mode), data, follow)
            decode(line, True)
            record[mode] = line.decode()
        [(wrapped, _)] = run(args.serial, data, follow, True)
        if wrapped.decode() != record["serial"] or record.pop("parallel") != record["serial"]:
            raise ValueError(f"native discrepancy on {name}")
        records[name] = record
    return records


def check(args, follow):
    stream = (straight_runs if args.runs else cases)(args.count, follow)
    hashes = {k: hashlib.sha256() for k in ("input", "serial", "parallel", "smlib", "pieces")}
    timings = {k: [] for k in ("serial", "parallel", "smlib")}
    modes = list(timings)
    groups, examples = {}, {}
    peaks = dict(poles=0., vertices=0., knots=0.)
    total = 0
    while batch := list(islice(stream, 512)):
        raw = b"".join(r for _, r in batch)
        hashes["input"].update(raw)
        rows = {}
        for mode in modes:
            rows[mode] = run(getattr(args, mode), raw, follow)
            hashes[mode].update(b"".join(r+b"\n" for r, _ in rows[mode]))
        wrapped = run(args.parallel if total // 512 % 2 else args.serial, raw, follow, True)
        if [line for line, _ in wrapped] != [line for line, _ in rows["serial"]]:
            raise ValueError(f"point-piece discrepancy at {total}")
        hashes["pieces"].update(b"".join(line+b"\n" for line, _ in wrapped))
        modes = modes[1:] + modes[:1]
        for n, ((kind, source), (x, t), (p, s), (y, v)) in enumerate(zip(
                batch, rows["serial"], rows["parallel"], rows["smlib"], strict=True)):
            if x != p:
                raise ValueError(f"build discrepancy at {total+n}")
            group = groups.setdefault(kind, Counter())
            group["rows"] += 1
            a, b = decode(x, True), decode(y, True)
            if any(not math.isfinite(value(q)) for r in (a,b) for arr in r[1:] for q in arr):
                raise ValueError("nonfinite coordinates")
            if not a[0][0] or not b[0][0]:
                status = "both_rejected" if a[0] == b[0] else ("reference_rejected" if a[0][0] else "native_rejected")
            elif a[0] != b[0]:
                status = "topology"
            else:
                poles, vertices = compare(a[1], b[1]), compare(a[2], b[2])
                knots = compare(a[3], b[3])
                peaks["knots"] = max(peaks["knots"], knots)
                group["exact_knots"] += int(a[3] == b[3])
                peaks["poles"] = max(peaks["poles"], poles)
                peaks["vertices"] = max(peaks["vertices"], vertices)
                group["faces"] += a[0][2]
                group["exact_poles"] += int(a[1] == b[1])
                group["exact_vertices"] += int(a[2] == b[2])
                status = "exact" if x == y else ("within" if max(poles, vertices, knots) <= 1.e-12 else "different")
                if status == "within" and max(poles, vertices, knots) == 0.:
                    group["signed_zero_only"] += 1
                if status == "exact":
                    for mode, duration in zip(timings, (t, s, v)):
                        timings[mode].append(int(duration))
            group[status] += 1
            if status != "exact":
                examples.setdefault(kind+"_"+status, dict(
                    index=total+n, input=source.decode().strip(), serial=x.decode(), smlib=y.decode()))
        total += len(batch)
    if total != args.count:
        raise ValueError("incomplete input")
    totals = sum(groups.values(), Counter())
    print("follow" if follow else "translate", totals, peaks, flush=True)
    evidence = dict(groups=groups, totals=totals, peaks=peaks, examples=examples,
                    sha256={k: h.hexdigest() for k, h in hashes.items()})
    times = {k: dict(exact=len(ns), median_ns=median(ns) if ns else None) for k, ns in timings.items()}
    return evidence, times


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("serial", "parallel", "smlib", "output"):
        parser.add_argument(key, type=Path)
    parser.add_argument("--count", type=int, default=50400)
    parser.add_argument("--timing", type=Path)
    parser.add_argument("--runs", action="store_true", help="compare long runs of straight sketch edges")
    args = parser.parse_args()
    if args.count < 1440:
        parser.error("include each path direction and frame")
    report, times = {}, {}
    for key in ("translate", "follow"):
        report[key], times[key] = check(args, key == "follow")
    if not args.runs:
        report["exceptions"] = exceptions(args)
    args.output.write_text(json.dumps(report, indent=2, sort_keys=True)+"\n")
    if args.timing:
        args.timing.write_text(json.dumps(times, indent=2, sort_keys=True)+"\n")
    if any(sum(r["totals"].get(k, 0) for k in ("exact", "within")) != args.count for r in (report['translate'], report['follow'])):
        raise SystemExit("inspect unexpected path sweep differences")
