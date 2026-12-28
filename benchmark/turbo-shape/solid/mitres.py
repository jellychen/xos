"""Compare orthogonal two-radius mitres directly against the pinned SMLib executive."""

import argparse
from array import array
import ctypes
from itertools import chain, islice
import sys
from bisect import bisect_right
from collections import Counter
from concurrent.futures import ThreadPoolExecutor
from hashlib import sha256
import json
import math
from pathlib import Path
import struct

import blends
import operations
import radii


RESULTS = Path(__file__).parent / "results" / "release"
TOLERANCE = 1.e-9


def digest(lines):
    return sha256("".join(line+"\n" for line in lines).encode()).hexdigest()


def identical(a, b):
    """Include the sign of zero when reporting raw binary64 equality."""
    return len(a) == len(b) and struct.pack(f">{len(a)}d", *a) == struct.pack(f">{len(b)}d", *b)


def decode(line, local):
    """Check both directed uses, continuity, native knots and homogeneous controls."""
    fields = line.split()
    if len(fields) < 126 or fields[1:4] != ["12", "18", "8"]:
        raise ValueError(("unexpected result", line[:120]))
    if not all(map(math.isfinite, map(float, fields))):
        raise ValueError(("nonfinite", fields[0]))
    mass = list(map(float, fields[4:9]))
    if min(mass[:2]) <= 0 or (local and fields[9] != "1"):
        raise ValueError(("invalid body", fields[0]))
    it = iter(fields[9+int(local):])
    points = [tuple(float(next(it)) for _ in range(3)) for _ in range(12)]
    edges = [(int(next(it)), int(next(it))) for _ in range(18)]
    if (len({tuple(sorted(pair)) for pair in edges}) != 18 or
            any(i == j or not 0 <= min(i, j) <= max(i, j) < 12 for i, j in edges)):
        raise ValueError(("invalid edge", fields[0]))
    loops, seen = [], Counter()
    for _ in range(8):
        ring = []
        for _ in range(int(next(it))):
            h = int(next(it))
            if not 1 <= abs(h) <= 18:
                raise ValueError(("bad use", h))
            seen[h] += 1
            pair = edges[abs(h)-1]
            ring.append(pair if h > 0 else pair[::-1])
        loop = [pair[0] for pair in ring]
        if (len(set(loop)) != len(loop) or len(loop) < 3 or
                [pair[1] for pair in ring] != loop[1:]+loop[:1]):
            raise ValueError(("broken face", fields[0], ring))
        loops.append(loop)
    if seen != Counter(i for i in range(-18, 19) if i):
        raise ValueError(("missing twin", fields[0]))
    n = int(next(it))
    knots = [float(next(it)) for _ in range(n+4)]
    poles = [tuple(float(next(it)) for _ in range(4)) for _ in range(n)]
    if (next(it, None) is not None or n < 4 or n % 3 != 1 or
            knots != sorted(knots) or knots[0] != 0 or knots[-1] <= 0 or
            any(k != (4 if t in (0., knots[-1]) else 3) for t, k in Counter(knots).items()) or
            any(w != 1. for x, y, z, w in poles)):
        raise ValueError(("unexpected cubic", fields[0]))
    ends = [min(range(12), key=lambda i: math.dist(points[i], p[:3])) for p in (poles[0], poles[-1])]
    if (any(math.dist(points[i], p[:3]) > TOLERANCE for i, p in zip(ends, (poles[0], poles[-1])))
            or tuple(ends) not in edges and tuple(ends[::-1]) not in edges):
        raise ValueError(("unbound cubic", fields[0]))
    return points, loops, mass, knots, poles, ends


def cycles(loops, labels):
    """Ignore only loop origin and face ordering. Preserve every directed edge."""
    result = []
    for loop in loops:
        row = [labels[i] for i in loop]
        i = row.index(min(row))
        result.append(tuple(row[i:]+row[:i]))
    return sorted(result)


def curve(knots, poles, t):
    """Evaluate a piecewise cubic without invoking either kernel's own evaluator."""
    u = t*knots[-1]
    i = min(len(poles)-1, bisect_right(knots, u)-1)
    s = (u-knots[i])/(knots[i+1]-knots[i])
    w = ((1.-s)**3, 3.*s*(1.-s)**2, 3.*s*s*(1.-s), s**3)
    return tuple(sum(w[j]*poles[i-3+j][k] for j in range(4)) for k in range(3))


def chord_samples(poles, direction):
    """Compare positions in the same transverse planes, independently of knot spacing."""
    origin = poles[0]
    projection = [sum((p[j]-origin[j])*direction[j] for j in range(3)) for p in poles]
    if any(b < a for a, b in zip(projection, projection[1:])) or projection[-1] <= 0.:
        raise ValueError("reversing mitre")
    samples = [origin[:3]]
    i = 0
    for j in range(1, 64):
        target = projection[-1]*j/64.
        while projection[i+3] < target:
            i += 3
        a, b, c, d = projection[i:i+4]
        lo, hi = 0., 1.
        for _ in range(44):
            t = (lo+hi)*.5
            u = 1.-t
            if u*u*(a*u+3.*b*t) + t*t*(3.*c*u+d*t) < target:
                lo = t
            else:
                hi = t
        samples.append(tuple(u*u*(poles[i][k]*u+3.*poles[i+1][k]*t) +
                             t*t*(3.*poles[i+2][k]*u+poles[i+3][k]*t) for k in range(3)))
    return samples+[poles[-1][:3]]


def sample_errors(knots, poles, nodes, controls):
    """Keep this independent evaluator available even when a compiled sampler is installed."""
    a = (curve(knots, poles, j/64.) for j in range(65))
    b = (curve(nodes, controls, j/64.) for j in range(65))
    parametric = max(map(math.dist, a, b))
    if identical(knots, nodes) and poles == controls:
        return parametric, 0.
    direction = tuple(b-a for a, b in zip(poles[0][:3], poles[-1][:3]))
    a = chord_samples(poles, direction)
    b = chord_samples(controls, direction)
    return parametric, max(map(math.dist, a, b))


class Sampler:
    """Optional independent binary64 evaluator. The kernel and its spline code stay unlinked."""

    def __init__(self, path):
        self.run = ctypes.CDLL(str(path.resolve())).MitreSamples
        self.run.argtypes = (ctypes.c_size_t, ctypes.c_void_p, ctypes.c_void_p,
                             ctypes.c_int, ctypes.c_void_p)
        self.run.restype = ctypes.c_int

    def samples(self, knots, poles, direction):
        """Evaluate all 65 or 130 points in one call. Reject incomplete buffers before crossing the ABI."""
        n = len(poles)
        if len(knots) != n + 4 or any(len(p) != 4 for p in poles):
            raise ValueError("wrong cubic dimensions")
        data = array("d", knots)
        data.extend(chain.from_iterable(poles))
        output = array("d", [0.]) * (195 if direction is None else 390)
        chord = None if direction is None else struct.pack("=3d", *direction)
        if not self.run(n, data.buffer_info()[0], chord, sys.version_info >= (3, 12),
                        output.buffer_info()[0]) or not all(map(math.isfinite, output)):
            raise ValueError("invalid cubic samples")
        return output

    def __call__(self, knots, poles, nodes, controls):
        """Compare with math.dist exactly as in the Python implementation."""
        direction = None
        if not identical(knots, nodes) or poles != controls:
            direction = tuple(b-a for a, b in zip(poles[0][:3], poles[-1][:3]))
        x = self.samples(knots, poles, direction)
        y = self.samples(nodes, controls, direction)
        distances = map(math.dist, struct.iter_unpack("=3d", x), struct.iter_unpack("=3d", y))
        return max(islice(distances, 65)), max(distances, default=0.)


def compare(rows, native, local, differences=None, samples=sample_errors):
    """Compare each retained edit and optionally collect its reproducible failure input."""
    groups, worst, maxima = Counter(), {}, {}
    exceptions, mass_failures = [], []
    first_mismatch = Counter()
    for (_, source, _), ref, candidate in zip(rows, native, local, strict=True):
        key = int(source.split()[0])
        p, rings, mass, knots, poles, ends = decode(ref, False)
        q, faces, props, nodes, controls, tips = decode(candidate, True)
        labels = [min(range(12), key=lambda j: math.dist(v, p[j])) for v in q]
        if (sorted(labels) != list(range(12)) or cycles(rings, range(12)) != cycles(faces, labels)
                or [labels[i] for i in tips] != ends):
            raise ValueError(("directed boundary mismatch", source))
        groups["directed_graph"] += 1
        distances = [math.dist(v, p[j]) for v, j in zip(q, labels)]
        if max(distances) > TOLERANCE:
            raise ValueError(("vertex mismatch", source, distances))
        groups["vertices_exact" if all(identical(v, p[j]) for v, j in zip(q, labels))
               else "vertices_close"] += 1
        delta = radii.compare(props, mass)
        prop = ("mass_exact" if identical(props, mass) else
                "mass_close" if max(delta.values()) <= TOLERANCE else "mass_different")
        groups[prop] += 1
        if prop == "mass_different":
            mass_failures.append(key)
        delta["vertex"] = max(distances)
        delta["curve_sample"], delta["chord_sample"] = samples(knots, poles, nodes, controls)
        if len(poles) != len(controls):
            status = "pole_count_different"
        else:
            delta["knot_same_count"] = max(abs(a-b) for a, b in zip(knots, nodes))
            delta["pole_same_count"] = max(math.dist(a, b) for a, b in zip(poles, controls))
            if identical(knots, nodes) and all(identical(a, b) for a, b in zip(poles, controls)):
                status = "curve_exact"
            elif max(delta["knot_same_count"], delta["pole_same_count"]) <= TOLERANCE:
                status = "curve_close"
            else:
                status = "curve_different"
        groups[status] += 1
        if status in ("curve_exact", "curve_close") and prop != "mass_different":
            groups["all_measured_within_tolerance"] += 1
        elif differences is not None:
            differences.append(dict(case_id=key, curve=status, mass=prop,
                                    reference_poles=len(poles), local_poles=len(controls),
                                    input=source, **delta))
        if status not in ("curve_exact", "curve_close"):
            exceptions.append(key)
            # A threefold interior knot separates consecutive cubic spans.
            old, new = knots[3::3], nodes[3::3]
            split = next((i for i, (a, b) in enumerate(zip(old, new))
                          if abs(a-b) > TOLERANCE), min(len(old), len(new)))
            first_mismatch[f"{len(old)-split}/{len(new)-split}"] += 1
        for name, value in delta.items():
            if value > maxima.get(name, -1.):
                maxima[name] = value
                worst[name] = dict(input=source, smlib=ref, local=candidate)
    return dict(groups=groups, maxima=maxima, worst=worst, different_curve_ids=exceptions,
                different_mass_ids=mass_failures, knot_tail_lengths=first_mismatch)


def replay_batches(pool, commands, rows, jobs, timeout=300):
    """Run contiguous input slices concurrently and restore their original order."""
    if not rows or jobs < 1:
        raise ValueError("expected a nonempty corpus and at least one worker")
    size = max(128, (len(rows) + jobs - 1) // jobs)
    pending = {name: [] for name in commands}
    for start in range(0, len(rows), size):
        batch = rows[start:start + size]
        for name, command in commands.items():
            pending[name].append(pool.submit(radii.replay, command, batch, timeout))
    for name, tasks in pending.items():
        yield name, [line for task in tasks for line in task.result()]


def regression(rows, binaries, pool, jobs):
    """Replay the same six families and independently check every unchanged line."""
    previous = json.loads((RESULTS/"radii.json").read_bytes())
    if digest(row[1] for row in rows) != previous["hashes"]["inputs"]:
        raise ValueError("changed input corpus")
    results = {}
    for key, output in replay_batches(pool, binaries, rows, jobs):
        results[key] = digest(output)
        if len(set(results.values())) > 1:
            raise ValueError("API or scheduler divergence")
    baseline = []
    counts = Counter()
    for (kind, source, _), line in zip(rows, output, strict=True):
        state, _ = radii.read(line, True)
        if kind == "two_distinct":
            if state != (12, 18, 8):
                raise ValueError(("lost two-radius corner", source, line))
            counts["new"] += 1
            baseline.append(source.partition(" ")[0]+" refused")
        else:
            counts["unchanged"] += 1
            baseline.append(line)
    if digest(baseline) != previous["hashes"]["serial"]:
        raise ValueError("changed cases outside two_distinct")
    return dict(counts=counts, previous_hash=digest(baseline), hashes=results)


def controls(binaries, pool):
    """Check the older mixed and all nonempty box edge subsets byte for byte."""
    previous = json.loads((RESULTS/"operations.json").read_bytes())
    records = {}
    for key, cases in (("mixed", operations.cases(1000)),
                       ("subsets", ((*row, 1) for row in blends.cases(4095, "chamfer")))):
        rows = dict(enumerate(cases, 1))
        inputs = operations.digest({i: [r[1]] for i, r in rows.items()})
        if len(rows) != previous[key]["count"] or inputs != previous[key]["input_sha256"]:
            raise ValueError(("changed control inputs", key))
        runs = [pool.submit(operations.run, binary, rows) for binary in binaries]
        hashes = [operations.digest(run.result()) for run in runs]
        if set(hashes) != {previous[key]["output_sha256"]}:
            raise ValueError(("control mismatch", key, hashes))
        records[key] = dict(count=len(rows), digest=hashes[0])
    return records


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("smlib", "serial", "tbb", "output"):
        parser.add_argument(name, type=Path)
    parser.add_argument("--jobs", type=int, default=3)
    args = parser.parse_args()
    with ThreadPoolExecutor(max_workers=args.jobs) as pool:
        run(args, pool)


def run(args, pool):
    rows = list(radii.cases(12000))
    pairs = [row for row in rows if row[0] == "two_distinct"]
    runs = {"smlib": [args.smlib, "--mitres"]}
    hashes = dict(inputs=digest(row[1] for row in pairs))
    binaries = {}
    for key, path in (("serial", args.serial), ("tbb", args.tbb)):
        for api, mode in (("pairs", "--mitres"), ("arrays", "--mitres-each")):
            name = key+"_"+api
            runs[name] = [path, mode]
            binaries[name] = [path, "--radii"] if api == "pairs" else [path]
    streams = replay_batches(pool, runs, pairs, args.jobs)
    _, raw = next(streams)
    hashes["smlib"] = digest(raw)
    for name, out in streams:
        hashes[name] = digest(out)
        if hashes[name] != hashes["serial_pairs"]:
            raise ValueError(("directed graph or curve changed", name))
    report = compare(pairs, raw, out)
    print(report["groups"], report["maxima"], flush=True)
    report.update(seed=radii.SEED, tolerance=TOLERANCE, samples=len(pairs), hashes=hashes,
                  regression=regression(rows, binaries, pool, args.jobs),
                  controls=controls((args.serial, args.tbb), pool))
    args.output.write_text(json.dumps(report, indent=2, sort_keys=True)+"\n")


if __name__ == "__main__":
    main()
