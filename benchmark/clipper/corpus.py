"""Generate distinct, reproducible polygon families without external packages."""

import math
import random
import struct

FAMILIES = (
    "triangle", "quadrilateral", "convex", "concave", "star", "comb", "spiral",
    "annulus", "one-hole", "many-holes", "island", "island-hole", "recursive-islands",
    "touching", "shared-edge", "overlapping", "disjoint", "bowtie", "pentagram",
    "self-crossing", "sliver", "spikes", "collinear", "repeated", "zero-area",
    "large-coordinates", "coincident", "closed-seam", "open-lines", "tiny",
    "nested-star", "grid",
)


def rectangle(x, y, w, h):
    return [(x, y), (x+w, y), (x+w, y+h), (x, y+h)]


def radial(n, rx, ry, inner=1, phase=0):
    return [(round(rx*(inner if j%2 else 1)*math.cos(phase+j*math.tau/n)),
             round(ry*(inner if j%2 else 1)*math.sin(phase+j*math.tau/n)))
            for j in range(n)]


def key(paths):
    """Exact translation, direction, ring-order and cyclic-start invariant input key."""
    x0 = min(x for path in paths for x, _ in path)
    y0 = min(y for path in paths for _, y in path)

    def canonical(path):
        low = min(path)
        rotations = (seq[i:]+seq[:i] for seq in (path, path[::-1])
                     for i, p in enumerate(seq) if p == low)
        ordered = min(rotations)
        return struct.pack("<I", len(path))+b"".join(
            struct.pack("<qq", x-x0, y-y0) for x, y in ordered)

    return b"".join(sorted(map(canonical, paths)))


def subject(kind, rng):
    """Use independent dimensions, angles and numbers of vertices for each trial."""
    x, y = rng.randint(2000, 9000), rng.randint(2000, 9000)
    w, h = 2*x, 2*y
    outer = rectangle(-x, -y, w, h)
    n = 2*rng.randint(5, 48)
    phase = rng.random()
    if kind == "triangle":
        return [[(-x, y), (rng.randrange(-x, x), -y), (x, y)]]
    if kind == "quadrilateral":
        return [[(-x, -y), (x, -y//2), (x-1, y), (-x+1, y//3)]]
    if kind == "convex":
        return [radial(n, x, y, phase=phase)]
    if kind == "concave":
        return [[(-x, -y), (x, -y), (x, y), (0, y), (0, 0), (-x, 0)]]
    if kind == "star":
        return [radial(n, x, y, rng.uniform(.15, .7), phase)]
    if kind == "comb":
        return [[(-x, -y), (x, -y), (x, y)]+
                [(x-i*w//n, z) for i in range(1, n)
                 for z in ((y, 0) if i%2 else (0, y))]+[(-x, 0)]]
    if kind == "spiral":
        def coil(scale):
            return [(round((i+scale)*x*math.cos(i*.4)/n),
                     round((i+scale)*y*math.sin(i*.4)/n)) for i in range(n)]
        return [coil(2)+coil(5)[::-1]]
    if kind == "annulus":
        return [radial(n, x, y), radial(n, x//2, y//2)[::-1]]
    if kind == "many-holes":
        return [outer]+[rectangle(i*x//4, j*y//4, x//6, y//6)[::-1]
                        for i in range(-3, 4) for j in range(-3, 4)]
    if kind in ("one-hole", "island", "island-hole", "recursive-islands"):
        depth = {"one-hole": 2, "island": 3, "island-hole": 4}.get(kind, rng.randint(5, 50))
        return [rectangle(-a, -b, 2*a, 2*b)[::(-1)**i]
                for i in range(depth) for a, b in [(x-i*x//depth, y-i*y//depth)]]
    if kind == "touching":
        return [outer, rectangle(x, y, y, x)]
    if kind == "shared-edge":
        return [outer, rectangle(x, -y//2, y, y)]
    if kind == "overlapping":
        return [outer, rectangle(-x//2, -y//2, w, h)]
    if kind == "disjoint":
        return [outer, rectangle(x+3, -y, x, y), rectangle(-x, y+3, w, y)]
    if kind == "bowtie":
        return [[outer[i] for i in (0, 2, 1, 3)]]
    if kind == "pentagram":
        p = radial(5, x, y, phase=phase)
        return [[p[i] for i in (0, 2, 4, 1, 3)]]
    if kind == "self-crossing":
        return [[(rng.randint(-x, x), rng.randint(-y, y)) for _ in range(rng.randint(8, 32))]]
    if kind == "sliver":
        return [[(-x, 0), (x, 1), (x-y, 2)]]
    if kind == "spikes":
        return [outer[:2]+[(x+17, -y), (x, -y)]+outer[2:]]
    if kind == "collinear":
        return [[(-x+i*w//n, -y) for i in range(n)]+outer[1:]]
    if kind == "repeated":
        return [[a for a in outer for _ in range(rng.randint(2, 8))]]
    if kind == "zero-area":
        return [[(i*x, i*y) for i in range(-5, 5)]]
    if kind == "large-coordinates":
        return [rectangle(10**14-x, 10**14-y, w, h)]
    if kind == "coincident":
        return [outer, outer[::-1]]
    if kind == "closed-seam":
        return [outer+outer[:1]]
    if kind == "open-lines":
        return [outer]
    if kind == "tiny":
        return [outer, [(x+1, y), (x+2, y), (x+1, y+1)]]
    if kind == "nested-star":
        return [radial(n, x, y, .7), radial(n, x//2, y//2, .65)[::-1], radial(8, x//5, y//5)]
    if kind == "grid":
        return [rectangle(i*x, j*y, x, y) for i in range(-3, 3) for j in range(-3, 3)]
    raise ValueError(kind)


def generate(count, seed=0xC11F):
    rng = random.Random(seed)
    seen = set()
    for index in range(count):
        case, family = divmod(index, len(FAMILIES))
        name = FAMILIES[family]
        while True:
            a = subject(name, rng)
            signature = key(a)
            if signature not in seen:
                seen.add(signature)
                break
        op, rule = case%5, (case//5)%4
        if name == "open-lines":
            op = case%4
        x = 10**14 if name == "large-coordinates" else 0
        b = [rectangle(x-rng.randint(1, 4000), x-rng.randint(1, 4000),
                       rng.randint(3000, 9000), rng.randint(3000, 9000))]
        lines = [[(-8000, 0), (0, 8000), (8000, -4000)]] if name == "open-lines" else []
        if op != 4 and rule == 3:
            a, b = [p[::-1] for p in a], [p[::-1] for p in b]
        delta = rng.choice([-1, 1])*rng.randint(1, 70)
        yield f"{name}/{index}", op, rule, delta, 0, 0, a, b if op != 4 else [], lines
