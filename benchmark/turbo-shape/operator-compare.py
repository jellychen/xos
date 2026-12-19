"""Compare independently built Layer3D, prior and current Surface executables."""

import argparse
import csv
import math
from pathlib import Path
from statistics import median
import subprocess


BUILDS = ("layer3d", "before", "after")
CASES = ((256, 208, 1), (320, 320, 0))
OPERATIONS = ("transform", "mirror-x", "mirror-y", "mirror-z", "cubization", "sphericize",
              "taper", "contort", "normal-offset", "laplace", "uniform-3", "cotangent-3")
RESOLUTIONS = (64, 256, 384)


def measure(programs, drag, builds):
    """Rotate the launch order so that no build always follows the warm-up process."""
    cases = [(n,) for n in RESOLUTIONS] if drag else CASES
    for case in cases:
        for i in range(7 if drag else 5):
            for j in range(len(builds)):
                slot = (i + j + (0 if drag else 2)) % len(builds)
                args = case if drag else (*case, 3)
                command = [str(programs[slot].resolve()), *map(str, args)]
                lines = subprocess.check_output(command, text=True).splitlines()
                if len(lines) != (1 if drag else len(OPERATIONS)):
                    raise ValueError(f"Incomplete output from {command}")
                for row in csv.reader(lines):
                    if drag:
                        n, first, frame, digest = row
                        if int(n) != case[0]:
                            raise ValueError(f"Unexpected grid from {command}")
                        yield [n, int(n)**2, i + 1, builds[slot], 8192, first, frame, digest]
                    else:
                        yield [*case, i + 1, 3, builds[slot], *row]
            print(f"Finished {case} round {i + 1}", flush=True)


def summarize(rows, drag, builds):
    """Require every timed build, round, case and reference digest to agree."""
    samples = {}
    digests = {}
    for row in rows:
        if drag:
            n, faces, trial, build, count, first, frame, digest = row
            if int(n) ** 2 != int(faces) or int(count) != 8192:
                raise ValueError(f"Invalid drag sample {row}")
            values = {"drag-first": float(first), "drag-frame": float(frame)}
        else:
            w, h, triangles, trial, count, build, name, elapsed, digest = row
            if (int(w), int(h), int(triangles)) not in CASES or int(count) != 3:
                raise ValueError(f"Invalid deformation sample {row}")
            faces = int(w) * int(h) * (1 + int(triangles))
            values = {name: float(elapsed)}
        for operation, time in values.items():
            key = (operation, int(faces))
            if not math.isfinite(time) or time <= 0 or not digest:
                raise ValueError(f"Invalid measurement {row}")
            if digests.setdefault(key, digest) != digest:
                raise ValueError(f"Different output in {row}")
            sample = (*key, int(trial), build)
            if sample in samples:
                raise ValueError(f"Duplicate sample {sample}")
            samples[sample] = time

    sizes = [n * n for n in RESOLUTIONS] if drag else [w * h * (1 + t) for w, h, t in CASES]
    operations = ("drag-first", "drag-frame") if drag else OPERATIONS
    rounds = 7 if drag else 5
    for size in sizes:
        for operation in operations:
            times = [[samples.pop((operation, size, i, b)) for i in range(1, rounds + 1)]
                     for b in builds]
            medians = list(map(median, times))
            old, after = medians[0], medians[-1]
            relative = round(medians[1] / after, 6) if "before" in builds else ""
            paired = [last / first for first, last in zip(times[0], times[-1], strict=True)]
            yield [operation, size, "us" if drag else "ms", *medians,
                   round(after / old, 6), relative,
                   round(median(paired), 6), sum(r > 1 for r in paired), rounds]
    if samples:
        raise ValueError(f"Unexpected measurements {list(samples)[:3]}")


def snapshot_trials(original, current):
    """Rotate caller-owned snapshot retention on the same 65,536-face grid."""
    order = [(original, "layer3d", 0), (current, "after", 0),
             (current, "after", 1), (original, "layer3d", 1)]
    for i in range(15):
        start = i % len(order)
        for exe, build, saved in order[start:] + order[:start]:
            cmd = [str(exe.resolve()), "256"]
            if not saved:
                cmd.append("--no-parent")
            n, first, frame, digest = subprocess.check_output(cmd, text=True).strip().split(",")
            if n != "256":
                raise ValueError(f"Unexpected resolution from {cmd}")
            yield [65536, i + 1, build, saved, 8192, first, frame, digest]


def verify_snapshots(rows, expected):
    """Check every retained and unretained trial before printing paired statistics."""
    times = {}
    for faces, trial, build, saved, steps, first, frame, digest in rows:
        key = (int(trial), build, int(saved))
        # A single write to an already private page may fit between two clock ticks.
        # Only the 8,192-frame interval participates in the paired comparison.
        if (int(faces) != 65536 or int(steps) != 8192 or key in times or digest != expected or
                not math.isfinite(float(first)) or float(first) < 0 or
                not math.isfinite(float(frame)) or float(frame) <= 0):
            raise ValueError(f"Invalid snapshot trial {key}")
        times[key] = float(frame)
    for saved in (0, 1):
        old, new = ([times.pop((r, b, saved)) for r in range(1, 16)] for b in ("layer3d", "after"))
        ratios = [b / a for a, b in zip(old, new, strict=True)]
        print(f"snapshot={saved} Layer3D {median(old)*1000:.3f} ns, current {median(new)*1000:.3f} ns, "
              f"median paired ratio {median(ratios):.4f}, faster {sum(x < 1 for x in ratios)}/15")
    if times:
        raise ValueError(f"Unexpected snapshot trials {times}")


def main():
    """Generate fresh CSVs or verify and summarize a saved comparison."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("out", type=Path)
    for kind in ("operators", "drags"):
        parser.add_argument("--" + kind, nargs="+", type=Path, metavar="EXE",
                            help="Layer3D, optional previous build, then current parallel build")
    parser.add_argument("--serial", type=Path, nargs=2, metavar=("OPERATORS", "DRAGS"),
                        help="Include the current serial build in the rotation")
    parser.add_argument("--snapshots", action="store_true",
                        help="Add 15 paired runs with and without an external snapshot")
    args = parser.parse_args()
    for binaries in (args.operators, args.drags):
        if binaries and len(binaries) not in (2, 3):
            parser.error("Specify Layer3D, optionally a previous build, and the current build")
    if args.operators and args.drags and len(args.operators) != len(args.drags):
        parser.error("Supply matching builds for both suites")
    if args.serial and not (args.operators and args.drags):
        parser.error("--serial requires --operators and --drags")
    if args.snapshots and not args.drags:
        parser.error("--snapshots requires --drags")
    args.out.mkdir(parents=True, exist_ok=True)
    output = []
    columns = None
    for drag, programs, filename, header in (
        (False, args.operators, "operator-layer3d.csv",
         "width,height,triangles,round,samples,build,operation,median_ms,digest"),
        (True, args.drags, "vertex-drag-layer3d.csv",
         "resolution,faces,round,build,steps,first_us,frame_us,positions_digest"),
    ):
        path = args.out / filename
        if programs:
            builds = list(BUILDS) if len(programs) == 3 else ["layer3d", "after"]
            rotation = list(programs)
            if args.serial:
                rotation.insert(-1, args.serial[int(drag)])
                builds.insert(-1, "serial")
            rows = list(measure(rotation, drag, builds))
        else:
            with path.open(newline="") as stream:
                reader = csv.reader(stream)
                if next(reader) != header.split(","):
                    raise ValueError(f"Unexpected schema in {path}")
                rows = list(reader)
            recorded = {row[3 if drag else 5] for row in rows}
            builds = list(BUILDS) if "before" in recorded else ["layer3d", "after"]
            if "serial" in recorded:
                builds.insert(-1, "serial")
        if columns and columns != builds:
            raise ValueError("Operator and drag builds differ")
        columns = builds
        output.extend(summarize(rows, drag, builds))
        if programs:
            with path.open("w", newline="") as stream:
                writer = csv.writer(stream, lineterminator="\n")
                writer.writerow(header.split(","))
                writer.writerows(rows)
    parent = args.out / "vertex-drag-parent.csv"
    header = "faces,round,build,caller_snapshot,steps,first_us,frame_us,positions_digest".split(",")
    if args.snapshots or parent.exists():
        if args.snapshots:
            trials = list(snapshot_trials(args.drags[0], args.drags[-1]))
        else:
            with parent.open(newline="") as stream:
                reader = csv.reader(stream)
                if next(reader) != header:
                    raise ValueError(f"Unexpected schema in {parent}")
                trials = list(reader)
        verify_snapshots(trials, next(row[-1] for row in rows if int(row[1]) == 65536))
        if args.snapshots:
            with parent.open("w", newline="") as stream:
                writer = csv.writer(stream, lineterminator="\n")
                writer.writerow(header)
                writer.writerows(trials)
    with (args.out / "operator-layer3d-summary.csv").open("w", newline="") as stream:
        writer = csv.writer(stream, lineterminator="\n")
        writer.writerow(["operation", "faces", "unit", *columns, "after_over_layer3d",
                         "before_over_after", "paired_after_over_layer3d", "slower_rounds", "rounds"])
        writer.writerows(output)
    for name, group in (("deformations", output[:24]), ("drags", output[24:])):
        print(name, len(group), "slower", sum(row[2 + len(columns)] > row[3] for row in group),
              "slower every round", sum(row[-2] == row[-1] for row in group))


if __name__ == "__main__":
    main()
