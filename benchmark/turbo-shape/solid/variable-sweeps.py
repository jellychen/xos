"""Replay 1024 independent cubic, quadratic and linear laws on the split swept stock."""

import argparse
from collections import Counter
from concurrent.futures import ThreadPoolExecutor
import csv
import math
from pathlib import Path
from random import Random
import runpy
import subprocess

CHECK = runpy.run_path(str(Path(__file__).with_name("variable-check.py")))
SHAPE = (129, 17)


def generate(seed=0x5EED031):
    """Vary the degree, endpoint collapse, traversal, knot positions and transitions."""
    rng = Random(seed)
    for i in range(1024):
        kind = i // 128
        degree = (1, 2, 3, 3, 3, 2, 3, 3)[kind]
        inner = ([], [], [], [], [], [.5], [.25, .75], [.375, .5, .625])[kind]
        values = [rng.uniform(.75, 3.25) for _ in range(degree + len(inner) + 1)]
        if kind == 3:
            values[0 if i % 4 < 2 else -1] = 0.
        if kind == 4:
            values = [values[0] + (v - values[0]) * 1.e-5 for v in values]
        knots = [0.] * (degree + 1) + inner + [1.] * (degree + 1)
        yield ["C", degree, len(values), *values, *knots, i % 2]


def mirror(case):
    """Reverse controls and knots together with traversal. All knots are exactly dyadic."""
    split = 3 + case[2]
    return [*case[:3], *case[3:split][::-1], *(1.-k for k in case[split:-1][::-1]), 1-case[-1]]


def encode(batch):
    return "".join(" ".join(map(str, (i, *case))) + "\n" for i, case in batch)


def run(command, batch):
    """Isolate crashes and timeouts. Never count an aborted process as a refusal."""
    try:
        return CHECK["stream"](command, encode(batch))
    except (subprocess.TimeoutExpired, subprocess.CalledProcessError, ValueError) as error:
        if len(batch) == 1:
            return [[str(batch[0][0]), "driver-error", type(error).__name__]]
        mid = len(batch) // 2
        return run(command, batch[:mid]) + run(command, batch[mid:])


def winding(strips):
    """Check both triangle windings in (z,y-x), normalized to each strip orientation."""
    nu, nv = SHAPE
    flipped = 0
    backwards = 0.
    for strip in strips:
        transverse = [y - x for x, y, z in strip]
        height = [z for x, y, z in strip]
        mid = nu // 2 * nv
        sign = 1 if transverse[mid + nv - 1] > transverse[mid] else -1

        def reversed_triangle(a, b, c):
            area = ((height[b] - height[a]) * (transverse[c] - transverse[a]) -
                    (height[c] - height[a]) * (transverse[b] - transverse[a]))
            return sign * area < -1.e-12

        for u in range(nu-1):
            for v in range(nv):
                a = u * nv + v
                b = a + nv
                backwards = max(backwards, height[a] - height[b])
                if v + 1 < nv:
                    flipped += reversed_triangle(a, b, b+1)
                    flipped += reversed_triangle(a, b+1, a+1)
    return flipped, backwards


def compare(i, case, left, right):
    if int(left[0]) != i or int(right[0]) != i:
        raise ValueError(("identity", i))
    row = dict(id=i, group=i // 128, local=left[1], native=right[1], input=encode([(i, case)]).strip())
    if right[1] == "ok":
        # A local rejection must not hide a fold in the reference.
        native, samples = CHECK["chain_grid"](right[1:], SHAPE)
        row["native_flip"], row["native_back"] = winding(samples)
        width = SHAPE[1]
        row["native_join"] = CHECK["section_gap"](samples[0][-width:], samples[1][:width])
    if left[1] != "ok":
        row["result"] = "local_" + left[1]
        return row
    local, strips = CHECK["chain_grid"](left[1:], SHAPE)
    data = CHECK["solid"](local)
    expected = (11, 17, 8) if 0. in case[3:3 + case[2]] else (12, 18, 8)
    nv = SHAPE[1]
    row["join"] = CHECK["section_gap"](strips[0][-nv:], strips[1][:nv])
    row["local_flip"], row["local_back"] = winding(strips)
    if data[0] != expected or row["join"] != 0. or not 0. < data[2] < 8000.:
        raise ValueError(("invalid local result", row))
    if right[1] != "ok":
        row["result"] = "native_" + right[1]
        return row
    report = CHECK["inspect"](i, case, local, native)
    for key in ("result", "max_vertex", "area_error", "volume_error"):
        row[key] = report.get(key, "")
    for name, a, b in zip(("first", "second"), strips, samples, strict=True):
        def residual(reverse):
            errors = [math.dist(p, b[k + (nv-1-2*(k % nv) if reverse else 0)])
                      for k, p in enumerate(a)]
            return max(errors), max(max(errors[::nv]), max(errors[nv-1::nv]))
        row[name], rail = min(residual(False), residual(True))
        row["rail"] = max(row.get("rail", 0.), rail)
    return row


def check(args):
    option = "--caps" if getattr(args, "caps", False) else "--dense"
    if getattr(args, "projected", False):
        option = "--projected"
    if getattr(args, "bidirectional", False):
        option = "--bidirectional"
    if getattr(args, "sections", False):
        option = "--sections"

    def execute(batch):
        local = run([args.local, option], batch)
        reversed_cases = [(i, mirror(case)) for i, case in batch]
        reflected = run([args.local, option], reversed_cases)
        native = run([args.smlib, "--dense"], batch)
        rows = []
        for (i, case), a, b, r in zip(batch, local, native, reflected, strict=True):
            if a != r:
                raise ValueError(("reversal mismatch", i))
            rows.append(compare(i, case, a, b))
        return rows

    cases = list(enumerate(generate(args.seed)))
    if len(set(tuple(row[3:-1]) for _, row in cases)) != 1024:
        raise ValueError("duplicate laws")
    with ThreadPoolExecutor(args.jobs) as pool:
        batches = pool.map(execute, [cases[i:i+16] for i in range(0,len(cases),16)])
        rows = [r for batch in batches for r in batch]
    fields = ("id", "group", "local", "native", "result", "join", "native_join",
              "max_vertex", "area_error", "volume_error", "first", "second", "rail", "local_flip", "local_back",
              "native_flip", "native_back", "input")
    with args.output.open("w", newline="") as file:
        writer = csv.DictWriter(file, fieldnames=fields, lineterminator="\n")
        writer.writeheader()
        writer.writerows(rows)
    print("local", Counter(r["local"] for r in rows), "native", Counter(r["native"] for r in rows))
    print("comparison", Counter(r["result"] for r in rows))
    paired = [r for r in rows if "rail" in r]
    print("paired", len(paired), "rails", sum(r["rail"] <= 1.e-7 for r in paired),
          "both strips", sum(max(r["first"],r["second"]) <= 1.e-7 for r in paired),
          "native join > 1e-7", sum(r["native_join"] > 1.e-7 for r in paired))
    for side in ("local", "native"):
        print(side, "reversed projected triangles", sum(r.get(side+"_flip", 0) for r in rows),
              "affected", sum(r.get(side+"_flip", 0) > 0 for r in rows),
              "backwards", sum(r.get(side+"_back", 0.) > 1.e-9 for r in rows))
    if any("driver-error" in (r["local"], r["native"]) for r in rows):
        raise SystemExit("A test process failed")
    rejected = [r["id"] for r in rows if r["local"] != "ok"]
    reversed_ids = [r["id"] for r in rows if r["local"] == "ok"
                    and (r["local_flip"] or r["local_back"] > 1.e-9)]
    if rejected or reversed_ids:
        raise SystemExit(f"Local refusals {rejected}, reversed or backwards patches {reversed_ids}")
    if args.strict and any(r["result"] != "within_tolerance" or
                           max(r["first"], r["second"]) > 1.e-7 for r in rows):
        raise SystemExit("Full swept solids differ from SMLib")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("local", "smlib", "output"):
        parser.add_argument(name, type=Path)
    parser.add_argument("--seed", type=lambda value: int(value, 0), default=0x5EED031,
                        help="Reproducible radius law seed. Use 0x5EED032 for the holdout.")
    parser.add_argument("--jobs", type=int, default=3)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--sections", action="store_true", help="Measure independent section sizes before fitting.")
    mode.add_argument("--bidirectional", action="store_true", help="Project after cumulative trace reversal.")
    mode.add_argument("--projected", action="store_true", help="Project the spatial trims and integrate in UV.")
    mode.add_argument("--caps", action="store_true", help="Use independently traced terminal caps.")
    parser.add_argument("--strict", action="store_true")
    check(parser.parse_args())
