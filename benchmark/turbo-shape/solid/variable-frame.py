"""Compare chained local projection on the native trial schedule, starting from the spatial curve."""

import argparse
from collections import Counter
from concurrent.futures import ThreadPoolExecutor
import csv
import math
from pathlib import Path
import runpy
import struct
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
NEXT = runpy.run_path(str(HERE / "variable-next.py"))
DROP = NEXT["DROP"]
WIDTHS = {"sides": 2, "start": 2, "velocity": 2, "point": 3, "normal": 3, "jet": 15,
          "prediction": 2, "solution": 2}
FIELDS = ("nets", "tested", "invalid", "carried", "restored", *WIDTHS, "all_bits",
          "max_prediction", "max_solution")


def compare(local, seed, status, logs, differences):
    """Supply the schedule, domains and spatial tolerance without feeding back reference solutions."""
    payload = bytearray()
    expected = []
    rows = {}
    side = None
    for line in logs.splitlines():
        if line.startswith(b"id "):
            index = int(line[3:])
            if index in rows:
                raise ValueError("Duplicate model")
            rows[index] = row = Counter()
            initial = None
            approximation = None
        elif line.startswith(b"approx "):
            approximation = line.split()[1]
        elif line.startswith(b"net "):
            if approximation is None:
                raise ValueError("Missing spatial tolerance")
            tolerance, approximation = approximation, None
            _, form, data = line.split(maxsplit=2)
            anomaly = NEXT["ACCURACY"]["backward"](b"net " + data)
            if form != b"0" or (anomaly and anomaly[0] != "u"):
                raise ValueError("Unexpected support")
            invalid = bool(anomaly)
            row["nets"] += 1
            payload.extend(line + b"\n")
            initial, previous = None, None
        elif line.startswith(b"side ") and side is None:
            side = line.split()
            if len(side) != 19 or side[4] != b"0":
                raise ValueError("Invalid or singular observation")
        elif line.startswith(b"next ") and side is not None:
            x = line.split()
            if len(x) != 36:
                raise ValueError("Missing trial data")
            data = x[5:10] + [x[14]] + side[5:7]
            if initial is None or invalid:
                data.append(tolerance)
            if initial is None:
                initial = x[9]
            if (initial != x[9]) != bool(int(side[1])):
                raise ValueError("Start propagation state diverged")
            row["tested"] += 1
            if not invalid and initial != x[9]:
                row["carried"] += 1
                row["restored"] += previous != x[9]
            previous = x[14]
            payload.extend(b"next " + b" ".join(data) + b"\n")
            fields = side[2:4] + x[10:14] + side[16:19] + side[13:16] + x[15:30] + x[1:5]
            expected.append((index, row["nets"], row["tested"] - 1, invalid,
                             float(x[9]), float(x[14]), tuple(map(float, fields))))
            side = None
        else:
            raise ValueError(line[:80])
    if side is not None:
        raise ValueError("Unfinished step")
    output = subprocess.check_output([local], input=payload, timeout=180)
    history = {}
    for (index, net, ordinal, invalid, t, end, values), line in zip(expected, output.splitlines(), strict=True):
        row = rows[index]
        if invalid:
            if line != b"invalid-u":
                raise ValueError("Unordered basis accepted")
            row["invalid"] += 1
            continue
        parsed = tuple(map(float, line.split()))
        actual, candidate = parsed[:-6], parsed[-6:]
        if len(actual) != sum(WIDTHS.values()) or not all(map(math.isfinite, values + parsed)):
            raise ValueError("Invalid frame")
        offset = 0
        complete = True
        for name, width in WIDTHS.items():
            x, y = values[offset:offset + width], actual[offset:offset + width]
            equal = struct.pack(f"{width}d", *x) == struct.pack(f"{width}d", *y)
            row[name] += equal
            complete &= equal
            if name in ("prediction", "solution"):
                key = "max_" + name
                row[key] = max(row[key], abs(x[0] - y[0]), abs(x[1] - y[1]))
            offset += width
        row["all_bits"] += complete
        trace = history.setdefault((index, net), {})
        if not complete:
            if (struct.pack("6d", *actual[:6]) != struct.pack("6d", *values[:6]) or
                    struct.pack("19d", *actual[12:]) != struct.pack("19d", *values[12:])):
                raise ValueError(("Projection state diverged", seed, index, ordinal))
            observed = struct.pack("6d", *values[6:12])
            local_frame = struct.pack("6d", *actual[6:12])
            if (observed not in trace or local_frame not in trace or
                    trace[local_frame][1] != t or trace[observed][1] >= t):
                raise ValueError(("Unexplained point or normal mismatch", seed, index, ordinal))
            differences.append([f"0x{seed:X}", index, net, ordinal, t, *trace[observed],
                                *values[6:12], *actual[6:12]])
        trace[struct.pack("6d", *candidate)] = (ordinal, end)
    result = []
    for (index, row), line in zip(rows.items(), status.splitlines(), strict=True):
        key, state = line.decode().split()[:2]
        if int(key) != index or state not in ("ok", "refused", "invalid-manifold"):
            raise ValueError(("Unexpected model", index, state))
        result.append([f"0x{seed:X}", index, state, *[row[k] for k in FIELDS]])
    return result


def report(path, rows, differences):
    if [(r[0], r[1]) for r in rows] != [(f"0x{s:X}", i) for s in (0x5EED031, 0x5EED032) for i in range(1024)]:
        raise ValueError("Incomplete model sequence")
    with path.with_name(path.stem + "-restore.csv").open("w", newline="") as stream:
        writer = csv.writer(stream, lineterminator="\n")
        writer.writerow(["seed", "id", "net", "ordinal", "start", "source_ordinal", "source_t",
                         *(f"{form}_{axis}" for form in ("native", "local")
                           for axis in ("x", "y", "z", "nx", "ny", "nz"))])
        writer.writerows(sorted(differences))
    with path.open("w", newline="") as stream:
        writer = csv.writer(stream, lineterminator="\n")
        writer.writerow(["seed", "id", "native", *FIELDS])
        writer.writerows(rows)
    print([sum(r[i] for r in rows) for i in range(3, len(rows[0]) - 2)],
          [max(r[i] for r in rows) for i in (-2, -1)], flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("local", "smlib", "source", "archive", "output"):
        parser.add_argument(name, type=Path)
    parser.add_argument("--jobs", type=int, default=4)
    parser.add_argument("--strict", action="store_true")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="ts-frame-") as tmp:
        folder = Path(tmp)
        NEXT["build"](args, folder, capture_tolerance=True)
        rows, differences = [], []
        for seed in (0x5EED031, 0x5EED032):
            cases = list(enumerate(DROP["SWEEPS"]["generate"](seed)))
            with ThreadPoolExecutor(args.jobs) as pool:
                for start in range(0, len(cases), 32 * args.jobs):
                    batches = [pool.submit(DROP["collect"], folder, args.smlib, cases[j:j + 32])
                               for j in range(start, min(len(cases), start + 32 * args.jobs), 32)]
                    for batch in batches:
                        rows.extend(compare(args.local, seed, *batch.result(), differences))
        report(args.output, rows, differences)
        if args.strict and any(r[4] != r[-3] for r in rows):
            raise SystemExit("Incomplete projection frame agreement")
