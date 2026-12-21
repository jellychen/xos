"""Cross-check lofts against native SolidCore and independent sections of known shape."""

import argparse
from collections import Counter
import json
import math
from pathlib import Path
import random
from statistics import median
from time import perf_counter_ns

from extrusions import LIMIT, NODES, discrepancies, run


SEED = 812649
FAMILIES = ("frustum", "bore", "pyramid", "cone", "dome", "ellipsoid", "circle", "tube",
            "hyperboloid", "parabolic", "barrel", "cubic", "linear", "through")


def frame(turn, tilt, sign):
    """Return an orthonormal basis and a location away from the global origin."""
    x, y = math.cos(turn), math.sin(turn)
    c, s = math.cos(tilt), math.sin(tilt)
    return (2*x, 3*y, s), (x*c, y*c, -s), (-sign*y, sign*x, 0.), (sign*x*s, sign*y*s, sign*c)


def outline(n, radius, height, axes, phase=0.):
    """Regular polygons and exact circles on an arbitrarily placed plane."""
    origin, u, v, normal = axes
    center = tuple(x + height*z for x, z in zip(origin, normal))

    def at(angle):
        return tuple(math.cos(angle)*x + math.sin(angle)*y for x, y in zip(u, v))

    if not n:
        return [("A", *center, *normal, *at(phase), radius, math.tau)]
    points = [tuple(x+radius*y for x, y in zip(center, at(phase+i*math.tau/n))) for i in range(n)]
    return [("L", *points[i], *points[(i+1) % n]) for i in range(n)]


def record(stations, apex=(0, 0, 0), degree=3, mode=0):
    values = [len(stations), *apex, degree, mode]
    for section in stations:
        values.append(len(section))
        for segment in section:
            values.extend(segment)
    if mode == 2:
        values.extend([0., .5, 1.])
    return " ".join(map(str, values))


def values(n, r, h, ratio, bore, kind, angle, axes):
    """Slice by physical height, without reading any kernel knots, curves or faces."""
    origin, _, _, normal = axes
    area = n*math.sin(math.tau/n)/2 if n else math.pi
    polar = area*(2+math.cos(math.tau/n))/6 if n else area/2
    perimeter = 2*n*math.sin(math.pi/n) if n else math.tau
    apothem = math.cos(math.pi/n) if n else 1.
    dome = kind in ("dome", "ellipsoid")
    delta = ratio-1

    def sample(t):
        if dome:
            phi = t*math.pi/2
            return math.sin(phi), math.pi/2*math.cos(phi), math.cos(phi), -math.pi/2*math.sin(phi)
        if kind == "hyperboloid":
            x, y = ratio*math.cos(angle)-1, ratio*math.sin(angle)
            radius = math.hypot(1+x*t, y*t)
            return t, 1., radius, (x+t*(x*x+y*y))/radius
        if kind in ("parabolic", "barrel"):
            return t, 1., 1+4*delta*t*(1-t), 4*delta*(1-2*t)
        if kind == "cubic":
            # Uniform chords through alternating radii 1, ratio, 1, ratio.
            return t, 1., 1+delta*t*(10-27*t+18*t*t), delta*(10-54*t+54*t*t)
        if kind == "through":
            return t, 1., (1-t)*(1+t*(4*ratio-2)), (4*ratio-3) - 2*t*(4*ratio-2)
        if kind == "linear":
            return t, 1., 1+delta*(1-abs(2*t-1)), (2 if t < .5 else -2)*delta
        return t, 1., 1+delta*t, delta

    scale = area*(1-bore*bore)
    surface = scale*r*r*(1+sample(1.)[2]**2)
    volume = moment = zz = radial = 0.
    panels = 16 if dome or kind in ("parabolic", "barrel", "hyperboloid", "cubic", "through") else 2
    for j in range(panels):
        for t, w in NODES:
            z, dz, s, ds = sample((j+t)/panels)
            weight = w/panels
            radius = s*r
            mass = weight*h*dz*scale*radius**2
            volume += mass
            moment += mass*z*h
            zz += mass*(z*h)**2
            radial += weight*h*dz*polar*(1-bore**4)*radius**4/2
            surface += weight*perimeter*radius*math.hypot(h*dz, apothem*r*ds)
            if bore:
                surface += weight*perimeter*radius*bore*math.hypot(h*dz, apothem*bore*r*ds)
    z = moment/volume
    zz -= moment*z
    center = [x+z*a for x, a in zip(origin, normal)]
    tensor = [(radial+zz if i == j else 0.) + (radial-zz)*normal[i]*normal[j]
              for i in range(3) for j in range(3)]
    return [surface, volume, *center, *tensor]


def cases(count):
    rng = random.Random(SEED)
    pole_rng = random.Random(SEED+2)
    for index in range(count):
        axes = frame(rng.uniform(-3., 3.), rng.uniform(-1.45, 1.45), 1 if index%2 else -1)
        r = rng.uniform(.8, 5.)
        h = r*rng.uniform(1.2, 3.)
        for kind in FAMILIES:
            n = 0 if kind in ("circle", "tube", "barrel", "cone", "ellipsoid", "hyperboloid") else 3+index%6
            bore = rng.uniform(.22, .48) if kind in ("bore", "tube") else 0.
            source = pole_rng if kind == "through" else rng
            ratio = source.uniform(.68, 1.32)
            angle = rng.uniform(-.65, .65) if kind == "hyperboloid" else source.uniform(-3., 3.)
            degree = 1+index%3
            mode = 0
            apex = (0, 0, 0)
            levels = [(0., 1.), (1., ratio)]
            if kind in ("cone", "pyramid", "dome", "ellipsoid"):
                mode = int(kind in ("dome", "ellipsoid"))
                apex = tuple(x+h*z for x, z in zip(axes[0], axes[-1]))
                ratio = 0.
                levels = levels[:1]
            if kind == "hyperboloid":
                mode = 1
            if kind in ("parabolic", "barrel", "linear"):
                degree = 1 if kind == "linear" else 2
                ratio = rng.uniform(.84, 1.16)
                levels = [(0., 1.), (.5, ratio), (1., 1.)]
            if kind == "cubic":
                degree = 3
                ratio = rng.uniform(.95, 1.05)
                levels = [(0., 1.), (1/3, ratio), (2/3, 1.), (1., ratio)]
            if kind == "through":
                mode, degree = 2, 2
                apex = tuple(x+h*z for x, z in zip(axes[0], axes[-1]))
                ratio = pole_rng.uniform(.54, 1.)
                levels = [(0., 1.), (.5, ratio)]
            stations = []
            for z, s in levels:
                phase = z*angle if not n else 0.
                edges = outline(n, s*r, z*h, axes, phase)
                if bore:
                    edges += outline(n, bore*s*r, z*h, axes, phase)
                stations.append(edges)
            yield kind, record(stations, apex, degree, mode), values(n, r, h, ratio, bore, kind, angle, axes)


def invalid(count):
    rng = random.Random(SEED+1)
    for i in range(count):
        axes = frame(0., 0., 1.)
        r, h = rng.uniform(.5, 10.), rng.uniform(.5, 10.)
        a, b = (outline(4, r, z, axes) for z in (0., h))
        ring = outline(0, r, 0., axes)
        yield "coplanar", record([a, outline(4, 2*r, 0., axes)]), None
        yield "zero_height", record([a, a]), None
        yield "open", record([a[:-1], b]), None
        yield "repeated", record([a, a, b]), None
        yield "pierced", record([a + ring, b]), None
        yield "pinch", record([a, b[2:]+b[:2]]), None
        yield "apex_in_plane", record([a], axes[0], mode=i%2), None
        yield "hole_to_pole", record([a+outline(0, .2*r, 0., axes)], (2., 0., h)), None
        yield "degree", record([a, b], degree=0 if i%2 else 4), None
        yield "backtrack", record([a, outline(4, r, -h, axes), b]), None


def check(args, operation='loft', samples=cases):
    cpp_only = args.invalid or args.stress
    report = dict(seed=SEED+int(args.invalid), limit=LIMIT, cases=0, passed=0,
                  stats={}, failures=[], worst={}, different_counts=0)
    good, initial = [], {}
    batch = []

    def verify():
        cpp = run(args.cpp, batch, operation)[0]
        rust = [None]*len(batch) if cpp_only else run(args.rust, batch, operation)[0]
        for case, a, b in zip(batch, cpp, rust, strict=True):
            name, _, target = case
            reasons = []
            if args.invalid:
                if a != "failed":
                    reasons.append("cpp_accepted")
            else:
                for label, row in (("cpp", a), ("rust", b)):
                    if row is None:
                        continue
                    if isinstance(row, str):
                        reasons.append(label+"_"+row)
                        continue
                    if not all(math.isfinite(value) for value in row):
                        raise ValueError((label, row))
                    for key, err in discrepancies(row[3:], target).items():
                        field = label+"_"+key
                        report["worst"][field] = max(report["worst"].get(field, 0.), err)
                        if err > LIMIT:
                            reasons.append(field)
                if not reasons and b is not None:
                    for key, err in discrepancies(a[3:], b[3:]).items():
                        if err > LIMIT:
                            reasons.append("pair_"+key)
                    if not reasons:
                        report["different_counts"] += a[:3] != b[:3]
                        if args.runs:
                            initial[len(good)] = {"cpp": a, "rust": b}
                            good.append(case)
            if reasons:
                report["failures"].append([report["cases"], name, *reasons])
            else:
                report["passed"] += 1
            report["stats"].setdefault(name, Counter())[",".join(reasons) or "pass"] += 1
            report["cases"] += 1
        batch.clear()

    for case in (invalid if args.invalid else samples)(args.count):
        batch.append(case)
        if len(batch) >= 128:
            verify()
    if batch:
        verify()
    if args.runs:
        if not good:
            raise ValueError("no comparable samples")
        for field in ("construct", "measured", "wall"):
            report[field] = {"cpp": [], "rust": []}
        for rep in range(args.runs):
            for label in (("cpp", "rust") if rep%2 else ("rust", "cpp")):
                start = perf_counter_ns()
                rows, elapsed, built = run(getattr(args, label), good, operation)
                report["wall"][label].append(perf_counter_ns()-start)
                if not 0 < built <= elapsed or any(row != initial[i][label] for i, row in enumerate(rows)):
                    raise ValueError(("unstable", label))
                report["measured"][label].append(elapsed)
                report["construct"][label].append(built)
        for field in ("construct", "measured", "wall"):
            entry = report[field]
            entry["rust_over_cpp"] = median(entry["rust"])/median(entry["cpp"])
    return report


def main(operation="loft", samples=cases):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("rust")
    parser.add_argument("cpp")
    parser.add_argument("output", type=Path)
    parser.add_argument("--count", type=int, default=16)
    parser.add_argument("--runs", type=int, default=0)
    mode = parser.add_mutually_exclusive_group()
    if operation == "loft":
        mode.add_argument("--invalid", action="store_true")
    else:
        parser.set_defaults(invalid=False)
    mode.add_argument("--stress", action="store_true")
    args = parser.parse_args()
    if args.count < 1 or args.runs < 0 or args.runs and (args.invalid or args.stress):
        parser.error("timing requires both kernels and positive sample counts")
    report = check(args, operation, samples)
    args.output.write_text(json.dumps(report, indent=2, allow_nan=False)+"\n")
    print(report["cases"], report["passed"], report["worst"])
    print({key: dict(value) for key, value in report["stats"].items() if set(value) != {"pass"}})
    if not report["passed"] or any(reason.startswith(("cpp_", "pair_"))
                                   for failure in report["failures"] for reason in failure[2:]):
        raise SystemExit(operation+" regression")


if __name__ == "__main__":
    main()
