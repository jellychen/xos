"""Compare two separately compiled programs on the same integer contours."""

from collections import Counter
import argparse
import math
import itertools
from corpus import FAMILIES, generate
import os
from pathlib import Path
import random
import re
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]
HERE = Path(__file__).resolve().parent
OPS = ["INTERSECTION", "UNION", "DIFFERENCE", "XOR", "OFFSET",
       "RECT_CLIP", "RECT_LINES", "MINKOWSKI_SUM", "MINKOWSKI_DIFF", "TRIANGULATE"]
RULES = ["EVENODD", "NONZERO", "POSITIVE", "NEGATIVE"]


def box(x, y, w, h):
    return [(x, y), (x+w, y), (x+w, y+h), (x, y+h)]


def ring(n, r, inner=None):
    def vertex(i):
        a = math.tau*i/n
        d = inner if i%2 and inner else r
        return round(d*math.cos(a)), round(d*math.sin(a))
    return [vertex(i) for i in range(n)]


def shapes():
    """Combine topology, orientation, degeneracy and rendering-specific fixtures."""
    outer = box(-100, -100, 200, 200)
    hole = box(-75, -75, 150, 150)[::-1]
    island = box(-45, -45, 90, 90)
    yield "triangle", [ring(3, 95)]
    yield "rectangle", [outer]
    yield "diamond", [ring(4, 90)]
    yield "pentagon", [ring(5, 93)]
    yield "hexagon", [ring(6, 95)]
    yield "convex", [ring(31, 98)]
    yield "concave", [[(0, 0), (70, 0), (70, 30), (30, 30), (30, 90), (0, 90)]]
    yield "star", [ring(16, 96, 38)]
    yield "pentagram", [[ring(5, 90)[i] for i in (0, 2, 4, 1, 3)]]
    yield "bowtie", [[(-80, -80), (80, 80), (-80, 80), (80, -80)]]
    yield "touch-point", [box(-50, -50, 50, 50), box(0, 0, 50, 50)]
    yield "shared-edge", [box(-50, -50, 50, 50), box(0, -50, 50, 50)]
    yield "overlap", [box(-50, -50, 80, 60), box(0, 0, 45, 60)]
    yield "collinear", [[(0, 0), (40, 0), (80, 0), (80, 80), (0, 80)]]
    yield "spike", [[(0, 0), (80, 0), (90, 0), (80, 0), (80, 80), (0, 80)]]
    yield "duplicates", [outer[:2]+outer[1:]+outer[:1]]
    yield "reverse", [outer[::-1]]
    yield "cancel", [outer, outer[::-1]]
    yield "disjoint", [box(-80, 0, 20, 30), box(40, 0, 20, 30)]
    yield "annulus", [ring(64, 100), ring(48, 60)[::-1]]
    yield "hole", [outer, hole]
    yield "holes", [outer, box(-80, -70, 40, 90)[::-1], box(10, -70, 60, 80)[::-1]]
    yield "island", [outer, hole, island]
    yield "island-hole", [outer, hole, island, box(-18, -18, 36, 36)[::-1]]
    yield "recursive-islands", [box(-r, -r, 2*r, 2*r)[::(-1)**i]
                                for i, r in enumerate(range(100, 0, -2))]
    yield "same-winding", [outer, island]
    yield "tangent-hole", [outer, [(0, -100), (-20, 0), (20, 0)]]
    yield "sliver", [[(0, 0), (10000, 1), (9999, 2)]]
    yield "degenerate", [[], [(1, 1)], [(0, 0), (1, 1)], [(0, 0), (1, 1), (2, 2)]]
    yield "large", [box(10**14, -10**14, 500, 600)]


def dense(count, seed=0xA4431):
    """High-intersection rings, independent star pairs and rectangular hole fields."""
    rng = random.Random(seed)
    for i in range(count):
        n = rng.choice([32, 64, 96, 128, 256, 384, 512])
        a = [ring(n, rng.randint(80000, 500000), rng.randint(25000, 79000))]
        b = [ring(n*5//8, rng.randint(100000, 450000), rng.randint(18000, 59000))]
        family = "dense-star"
        if i%3 == 1:
            family = "dense-cross"
            a = [[(rng.randrange(-50000, 50000), rng.randrange(-50000, 50000))
                  for _ in range(min(n, 110))]]
            b = [box(-27000, -21000, 52000, 38000)]
        elif i%3 == 2:
            family = "dense-holes"
            height = rng.randrange(2, 15)
            a = [box(-10000, -10000, 20000, 20000)] + [
                box(-9000+1100*(j%16), -9000+1100*(j//16),
                    rng.randint(400, 1000), rng.randint(400, 1000))[::-1]
                for j in range(16*height-1)]
            b = [box(rng.randint(-9700, -5000), rng.randint(-9000, -4000),
                     rng.randint(9000, 19000), rng.randint(9000, 19000))]
        op = (i//3)%5
        rule = rng.randrange(4 if op == 4 else 3)
        delta = rng.randint(-40, 45) or 1
        yield f"{family}/{i}", op, rule, delta, 0, 0, a, b if op != 4 else [], []


def official(directory):
    """Parse original text fixtures without linking the reference to the component."""
    for file in sorted(directory.glob("*.txt")):
        for case in file.read_text(encoding="utf-8-sig").split("CAPTION:")[1:]:
            a, b, lines = [], [], []
            target = None
            op, rule = 1, 1
            for raw in case.splitlines()[1:]:
                line = raw.strip()
                if line.startswith("CLIPTYPE:"):
                    op = OPS.index(line.split()[1])
                elif line.startswith("FILLRULE:"):
                    rule = RULES.index(line.split()[1])
                elif line in {"SUBJECTS", "CLIPS", "SUBJECTS_OPEN"}:
                    target = {"SUBJECTS": a, "CLIPS": b, "SUBJECTS_OPEN": lines}[line]
                elif line and target is not None and re.match(r"[-0-9]", line):
                    values = list(map(int, re.findall(r"-?\d+", line)))
                    target.append(list(zip(values[::2], values[1::2])))
            if op == 4:
                rule = 2
            yield file.stem+"-"+case.splitlines()[0].strip(), op, rule, 1, 0, 0, a, b, lines


def contacts():
    """Exercise the 13 interval relations on each axis against the interval [0, 12]."""
    intervals = ((-9, -3), (-6, 0), (-6, 5), (-6, 12), (-6, 17),
                 (0, 5), (0, 12), (0, 17), (3, 9), (3, 12), (3, 17),
                 (12, 17), (15, 20))
    for (left, right), (top, bottom) in itertools.product(intervals, repeat=2):
        name = f"contact/{left}_{top}_{right}_{bottom}"
        a = box(left, top, right-left, bottom-top)
        b = box(0, 0, 12, 12)
        for op, rule in itertools.product(range(4), repeat=2):
            # Reverse both inputs for negative winding so these cases exercise filled shapes.
            step = -1 if rule == 3 else 1
            yield name, op, rule, 0, 0, 0, [a[::step]], [b[::step]], []


def cases(source, count, smoke=False):
    mask = [box(-23, -31, 102, 75)]
    for name, shape in shapes():
        for op in range(4):
            for rule in range(4):
                yield "shape/"+name, op, rule, 0, 0, 0, shape, mask, []
    rng = random.Random(419)
    for i in range(count):
        x, y = rng.randint(-80, 80), rng.randint(-80, 80)
        if i%2:
            a = [box(x, y, rng.randrange(2, 140), rng.randrange(2, 140))]
            name = "boxes"
        else:
            a = [[(rng.randint(-100, 100), rng.randint(-100, 100)) for _ in range(9)]]
            name = "crossings"
        yield name+"/%d"%i, (i//2)%4, (i//8)%4, 0, 0, 0, a, mask, []
    offset_shapes = [mask, [ring(5, 100)], [ring(16, 100, 40)],
                     [ring(24, 100), ring(12, 40)[::-1]]]
    for index, shape in enumerate(offset_shapes):
        for join in range(4):
            for delta in (-8, -2, 2, 8, 20):
                yield f"offset/polygon-{index}", 4, join, delta, 0, 0, shape, [], []
    for end in range(1, 5):
        for join in range(4):
            yield "offset/stroke", 4, join, 9, end, 0, [[(0, 0), (50, 60), (90, 20)]], [], []
    if not smoke:
        for item in official(source/"Tests"):
            yield ("upstream/"+item[0], *item[1:])
    for name, shape in shapes():
        yield "window/"+name, 5, 0, 0, 0, 0, shape, mask, []
        yield "window-lines/"+name, 6, 0, 0, 0, 0, [], mask, shape
        if name in {"triangle", "rectangle", "pentagon", "concave", "star", "hole",
                    "holes", "island", "island-hole", "annulus", "recursive-islands"}:
            for refine in (0, 1):
                yield "triangulation/"+name, 9, 0, 0, refine, 0, shape, [], []
        if name in {"triangle", "rectangle", "pentagon", "concave", "star", "bowtie"}:
            for op in (7, 8):
                for closed in (0, 1):
                    yield "sweep/"+name, op, 0, 0, closed, 0, [ring(3, 12)], shape, []
    if smoke:
        yield from contacts()
        return
    for op in range(5):
        yield "timing/rect-"+OPS[op], op, 3 if op==4 else 1, 8, 0, 20000, [box(0, 0, 100, 100)], mask, []
    for op in range(5):
        yield "timing/star-"+OPS[op], op, 3 if op==4 else 1, 3, 0, 300, [ring(64, 5000, 3200)], [box(0, 0, 6000, 6000)], []


    # Also measure operations requiring the general arrangement engine.
    for name, subject, clip in [
        ("nonconvex", [ring(64, 5000, 3100)], [ring(40, 4100, 2450,)]),
        ("holes", [box(-4000, -4000, 8000, 8000), box(-2000, -2000, 4000, 4000)[::-1]],
         [box(-3000, -3000, 6000, 6000)]),
        ("self-cross", [[(-3200, -2400), (3200, 2400), (-3200, 2400), (3200, -2400)]],
         [box(-3000, -2100, 6000, 4200)]),
    ]:
        for op in range(5):
            yield "timing/"+name+"-"+OPS[op], op, 3 if op == 4 else 1, 3, 0, 120, subject, clip, []


def pack(paths):
    return " ".join([str(len(paths))]+[str(len(p))+" "+" ".join(f"{x} {y}" for x, y in p) for p in paths])


def unpack(answer):
    if answer.startswith("error"):
        return None
    values = iter(map(int, answer.split()[1:]))
    def read():
        return [tuple((next(values), next(values)) for _ in range(next(values)))
                for _ in range(next(values))]
    return read(), read()


def normalized(result):
    """Ignore ring seams and contour order only, retaining all vertices and winding."""
    def rotate(path):
        if not path:
            return path
        low = min(path)
        return min(path[i:]+path[:i] for i, p in enumerate(path) if p == low)
    return sorted(map(rotate, result[0])), sorted(result[1])


def build(work, source, reference, scalar=False):
    target = work/("original" if reference else "scalar" if scalar else "candidate")
    lib = source/"CPP/Clipper2Lib"
    flags = ["-DCLIPPER_REFERENCE", "-I"+str(lib/"include")] if reference else ["-I.", "-DXOS_CLIPPER_SIMD"]
    if scalar:
        flags = ["-I."]
    files = sorted((lib/"src").glob("*.cpp")) if reference else sorted((ROOT/"components/clipper").glob("*.cc"))
    subprocess.run([os.environ.get("CXX", "c++"), "-std=c++20", "-O3", "-DNDEBUG", *flags,
                    HERE/"driver.cc", *files, "-o", target], cwd=ROOT, check=True)
    return target


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("source", type=Path)
    parser.add_argument("--count", type=int)
    parser.add_argument("--smoke", action="store_true",
                        help="check fixed geometry and contact cases without timing or random inputs")
    parser.add_argument("--details", type=Path)
    parser.add_argument("--complex", type=int, default=0)
    parser.add_argument("--dense", type=int, default=0,
                        help="additional dense self-crossings, star pairs and hole fields")
    parser.add_argument("--seed", type=lambda s: int(s, 0), default=0xC11F,
                        help="seed for the distinct polygon corpus")
    parser.add_argument("--scalar", action="store_true", help="also check every result without SIMD")
    parser.add_argument("--failures", type=Path, help="write every mismatched fixture ID")
    args = parser.parse_args()
    source = args.source.resolve()
    if args.smoke and (args.count is not None or args.complex or args.dense):
        parser.error("--smoke cannot be combined with --count, --complex or --dense")
    if not args.smoke and not (source / "Tests" / "Polygons.txt").is_file():
        parser.error("provide a Clipper2 source root containing Tests/Polygons.txt")
    if args.count is None:
        args.count = 0 if args.smoke else 2000
    if min(args.count, args.complex, args.dense) < 0:
        parser.error("case counts must be nonnegative")
    stream = itertools.chain(cases(source, args.count, args.smoke),
                             generate(args.complex, args.seed), dense(args.dense))
    stats = {}
    failures = []
    mismatches = []
    speed = []
    vector_errors = 0
    with tempfile.TemporaryDirectory() as scratch:
        binaries = [build(Path(scratch), source, ref) for ref in (True, False)]
        if args.scalar:
            binaries.append(build(Path(scratch), source, False, scalar=True))
        while inputs := list(itertools.islice(stream, 512)):
            data = "".join(f"{op} {rule} {delta} {end} {count} {pack(a)} {pack(b)} {pack(lines)}\n"
                           for _, op, rule, delta, end, count, a, b, lines in inputs)
            outputs = [subprocess.run([binary], input=data, text=True, capture_output=True,
                                      check=True, timeout=120).stdout.splitlines() for binary in binaries]
            if args.scalar:
                vector_errors += sum(a.partition(" ")[2] != b.partition(" ")[2]
                                     for a, b in zip(outputs[1], outputs[2], strict=True))
            for case, ref, got in zip(inputs, *outputs[:2], strict=True):
                group, name = case[0].split("/", 1)
                a, b = unpack(ref), unpack(got)
                stat = stats.setdefault(group, Counter())
                stat["total"] += 1
                reason = None
                if a is None or b is None:
                    reason = "errors"
                    stat[reason] += 1
                elif a == b:
                    stat["exact"] += 1
                elif normalized(a) == normalized(b):
                    reason = "order"
                    stat[reason] += 1
                else:
                    reason = "different"
                    stat[reason] += 1
                if reason:
                    mismatches.append(f"{case[0]},{case[1]},{case[2]},{case[3]},{case[4]},{reason}")
                    if len(failures) < 2000:
                        failures.append(f"{case[:5]}\nreference {a}\ncandidate {b}\n")
                if group == "timing" and a is not None and b is not None:
                    base, local = float(ref.split()[0]), float(got.split()[0])
                    speed.append(a == b and base >= 10*local)
                    print(f"{name:24} {base:9.1f} / {local:9.1f} ns  {base/local:6.2f}x  exact={a==b}")
    for group, stat in stats.items():
        print(group, dict(stat))
    print("total", dict(sum(stats.values(), Counter())))
    if not args.smoke:
        print("complex", dict(sum((stats.get(k, Counter()) for k in FAMILIES), Counter())))
        if args.dense:
            print("dense", dict(sum((s for k, s in stats.items() if k.startswith("dense-")), Counter())))
        print("exact and at least 10x", sum(speed), "/", stats["timing"]["total"])
    if args.scalar:
        print("scalar vs SIMD mismatches", vector_errors)
    if args.failures:
        args.failures.write_text("case,op,rule,delta,end,reason\n"+ "".join(line + "\n" for line in mismatches))
    if args.details:
        args.details.write_text("".join(failures))
    return int(bool(mismatches or vector_errors or not all(speed)))


if __name__ == "__main__":
    raise SystemExit(main())
