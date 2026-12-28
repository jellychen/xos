"""Measure planar foot blends against SolidCore, including source support order."""

import argparse
import csv
import math
import struct
import subprocess
from collections import Counter
from pathlib import Path


def prism(degrees, rotate, first, second, sagitta, dx=0.):
    """Sweep the six-vertex inside corner used in the upstream bead tests."""
    angle = math.radians(degrees)
    c, s = math.cos(angle), math.sin(angle)
    thickness, reach = 5., 40.
    t = -thickness * (1. + c) / s
    points = [(0., 0.), (reach, 0.), (reach, -thickness),
              (-thickness * s + t * c, -thickness),
              (reach * c - thickness * s, reach * s + thickness * c),
              (reach * c, reach * s)]
    points.reverse()
    n = rotate % 6
    points = points[n:] + points[:n]
    u, v, axis = [((1., 0., 0.), (0., 1., 0.), (0., 0., 1.)),
                  ((0., 1., 0.), (0., 0., 1.), (1., 0., 0.)),
                  ((0., 0., 1.), (1., 0., 0.), (0., 1., 0.)),
                  ((.8, .6, 0.), (0., 0., 1.), (.6, -.8, 0.))][rotate % 4]
    origin = [rotate * 2.5, -rotate * .125, rotate * 3.25]
    length = 10. + rotate * 8.125
    pick = [o + a * length * .5 + dx * x for o, a, x in zip(origin, axis, u)]
    xyz = [o + a * x + b * y for a, b in points for o, x, y in zip(origin, u, v)]
    return [6, *pick, first, second, sagitta, *axis, length, *xyz]


def cases():
    """The boolean L, tilted and reordered wedges, and bounds on both signed arcs."""
    for a, b, h in [(3., 3., 0.), (4., 2., .5), (4., 2., -.3), (5., 5., 4.),
                    (3., 3., 4.), (3., 3., -1.), (20., 30., .5), (18., 10., 0.),
                    (18.1, 3., 0.), (4., 10.1, 0.), (3., 3., -0.87868), (3., 3., -0.87869),
                    (3., 3., 5.12), (3., 3., 5.13), (.001, 5., 0.), (3., 3., .0001),
                    (0., 2., 0.), (2., -1., 0.)]:
        yield [0, 2, 5, 2, a, b, h]
    yield [0, 0, 5, 0, 2, 2, 0]
    yield [0, 2.01, 5, 2.01, 2, 3, 0]
    for i, degrees in enumerate((25, 45, 60, 75, 90, 110, 120, 135, 150, 165)):
        for j, (a, b, h) in enumerate(((3, 3, 0), (4, 2, .25), (2, 4, -.1), (3, 3, 1.5),
                                       (5, 5, -.75), (3, 3, 4), (3, 3, -3), (1, 8, 0),
                                       (5, 7, 2), (6, 8, -.4), (1.5, 5, .75), (4, 2, 0))):
            yield prism(degrees, (i+j) % 12, a, b, h)
    for degrees in (60, 90, 120, 150):
        c = 6 * math.sin(math.radians(degrees) / 2)
        toe = (math.pi - math.radians(degrees)) / 2
        for landmark in (-c/2 * math.tan(toe/2), c/2 * math.tan((math.pi-toe)/2)):
            for factor in (.999, 1.001):
                yield prism(degrees, 0, 3, 3, landmark * factor)


def independent():
    """Cycle the start and reverse the winding of an unequal-leg, tilted weld."""
    frames = [((1., 0., 0.), (0., 1., 0.), (0., 0., 1.)),
              ((0., 1., 0.), (1., 0., 0.), (0., 0., -1.)),
              ((.8, .6, 0.), (0., 0., 1.), (.6, -.8, 0.)),
              ((0., 0., 1.), (-.6, .8, 0.), (-.8, -.6, 0.))]
    for fi, (u, v, axis) in enumerate(frames):
        for degrees in (45, 90, 135):
            source = prism(degrees, 0, 4., 2., .25)
            origin = (-6.25 + fi, 1.5, 15.75 - fi)
            length = 14.125 + 9.375 * fi
            pick = [o + z * length * .5 for o, z in zip(origin, axis)]
            ring = [[o + a * x + b * y for o, x, y in zip(origin, u, v)]
                    for a, b in zip(source[11::3], source[12::3])]
            for wire in (ring, ring[::-1]):
                for start in range(len(wire)):
                    loop = wire[start:] + wire[:start]
                    yield [len(loop), *pick, 4., 2., .25, *axis, length,
                           *(coord for p in loop for coord in p)]


def run(exe, data, *flags):
    """Separate subprocesses keep source registration independent of local geometry."""
    return subprocess.run([str(exe.resolve()), *flags], text=True, input=data,
                          stdout=subprocess.PIPE, check=True).stdout


def parse(row, index):
    """Reject any truncated output, invalid stock, invalid result or non-finite field."""
    fields = row.split()
    if int(fields[0]) != index:
        raise ValueError(f"unexpected case id at row {index}")
    if fields[1:] == ["refused"]:
        return dict(state="refused")
    if fields[1:3] != ["ok", "true"]:
        raise ValueError(row)
    v, e, f = map(int, fields[3:6])
    area, volume = map(float, fields[6:8])
    xyz = list(map(float, fields[8:]))
    if v-e+f != 2 or min(v, e, f, area, volume) <= 0. or len(xyz) != 3*v + 9*e:
        raise ValueError(row)
    if not all(map(math.isfinite, [area, volume, *xyz])):
        raise ValueError(row)
    points = [tuple(xyz[j:j+3]) for j in range(0, len(xyz), 3)]
    return dict(state="ok", topology=f"{v}/{e}/{f}", area=area, volume=volume,
                vertices=[[p] for p in points[:v]],
                edges=[points[j:j+3] for j in range(v, len(points), 3)])


def match(actual, expected):
    """Match each spatial edge as one triple, in either parameter direction, at most once."""
    pool = list(expected)
    peak = 0.
    exact = True
    for chain in actual:
        def gap(seq):
            return max(math.dist(x, y) for x, y in zip(seq, chain))
        i, aligned = min(((i, seq) for i, group in enumerate(pool) for seq in (group, group[::-1])),
                         key=lambda pair: gap(pair[1]))
        peak = max(peak, gap(aligned))
        exact &= all(struct.pack(">ddd", *x) == struct.pack(">ddd", *y)
                     for x, y in zip(chain, aligned))
        pool.pop(i)
    return peak, exact


def compare(local, source):
    """Classify refusals separately from topology, shape and integral differences."""
    if source["state"] != "ok":
        return dict(result="reference-refused" if local["state"] == "ok" else "both-refused")
    if local["state"] != "ok":
        return dict(result="local-refused")
    da, dv = (abs(local[k]-source[k]) for k in ("area", "volume"))
    out = dict(area_error=da, volume_error=dv)
    if local["topology"] != source["topology"]:
        return dict(out, result="topology")
    vertices, ve = match(local["vertices"], source["vertices"])
    edges, ee = match(local["edges"], source["edges"])
    result = "exact" if ve and ee and da == dv == 0. else "within"
    if max(vertices, edges) > 1.e-8 or max(da, dv) > 1.e-7:
        result = "different"
    return dict(out, vertex_error=vertices, edge_error=edges, result=result)


def analytic(row, directions):
    """Integrate the triangle and the signed circular segment without using the spline net."""
    a, b, h = row[4:7]
    length = row[10] if row[0] else 10.
    cosine = math.fsum(x*y for x, y in zip(directions[:3], directions[3:]))
    chord = math.sqrt(a*a + b*b - 2.*a*b*cosine)
    section = .5*a*b*math.sqrt(1.-cosine*cosine)
    arc = chord
    if h:
        radius = (.25*chord*chord + h*h) / (2.*abs(h))
        angle = 4.*math.atan(2.*abs(h)/chord)
        section += math.copysign(.5*radius*radius*(angle-math.sin(angle)), h)
        arc = radius*angle
    return 2.*section + length*(a+b+arc), length*section


def process(rows, source, raw, sides, local_sides):
    """Check original pair direction separately from generated geometry and integral values."""
    records = []
    inputs = zip(rows, source, raw, sides, local_sides, strict=True)
    for i, (row, ref, default, side, local_side) in enumerate(inputs):
        tag, *directions = side.split()
        label, *computed = local_side.split()
        if int(tag) != i or int(label) != i or len(directions) not in (0, 6) or len(computed) != 3:
            raise ValueError("incomplete support stream")
        original, result = parse(ref, i), parse(default, i)
        result.update(compare(result, original))
        item = dict(case_id=i, input=" ".join(map(str, row)),
                    support_directions=" ".join(directions), local_first=" ".join(computed))
        if directions:
            gap = math.dist(list(map(float, directions[:3])), list(map(float, computed)))
            if not math.isfinite(gap):
                raise ValueError("nonfinite direction")
            item["support_error"] = gap
        if result["state"] == "ok":
            if not directions:
                raise ValueError(f"missing supports at {i}")
            a, v = analytic(row, list(map(float, directions)))
            delta = max(abs(result["area"] - a), abs(result["volume"] - v))
            if not delta <= 1.e-7:
                raise ValueError(f"section error at {i}: {delta}")
            result["analytic_error"] = delta
        for prefix, record in (("source", original), ("direct", result)):
            for key, value in record.items():
                if key not in ("vertices", "edges"):
                    item[f"{prefix}_{key}"] = value
        records.append(item)
    return records


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("local", type=Path)
    group = parser.add_mutually_exclusive_group(required=True)
    group.add_argument("--solidcore", type=Path, help="compiled foot-reference.rs")
    group.add_argument("--reuse", type=Path, help="prefix of .in, .sides and .ref streams")
    parser.add_argument("--save", type=Path, help="prefix to save the independent reference streams")
    parser.add_argument("--csv", type=Path)
    parser.add_argument("--strict", action="store_true", help="reject any divergence")
    parser.add_argument("--extra", action="store_true", help="run independent sweep-order cases")
    args = parser.parse_args()
    rows = list(independent() if args.extra else cases())
    lines = [" ".join(map(str, (i, *row))) for i, row in enumerate(rows)]
    data = "\n".join(lines) + "\n"
    subprocess.run([str(args.local.resolve())], check=True)
    direct = run(args.local, data, "--compare")
    local_sides = run(args.local, data, "--supports")
    if args.reuse:
        previous, sides, native = [Path(str(args.reuse)+ext).read_text() for ext in (".in", ".sides", ".ref")]
        if previous != data:
            raise ValueError("reference input differs")
    else:
        sides = run(args.solidcore, data, "--supports")
        native = run(args.solidcore, data)
    if args.save:
        for ext, text in ((".in", data), (".sides", sides), (".ref", native)):
            Path(str(args.save)+ext).write_text(text)
    report = process(rows, native.splitlines(), direct.splitlines(), sides.splitlines(),
                     local_sides.splitlines())
    if args.csv:
        with args.csv.open("w", newline="") as fp:
            fields = list(dict.fromkeys(key for item in report for key in item))
            writer = csv.DictWriter(fp, fields, lineterminator="\n")
            writer.writeheader()
            writer.writerows(report)
    print("direct_result", dict(Counter(row["direct_result"] for row in report)))
    difference = [row["case_id"] for row in report
                  if row["direct_result"] not in ("exact", "within", "both-refused")]
    wrong = [row["case_id"] for row in report if row.get("support_error", 0.) > 1.e-8]
    print("divergent ids", difference)
    print("support mismatches", wrong)
    paired = [row for row in report if row["direct_result"] in ("exact", "within", "different")]
    metrics = {"support_error": report, "direct_analytic_error": report,
               **{f"direct_{key}_error": paired for key in ("vertex", "edge", "area", "volume")}}
    for key, items in metrics.items():
        values = [row[key] for row in items if key in row]
        print(key, len(values), max(values, default=0.))
    if wrong or (args.strict and difference):
        raise SystemExit(1)


if __name__ == "__main__":
    main()
