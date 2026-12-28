"""Differential verification of uncapped loft walls, including unsimplified directed loops."""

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

common = runpy.run_path(str(Path(__file__).with_name("swept-sheet.py")))
bits, value, decode = (common[k] for k in ("bits", "value", "decode"))


def record(chains, axis, degree):
    fields = [len(chains), axis, degree]
    for z, chain in chains:
        fields.extend([len(chain), bits(z)])
    for _, chain in chains:
        for piece in chain:
            fields.append(len(piece))
            for pole in piece:
                fields.extend(map(bits, pole if len(pole) == 3 else (*pole, 1.)))
    return (" ".join(map(str, fields))+"\n").encode()


def contour(kind, x, y, w, h):
    a, b, c, d = (x, y), (x+w, y), (x+w, y+h), (x, y+h)
    if kind == "line":
        return [[a, b]]
    if kind == "corner":
        return [[a, b], [b, c]]
    if kind == "straight":
        return [[a, b], [b, (x+2*w, y)]]
    if kind == "box":
        return [[a, b], [b, c], [c, d], [d, a]]
    if kind == "reverse":
        return [[a, d], [d, c], [c, b], [b, a]]
    if kind == "conic":
        return [[a, (x+w*.5, y+h, .75), b]]
    if kind == "mixed":
        return [[a, b], [b, (x+w*1.25, y+h*.5, .75), c]]
    if kind == "cubic":
        return [[a, (x+w*.25, y+h), (x+w*.75, y-h), b]]
    if kind == "circle":
        return [[(x, y, w)]]
    if kind == "cross":
        return [[a, c], [c, b], [b, d]]
    raise ValueError(kind)


def replay(binary, payload):
    raw = subprocess.check_output([binary, "--loft"], input=payload, timeout=180).splitlines()
    return [(r, int(t)) for r, t in (row.rsplit(b' ', 1) for row in raw)]


def rows(count):
    rng = random.Random(789605)
    groups = ("line", "corner", "straight", "box", "reverse", "conic", "mixed", "cubic")
    for i in range(count):
        kind = groups[i % len(groups)]
        axis = (i // len(groups)) % 6
        degree = 1 + (i // 48) % 3
        count_levels = rng.randint(2, 8)
        x, y, z = (rng.uniform(-20., 20.) for _ in range(3))
        w, h = rng.uniform(2., 10.), rng.uniform(2., 10.)
        levels = []
        for j in range(count_levels):
            z += rng.uniform(2., 4.)
            x += rng.uniform(-.125, .125)
            y += rng.uniform(-.125, .125)
            w *= rng.uniform(.98, 1.02)
            h *= rng.uniform(.98, 1.02)
            levels.append((z, contour(kind, x, y, w, h)))
        yield kind, record(levels, axis, degree)


def special(args):
    cases = {}
    for name in ("circle", "cross", "retrace", "backtrack", "fold", "pinch"):
        levels = []
        for j, z in enumerate((0., 2., 4.)):
            chain = contour(name if name in ("cross", "circle") else "line", 0., 0., 4., 2.)
            if name == "retrace":
                chain.append([(4., 0.), (1., 0.)])
            if name == "backtrack" and j == 2:
                z = 1.
            if name == "fold" and j == 1:
                chain[0].reverse()
            if name == "pinch":
                chain = [[(0., 0.), (4., 0.)], [(4., 0.), (4., 2.)],
                         [(4., 2.), (2., 0.)]]
            levels.append((z, chain))
        payload = record(levels, 0, 2)
        result = {key: replay(getattr(args, key), payload)[0][0].decode()
                  for key in ("serial", "parallel", "smlib")}
        if result["parallel"] != result["serial"]:
            raise ValueError(f"parallel mismatch on {name}")
        if name == "circle":
            if list(map(int, result["serial"].split()[:5])) != [1, 1, 4, 12, 8]:
                raise ValueError("same-face seam or missing periodic wall")
        elif result["serial"] != "0":
            raise ValueError(f"unsafe wall accepted on {name}")
        cases[name] = dict(input=payload.decode(), **result)
    return cases


def run(args):
    stream = rows(args.count)
    names = ["smlib", "serial", "parallel"]
    hashes = {k: hashlib.sha256() for k in [*names, "input"]}
    stats = {k: [] for k in names}
    groups, examples = {}, {}
    total = 0
    while block := list(islice(stream, 256)):
        payload = b"".join(row for _, row in block)
        hashes["input"].update(payload)
        results = {key: replay(getattr(args, key), payload) for key in names}
        for key in names:
            if len(results[key]) != len(block):
                raise ValueError(f"incomplete response at {total}")
            for raw, _ in results[key]:
                hashes[key].update(raw+b"\n")
        names = names[1:]+names[:1]
        for j, (kind, row) in enumerate(block):
            if total and total % 10000 == 0:
                print(f"{total} lofts compared", flush=True)
            original, tested, other = (results[k][j][0] for k in ("smlib", "serial", "parallel"))
            if tested != other:
                raise ValueError(f"parallel mismatch at {total}")
            group = groups.setdefault(kind, Counter())
            group["rows"] += 1
            target, local = decode(original, True), decode(tested, True)
            group["reference_ok"] += target[0][0]
            group["native_ok"] += local[0][0]
            reason = ""
            if tested == original:
                group["exact"] += 1
                if target[0][0]:
                    for key, items in results.items():
                        stats[key].append(items[j][1])
            elif target[0] != local[0]:
                reason = "status" if target[0][0] != local[0][0] else "topology"
            else:
                reason = "numeric"
                for index, field in enumerate(("controls", "vertices", "knots"), start=1):
                    delta = common["compare"](target[index], local[index])
                    group[field] += int(target[index] != local[index])
                    group["max_"+field] = max(group["max_"+field], delta)
                    if delta > 1.e-10:
                        reason = "outside"
            if reason:
                group[reason] += 1
                key = f"{kind}-{reason}"
                if key not in examples:
                    examples[key] = dict(index=total, input=row.decode(), smlib=original.decode(),
                                         native=tested.decode())
            total += 1
    report = dict(rows=total, groups=groups, examples=examples, special=special(args),
                  sha256={k: d.hexdigest() for k, d in hashes.items()})
    args.output.write_text(json.dumps(report, sort_keys=True, indent=2)+"\n")
    if args.timing:
        summary = {}
        for k, samples in stats.items():
            samples.sort()
            summary[k] = dict(exact_accepted=len(samples), median_ns=median(samples),
                              p95_ns=samples[math.ceil(len(samples)*.95)-1])
        args.timing.write_text(json.dumps(summary, sort_keys=True, indent=2)+"\n")
    print(total, sum(s["exact"] for s in groups.values()), "rows and exact matches")
    if total != args.count or any(s["status"]+s["outside"]+s["topology"] for s in groups.values()):
        raise SystemExit("Inspect loft discrepancy")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("serial", "parallel", "smlib", "output"):
        parser.add_argument(key, type=Path)
    parser.add_argument("--count", type=int, default=100000)
    parser.add_argument("--timing", type=Path)
    run(parser.parse_args())
