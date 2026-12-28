"""Compare actual oriented SMLib UV endpoints with independent local closure failures."""

import argparse
from collections import Counter
from concurrent.futures import ThreadPoolExecutor
import csv
import math
from pathlib import Path
import runpy
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
ISO = runpy.run_path(str(HERE / "variable-iso.py"))
LIMITS = runpy.run_path(str(HERE / "variable-limits.py"))


def endpoints(curve):
    degree, size = map(int, curve[:2])
    knots = curve[2:2 + size]
    controls = curve[2 + size:]
    if (len(set(knots[:degree + 1])) != 1 or len(set(knots[-degree - 1:])) != 1 or
            len(controls) != 4 * (size - degree - 1)):
        raise ValueError("Expected a clamped native trim")
    for pole in (controls[:4], controls[-4:]):
        x, y, z, w = map(float, pole)
        if not (math.isfinite(x) and math.isfinite(y) and z == 0. and w == 1.):
            raise ValueError(("Invalid trim endpoint", pole))
        yield x, y


def ratio(a, b):
    return abs(a - b) / (1.e-12 * (1. + max(abs(a), abs(b))))


def worst(model):
    values = []
    for face, (_, _, curves) in enumerate(model["faces"]):
        pairs = [tuple(endpoints(c)) for c in curves]
        for j, ((_, a), (b, _)) in enumerate(zip(pairs[-1:] + pairs[:-1], pairs, strict=True)):
            values.append((max(map(ratio, a, b)), face, j, *a, *b))
    return max(values) if values else ('',) * 7


def local_gaps(args, folder, rows):
    cases = [r for r in rows if r["local"] == "refused" or r["id"] in ("600", "885")]
    data = "".join(r["input"] + "\n" for r in cases).encode()
    probe = subprocess.run([folder / "fit", "--sections"], input=data, capture_output=True,
                           check=True, timeout=180)
    if probe.stdout != subprocess.check_output([args.local, "--sections"], input=data, timeout=180):
        raise ValueError("Local observer changed results")
    gaps = {}
    for line in probe.stderr.decode().splitlines():
        tag, *values = line.split()
        if tag == "id":
            index, = values
        elif tag == "gap":
            x, y, u, v = map(float, values)
            if index in gaps or not max(ratio(x, u), ratio(y, v)) > 1.:
                raise ValueError(("Invalid gap", index, values))
            gaps[index] = (x, y, u, v)
        elif tag != "fit":
            raise ValueError(line)
    for row, line in zip(cases, probe.stdout.decode().splitlines(), strict=True):
        if line.split()[:2] != [row["id"], row["local"]]:
            raise ValueError(("Local status", row))
    return gaps


def compare(args, folder, seed, group):
    with (HERE / f"variable-limits-{group}.csv").open(newline="") as stream:
        rows = list(csv.DictReader(stream))
    gaps = local_gaps(args, folder, rows)

    def batch(cases):
        data = "".join(r["input"] + "\n" for r in cases).encode()
        native = subprocess.run([folder / "observed"], input=data, capture_output=True,
                                check=True, timeout=180)
        if native.stdout != subprocess.check_output([args.smlib], input=data, timeout=180):
            raise ValueError("Native observer changed results")
        result = []
        models = ISO["records"](native.stderr)
        for row, line, model in zip(cases, native.stdout.decode().splitlines(), models, strict=True):
            i = row["id"]
            if (line.split()[:2] != [i, row["native"]] or model["index"] != int(i) or
                    len(model["faces"]) != (2 if row["native"] == "ok" else 0)):
                raise ValueError(("Native status", i))
            result.append((seed, i, row["result"], row["native"], *worst(model),
                           *gaps.get(i, ("",) * 4)))
        return result

    with ThreadPoolExecutor(args.jobs) as pool:
        for result in pool.map(batch, [rows[i:i+16] for i in range(0, len(rows), 16)]):
            yield from result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("local", "smlib", "source", "archive", "glm", "kernel", "output"):
        parser.add_argument(name, type=Path)
    parser.add_argument("--jobs", type=int, default=2)
    args = parser.parse_args()
    rows = []
    with tempfile.TemporaryDirectory() as tmp:
        folder = Path(tmp)
        ISO["build"](args, folder)
        LIMITS["build"](folder, args)
        for seed, group in (("0x5EED031", "sweeps"), ("0x5EED032", "holdout")):
            rows.extend(compare(args, folder, seed, group))
    print(Counter((r[2], r[4] != "" and r[4] > 1., r[11] != "") for r in rows))
    with args.output.open("w", newline="") as stream:
        writer = csv.writer(stream, lineterminator="\n")
        writer.writerow("seed id result native ratio face join previous_u previous_v start_u start_v "
                        "local_previous_u local_previous_v local_start_u local_start_v".split())
        writer.writerows(rows)
