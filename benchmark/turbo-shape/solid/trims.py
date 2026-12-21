"""Compare native pcurves, fillet edge fits and analytic inverse maps against SolidCore."""

import argparse
from itertools import chain
import json
import math
from pathlib import Path
import random
import statistics
import subprocess
import tempfile

from patches import check, rotations, run
from tapers import rotated
from walls import sample


def batch(program, option, data):
    """Use a prepared input stream and keep parsing outside the timed section."""
    return subprocess.check_output([program, option], input=data, text=True).splitlines()


def lift(surface, u, v):
    """Independently turn the meridian using the rational quadratic quarter parameter."""
    sector = math.floor(u)
    t = u-sector
    theta = sector*math.pi/2+2*math.atan2(t, math.sqrt(2)*(1-t)+t)
    c, s = math.cos(theta), math.sin(theta)
    if surface["kind"] == "cylinder":
        frame = surface["frame"]
        x, y = frame["x_axis"], frame["y_axis"]
        z = [x[i-2]*y[i-1]-x[i-1]*y[i-2] for i in range(3)]
        return [o+surface["radius"]*(c*a+s*b)+v*h
                for o, a, b, h in zip(frame["origin"], x, y, z)]
    profile = surface["profile"]["homogeneous"]
    a, b, d = profile
    h = [(1-v)**2*x+2*(1-v)*v*y+v*v*z for x, y, z in zip(a, b, d)]
    delta = [q/h[3]-o for q, o in zip(h, surface["origin"])]
    axis = surface["axis"]
    cross = [axis[i-2]*delta[i-1]-axis[i-1]*delta[i-2] for i in range(3)]
    dot = sum(p*q for p, q in zip(axis, delta))
    return [o+c*r+s*q+(1-c)*dot*n for o, r, q, n in zip(surface["origin"], delta, cross, axis)]


def lifted_errors(surface, rail, pc, poles):
    """Check the dense fit and the two endpoints of each interpolation interval."""
    curve = dict(pc, points=list(zip(poles[::2], poles[1::2])))
    residual = agreement = measured = 0.
    for i in range(4097):
        t = rail["knots"][-1]*i/4096
        p = lift(surface, *sample(curve, t))
        gap = math.dist(p, sample(rail, t))
        residual = max(residual, gap)
        if not i % 4:
            measured = max(measured, gap)
        agreement = max(agreement, math.dist(p, lift(surface, *sample(pc, t))))
    return measured, residual, agreement


def rotate_rails(args, path, axes, rows):
    """Rotate the STEP splines and analytic frame together before fitting either side."""
    text = path.read_text()
    maximum = 0.
    upper = 0.
    for matrix in list(rotations(args.rotations))[24:]:
        values = [axes[0]]
        for i in (1, 4, 7):
            values.extend(sum(x*y for x, y in zip(row, axes[i:i+3])) for row in matrix)
        path.write_text(rotated(text, matrix))
        other = subprocess.check_output([args.candidate, "--fitted-trims", path],
                                        input=" ".join(map(str, values)), text=True).splitlines()
        for i, (expected, actual) in enumerate(zip(rows, other, strict=True)):
            t, gap, _, bound, *p = map(float, actual.split())
            stop, _, _, _, *q = map(float, expected.split())
            check(t-stop, 1e-15, "rotated spatial domain")
            check(gap, bound, "rotated measured residual")
            check(bound, .0348, "rotated complete bound")
            upper = max(upper, bound)
            if i % 3 == 0:
                # The recovered full turn is rephased to world X after rotation.
                continue
            shift = round((p[0]-q[0])/4)*4 if i % 3 == 1 else 0
            for j, (a, b) in enumerate(zip(p, q, strict=True)):
                error = a-b-(shift if j % 2 == 0 else 0.)
                check(error, 1e-7, "rotated original UV")
                maximum = max(maximum, abs(error))
    return dict(count=args.rotations, coordinate_error=maximum, maximum_bound_mm=upper)


def fitted(args, source, record):
    """Read raw STEP splines separately from the upstream reference pcurves."""
    lines = source.read_text().splitlines()
    selected = ("=CARTESIAN_POINT", "=(BOUNDED_SURFACE", "=B_SPLINE_CURVE_WITH_KNOTS")
    wall, = [f for f in record["faces"] if f["surface"]["kind"] == "cylinder"
             and f["surface"]["radius"] > 300.]
    carrier = wall["surface"]
    frame = carrier["frame"]
    x, y = frame["x_axis"], frame["y_axis"]
    z = [x[i-2]*y[i-1]-x[i-1]*y[i-2] for i in range(3)]
    values = [carrier["radius"], *frame["origin"], *z, *x]
    with tempfile.TemporaryDirectory() as temp:
        path = Path(temp)/"fillet-rails.step"
        path.write_text("\n".join([*lines[:lines.index("DATA;")+1],
                                  *(s for s in lines if any(t in s for t in selected)),
                                  "ENDSEC;", "END-ISO-10303-21;", ""]))
        rows = subprocess.check_output(
            [args.candidate, "--fitted-trims", path], input=" ".join(map(str, values)),
            text=True).splitlines()
        rotated_stats = rotate_rails(args, path, values, rows)
    if len(rows) != 24:
        raise ValueError("missing fillet trims")
    turns = [f for f in record["faces"] if f["surface"]["kind"] == "placed_revolution"]
    if len(turns) != 4:
        raise ValueError("missing reference fillets")
    result = {}
    for i in range(0, len(rows), 3):
        turn = turns[i//6]
        end = float(rows[i].split()[0])
        edge, = [e["edge"] for e in turn["loops"][0]["edges"]
                 if record["edges"][e["edge"]]["interval"][1] == end]
        if edge in result:
            raise ValueError(edge)
        errors, gaps, shifts, tolerances = [], [], [], []
        dense, lifted, bounds = [], [], []
        for j, face in enumerate((turn, wall, None)):
            stop, gap, tolerance, bound, *uv = map(float, rows[i+j].split())
            bounds.append(bound)
            check(stop-end, 1e-15, "rail interval")
            gaps.append(gap)
            tolerances.append(tolerance)
            if len(uv) != 1538:
                raise ValueError("incomplete Bezier chain")
            if face is None:
                continue
            pc, = [e["pcurve"] for e in face["loops"][0]["edges"] if e["edge"] == edge]
            expected = pc["points"]
            shift = 4*round((uv[0]-expected[0][0])/4)
            shifts.append(shift)
            errors.append(max(math.hypot(a-shift-p, b-q)
                              for a, b, (p, q) in zip(uv[::2], uv[1::2], expected, strict=True)))
            check(errors[-1], 1e-8, "pcurve control")
            measured, peak, separation = lifted_errors(
                face["surface"], record["edges"][edge]["curve"], pc, uv)
            check(measured-gap, 1e-8, "independent gap")
            check(separation, 1e-7, "lifted difference")
            check(peak, bound, "bounded lift")
            dense.append(peak)
            lifted.append(separation)
        original = record["edges"][edge]["tolerance"]
        check(max(tolerances[:2])-original, 1e-9, "record tolerance")
        for gap in gaps+dense+bounds:
            check(gap, original, "lifted gap")
        result[edge] = dict(control_errors=errors, periods=[k//4 for k in shifts],
                            sampled_mm=gaps, edge_mm=original, per_face_mm=tolerances,
                            dense_mm=dense, lifted_difference_mm=lifted, bounds_mm=bounds)
    return result, rotated_stats


def curves(record):
    """Use every edge use and clamped polynomial and rational profiles up to degree 16."""
    for face in record["faces"]:
        for loop in face["loops"]:
            for use in loop["edges"]:
                yield use["pcurve"]
    rng = random.Random(8127)
    for degree in range(1, 17):
        for rational in (False, True):
            for n in range(8):
                knots = [-2.]*(degree+1)+[0.]*(1+n % degree)+[.5]+[2.]*(degree+1)
                points = []
                for _ in range(len(knots)-degree-1):
                    u, v = rng.uniform(-10., 10.), rng.uniform(-10., 10.)
                    w = rng.uniform(.2, 2.)
                    points.append([w*u, w*v, w] if rational else [u, v])
                if rational:
                    yield dict(kind="rational_spline", knots=knots, homogeneous=points)
                else:
                    yield dict(kind="spline", knots=knots, points=points)


def uv_points(args, record):
    """Compare points, derivatives, repeated knot behavior and out-of-range rejection."""
    rust, cpp = [], []
    n = 0
    for curve in curves(record):
        rational = curve["kind"] == "rational_spline"
        points = curve["homogeneous" if rational else "points"]
        knots = curve["knots"]
        degree = len(knots)-len(points)-1
        a, b = knots[degree], knots[len(points)]
        times = [a-.01, b+.01, a, b, *sorted(set(knots[degree:len(points)+1]))]
        times += [a+(b-a)*i/128 for i in range(1, 128)]
        rust.append(json.dumps([curve, times]))
        cpp.append(" ".join(map(str, [len(points), degree, int(rational), len(times),
                                      *knots, *chain.from_iterable(points), *times])))
        n += len(times)
    expected = batch(args.reference, "--uv-points", "\n".join(rust))
    got = batch(args.candidate, "--uv-points", "\n".join(cpp))
    if len(got) != n:
        raise ValueError("missing UV results")
    errors = [0.]*4
    rejected = 0
    for a, b in zip(expected, got, strict=True):
        if a == b == "none":
            rejected += 1
            continue
        for i, (x, y) in enumerate(zip(map(float, a.split()), map(float, b.split()), strict=True)):
            delta = abs(x-y)/max(1., abs(x))
            check(delta, 1e-8, "normalized pcurve difference")
            errors[i] = max(errors[i], delta)
    if rejected != 2*len(cpp):
        raise ValueError(("wrong rejection count", rejected))
    return dict(records=len(cpp), samples=n, rejected=rejected, scaled_errors=errors)


def analytic(args):
    """Use the same off-origin tilted frame and independent positions on each surface."""
    rng = random.Random(807)
    origin = [7., -5., 2.]
    x, y, z = [.6, .8, 0.], [-.64, .48, .6], [.48, -.36, .8]
    n = args.samples
    rows, targets = [], []
    for kind, end in enumerate((5., 1., 0., 2.)):
        rows.append([kind, n, *origin, *x, *y, 5., end, 9.])
        block = []
        for _ in range(n):
            u = rng.uniform(.001, math.tau-.001)
            if kind < 2:
                v = rng.uniform(.01, 8.99)
                r, h = 5.+(end-5.)*v/9., v
            else:
                v = rng.uniform(-1.55, 1.55) if kind == 2 else rng.uniform(.001, math.tau-.001)
                r = 5.*math.cos(v) if kind == 2 else 5.+end*math.cos(v)
                h = (5. if kind == 2 else end)*math.sin(v)
            block.append((u, v))
            rows.append([o+r*(math.cos(u)*a+math.sin(u)*b)+h*c
                         for o, a, b, c in zip(origin, x, y, z)])
        targets.append(block)
    data = "\n".join(" ".join(map(str, row)) for row in rows)
    programs = [("rust", args.reference), ("cpp", args.candidate)]
    if args.before:
        programs.append(("previous", args.before))
    output = {k: dict(error=0., ns=[[] for _ in targets]) for k, _ in programs}
    for trial in range(args.trials):
        for key, program in programs[trial % len(programs):]+programs[:trial % len(programs)]:
            result = iter(batch(program, "--project-round", data))
            stats = output[key]
            for i, block in enumerate(targets):
                elapsed = int(next(result))/(8*n)
                if elapsed <= 0.:
                    raise ValueError(elapsed)
                stats["ns"][i].append(elapsed)
                for u, v in block:
                    a, b = map(float, next(result).split())
                    error = math.hypot(math.remainder(a-u, math.tau),
                                       math.remainder(b-v, math.tau) if i == 3 else b-v)
                    check(error, 1e-8, "inverse projection")
                    stats["error"] = max(error, stats["error"])
            if next(result, None) is not None:
                raise ValueError("unexpected projections")
    for stats in output.values():
        stats["median_ns"] = list(map(statistics.median, stats["ns"]))
    return dict(samples_per_surface=n, trials=args.trials, measurements=output)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("solidcore", type=Path)
    parser.add_argument("reference", type=Path)
    parser.add_argument("candidate", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--before", type=Path)
    parser.add_argument("--rotations", type=int, default=0)
    parser.add_argument("--samples", type=int, default=4096)
    parser.add_argument("--trials", type=int, default=5)
    args = parser.parse_args()
    source = args.solidcore/"crates/solidcore-step/tests/fixtures/discord-2026-10-30-fillet.step"
    record = json.loads(run(args.reference, "--fitted-record", source))["record"]
    rails, stats = fitted(args, source, record)
    report = dict(rails=rails, rotated=stats, uv=uv_points(args, record),
                  analytic=analytic(args), whole=run(args.candidate, "--inspect-step", source).strip())
    print(report["uv"], report["whole"])
    for name, stats in report["analytic"]["measurements"].items():
        print(name, stats["error"], stats["median_ns"])
    args.output.write_text(json.dumps(report, indent=2)+"\n")


if __name__ == "__main__":
    main()
