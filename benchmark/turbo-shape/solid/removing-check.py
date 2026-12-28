"""Compare the NVIDIA standard executive and the SolidCore deletion extension separately."""

import argparse
import csv
import math
import struct
import subprocess
from collections import Counter
from pathlib import Path


def cases():
    """All twelve leading edges, both transverse directions, and the four upstream turn rules."""
    for axis in range(3):
        for small in ((axis + 1) % 3, (axis + 2) % 3):
            high = 3 - axis - small
            for corner in range(4):
                for turn in range(4):
                    for variant in range(4):
                        size = [0.] * 3
                        size[axis] = 40 + axis * 3 + turn
                        size[small] = 8 + small + corner + variant
                        size[high] = 25 + high + turn
                        radius = (size[small] + .125, size[small] + 2., size[high] - .5, size[high])[variant]
                        lead = [0.] * 3
                        lead[axis] = size[axis] / 2
                        lead[small] = size[small] if corner & 1 else 0.
                        lead[high] = size[high] if corner & 2 else 0.
                        first, last = lead[:], lead[:]
                        first[axis], last[axis] = 0., size[axis]
                        first[small] = last[small] = size[small] / 2
                        picks = ([lead, first], [last, lead], [first, lead, last], [last, first, lead])
                        chosen = picks[(turn + variant + corner) % 4]
                        yield [*size, radius, turn, len(chosen), *(x for pick in chosen for x in pick)]
    for radius in (14.99, 15., 15.000001, 15.0001, 17., 25., 26.):
        for count in (1, 2, 3):
            yield [40, 15, 25, radius, 0, count, *[20, 0, 0, 0, 7.5, 0, 40, 7.5, 0][:3 * count]]

    for w in (8., 15., 65., 150.):
        for extra in (3.e-5, 4.9e-5, 5.e-5, 5.1e-5, 6.e-5):
            yield [3*w, w, 2*w, w+extra, 0, 3, 1.5*w, 0, 0, 0, .5*w, 0, 3*w, .5*w, 0]
    for radius in (15.005, 15.010, 15.012, 15.013, 15.014, 15.016, 15.0173, 15.0174, 15.025):
        yield [40, 15, 25, radius, 0, 1, 20, 0, 0]


def execute(command, data):
    """Use separate processes so a native operation never sees the local output."""
    return subprocess.run(command, input=data, text=True, check=True, stdout=subprocess.PIPE).stdout


def parse(line, index, count, native):
    """Reject incomplete, reordered, invalid or non-finite reference records."""
    row = line.split()
    if int(row[0]) != index:
        raise ValueError(f"out of order at {index}")
    if row[1] == "refused":
        if len(row) != (3 if native else 2):
            raise ValueError(line)
        return {"state": row[2] if native else "refused"}
    if row[1:3] != ["ok", "true"]:
        raise ValueError(line)
    v, e, f = map(int, row[3:6])
    area, volume = map(float, row[6:8])
    flags = row[8]
    coords = list(map(float, row[9:]))
    if v - e + f != 2 or min(v, e, f, area, volume) <= 0 or len(coords) != 3 * v:
        raise ValueError(line)
    if not all(map(math.isfinite, [*coords, area, volume])):
        raise ValueError(line)
    if native and flags != "unknown":
        raise ValueError(line)
    if not native and (len(flags) != count or set(flags) - set("01")):
        raise ValueError(line)
    return dict(state="ok", counts=f"{v}/{e}/{f}", area=area, volume=volume, dropped=flags,
                vertices=[coords[k:k+3] for k in range(0, len(coords), 3)])


def compare(a, b, native):
    """Match vertices one-to-one and classify exact binary64 agreement separately."""
    if b["state"] != "ok":
        return dict(result="reference-refused" if a["state"] == "ok" else "both-refused")
    if a["state"] != "ok":
        return dict(result="local-refused")
    if a["counts"] != b["counts"]:
        return dict(result="topology")
    if not native and a["dropped"] != b["dropped"]:
        return dict(result="deletions")
    remaining = b["vertices"][:]
    worst = 0.
    exact = True
    for p in a["vertices"]:
        q = min(remaining, key=lambda x: math.dist(x, p))
        remaining.remove(q)
        worst = max(worst, math.dist(p, q))
        exact &= struct.pack(">ddd", *p) == struct.pack(">ddd", *q)
    da = abs(a["area"] - b["area"])
    dv = abs(a["volume"] - b["volume"])
    exact &= da == dv == 0.
    result = "exact" if exact else "within" if worst <= 1.e-8 and max(da, dv) <= 1.e-7 else "different"
    return dict(result=result, vertex_max=worst, area_error=da, volume_error=dv)


def summarize(inputs, local, native, core, output):
    """Keep both reference decisions and every discrepancy in the CSV."""
    streams = [x.splitlines() for x in (local, native, core)]
    if any(len(x) != len(inputs) for x in streams):
        raise ValueError("stream length")
    report = []
    for i, row in enumerate(inputs):
        records = [parse(lines[i], i, row[5], k == 1) for k, lines in enumerate(streams)]
        item = dict(case_id=i, input=" ".join(map(str, row)))
        for name, record in zip(("local", "smlib", "solidcore"), records):
            if name != "local":
                record.update(compare(records[0], record, name == "smlib"))
            for key, value in record.items():
                if key != "vertices":
                    item[f"{name}_{key}"] = value
        report.append(item)
    fields = ["case_id", "input"]
    for name in ("local", "smlib", "solidcore"):
        keys = ["state", "counts", "area", "volume", "dropped"]
        if name != "local":
            keys.extend(("result", "vertex_max", "area_error", "volume_error"))
        fields.extend(f"{name}_{key}" for key in keys)
    if output:
        with output.open("w", newline="") as fp:
            writer = csv.DictWriter(fp, fields, lineterminator="\n")
            writer.writeheader()
            writer.writerows(report)
    print("rows", len(report), "nonempty deletions", sum("1" in r.get("local_dropped", "") for r in report))
    for key in ("smlib_result", "solidcore_result"):
        print(key, dict(Counter(r[key] for r in report)))
        for r in report:
            if r[key] not in ("exact", "within", "both-refused", "reference-refused"):
                print(key, r["case_id"], r[key])
    return report


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("local", type=Path)
    parser.add_argument("--smlib", type=Path, help="standard SmFilletExecutive driver")
    parser.add_argument("--solidcore", type=Path, help="WR-634 SolidCore driver")
    parser.add_argument("--reuse", type=Path, help="prefix of previously generated .in/.nv/.ref streams")
    parser.add_argument("--csv", type=Path)
    parser.add_argument("--strict", action="store_true", help="fail on any reference divergence")
    args = parser.parse_args()
    inputs = list(cases())
    data = "".join(" ".join(map(str, (i, *row))) + "\n" for i, row in enumerate(inputs))
    subprocess.run([args.local.resolve()], check=True)
    local = execute([args.local.resolve(), "--compare"], data)
    if args.reuse:
        if args.smlib or args.solidcore:
            parser.error("use --reuse alone")
        if Path(str(args.reuse) + ".in").read_text() != data:
            raise ValueError("cached input differs")
        nv, core = (Path(str(args.reuse) + suffix).read_text() for suffix in (".nv", ".ref"))
    else:
        if not args.smlib or not args.solidcore:
            parser.error("provide --smlib and --solidcore or --reuse")
        nv = execute([args.smlib.resolve()], data)
        core = execute([args.solidcore.resolve()], data)
    report = summarize(inputs, local, nv, core, args.csv)
    if args.strict and any(row[key] not in ("exact", "within", "both-refused")
                           for row in report for key in ("smlib_result", "solidcore_result")):
        raise SystemExit(1)


if __name__ == "__main__":
    main()
