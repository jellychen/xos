"""Run the seven SolidCore pipe queries and verify directed cage boundaries."""

import argparse
from collections import Counter
import hashlib
import json
import math
from pathlib import Path
import random
import struct
import subprocess


NAMES = ("prepare_network", "sample", "clearance", "trim", "outward_port", "sweep", "junction")
ORIGIN = (0., 0., 0.)


def path(points):
    return [len(points), *(v for p in points for v in p)]


def junction(i, branches, density, invalid=False):
    """Construct independent control rings and their required boundary winding."""
    axes = [(1, 0, 0), (0, 1, 0), (0, 0, 1), (-1, 0, 0), (0, -1, 0), (0, 0, -1)]
    center = (i / 12, i % 7, i % 13)
    points, ports, expected = [], [], set()
    for j in range(branches):
        axis = axes[(i + j) % 6]
        radius = .5 + (j % 3) * .125
        n = 8 * density
        reverse = (i + j) % 2
        start = len(points)
        ids = list(range(start, start + n))
        longitudinal = next(k for k, x in enumerate(axis) if x)
        for k in range(n):
            angle = (k + i % n) * math.tau / n
            v = [center[t] + 4. * axis[t] for t in range(3)]
            v[(longitudinal + 1) % 3] += radius * math.cos(angle)
            direction = axis[longitudinal] * (-1 if reverse else 1)
            v[(longitudinal + 2) % 3] += direction * radius * math.sin(angle)
            points.append(v)
            edge = (start + k, start + (k + 1) % n)
            expected.add(edge if reverse else edge[::-1])
        if invalid and j == 1:
            ids[2] = 0
        ports.extend([*axis, radius, reverse, n, *ids])
    return [6, 30, *center, density, *path(points), branches, *ports], (len(points), expected)


def cases(count):
    """Use independent path seeds and include thresholds, refusals and closing seams."""
    rand = random.Random(279363)
    for i in range(count):
        a = tuple(rand.uniform(-80., 80.) for _ in range(3))
        b = tuple(rand.uniform(-80., 80.) for _ in range(3))
        c = tuple(rand.uniform(-80., 80.) for _ in range(3))
        near = (b[0] + (1.e-8 if i % 2 else 2.e-7), b[1], b[2])
        if i % 17 == 0:
            yield [0, 1, *path([a, a])], None
        else:
            yield [0, 2, *path([a, a, b]), *path([near, c])], None
        yield [1, i % 22, i % 4, 2, i % 2, *path([a, b, c]), (i // 2) % 2,
               *path([b, c])], None
        yield [2, 2, *a, *b, .5, *a, *(c if i % 13 else b), .1 + i % 7], None
        distance = math.dist(a, b) + math.dist(b, c)
        yield [3, distance * (i % 11) / 10., distance * .12, *path([a, b, c])], None
        yield [4, *(a if i % 29 else ORIGIN), i % 3], None

    for i in range(max(144, count // 8)):
        closed = int(i % 5 == 0)
        points = [(0., 0., 0.), (10., 0., 0.), (13., 8., i % 9), (6., 16., 2.)]
        if closed:
            points.append(points[0])
        density = 1 + (i % 12 if i < 144 else i % 3)
        caps = [i % 2, (i // 2) % 2]
        sides = 8 * density
        expected = set()
        for end, cap in enumerate(caps):
            if not closed and not cap:
                start = (len(points) - 1) * sides * end
                for j in range(sides):
                    edge = (start + j, start + (j + 1) % sides)
                    expected.add(edge[::-1] if end else edge)
        yield [5, .25 + (i % 5) * .125, density, closed, *caps, *path(points)], (0, expected)
    for i in range(max(60, count // 25)):
        yield junction(i, 3 + i % 4, 1 + (i % 12 if i < 24 else i % 2), i % 19 == 0)

    yield [0, 0], None
    yield [0, 1, *path([ORIGIN, (100001., 0., 0.)])], None
    yield [1, 1, 1, 0], None
    yield [2, 0], None
    yield [2, 1, *ORIGIN, *ORIGIN, 1], None
    yield [3, -1, 0, *path([ORIGIN, (10, 0, 0)])], None
    yield [3, 5, 4, *path([ORIGIN, (10, 0, 0)])], None
    yield [4, 1.e-12, 0, 0, 1], None
    for radius, density, closed, points in [
            (.01, 1, 0, [ORIGIN, (1, 0, 0)]), (2, 13, 0, [ORIGIN, (1, 0, 0)]),
            (1, 1, 1, [ORIGIN, (1, 0, 0)]), (1, 1, 0, [ORIGIN, (1, 0, 0), ORIGIN]),
            (1, 1, 0, [ORIGIN, ORIGIN]), (1, 12, 0, [(x,0,0) for x in range(400)])]:
        yield [5, radius, density, closed, 1, 1, *path(points)], None
    yield junction(8, 2, 1)
    yield junction(7, 7, 1)
    too_many, _ = junction(1, 3, 1)
    too_many[1] = 30000
    yield too_many, None


def check_cage(values, ids, boundary):
    """Audit all quads, halfedge twins, boundary loops and the vertex links."""
    first, expected = boundary
    points, faces, rim = ids[:3]
    if len(values) != 3 * points + (6 if rim else 0) or len(ids) != 3 + 4 * faces + 2 * rim:
        raise ValueError("malformed cage record")
    links = [{} for _ in range(points + first)]
    border = set()
    for j in range(faces):
        face = ids[3 + 4*j:7 + 4*j]
        if len(set(face)) != 4 or max(face) >= len(links):
            raise ValueError("invalid quad")
        for i, p in enumerate(face):
            q = face[(i+1) % 4]
            if q in links[p]:
                raise ValueError("repeated directed edge")
            links[p][q] = face[i-1]
            if (q, p) in border:
                border.remove((q, p))
            else:
                border.add((p, q))
    if border != expected:
        raise ValueError("unwelded or reversed terminal")
    for link in links:
        if not link:
            raise ValueError("unreferenced control")
        start = next(iter(link.keys() - set(link.values())), next(iter(link)))
        current = start
        while current in link:
            current = link.pop(current)
        if link:
            raise ValueError("disconnected vertex fan")


def read_records(raw, total):
    cursor = 0
    for _ in range(total):
        ok, n, m = struct.unpack_from("=QQQ", raw, cursor)
        cursor += 24
        values = raw[cursor:cursor + n*8]
        cursor += n*8
        ids = raw[cursor:cursor + m*8]
        cursor += m*8
        if ok not in (0, 1) or not ok and (n or m):
            raise ValueError("malformed status")
        yield ok, values, ids
    if cursor != len(raw):
        raise ValueError("unexpected output length")


def run(programs, count):
    totals = [Counter() for _ in NAMES]
    high = [0.] * len(NAMES)
    checks = [hashlib.sha256() for _ in range(1 + len(programs))]
    fixtures = list(cases(count))
    for begin in range(0, len(fixtures), 500):
        block = fixtures[begin:begin + 500]
        data = "".join(" ".join(map(str, row)) + "\n" for row, _ in block).encode()
        checks[0].update(data)
        batches = []
        for program, digest in zip(programs, checks[1:], strict=True):
            raw = subprocess.run([program], input=data, stdout=subprocess.PIPE,
                                 timeout=120, check=True).stdout
            digest.update(raw)
            batches.append(raw)
        if any(local != batches[1] for local in batches[2:]):
            raise ValueError("local build outputs differ")
        for index, ((row, boundary), a, b) in enumerate(zip(
                block, read_records(batches[0], len(block)),
                read_records(batches[1], len(block)), strict=True), begin):
            kind = row[0]
            stats = totals[kind]
            stats["calls"] += 1
            if a[0] != b[0] or a[2] != b[2] or len(a[1]) != len(b[1]):
                raise ValueError(("status, vertex count or topology mismatch", index, row[:16]))
            if not a[0]:
                stats["both_refused"] += 1
                continue
            stats["accepted"] += 1
            values = memoryview(b[1]).cast("d")
            if not all(map(math.isfinite, values)):
                raise ValueError("nonfinite local coordinates")
            if boundary is not None:
                check_cage(values, memoryview(b[2]).cast("Q").tolist(), boundary)
                stats["cages_checked"] += 1
            if a[1] == b[1]:
                stats["bit_equal"] += 1
            else:
                error = max(abs(x-y) for x, y in zip(memoryview(a[1]).cast("d"), values, strict=True))
                high[kind] = max(high[kind], error)
                if error > 1.e-12:
                    raise ValueError(("coordinate mismatch", index, error, row[:16]))
                stats["within_tolerance_only"] += 1
    return dict(revision="2e34587e1c246dbce92b509ae07a7022344798c8", count=count,
                cases=len(fixtures), checksums=[h.hexdigest() for h in checks],
                methods={name:dict(stats, max_error=gap) for name, stats, gap in zip(
                    NAMES, totals, high, strict=True)})


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for arg in ("reference", "local", "output"):
        parser.add_argument(arg, type=Path)
    parser.add_argument("--also", type=Path, action="append", default=[])
    parser.add_argument("--count", type=int, default=10000)
    args = parser.parse_args()
    report = run([args.reference, args.local, *args.also], args.count)
    args.output.write_text(json.dumps(report, indent=2, sort_keys=True) + "\n")
    print(report["cases"], report["methods"])
