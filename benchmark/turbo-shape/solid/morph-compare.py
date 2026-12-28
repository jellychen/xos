"""Compare HeldKernel::Morph with SolidCore in the same physical face frames."""

import argparse
import math
import subprocess
from dataclasses import dataclass
from pathlib import Path


def cases():
    """Generate the same references, options, face selections and misses for each binary."""
    def row(kind=0, size=(10, 12), rise=0, at=(-1, -2, 1), scale=1, tol=.01, flags=0,
            direction=(0, 0, 0), faces=()):
        return (kind, *size, rise, *at, scale, tol, flags, *direction, *faces)

    for kind in (0, 1):
        for flags in range(16):
            yield row(kind, flags=flags)
    for scale in (-1, 0, .25, .5, .75, 1, 1.5):
        for flags in (0, 1, 3):
            yield row(size=(12, 24), scale=scale, flags=flags)
    for d in ((0, 0, 1), (.1, .2, 1), (.1, .2, -1), (1, 0, 0), (0, 0, 0),
              (1e-250, 0, 1e-249), (0, 1e250, 1e251), (5, 6, 1)):
        for flags in (16, 24):
            yield row(flags=flags, direction=d)
    for rise in (-1, .5, 1, 2, 4):
        for flags in (0, 8, 11):
            yield row(2, rise=rise, flags=flags)
    for faces in ((1,), (0, 1), (1, 1), (0, 1, 2, 3, 4, 5, 1), (6,)):
        for kind in (0, 4):
            yield row(kind, faces=faces)
    yield row(tol=0)
    yield row(tol=-1)
    yield row(kind=3, scale=0)
    yield row(scale=0, faces=(6,))
    yield row(scale=0, flags=16)
    yield row(at=(7, 8, 1))
    yield row(at=(7, 8, 1), flags=16, direction=(0, 0, 1))
    yield row(at=(3, 2, 0))
    yield row(at=(4, 2, 0))


@dataclass
class Shape:
    volume: float
    vertices: list
    edges: list
    faces: list


def decode(line):
    """Read complete records and keep explicit refusals distinct from invalid output."""
    fields = iter(line.split())
    status = next(fields)
    if status == "rejected":
        return None
    if status != "ok":
        raise ValueError(line)

    def numbers(count):
        return tuple(int(next(fields)) for _ in range(count))

    def point():
        xyz = tuple(float(next(fields)) for _ in range(3))
        if not all(map(math.isfinite, xyz)):
            raise ValueError("nonfinite coordinate")
        return xyz

    v, e, f = numbers(3)
    volume = float(next(fields))
    if (v, e, f) != (8, 12, 6) or not (math.isfinite(volume) and volume > 0):
        raise ValueError("bad incidence or mass")
    vertices = [point() for _ in range(v)]
    edges, faces = [], []
    for _ in range(e):
        n, = numbers(1)
        if n:
            degree, = numbers(1)
            edges.append(((n, degree), [point() for _ in range(n)]))
    for _ in range(f):
        n, = numbers(1)
        if n:
            m, du, dv = numbers(3)
            faces.append(((n, m, du, dv), [point() for _ in range(m * n)]))
    if next(fields, None) is not None:
        raise ValueError("trailing data")
    return Shape(volume, vertices, edges, faces)


def order(size, orientation):
    """Map a tensor grid to the matching parameter order, allowing the eight UV symmetries."""
    u, v = size
    rows = range(u - 1, -1, -1) if orientation & 1 else range(u)
    cols = range(v - 1, -1, -1) if orientation & 2 else range(v)
    if orientation & 4:
        return [i * v + j for j in cols for i in rows]
    return [i * v + j for i in rows for j in cols]


def poles(a, b):
    """Return the smallest maximum pole gap after reversing or transposing axes."""
    dimensions, controls = a
    other, points = b
    if len(dimensions) == 2:
        if dimensions != other:
            return math.inf
        return min(max(map(math.dist, controls, p)) for p in (points, reversed(points)))
    u, v, du, dv = other
    return min((max(math.dist(p, points[i]) for p, i in zip(controls, order((u, v), axis)))
                for axis in range(8) if dimensions == ((v, u, dv, du) if axis & 4 else other)),
               default=math.inf)


def bijection(a, b, metric):
    """Match each vertex, curve or surface with one distinct local counterpart."""
    if len(a) != len(b):
        return math.inf
    indices = set(range(len(b)))
    largest = 0.
    for p in a:
        gap, j = min((metric(p, b[j]), j) for j in indices)
        indices.remove(j)
        largest = max(largest, gap)
    return largest


def compare(rows, reference, candidate):
    """Fail on a decision mismatch, changed basis dimensions or excess geometric error."""
    if len(reference) != len(rows) or len(candidate) != len(rows):
        raise ValueError("incomplete result stream")
    accepted = refused = fitted = failures = exact = 0
    maxima = [0.] * 4
    for i, (row, a, b) in enumerate(zip(rows, reference, candidate), 1):
        left, right = decode(a), decode(b)
        if not left and not right:
            refused += 1
            continue
        if not left or not right:
            failures += 1
            print("decision", i, row, a.split()[0], b.split()[0])
            continue
        accepted += 1
        fitted += bool(left.faces)
        gaps = [abs(left.volume - right.volume) / left.volume,
                bijection(left.vertices, right.vertices, math.dist),
                bijection(left.edges, right.edges, poles),
                bijection(left.faces, right.faces, poles)]
        maxima = list(map(max, maxima, gaps))
        exact += max(gaps) == 0.
        if max(gaps) > 1.e-9:
            failures += 1
            print("geometry", i, row, gaps)
    print(f"cases={len(rows)} accepted={accepted} fitted={fitted} refused={refused} "
          f"exact={exact} failures={failures}")
    for metric, value in zip(("relative_volume", "vertex", "edge_pole", "face_pole"), maxima):
        print(f"{metric}={value:.12g}")
    return int(failures != 0)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("local", type=Path)
    ref = parser.add_mutually_exclusive_group(required=True)
    ref.add_argument("--native", type=Path)
    ref.add_argument("--reference", type=Path)
    parser.add_argument("--save", type=Path)
    args = parser.parse_args()
    rows = [" ".join(map(str, values)) for values in cases()]
    inputs = "\n".join(rows) + "\n"

    def run(path, *options):
        return subprocess.run([path.resolve(), *options], input=inputs, stdout=subprocess.PIPE,
                              text=True, check=True).stdout

    if args.native:
        reference = run(args.native)
        if args.save:
            args.save.write_text(reference)
    else:
        reference = args.reference.read_text()
    candidate = run(args.local, "--compare")
    return compare(rows, reference.splitlines(), candidate.splitlines())


if __name__ == "__main__":
    raise SystemExit(main())
