"""Compare dynamic edge tolerances after the initial march and final spatial check."""

import argparse
from concurrent.futures import ThreadPoolExecutor
import csv
import math
from pathlib import Path
import runpy
import subprocess
import tempfile

ISO = runpy.run_path(str(Path(__file__).with_name("variable-iso.py")))
DROP = ISO["DROP"]
FIELDS = "runs invalid refused missing multiple compared normal_bits lateral_bits edge_bits adjusted".split()


def compare(local, seed, logs):
    """Match each final pair of maxima with the spatial input that produced the trim."""
    filtered, peaks = [], []
    for line in logs.splitlines():
        if line.startswith(b"net "):
            peaks.append([])
        if line.startswith(b"peak "):
            normal, checked, lateral, dev = map(float, line.split()[1:])
            peaks[-1].append((max(normal, checked), max(lateral, dev)))
        else:
            filtered.append(line)
    models = list(ISO["records"](b"\n".join(filtered)))
    payload = [r["payload"] for model in models for r in model["runs"]]
    data = f"{len(payload)} 0\n".encode() + b"\n".join(payload) + b"\n"
    actual = subprocess.check_output([local, "--gaps"], input=data).splitlines()
    if len(peaks) != len(actual) or len(actual) != len(payload):
        raise ValueError("Projection count mismatch")
    pairs = iter(zip(peaks, actual))
    for model in models:
        counts = dict.fromkeys(FIELDS, 0)
        worst = 0.
        for r in model["runs"]:
            target, raw = next(pairs)
            counts["runs"] += 1
            if r["invalid"] != (raw == b"invalid-u"):
                raise ValueError((seed, model["index"], raw))
            if r["invalid"]:
                counts["invalid"] += 1
                continue
            if raw in (b"shortfall", b"refused"):
                counts["refused"] += 1
                continue
            if not target:
                counts["missing"] += 1
                continue
            if len(target) != 1:
                counts["multiple"] += 1
                continue
            target = target[0]
            kind, x, y = raw.split()
            if kind != r["status"]:
                raise ValueError(("Projection branch", seed, model["index"], kind, r["status"]))
            measured = (float(x), float(y))
            if not all(math.isfinite(v) and v >= 0. for v in (*target, *measured)):
                raise ValueError("Nonfinite projection gap")
            base = float(r["payload"].split()[8])

            def tolerance(a, b):
                return max(base, 2. * math.sqrt(a * a + b * b))

            counts["compared"] += 1
            counts["normal_bits"] += target[0] == measured[0]
            counts["lateral_bits"] += target[1] == measured[1]
            counts["adjusted"] += tolerance(*target) > base
            counts["edge_bits"] += tolerance(*target) == tolerance(*measured)
            worst = max(worst, abs(tolerance(*target) - tolerance(*measured)))
        yield [f"0x{seed:X}", model["index"], *counts.values(), worst]


def run(args, folder):
    ISO["build"](args, folder, gaps=True)
    rows = []
    for seed in (0x5EED031, 0x5EED032):
        cases = list(enumerate(DROP["SWEEPS"]["generate"](seed)))

        def batch(start):
            _, logs = DROP["collect"](folder, args.smlib, cases[start:start + 16])
            return list(compare(args.local, seed, logs))

        with ThreadPoolExecutor(max_workers=args.jobs) as pool:
            for group in pool.map(batch, range(0, len(cases), 16)):
                rows.extend(group)
        print(len(rows), flush=True)
    with args.output.open("w", newline="") as stream:
        writer = csv.writer(stream, lineterminator="\n")
        writer.writerow(["seed", "id", *FIELDS, "max_edge_error"])
        writer.writerows(rows)
    print(dict(zip(FIELDS, map(sum, list(zip(*rows))[2:-1]))), max(r[-1] for r in rows))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("local", "smlib", "source", "archive", "output"):
        parser.add_argument(name, type=Path)
    parser.add_argument("--jobs", type=int, default=3)
    with tempfile.TemporaryDirectory(prefix="ts-gap-") as tmp:
        run(parser.parse_args(), Path(tmp))
