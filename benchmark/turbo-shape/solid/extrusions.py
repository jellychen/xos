"""Compare capped spatial profiles against SolidCore and independent section integrals."""

import argparse
from collections import Counter
import json
import math
import os
from pathlib import Path
import random
from statistics import median
import subprocess
from time import perf_counter_ns


SEED = 671023
LIMIT = 1.e-8
SHAPES = ("rectangle", "notch", "disc", "half", "slot", "round", "tube", "plate", "arch",
          "ellipse", "draft_box", "draft_disc", "draft_round")


# Four-point Gauss integration is exact through degree seven, including the
# quadratic arch's second moments and all powers of the draft height.
NODES = ((.06943184420297371, .17392742256872693), (.33000947820757187, .32607257743127307),
         (.6699905217924281, .32607257743127307), (.9305681557970262, .17392742256872693))


def moments(shape, a, b, r):
    """Area and integrals of x, y, x², y², xy in one local section."""
    pi = math.pi
    rect = 4. * a * b
    if shape in ("box", "rectangle", "plate"):
        hole = r if shape == "plate" else 0.
        return (rect - pi * hole**2, 0., 0., rect * a*a/3 - pi * hole**4/4,
                rect * b*b/3 - pi * hole**4/4, 0.)
    if shape in ("disc", "tube"):
        inner = b - .25 * r if shape == "tube" else 0.
        m = pi * (b**4 - inner**4) / 4
        return pi * (b*b - inner**2), 0., 0., m, m, 0.
    if shape == "half":
        return pi*b*b/2, 0., 2*b**3/3, pi*b**4/8, pi*b**4/8, 0.
    if shape == "ellipse":
        return pi*a*b, 0., 0., pi*a**3*b/4, pi*a*b**3/4, 0.
    if shape == "notch":
        return 3*a*b, -a*a*b/2, -a*b*b/2, a**3*b, b**3*a, -a*a*b*b/4
    if shape == "slot":
        return (4*a*r + pi*r*r, 0., 0., 4*a**3*r/3 + pi*r**4/4 + 8*a*r**3/3 + pi*a*a*r*r,
                4*a*r**3/3 + pi*r**4/4, 0.)
    if shape == "arch":
        def integrate(i, j):
            return sum(w * (a * (1-t*t))**(i+1) * (b*t*(2-t))**j * 2*b*(1-t) / (i+1)
                       for t, w in NODES)
        return tuple(integrate(i, j) for i, j in ((0, 0), (1, 0), (0, 1), (2, 0), (0, 2), (1, 1)))
    if shape == "round":
        def corner(x):
            return ((1-pi/4) * x*x*r*r + x*r**3/3 + (1/3 - pi/16) * r**4)
        return (rect - (4-pi)*r*r, 0., 0., rect*a*a/3 - 4*corner(a-r),
                rect*b*b/3 - 4*corner(b-r), 0.)
    raise ValueError(shape)


def reference(shape, a, b, r, h, draft, lean, sign, origin, u, v, normal, segments):
    """Integrate slices in local coordinates and transform the central tensor independently."""
    inset = h * math.tan(draft)
    travel = [h * (lean * (x + .5*y) + sign*z) for x, y, z in zip(u, v, normal)]

    def section(t):
        d = t * inset
        return moments(shape, a-d, b-d, r-d)

    def length(dx, dy, dz):
        x, y, z = travel
        return math.hypot(dy*z-dz*y, dz*x-dx*z, dx*y-dy*x)

    def integrate(speed):
        return sum(w*speed((j+t)/64) for j in range(64) for t, w in NODES) / 64

    def side(edge):
        if edge[0] == "L":
            return length(*(edge[4+i]-edge[1+i] for i in range(3)))
        if edge[0] == "A":
            x, y, z = edge[7:10]
            p, q, k = normal
            tangent = (q*z-k*y, k*x-p*z, p*y-q*x)
            angle = edge[-1]
            return edge[-2]*angle*integrate(lambda t: length(*(
                dy*math.cos(t*angle) - dx*math.sin(t*angle)
                for dx, dy in zip((x, y, z), tangent))))
        if shape == "ellipse":
            return math.tau * integrate(lambda t: length(*(
                -a*x*math.sin(t*math.tau) + b*y*math.cos(t*math.tau) for x, y in zip(u, v))))
        return integrate(lambda t: length(*(-2*a*x*t + 2*b*y*(1-t) for x, y in zip(u, v))))

    area = section(0.)[0] + section(1.)[0]
    if draft:
        perimeter = {"box": 4*(a+b-inset), "disc": math.tau*(b-inset/2),
                     "round": 4*(a+b-2*r) + math.tau*(r-inset/2)}
        area += h * perimeter[shape] / math.cos(draft)
    else:
        area += sum(side(s) for s in segments)

    samples = [(t, w*h, section(t)) for t, w in NODES]
    volume, mx, my, xx, yy, xy = [sum(w*m[j] for _, w, m in samples) for j in range(6)]
    cx, cy = mx / volume, my / volume
    ct = sum(w*t*m[0] for t, w, m in samples) / volume
    centroid = [p+cx*x+cy*y+ct*d for p, x, y, d in zip(origin, u, v, travel)]
    xx -= mx * cx
    yy -= my * cy
    xy -= mx * cy
    tt = sum(w*(t-ct)**2*m[0] for t, w, m in samples)

    def covariance(i, j):
        return (xx*u[i]*u[j] + yy*v[i]*v[j] + xy*(u[i]*v[j] + v[i]*u[j]) +
                tt*travel[i]*travel[j])

    tensor = [sum(covariance(k, k) for k in range(3) if k != i) if i == j else -covariance(i, j)
              for i in range(3) for j in range(3)]
    return [area, volume, *centroid, *tensor]


def specimen(name, a, b, r, height, slope, turn, tilt, lean, sign):
    """Return native profile records and the volume from the swept area polynomial."""
    co, si = math.cos(turn), math.sin(turn)
    c, s = math.cos(tilt), math.sin(tilt)
    normal = (co * s, si * s, c)
    origin = (3. * si, 4. * co, 2. * s)
    segments = []

    def vector(x, y):
        return (x * co * c - y * si, x * si * c + y * co, -x * s)

    def point(x, y):
        return tuple(u + v for u, v in zip(origin, vector(x, y)))

    def line(p, q):
        segments.append(("L", *point(*p), *point(*q)))

    def polygon(ring):
        for p, q in zip(ring, ring[1:] + ring[:1]):
            line(p, q)

    def arc(center, start, radius, angle):
        segments.append(("A", *point(*center), *normal, *vector(*start), radius, angle))

    def spline(controls, knots):
        data = [k for x, y, w in controls for k in (*point(x, y), w)]
        segments.append(("N", 2, len(controls), *data, *knots))

    draft = slope if name.startswith("draft_") else 0.
    if draft:
        lean = 0.
    shape = name.removeprefix("draft_")
    if shape in ("box", "rectangle", "plate"):
        polygon([(-a, -b), (a, -b), (a, b), (-a, b)])
        if shape == "plate":
            arc((0, 0), (1, 0), r, math.tau)
    elif shape == "notch":
        polygon([(-a, -b), (a, -b), (a, 0), (0, 0), (0, b), (-a, b)])
    elif shape in ("disc", "tube", "half"):
        arc((0, 0), (1, 0), b, math.pi if shape == "half" else math.tau)
        if shape == "tube":
            arc((0, 0), (math.cos(a), math.sin(a)), b - r * .25, math.tau)
        if shape == "half":
            line((-b, 0), (b, 0))
    elif shape == "slot":
        line((-a, -r), (a, -r))
        arc((a, 0), (0, -1), r, math.pi)
        line((a, r), (-a, r))
        arc((-a, 0), (0, 1), r, math.pi)
    elif shape == "round":
        for u, v in ((1, 0), (0, 1), (-1, 0), (0, -1)):
            x, y = (u - v) * (a - r), (u + v) * (b - r)
            arc((x, y), (u, v), r, math.pi / 2)
            p, q = x - r * v, y + r * u
            line((p, q), (p - 2 * u * (a - r), q - 2 * v * (b - r)))
    elif shape == "arch":
        line((0, 0), (a, 0))
        spline([(a, 0, 1), (a, b, 1), (0, b, 1)], [0, 0, 0, 1, 1, 1])
        line((0, b), (0, 0))
    elif shape == "ellipse":
        controls = []
        for x, y in ((1, 0), (0, 1), (-1, 0), (0, -1)):
            controls.extend([(a * x, b * y, 1), (a * (x - y), b * (y + x), math.sqrt(.5))])
        spline(controls + [controls[0]], [0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 4])
    else:
        raise ValueError(shape)

    target = reference(shape, a, b, r, height, draft, lean, sign, origin,
                       vector(1., 0.), vector(0., 1.), normal, segments)
    direction = [3. * (sign * n + lateral) for n, lateral in zip(normal, vector(lean, lean * .5))]
    travel = height * math.sqrt(1. + 1.25 * lean**2)
    params = [len(segments), *direction, travel, draft, *sum(segments, ())]
    return name, " ".join(map(str, params)), target


def cases(count):
    """Include fixed upstream regression dimensions before the seeded profiles."""
    rng = random.Random(SEED)
    for h in (2., 2.01, 2.5):
        yield specimen("draft_round", 111.48254626441849, 41.48254626441848,
                       8.982546264418483, h, math.radians(.5), 0., 0., 0., 1.)
    for i in range(count):
        a, b, h = rng.uniform(3., 8.), rng.uniform(2., 5.), rng.uniform(.75, 6.)
        r = min(a, b) * rng.uniform(.2, .65)
        draft = math.atan(r * rng.uniform(.04, .55) / h) * (-1 if i % 2 else 1)
        turn, tilt = (0., 0.) if i < 2 else (rng.random() * math.tau, rng.uniform(-1.4, 1.4))
        lean = 0. if i % 3 == 0 else rng.uniform(-.85, .85)
        for name in SHAPES:
            yield specimen(name, a, b, r, h, draft, turn, tilt, lean, -1. if i % 4 > 1 else 1.)


def run(binary, records, operation="extrude"):
    """Keep parsing, textual output and the first warmup case out of kernel timing."""
    measurements = []
    elapsed = 0
    construction = 0
    for start in range(0, len(records), 128):
        batch = records[start:start + 128]
        payload = "".join(f"{i} {row}\n" for i, (_, row, _) in enumerate([batch[0], *batch]))
        result = subprocess.run([binary, f"--{operation}-trial"], input=payload, text=True,
                                capture_output=True, timeout=180, check=True,
                                env={**os.environ, "RAYON_NUM_THREADS": "1"})
        lines = result.stdout.splitlines()
        if len(lines) != len(batch) + 1:
            raise ValueError("missing rows")
        for i, line in enumerate(lines):
            parts = line.split()
            if int(parts[0]) != i or len(parts) not in (2, 18):
                raise ValueError(line)
            if i:
                measurements.append(parts[1] if len(parts) == 2 else list(map(float, parts[1:])))
        ns, = [int(line.split()[1]) for line in result.stderr.splitlines()
               if line.startswith(f"{operation}_ns ")]
        built, = [int(line.split()[1]) for line in result.stderr.splitlines()
                  if line.startswith("construct_ns ")]
        construction += built
        elapsed += ns
    return measurements, elapsed, construction


def discrepancies(data, target):
    """Scale products of inertia with the largest component, including for symmetric parts."""
    tensor_scale = max(map(abs, target[5:]))
    delta = [abs(x-y) for x, y in zip(data, target, strict=True)]
    return dict(area=delta[0]/target[0], volume=delta[1]/target[1],
                centroid=max(delta[2:5]), inertia=max(delta[5:])/tensor_scale)


def compare(rows, cpp, rust):
    """Classify deviations against independent values before comparing timings."""
    stats = {key: Counter() for key in SHAPES}
    failures, good = [], []
    worst = {}
    counts = 0
    for i, ((name, _, target), a, b) in enumerate(zip(rows, cpp, rust, strict=True)):
        reason = []
        for key, data in (("cpp", a), ("rust", b)):
            if isinstance(data, str):
                reason.append(f"{key}_{data}")
                continue
            if not all(map(math.isfinite, data)):
                raise ValueError(("nonfinite", i))
            for prop, err in discrepancies(data[3:], target).items():
                field = key + "_" + prop
                worst[field] = max(worst.get(field, 0.), err)
                if err > LIMIT:
                    reason.append(field)
        if not reason:
            for prop, err in discrepancies(a[3:], b[3:]).items():
                field = "pair_" + prop
                worst[field] = max(worst.get(field, 0.), err)
                if err > LIMIT:
                    reason.append(field)
        if reason:
            failures.append([i, name, *reason])
        else:
            counts += a[:3] != b[:3]
            good.append(i)
        stats[name][",".join(reason) if reason else "pass"] += 1
    return dict(seed=SEED, cases=len(rows), limit=LIMIT, stats=stats, different_counts=counts,
                worst=worst, failures=failures, compared=len(good)), good


def refusals(count):
    """Generate analytic counterexamples with valid individual edges but invalid closed sweeps."""
    rng = random.Random(SEED + 1)
    for _ in range(count):
        x, y = rng.uniform(-10., 10.), rng.uniform(-10., 10.)
        radius, height = rng.uniform(2., 20.), rng.uniform(.1, 8.)
        small = radius * .25
        angle = rng.random() * math.tau
        co, si = math.cos(angle), math.sin(angle)

        def ring(shift, r, z=0., sweep=math.tau):
            return ("A", x+shift*co, y+shift*si, z, 0, 0, 1, 1, 0, 0, r, sweep)

        def row(name, segments, direction=(0, 0, 1), draft=0.):
            values = [len(segments), *direction, height, draft, *sum(segments, ())]
            return name, " ".join(map(str, values)), None

        outer = ring(0., radius)
        yield row("crossing", [outer, ring(radius, small)])
        yield row("pinch", [outer, ring(radius-small, small)])
        yield row("duplicate", [outer, outer])
        yield row("overlapping_holes", [outer, ring(0., small), ring(small, small)])
        yield row("outside_hole", [outer, ring(2*radius, small)])
        yield row("nonplanar", [outer, ring(0., small, height*.05)])
        yield row("open_arc", [ring(0., radius, sweep=1.7*math.pi)])
        yield row("in_plane", [outer], (co, si, 0))
        yield row("collapse", [outer], draft=math.atan(1.1*radius/height))
        p = [(x-radius, y-radius, 0), (x+radius, y+radius, 0),
             (x+radius, y-radius, 0), (x-radius, y+radius, 0)]
        yield row("bow_tie", [("L", *p[i-1], *p[i]) for i in range(4)])


def reject_invalid(binary, count):
    """Require empty results for every illegal case, including singular point contacts."""
    records = list(refusals(count))
    failed = []
    for i, result in enumerate(run(binary, records)[0]):
        if result != "failed":
            failed.append([i, records[i][0]])
    return dict(cases=len(records), seed=SEED+1, stats=Counter(r[0] for r in records),
                failures=failed)


def stress(binary, count):
    """Check independent integrals in bounded batches without loading the reference library."""
    stats = Counter()
    failures = []
    worst = {}
    pending = []
    total = 0

    def verify():
        nonlocal total
        for (name, _, target), row in zip(pending, run(binary, pending)[0], strict=True):
            if isinstance(row, str):
                failures.append([total, name, row])
            else:
                for prop, err in discrepancies(row[3:], target).items():
                    worst[prop] = max(worst.get(prop, 0.), err)
                    if not math.isfinite(err) or err > LIMIT:
                        failures.append([total, name, prop, err])
            stats[name] += 1
            total += 1
        pending.clear()

    for sample in cases(count):
        pending.append(sample)
        if len(pending) == 128:
            verify()
    if pending:
        verify()
    return dict(cases=total, seed=SEED, limit=LIMIT, stats=stats, failures=failures, worst=worst)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("rust")
    parser.add_argument("cpp")
    parser.add_argument("output", type=Path)
    parser.add_argument("--count", type=int, default=80)
    parser.add_argument("--runs", type=int, default=0)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--stress", action="store_true", help="use only independent integrals")
    mode.add_argument("--invalid", action="store_true", help="check refused geometry only")
    args = parser.parse_args()
    if args.count <= 0 or args.runs < 0:
        parser.error("count must be positive and runs nonnegative")
    if args.invalid or args.stress:
        report = reject_invalid(args.cpp, args.count) if args.invalid else stress(args.cpp, args.count)
        args.output.write_text(json.dumps(report, indent=2, allow_nan=False) + "\n")
        print(report["cases"], len(report["failures"]), report.get("worst"))
        if report["failures"]:
            raise SystemExit("independent extrusion regression")
        return
    rows = list(cases(args.count))
    cpp, _, _ = run(args.cpp, rows)
    rust, _, _ = run(args.rust, rows)
    report, good = compare(rows, cpp, rust)
    if args.runs and good:
        samples = [rows[i] for i in good]
        timing = {"cpp": [], "rust": []}
        construction = {"cpp": [], "rust": []}
        wall = {"cpp": [], "rust": []}
        for rep in range(args.runs):
            for key in (("cpp", "rust") if rep % 2 else ("rust", "cpp")):
                begin = perf_counter_ns()
                result, elapsed, built = run(getattr(args, key), samples)
                wall[key].append(perf_counter_ns() - begin)
                if not 0 < built <= elapsed:
                    raise ValueError("invalid construction time")
                target = cpp if key == "cpp" else rust
                if any(data != target[i] for i, data in zip(good, result, strict=True)):
                    raise ValueError(("unstable", key))
                timing[key].append(elapsed)
                construction[key].append(built)
        report["construct_ns"] = construction
        report["construct_rust_over_cpp"] = median(construction["rust"]) / median(construction["cpp"])
        report["wall_ns"] = wall
        report["wall_rust_over_cpp"] = median(wall["rust"]) / median(wall["cpp"])
        report["ns"] = timing
        report["rust_over_cpp"] = median(timing["rust"]) / median(timing["cpp"])
    args.output.write_text(json.dumps(report, indent=2, allow_nan=False) + "\n")
    print(len(rows), len(good), report["worst"], report.get("rust_over_cpp"))
    if not good or any(any(x.startswith(("cpp_", "pair_")) for x in fail[2:])
                       for fail in report["failures"]):
        raise SystemExit("extrusion regression")


if __name__ == "__main__":
    main()
