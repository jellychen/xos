"""Audit display vertices, original CPU evaluation and independent native planning."""

import argparse
from collections import Counter
from hashlib import sha256
import math
from pathlib import Path
import struct
import subprocess


def inputs(kinds, shift):
    settings = [(0.05, 0), (0.02, 0.34), (0.1, 0.2), (0.01, 1.),
                (-0.25, math.nan), (math.inf, -1.), (math.nan, math.inf), (0.5, 0.7)]
    for kind in kinds:
        for i, (chord, angle) in enumerate(settings):
            scale = (1., 0.5, 1.5, 2.)[shift % 4]
            p = (i * .5 + shift, -i * 1.75, i * .125)
            size = (2. * scale, 3. * scale, 4. * scale)
            values = (*p, *size, chord, angle)
            yield kind, values


def stream(cases):
    def bit(x):
        return str(struct.unpack("<Q", struct.pack("<d", x))[0])

    return "".join(k + " " + " ".join(map(bit, q)) + "\n" for k, q in cases).encode()


def call(executable, data, *args):
    return subprocess.check_output([executable, *args], input=data)


def require(condition, context):
    if not condition:
        raise AssertionError(context)


def read(data, count):
    offset = 0

    def take(fmt):
        nonlocal offset
        fmt = "<" + fmt
        result = struct.unpack_from(fmt, data, offset)
        offset += struct.calcsize(fmt)
        return result

    for _ in range(count):
        start = offset
        meta = take("5Q")
        nodes = [take("6d") for _ in range(meta[4])]
        suffix = offset
        triangles = [take("4Q") for _ in range(take("Q")[0])]
        edges = []
        for _ in range(take("Q")[0]):
            faces = take(f"{take('Q')[0]}Q")
            points = [take("3d") for _ in range(take("Q")[0])]
            edges.append((faces, points))
        yield meta, nodes, triangles, edges, data[suffix:offset], data[start:offset]
    require(offset == len(data), ("trailing output", offset, len(data)))


def sub(a, b):
    return tuple(x - y for x, y in zip(a, b))


def cross(a, b):
    x, y, z = a
    u, v, w = b
    return y*w - z*v, z*u - x*w, x*v - y*u


def dot(a, b):
    return sum(x*y for x, y in zip(a, b))


def ellipsoid_distance(p, radius):
    # Orthogonal projection of a chord sample inside an ellipsoid.
    # The regular multiplier is in (-min(axis^2), 0]. On the shortest
    # axis's medial disk the missing coordinate follows from the surface.
    x, y, z = (v / radius for v in p)
    a, b, c = 1., 1.2**2, .8**2
    lo, hi = -c, 0.
    if z == 0. and a*x*x/(a-c)**2 + b*y*y/(b-c)**2 <= 1.:
        u, v = a*x/(a-c), b*y/(b-c)
        w = math.sqrt(max(0., c*(1. - u*u/a - v*v/b)))
        return radius * math.dist((x, y, z), (u, v, w))
    for _ in range(56):
        m = (lo + hi) * .5
        if m == lo or m == hi:
            break
        if a*x*x/(a+m)**2 + b*y*y/(b+m)**2 + c*z*z/(c+m)**2 > 1.:
            lo = m
        else:
            hi = m
    return radius * math.dist((x, y, z), (a*x/(a+hi), b*y/(b+hi), c*z/(c+hi)))


def deviation(kind, points, normals, origin, radius, end, height):
    if kind in ("B", "H"):
        return 0.
    axis = (.8, -.6, 0.) if kind == "U" else (0., 0., 1.)
    cap = kind not in ("E", "S") and all(abs(dot(n, axis)) > 1. - 1e-10 for n in normals)
    tip = height if cap and dot(normals[0], axis) > 0 else 0.
    worst = 0.
    a, b, c = [sub(p, origin) for p in points]
    for corners in ((a, b), (b, c), (c, a), (a, b, c)):
        x, y, z = p = tuple(sum(row)/len(corners) for row in zip(*corners))
        if kind == "S":
            error = abs(math.hypot(*p) - radius)
        elif kind == "E":
            error = ellipsoid_distance(p, radius)
        elif cap:
            error = abs(dot(p, axis) - tip)
        else:
            r = math.hypot(*cross(p, axis))
            if kind == "F":
                slope = (end - radius) / height
                error = abs(r - radius - slope*z) / math.hypot(1., slope)
            elif kind == "T":
                error = min(abs(r - radius), abs(r - .5*radius))
            else:
                error = abs(r - radius)
        worst = max(worst, error)
    return worst


def inspect(mesh, case):
    kind, fields = case
    origin = fields[:3]
    radius, end, height, chord, _ = fields[3:]
    if not math.isfinite(chord) or chord <= 0:
        chord = .05
    meta, vertices, triangles, edges = mesh[:4]
    require(meta[0] == meta[2] and meta[1] == meta[4], ("coverage", case, meta))
    require(all(math.isfinite(x) for v in vertices for x in v), ("nonfinite", case))
    require(all(abs(math.hypot(*v[3:]) - 1.) < 1e-11 for v in vertices), ("normal", case))
    seen = Counter()
    volume, area, sag = 0., 0., 0.
    for i, j, k, f in triangles:
        require(f < meta[0], ("face", case, f))
        a, b, c = (vertices[idx][:3] for idx in (i, j, k))
        n = cross(sub(b, a), sub(c, a))
        normals = [vertices[idx][3:] for idx in (i, j, k)]
        require(dot(n, [sum(row) for row in zip(*normals)]) > 0., ("winding", case))
        sag = max(sag, deviation(kind, (a, b, c), normals, origin, radius, end, height))
        area += math.hypot(*n) / 2.
        volume += dot(sub(a, origin), n) / 6.
        for x, y in ((a, b), (b, c), (c, a)):
            seen[x, y] += 1
    require(all(n == 1 and seen[y, x] == 1 for (x, y), n in seen.items()), ("edge", case))
    for adjacent, points in edges:
        require(adjacent and len(points) > 1, ("empty polyline", case))
        for x, y in zip(points, points[1:]):
            require((x, y) in seen and (y, x) in seen, ("disconnected polyline", case))
    exact = {
        "B": radius * end * height,
        "C": math.pi * radius**2 * height,
        "F": math.pi * height * (radius**2 + radius*end + end**2) / 3.,
        "S": math.pi * 4. * radius**3 / 3.,
        "E": math.pi * 4. * radius**3 * 1.2 * .8 / 3.,
        "T": math.pi * radius**2 * .75 * height,
        "U": math.pi * radius**2 * height,
        "H": 17. * (radius / 4.)**2 * height,
    }[kind]
    require(volume > 0. and abs(volume - exact) <= 1.5 * area * chord + 1e-9,
            ("volume", case, volume, exact, area, chord))
    require(sag <= chord + 1e-11, ("sag", case, sag, chord))
    return volume, sag / chord


def check_tensor_nodes(wire, evaluations, cpu):
    """Correlate original NVIDIA samples with the CPU mesh using the actual face order."""
    cursor = 0
    expected = iter(struct.iter_unpack("<9d", evaluations))
    interior, exact, peak = 0, 0, 0.

    def take():
        nonlocal cursor
        x, = struct.unpack_from("<Q", wire, cursor)
        cursor += 8
        return x

    for mesh in cpu:
        nodes = iter(mesh[1])
        for _ in range(take()):
            tensor = take()
            if tensor:
                pu, pv = take(), take()
                nu = take()
                cursor += 8 * nu
                nv = take()
                cursor += 8 * nv
                cursor += 16 + 32 * (nu - pu - 1) * (nv - pv - 1)
            else:
                cursor += 72
            cursor += 16
            reverse = take()
            count = take()
            cursor += 16 * count
            fixed = take()
            cursor += 24 * fixed
            n = take()
            cursor += 24 * n
            for k in range(count):
                v = next(nodes)
                if not tensor:
                    continue
                jet = next(expected)
                if k >= fixed:
                    interior += 1
                    exact += struct.pack("<3d", *v[:3]) == struct.pack("<3d", *jet[:3])
                    peak = max(peak, math.dist(v[:3], jet[:3]))
                normal = cross(jet[3:6], jet[6:])
                if math.hypot(*normal) > 1e-12:
                    cosine = dot(v[3:], normal) / math.hypot(*normal)
                    require(abs(cosine - (-1. if reverse else 1.)) < 1e-10, "NVIDIA orientation")
        require(next(nodes, None) is None, "unused CPU node")
        for _ in range(take()):
            faces = take()
            cursor += 8 * faces
            points = take()
            cursor += 24 * points
    require(cursor == len(wire) and next(expected, None) is None, "NVIDIA node mapping")
    require(exact == interior, ("NVIDIA interior nodes", exact, interior, peak))
    return interior, exact, peak


def main(args):
    totals = Counter()
    result = sha256()
    peak = [0., 0.]
    observed = 0.
    independent = Counter()
    ratios = Counter()
    for program, flags in ((args.local, ()), (args.native, ("--data",)), (args.smlib, ())):
        require(not call(program, b"", *flags), "empty batch")
    for batch in range(args.batches):
        cases = list(inputs("BCFSTUEH", batch))
        data = stream(cases)
        local = call(args.local, data)
        result.update(local)
        neutral = call(args.local, data, "--data")
        original = call(args.native, neutral, "--data")
        require(len(local) == len(original), "same-plan byte count")
        jets = call(args.local, data, "--jets")
        expected = call(args.smlib, call(args.local, data, "--tensors"))
        require(len(jets) == len(expected) and len(jets) % 72 == 0, "jet count")
        totals["NVIDIA tensor nodes"] += len(jets) // 72
        if jets != expected:
            for i, (u, v) in enumerate(zip(struct.iter_unpack("<9d", jets),
                                          struct.iter_unpack("<9d", expected))):
                require(u == v, ("NVIDIA point/derivatives", i, u, v))
            raise AssertionError("NVIDIA signed-zero difference")
        ours = list(read(local, len(cases)))
        references = list(read(original, len(cases)))
        interior, exact, error = check_tensor_nodes(neutral, expected, ours)
        totals["interior"] += interior
        totals["NVIDIA bit-identical interior"] += exact
        observed = max(observed, error)
        original_cases = list(inputs("BCFS", batch))
        native = list(read(call(args.native, stream(original_cases)), len(original_cases)))
        for number, (case, a, b) in enumerate(zip(cases, ours, references)):
            require(a[0] == b[0] and a[4] == b[4], ("topology", case))
            totals["plans"] += 1
            totals["nodes"] += len(a[1])
            totals["triangles"] += len(a[2])
            totals["edges"] += len(a[3])
            totals["fixed"] += a[0][3]
            for x, y in zip(a[1], b[1]):
                peak[0] = max(peak[0], math.dist(x[:3], y[:3]))
                peak[1] = max(peak[1], math.dist(x[3:], y[3:]))
                totals["bit-identical nodes"] += struct.pack("<6d", *x) == struct.pack("<6d", *y)
            require(max(peak) <= 1e-11, ("shared evaluation", case, peak))
            local_volume, ratio = inspect(a, case)
            ratios["local " + case[0]] = max(ratios["local " + case[0]], ratio)
            if number < len(native):
                c = native[number]
                reference_volume, ratio = inspect(c, case)
                ratios["native " + case[0]] = max(ratios["native " + case[0]], ratio)
                equal = (a[0], len(a[2]), len(a[3])) == (c[0], len(c[2]), len(c[3]))
                independent[case[0], equal, a[5] == c[5]] += 1
                if args.details or (batch == 0 and number % 8 == 0):
                    print(case[0], "native then local, faces/nodes/facets/edges/volume",
                          (c[0][0], len(c[1]), len(c[2]), len(c[3]), reference_volume),
                          (a[0][0], len(a[1]), len(a[2]), len(a[3]), local_volume))
        if args.save:
            args.save.mkdir(parents=True, exist_ok=True)
            for suffix, payload in (("input", data), ("local", local), ("reference", original)):
                (args.save / f"display-{batch}.{suffix}").write_bytes(payload)
    print(dict(totals))
    print("peak midpoint or centroid sag / chord", dict(ratios))
    print("shared plan max position, normal differences", peak)
    print("NVIDIA interior position maximum", observed)
    print("independent primitive (shape, same counts, same evaluated bytes)", sorted(independent.items()))
    print("local sha256", result.hexdigest())


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    for name in ("local", "native", "smlib"):
        cli.add_argument(name, type=Path)
    cli.add_argument("--save", type=Path)
    cli.add_argument("--batches", type=int, default=1)
    cli.add_argument("--details", action="store_true")
    main(cli.parse_args())
