"""Recompute both UV tolerances without passing the original values to the local evaluator."""

import argparse
from concurrent.futures import ThreadPoolExecutor
import csv
from pathlib import Path
import runpy
import subprocess
import tempfile

ISO = runpy.run_path(str(Path(__file__).with_name("variable-iso.py")))
DROP = ISO["DROP"]


def compare(local, seed, logs):
    for model in ISO["records"](logs):
        runs = model["runs"]
        if not runs:
            yield [f"0x{seed:X}", model["index"], 0, 0, 0, 0, 0]
            continue
        data = [f"{len(runs)} 0".encode()]
        expected = []
        for record in runs:
            fields = record["payload"].split()
            expected.append(tuple(map(float, fields[4:6])))
            fields[4:6] = [b"0", b"0"]
            data.append(b" ".join(fields))
        output = subprocess.check_output([local, "--tolerance"], input=b"\n".join(data) + b"\n")
        invalid = refused = equal = different = 0
        for raw, target, record in zip(output.splitlines(), expected, runs, strict=True):
            if record["invalid"] != (raw == b"invalid-u"):
                raise ValueError((model["index"], raw))
            if raw == b"invalid-u":
                invalid += 1
            elif raw == b"refused":
                refused += 1
            elif tuple(map(float, raw.split())) == target:
                equal += 1
            else:
                different += 1
        yield [f"0x{seed:X}", model["index"], len(runs), invalid, refused, equal, different]


def run(folder, reference, local, output, jobs):
    rows = []
    for seed in (0x5EED031, 0x5EED032):
        cases = list(enumerate(DROP["SWEEPS"]["generate"](seed)))

        def batch(start):
            _, logs = DROP["collect"](folder, reference, cases[start:start + 32])
            return list(compare(local, seed, logs))

        with ThreadPoolExecutor(max_workers=jobs) as pool:
            for group in pool.map(batch, range(0, len(cases), 32)):
                rows.extend(group)
    print([sum(column) for column in list(zip(*rows))[2:]])
    with output.open("w", newline="") as stream:
        writer = csv.writer(stream, lineterminator="\n")
        writer.writerow(["seed", "id", "runs", "invalid", "refused", "equal", "different"])
        writer.writerows(rows)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("local", "smlib", "source", "archive", "output"):
        parser.add_argument(name, type=Path)
    parser.add_argument("--jobs", type=int, default=4)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="ts-tolerance-") as tmp:
        path = Path(tmp)
        ISO["build"](args, path)
        run(path, args.smlib, args.local, args.output, args.jobs)
