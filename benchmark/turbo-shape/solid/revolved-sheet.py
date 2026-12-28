"""Compare raw rotation primitives, including face loops and the original vertex order."""

import argparse
from collections import Counter
import hashlib
from itertools import islice
import json
import math
from pathlib import Path
import random
import runpy
from statistics import median
import subprocess


linear = runpy.run_path(str(Path(__file__).with_name("swept-sheet.py")))
bits, decode, compare = (linear[key] for key in ("bits", "decode", "compare"))


def request(rows, axis, angle):
    record = [len(rows), axis, bits(0.), bits(angle)]
    for row in rows:
        record.append(len(row))
        for p in row:
            record.extend(map(bits, p))
            if len(p) == 2:
                record.append(bits(1.))
    return (" ".join(map(str, record)) + "\n").encode()


def cases(count):
    rng = random.Random(48662)
    for i in range(count):
        x, y, d, h = [rng.randint(16, 80) / 8. for _ in range(4)]
        a, b = (x, y), (x+d, y+h)
        c, e = (b[0], y), (x, b[1])
        groups = {
            "cylinder": [[a, c]],
            "frustum": [[a, b]],
            "first_pole": [[(x, 0.), b]],
            "last_pole": [[a, (x+d, 0.)]],
            "radial": [[a, e]],
            "conic": [[a, (x+d/2., y+2*h, .5), c]],
            "cubic": [[a, (x+d/4., y+h/2.), (x+3*d/4., y+h), c]],
            "two_lines": [[a, b], [b, (x+2*d, y+.5*h)]],
            "closed": [[a, c], [c, b], [b, e], [e, a]],
        }
        k = i // len(groups)
        name = list(groups)[i % len(groups)]
        angle = [90., 180., 270., 360., rng.uniform(2., 355.)][k % 5]
        angle *= -1. if k // 5 % 2 else 1.
        yield name + ("_full" if abs(angle) == 360. else ""), request(
            groups[name], k // 10 % 6, math.radians(angle))


def run(binary, data):
    output = subprocess.check_output([binary, "--revolve"], input=data, timeout=120)
    return [line.rsplit(b" ", 1) for line in output.splitlines()]


def faces(decoded):
    """Keep point order and homogeneous weights, including the two uses of a seam."""
    top, net, points = decoded
    i, j, k = 5, 0, 0
    result = []
    for _ in range(top[2]):
        u, v, loops = top[i:i+3]
        i += 3
        edges = []
        for _ in range(loops):
            n = top[i]
            edges.extend(top[i+1:i+1+n])
            i += n + 1
        end = j + u*v*4
        last = k + len(edges)*4
        result.append((u, v, net[j:end], points[k:last], edges))
        j, k = end, last
    if (i, j, k) != tuple(map(len, decoded)):
        raise ValueError("incomplete face stream")
    return result


def radial_error(pair, plane, axis):
    """The full reference annulus has two circular trims on a plane, not a 9-column net."""
    component = axis % 3
    def measures(coords):
        p = [linear["value"](n) for n in coords]
        return p[component] / p[3], math.hypot(p[(component+1)%3], p[(component+2)%3]) / p[3]

    x, y = [measures(plane[3][i:i+4]) for i in (0, 4)]
    peak = abs(x[0] - y[0])
    for i in range(0, 16, 4):
        peak = max(peak, abs(measures(plane[2][i:i+4])[0] - x[0]))
    radii = sorted((x[1], y[1]))
    for u, v, poles, _, _ in pair:
        if (u, v) != (5, 2):
            raise ValueError("expected two half annuli")
        for i in range(0, 5, 2):
            a, b = [measures(poles[j:j+4]) for j in (4*i, 20+4*i)]
            peak = max(peak, abs(a[0]-x[0]), abs(b[0]-x[0]),
                       abs(min(a[1], b[1])-radii[0]), abs(max(a[1], b[1])-radii[1]))
    return peak


def periodic(a, b, axis):
    """Independently compare the two half nets, without counting them as identical topology."""
    if a[0][1] != b[0][1] or a[0][2] != 2*b[0][2]:
        raise ValueError("unexpected periodic face count")
    halves = faces(a)
    plane_error = pole_error = 0.
    seams = planes = 0
    for i, face in enumerate(faces(b)):
        pair = halves[2*i:2*i+2]
        if any(len(set(f[4])) != len(f[4]) for f in pair):
            raise ValueError("same-face edge in native loop")
        u, v, net, _, uses = face
        if (u, v) == (2, 2):
            planes += 1
            plane_error = max(plane_error, radial_error(pair, face, axis))
            continue
        if max(u, v) != 9 or len(uses) == len(set(uses)):
            raise ValueError("unknown periodic chart")
        seams += 1
        for part, (width, height, poles, _, _) in enumerate(pair):
            if width != 5 or height != min(u, v):
                raise ValueError("missing half chart")
            for y in range(height):
                for x in range(width):
                    angle = x + 4*part
                    k = 4*(angle + u*y if u == 9 else y + u*angle)
                    h = 4*(x + width*y)
                    pole_error = max(pole_error, compare(net[k:k+4], poles[h:h+4]))
    return seams, planes, pole_error, plane_error


def contacts(args):
    """Preserve complete records for folded meridians, pinch points and an almost closed sweep."""
    fixtures = {
        "cross_axis": [[(1., 2.), (3., -1.)]],
        "touch_axis": [[(0., 2.), (2., -2., 1.), (4., 2.)]],
        "duplicate": [[(0., 2.), (1., 3.)], [(1., 3.), (0., 2.)]],
        "fold": [[(0., 2.), (6., 2.)], [(6., 2.), (4., 2.)]],
        "near_closure": [[(0., 2.), (2., 2.)]],
    }
    result = {}
    for name, rows in fixtures.items():
        angles = [math.tau - 1.e-5] if name == "near_closure" else [1.5, math.tau]
        for a in angles:
            payload = request(rows, 0, a)
            serial, parallel, reference = (run(f, payload)[0][0] for f in (
                args.serial, args.parallel, args.smlib))
            if serial != b"0" or serial != parallel:
                raise ValueError(f"unsafe rotational sheet for {name}")
            key = name + ("_full" if a == math.tau else "")
            result[key] = dict(input=payload.decode().strip(), serial=serial.decode(),
                               smlib=reference.decode(), accepted=bool(decode(reference)[0][0]))
    return result


def check(args):
    data = cases(args.count)
    hashes = {k: hashlib.sha256() for k in ("input", "serial", "parallel", "smlib")}
    samples = {k: [] for k in ("serial", "parallel", "smlib")}
    modes = list(samples)
    groups, examples = {}, {}
    peaks = dict(poles=0., vertices=0., split_poles=0., annulus=0.)
    total = 0
    worst = {}
    while batch := list(islice(data, 512)):
        payload = b"".join(r for _, r in batch)
        hashes["input"].update(payload)
        rows = {}
        for name in modes:
            rows[name] = run(getattr(args, name), payload)
            hashes[name].update(b"".join(row+b"\n" for row, _ in rows[name]))
        modes = modes[1:] + modes[:1]
        for n, ((kind, source), (x, t), (parallel, p), (y, u)) in enumerate(zip(
                batch, rows["serial"], rows["parallel"], rows["smlib"], strict=True)):
            if x != parallel:
                raise ValueError(f"parallel discrepancy at {total+n}")
            group = groups.setdefault(kind, Counter())
            group["rows"] += 1
            a, b = decode(x), decode(y)
            if any(not math.isfinite(linear["value"](v)) for r in (a, b)
                   for field in r[1:] for v in field):
                raise ValueError("nonfinite value")
            category = "different"
            if a[0] == b[0] == [0]:
                category = "both_rejected"
            elif kind.endswith("_full") and a[0][0] and b[0][0]:
                seams, planes, err, plane = periodic(a, b, int(source.split()[1]))
                peaks["split_poles"] = max(peaks["split_poles"], err)
                peaks["annulus"] = max(peaks["annulus"], plane)
                group["reference_seams"] += seams
                group["reference_annuli"] += planes
                if max(err, plane) <= 1.e-12:
                    category = "split_topology"
            elif a[0] == b[0]:
                controls, vertices = compare(a[1], b[1]), compare(a[2], b[2])
                peaks["poles"] = max(peaks["poles"], controls)
                peaks["vertices"] = max(peaks["vertices"], vertices)
                error = max(controls, vertices)
                if error > worst.get("error", 0.):
                    worst = dict(index=total+n, family=kind, error=error,
                                 input=source.decode().strip(), serial=x.decode(), smlib=y.decode())
                if error <= 1.e-9:
                    category = "exact" if x == y else ("within_1e-12" if error <= 1.e-12 else "within_1e-9")
                    for k, time in zip(samples, (t, p, u)):
                        samples[k].append(int(time))
            group[category] += 1
            if category != "exact":
                examples.setdefault(kind+"_"+category, dict(
                    index=total+n, input=source.decode().strip(), serial=x.decode(), smlib=y.decode()))
        total += len(batch)
    totals = sum(groups.values(), Counter())
    report = dict(groups=groups, totals=totals, peaks=peaks, examples=examples,
                  worst=worst, contacts=contacts(args),
                  sha256={k: h.hexdigest() for k, h in hashes.items()})
    args.output.write_text(json.dumps(report, indent=2, sort_keys=True)+"\n")
    if args.timing:
        stats = {name: dict(accepted=len(ns), median_ns=median(ns)) for name, ns in samples.items()}
        args.timing.write_text(json.dumps(stats, indent=2, sort_keys=True)+"\n")
    print(totals, peaks)
    if total != args.count or totals["different"]:
        raise SystemExit("inspect mismatched rotation primitives")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("serial", "parallel", "smlib", "output"):
        parser.add_argument(key, type=Path)
    parser.add_argument("--count", type=int, default=100440)
    parser.add_argument("--timing", type=Path)
    options = parser.parse_args()
    if options.count < 540:
        parser.error("include each angular interval and signed frame")
    check(options)
