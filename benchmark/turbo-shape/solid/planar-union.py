"""Compare indexed planar unions, winding and welded seams with solidcore-tess."""

import argparse
from collections import Counter
import hashlib
import json
import math
from pathlib import Path
import subprocess


def cases(count):
    """Generate reproducible crossings, abutments, holes, disconnected and nested material."""
    def box(x, y, w, h):
        return [(x, y), (x + w, y), (x + w, y + h), (x, y + h)]

    for i in range(count):
        x, y = (i % 89) - 50, (i // 89) - 10
        w, h = (i % 23) + 8, (i % 19) + 8
        a = box(x, y, w, h)
        b = box(x + 2, y + 2, 4, 4)
        groups = [
            ("closed", [[a + [a[0]]]]),
            ("overlap", [[a], [box(x + w - 2, y + 1, 4, 5)]]),
            ("abut", [[a], [box(x + w, y, 3, h)]]),
            ("partial_edge", [[a], [box(x + w, y + 1, 3, 5)]]),
            ("duplicate", [[a], [a[::-1]]]),
            ("separate", [[a], [box(x + w + 2, y + 1, 3, 4)]]),
            ("hole_last_outline", [[b, a[::-1]]]),
            ("island", [[a, b], [box(x + 3, y + 3, 2, 2)]]),
            ("cut_hole", [[b, a], [box(x + 3, y, 1, 8)]]),
            ("diagonal", [[a], [[(x - 2, y + 1), (x + 4, y + 4), (x - 2, y + 7)]]]),
            ("sloped", [[a], [[(x - 3, y), (x + 4, y + 4), (x - 1, y + 8)]]]),
            ("pinch", [[a], [box(x + w, y + h, 3, 4)]])
        ]
        yield groups[i % len(groups)]
    yield "invalid", []
    yield "invalid", [[]]
    yield "invalid", [[[]]]
    yield "invalid", [[[(0, 1), (1, 2)]]]
    yield "invalid", [[[(0, 1), (1, 2), (0, 1)]]]


def encode(regions):
    fields = [str(len(regions))]
    for group in regions:
        fields.append(str(len(group)))
        for loop in group:
            fields.append(str(len(loop)))
            fields.extend(str(value) for point in loop for value in point)
    return " ".join(fields) + "\n"


def measure(row):
    if row == b"err":
        return None
    n, m, *fields = row.split()
    n, m = int(n), int(m)
    if len(fields) != n * 2 + 3 * m:
        raise ValueError("unexpected vertex or triangle count")
    points = list(zip(*[iter(map(float, fields[:2 * n]))] * 2))
    tris = list(zip(*[iter(map(int, fields[2 * n:]))] * 3))
    edges, faces, total = set(), [], 0.
    for tri in tris:
        a, b, c = [points[j] for j in tri]
        area = (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0])
        if not math.isfinite(area) or area <= 0.:
            raise ValueError("invalid oriented triangle")
        total += area
        faces.append(tuple(sorted((a, b, c))))
        for edge in zip(tri, tri[1:] + tri[:1]):
            if edge in edges:
                raise ValueError("duplicate directed edge")
            edges.add(edge)
    border = [(a, b) for a, b in edges if (b, a) not in edges]
    manifold = len({points[a] for a, _ in border}) == len(border)
    return (total, manifold, sorted((points[a], points[b]) for a, b in border),
            sorted(faces), points, tris)


def run(reference, local, count):
    tests = list(cases(count))
    data = "".join(encode(group) for _, group in tests).encode()
    runs = [subprocess.run([driver], input=data, stdout=subprocess.PIPE, check=True).stdout
            for driver in (reference, local)]
    counts = Counter()
    issues = Counter()
    for (name, _), x, y in zip(tests, *[r.splitlines() for r in runs], strict=True):
        left, right = measure(x), measure(y)
        if left is None and right is None:
            counts["both_refused"] += 1
        elif left and not left[1] and right is None:
            counts["reference_pinch_refused"] += 1
        elif left is None or right is None or not right[1]:
            issues[name, "status"] += 1
        elif (abs(left[0] - right[0]) > 1.e-9 or len(left[2]) != len(right[2]) or
              not all(any(math.dist(a, x) <= 1.e-12 and math.dist(b, y) <= 1.e-12
                          for x, y in right[2]) for a, b in left[2])):
            issues[name, "boundary"] += 1
        else:
            counts["close_boundary"] += 1
            counts["same_boundary"] += left[2] == right[2]
            counts["same_triangles"] += left[3] == right[3]
            counts["same_order"] += left == right
            counts["same_points"] += left[4] == right[4]
            counts["same_count"] += len(left[5]) == len(right[5])
    print(counts, issues)
    return dict(counts, samples=len(tests), differences={str(k): v for k, v in issues.items()},
                inputs=hashlib.sha256(data).hexdigest(), reference=hashlib.sha256(runs[0]).hexdigest(),
                candidate=hashlib.sha256(runs[1]).hexdigest())


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("reference", type=Path)
    parser.add_argument("local", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--count", type=int, default=12000)
    args = parser.parse_args()
    report = run(args.reference, args.local, args.count)
    args.output.write_text(json.dumps(report, indent=2, sort_keys=True) + "\n")
    if report["differences"]:
        raise SystemExit("review union differences")
