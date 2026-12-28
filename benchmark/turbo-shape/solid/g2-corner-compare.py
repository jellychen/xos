"""Compare native SMLib corner poles, knot vectors, boundary derivatives and incidence."""

import argparse
import hashlib
import json
import math
import subprocess
from dataclasses import dataclass
from pathlib import Path

NATIVE_SHA256 = 'e0288732ee85049c34aa37540665095f5479177a7ac88ce6912294ba9501733e'


@dataclass
class Patch:
    degree: int
    size: tuple
    knots: list
    poles: list
    grid: list
    jets: list


@dataclass
class Body:
    volume: float | None
    area: float | None
    vertices: list
    patches: list


def decode(line):
    """Read the two drivers' shared shape record without tolerating incomplete data."""
    fields = iter(line.split())
    status = next(fields)
    if status in {"1001", "rejected"}:
        assert next(fields, None) is None
        return None
    assert status in {"1000", "ok", "surfaces"}

    def vector(count=3):
        result = tuple(float(next(fields)) for _ in range(count))
        assert all(map(math.isfinite, result))
        return result

    if status == "surfaces":
        v, count = 0, 6
        volume = area = None
    else:
        closed, v, e, f = (int(next(fields)) for _ in range(4))
        if not closed:
            assert next(fields, None) is None
            return None
        assert (v, e, f) == (23, 36, 15)
        volume, area = vector(2)
        assert min(volume, area) > 0
        count = int(next(fields))
        assert count == 6
    vertices = [vector() for _ in range(v)]
    patches = []
    for _ in range(count):
        degree, u, v = (int(next(fields)) for _ in range(3))
        knots = [vector(n + degree + 1) for n in (u, v)]
        poles = [vector(4) for _ in range(u * v)]
        grid = [vector() for _ in range(81)]
        jets = [[tuple(vector() for _ in range(5)) for _ in range(3)] for _ in range(4)]
        patches.append(Patch(degree, (u, v), knots, poles, grid, jets))
    assert next(fields, None) is None
    return Body(volume, area, vertices, patches)


def order(size, orientation):
    """Map a tensor grid to the matching parameter order, allowing the eight UV symmetries."""
    u, v = size
    rows = range(u - 1, -1, -1) if orientation & 1 else range(u)
    cols = range(v - 1, -1, -1) if orientation & 2 else range(v)
    if orientation & 4:
        return [i * v + j for j in cols for i in rows]
    return [i * v + j for i in rows for j in cols]


GRIDS = [order((9, 9), axis) for axis in range(8)]


def correspond(reference, candidate):
    """Pair all six patches bijectively by the maximum distance on each sampled grid."""
    choices = set(range(len(candidate)))
    for patch in reference:
        def gap(i, k):
            points = candidate[i].grid
            return max(math.dist(p, points[j]) for p, j in zip(patch.grid, GRIDS[k]))

        error, i, axis = min((gap(i, k), i, k) for i in choices for k in range(8))
        choices.remove(i)
        yield patch, candidate[i], axis, error


def cases():
    """Exercise every directed corner, both section types and the two travel limits."""
    for corner in range(8):
        for curvature in (0, 1):
            yield 60, 40, 20, corner, 5, 7.5, curvature
    for x, y, z, radius, travel in (
        (60, 40, 20, 2, 3),
        (60, 40, 20, 3, 6),
        (60, 40, 20, 5, 8),
        (60, 40, 20, 5, 10),
        (60, 40, 20, 5, 11),
        (80, 50, 35, 7, 11),
        (25, 28, 22, 2, 4),
        (24, 36, 27, 4, 7),
        (12, 16, 18, 1, 1.5),
        (60, 40, 20, 5, 4),
        (60, 40, 20, 5, 20),
    ):
        for corner in (1, 3):
            for curvature in (0, 1):
                yield x, y, z, corner, radius, travel, curvature


def curvature(jet, swap):
    """Normal curvature perpendicular to the edge in its tangent plane."""
    u, v, uu, uv, vv = jet
    if swap:
        u, v, uu, vv = v, u, vv, uu

    def dot(a, b):
        return sum(x * y for x, y in zip(a, b))

    normal = tuple(u[i - 2] * v[i - 1] - u[i - 1] * v[i - 2] for i in range(3))
    factor = dot(u, v) / dot(u, u)
    transverse = tuple(y - factor * x for x, y in zip(u, v))
    second = tuple(c - 2 * factor * b + factor * factor * a for a, b, c in zip(uu, uv, vv))
    return abs(dot(normal, second)) / (math.hypot(*normal) * dot(transverse, transverse))


def rim_curvature(patches):
    """The two outer sides of each patch have no duplicate radial midpoint."""
    mids = [(p.grid[k], p, side) for p in patches for side, k in enumerate((36, 44, 4, 76))]
    values = []
    for point, patch, side in mids:
        if all(patch is q or math.dist(point, other) > 1e-5 for other, q, _ in mids):
            values.extend(curvature(jet, side >= 2) for jet in patch.jets[side])
    assert len(values) == 36
    return values


def changes(a, b, axis):
    """Return max knot and pole differences only when the two control grids have equal shape."""
    if a.size != (b.size[::-1] if axis & 4 else b.size):
        return None
    knot = 0.0
    for i in range(2):
        j = 1 - i if axis & 4 else i
        knots = b.knots[j]
        if axis & (1 << j):
            knots = [1 - t for t in reversed(knots)]
        knot = max(knot, max(abs(x - y) for x, y in zip(a.knots[i], knots)))
    pole = max(math.dist(p, b.poles[k]) for p, k in zip(a.poles, order(b.size, axis)))
    return knot, pole


def measure(rows, references, actual):
    """Record all rejections and distinguish a raw fit from an accepted manifold solid."""
    assert len(rows) == len(references) == len(actual)
    record = {"cases": len(rows), "native": 0, "solid": 0, "patches": 0, "same_size": 0, "close_knots": 0,
              "joint_rejection": [], "surface_only": [], "missing": [], "wrong_accept": []}
    maxima = {key: 0.0 for key in ("volume_rel", "area_rel", "vertex", "solid_grid", "grid",
                                   "knot", "pole", "close_pole", "native_curvature", "ts_curvature")}
    for index, (data, reference, result) in enumerate(zip(rows, references, actual), 1):
        source = decode(reference)
        output = decode(result)
        if source is None:
            record["wrong_accept" if output and output.vertices else "joint_rejection"].append(index)
            continue
        record["native"] += 1
        if output is None:
            record["missing"].append(index)
            continue
        if not output.vertices:
            record["surface_only"].append(index)
        else:
            record["solid"] += 1
            for key in ("volume", "area"):
                rel = abs(getattr(output, key) / getattr(source, key) - 1)
                maxima[key + "_rel"] = max(maxima[key + "_rel"], rel)
            remaining = set(range(len(source.vertices)))
            for point in output.vertices:
                error, i = min((math.dist(point, source.vertices[i]), i) for i in remaining)
                remaining.remove(i)
                maxima["vertex"] = max(maxima["vertex"], error)
        for a, b, axis, error in correspond(source.patches, output.patches):
            assert a.degree == b.degree == (6 if data[-1] else 4)
            record["patches"] += 1
            maxima["grid"] = max(error, maxima["grid"])
            if output.vertices:
                maxima["solid_grid"] = max(error, maxima["solid_grid"])
            if (change := changes(a, b, axis)) is not None:
                record["same_size"] += 1
                if change[0] <= 1e-6:
                    record["close_knots"] += 1
                    maxima["close_pole"] = max(maxima["close_pole"], change[1])
                maxima["knot"] = max(maxima["knot"], change[0])
                maxima["pole"] = max(maxima["pole"], change[1])
        for key, body in (("native_curvature", source), ("ts_curvature", output)):
            peak = max(rim_curvature(body.patches))
            maxima[key] = max(maxima[key], peak)
    record["max"] = maxima
    return record


def main():
    """Execute both binaries or replay a captured SMLib stream."""
    parser = argparse.ArgumentParser()
    parser.add_argument("local")
    binary = parser.add_mutually_exclusive_group(required=True)
    binary.add_argument("--native")
    binary.add_argument("--reference", type=Path)
    parser.add_argument("--strict", action="store_true")
    args = parser.parse_args()
    rows = list(cases())
    data = "".join(" ".join(map(str, row)) + "\n" for row in rows)
    original = args.reference.read_text() if args.reference else subprocess.check_output(
        [args.native], input=data, text=True)
    digest = hashlib.sha256(original.encode()).hexdigest()
    if args.reference and digest != NATIVE_SHA256:
        raise ValueError("reference stream does not match the pinned NVIDIA fixture")
    current = subprocess.check_output([args.local, "--compare"], input=data, text=True)
    native, local = original.splitlines(), current.splitlines()
    summary = measure(rows, native, local)
    report = {"native_sha256": digest, "all": summary}
    for i, name in enumerate(("circular", "quintic")):
        report[name] = measure(rows[i::2], native[i::2], local[i::2])
    print(json.dumps(report, indent=2))
    high = summary["max"]
    failed = (summary["native"] != 52 or summary["wrong_accept"] or summary["missing"]
              or summary["solid"] < 40 or summary["patches"] != 312
              or max(high["volume_rel"], high["area_rel"]) > 1e-6
              or max(high["vertex"], high["grid"], high["close_pole"]) > 1e-4)
    if failed or (args.strict and summary["surface_only"]):
        raise SystemExit(1)


if __name__ == "__main__":
    main()
