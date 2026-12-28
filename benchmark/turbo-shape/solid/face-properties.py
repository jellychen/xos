"""Replay native fillet surfaces, then compare every zero-thickness face property selection."""

import argparse
from collections import Counter
from concurrent.futures import ThreadPoolExecutor
import json
import math
from pathlib import Path
import runpy

import mitres
import radii


ROOT = Path(__file__).resolve().parent
CHARTS = runpy.run_path(str(ROOT / "mitre-charts.py"))
FIELDS = (1, 8) + (2,)*3 + (4,)*9 + (16,)*3 + (32,)*9


def inspect_support(record):
    """Measure clamped UV endpoint gaps independently of the local closure predicate."""
    stream = iter(record.split())
    key = int(next(stream))
    faces = {}

    def take(n):
        values = tuple(float(next(stream)) for _ in range(n))
        if not all(map(math.isfinite, values)):
            raise ValueError(("nonfinite input", key))
        return values

    for _ in range(2):
        size = int(next(stream))
        reverse, minimum, estimate, distance = take(4)
        if (size not in (4, 5) or size in faces or reverse not in (0., 1.) or
                estimate <= 0. or distance < 0.):
            raise ValueError(("invalid face", key, size))
        take(10)
        net = take(24)
        axis = max(range(3), key=lambda i: abs(net[i]-net[i+12]))
        ends = []
        for _ in range(size):
            degree, count = int(next(stream)), int(next(stream))
            knots, poles = take(count + degree + 1), take(4*count)
            if (not 0 < degree < count or knots[0] >= knots[-1] or
                    knots[0] != knots[degree] or knots[-1] != knots[count] or
                    any(w != 1. for w in poles[3::4])):
                raise ValueError(("expected clamped polynomial trim", key, size))
            ends.append((poles[:2], poles[-4:-2]))
        gaps = [abs(a-b) for left, right in zip(ends, ends[1:]+ends[:1])
                for a, b in zip(left[1], right[0]) if abs(a-b) > 1.e-12*(1.+max(abs(a), abs(b)))]
        faces[size] = ("xyz"[axis], max(gaps, default=0.))
    if next(stream, None) is not None:
        raise ValueError(("trailing input", key))
    return key, faces


def results(record, key, groups):
    """Require both faces in each record, full field counts and zero unrequested outputs."""
    stream = iter(record.split())
    if int(next(stream)) != key:
        raise ValueError(("wrong result id", key))
    faces = {}
    for _ in range(2):
        size = int(next(stream))
        if size not in (4, 5) or size in faces:
            raise ValueError(("wrong result face", key, size))
        values = {}
        for mask in range(66) if groups else (63,):
            if groups and int(next(stream)) != mask:
                raise ValueError(("out of order", key, size, mask))
            ok = int(next(stream))
            if ok not in (0, 1) or (ok and not 1 <= mask <= 63):
                raise ValueError(("invalid status", key, size, mask))
            result = tuple(float(next(stream)) for _ in FIELDS) if ok else ()
            if ok and any(not math.isfinite(x) or (not (flag & mask) and x != 0.)
                          for x, flag in zip(result, FIELDS, strict=True)):
                raise ValueError(("nonfinite or unselected field", key, size, mask))
            values[mask] = result
        faces[size] = values
    if next(stream, None) is not None:
        raise ValueError(("trailing output", key))
    return faces


def compare(rows, data, quick=False):
    """Keep refusal differences distinct from integration errors and prior geometry errors."""
    previous = json.loads((ROOT / "results/release/mitre-trace-charts.json").read_bytes())
    hashes = {name: mitres.digest(lines) for name, lines in data.items()}
    hashes["inputs"] = mitres.digest(row[1] for row in rows)
    if not quick and (hashes["inputs"] != previous["hashes"]["inputs"] or
                      hashes["charts"] != previous["hashes"]["smlib"]):
        raise ValueError("the original charts or their inputs changed")
    for suffix in ("", "_groups"):
        if data["serial"+suffix] != data["tbb"+suffix]:
            raise ValueError("inconsistent scheduler results")
    counts, axes = Counter(), Counter()
    refused = {}
    columns = ("supports", "charts", "serial", "groups", "serial_groups")
    for row, support, chart, single, flags, selected in zip(
            rows, *(data[name] for name in columns), strict=True):
        key, faces = inspect_support(support)
        index, native = CHARTS["decode"](chart)
        if key != int(row[1].split()[0]) or key != index:
            raise ValueError(("input order", key))
        full = results(single, key, False)
        expected = results(flags, key, True)
        actual = results(selected, key, True)
        for size, (axis, gap) in faces.items():
            tag = f"{key}/{size}"
            failed = previous["failed"].get(tag, [])
            if failed == ["integrals"]:
                axes[axis] += 1
            if (not mitres.identical(native[size]["integrals"], expected[size][63]) or
                    not mitres.identical(full[size][63], actual[size][63])):
                raise ValueError(("different all-fields result", tag))
            if gap:
                refused[tag] = gap
            for mask, target in expected[size].items():
                local = actual[size][mask]
                if mask in (0, 64, 65):
                    counts["invalid_both"] += 1
                    continue
                if not target or bool(local) == bool(gap):
                    raise ValueError(("unexpected refusal or invalid loop accepted", tag, mask))
                if not local:
                    counts["selected_refused"] += 1
                elif not mitres.identical(local, target):
                    raise ValueError(("different property", tag, mask, target, local))
                else:
                    counts["selected_bit_equal"] += 1
            counts["full_refused" if gap else "full_bit_equal"] += 1
            if "integrals" in failed:
                counts["prior_error_refused" if gap else "prior_error_bit_equal"] += 1
    return dict(hashes=hashes, samples=len(rows), faces=2*len(rows), seed=radii.SEED,
                counts=dict(counts), fields=len(FIELDS), selections=63, rejected_uv_gaps=refused,
                prior_integrals_only_by_axis=dict(axes))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("smlib", "serial", "tbb", "output"):
        parser.add_argument(name, type=Path)
    parser.add_argument("--jobs", type=int, default=3)
    parser.add_argument("--quick", action="store_true", help="Replay every 16th pair and regression cases")
    parser.add_argument("--cache", type=Path, help="Store or reuse pinned native streams only")
    args = parser.parse_args()
    rows = [row for row in radii.cases(12000) if row[0] == "two_distinct"]
    commands = {name: [args.smlib, "--mitre-"+name] for name in ("supports", "charts", "groups")}
    data = {}
    if args.quick:
        if args.output.resolve() == (ROOT / "results/release/face-properties.json").resolve():
            parser.error("use a separate output for quick checks")
        # Include the eight broken loops, the near-zero inertia example and nine rounding cases.
        cases = {256, 982, 1258, 5350, 5758, 6712, 9202, 9514, 6118,
                 148, 928, 4960, 8254, 8272, 8776, 9922, 11146, 11200}
        indices = [i for i, row in enumerate(rows) if i % 16 == 0 or int(row[1].split()[0]) in cases]
        rows = [rows[i] for i in indices]
    with ThreadPoolExecutor(max_workers=args.jobs) as pool:
        if args.cache:
            args.cache.mkdir(parents=True, exist_ok=True)
            report = ROOT / "results/release/face-properties.json"
            pinned = json.loads(report.read_bytes())["hashes"] if report.exists() else {}
            for name in list(commands):
                path = args.cache / (name+".txt")
                if path.exists():
                    lines = path.read_text().splitlines()
                    if mitres.digest(lines) != pinned.get(name):
                        raise ValueError(("unverified reference cache", path))
                    data[name] = [lines[i] for i in indices] if args.quick else lines
                    del commands[name]
        for name, lines in mitres.replay_batches(pool, commands, rows, args.jobs, timeout=1200):
            data[name] = lines
            if args.cache and not args.quick:
                (args.cache / (name+".txt")).write_text("".join(line+"\n" for line in lines))
        replay = [("trim", line, None) for line in data["supports"]]
        commands = {mode+suffix: [getattr(args, mode), "--integrate-"+option]
                    for mode in ("serial", "tbb")
                    for suffix, option in (("", "mitres"), ("_groups", "groups"))}
        data.update(mitres.replay_batches(pool, commands, replay, args.jobs, timeout=1200))
    report = compare(rows, data, args.quick)
    print(report["counts"])
    args.output.write_text(json.dumps(report, sort_keys=True, indent=2)+"\n")


if __name__ == "__main__":
    main()
