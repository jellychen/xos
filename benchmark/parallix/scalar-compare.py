"""Check Warp and device comparisons separately for one pinned scalar workload."""

import argparse
import csv
import hashlib
from pathlib import Path
import runpy
import struct

AUDIT = runpy.run_path(str(Path(__file__).with_name("audit.py")))
SCALAR = AUDIT["SCALARS"]
NAMES = [row["symbol"][5:] for row in SCALAR["manifest"]()]
WIDTH = len(NAMES) * 4
CASES = {"fixed": (SCALAR["LANES"], SCALAR["SEED"]),
         "edges": (SCALAR["LANES"], SCALAR["EDGE_SEED"]),
         "polar": (SCALAR["LANES"], SCALAR["POLAR_SEED"]),
         "medium": (65_536, 3921467951),
         "million": (1_000_000, 2198741293)}


def reference(case, path=None):
    """Load raw fixed words. Large runs contain counters only."""
    if case in {"medium", "million"}:
        if path:
            raise ValueError("No raw words for a large run")
        return None
    if case == "fixed" and not path:
        return [tuple(map(int, row.split(",")[2:])) for row in SCALAR["reference"]()]
    if not path:
        raise ValueError("Supply the Warp fixture binary with --reference")
    data = path.read_bytes()
    lanes, seed = CASES[case]
    if hashlib.sha256(data).hexdigest() != SCALAR["DIGESTS"][lanes, seed]:
        raise ValueError("Scalar reference digest mismatch")
    return list(struct.iter_unpack(f"<{WIDTH}I", data[24 + lanes * 16:]))


def counters(fields, mode, device, case, index):
    """Reject incomplete, reordered or mislabeled operator counters."""
    lanes, seed = CASES[case]
    name, ordinal = device
    if (len(fields) != 11 or fields[1:7] != [mode, name, str(ordinal), str(seed), str(lanes), NAMES[index]]
            or not all(x.isdecimal() and 0 <= int(x) <= lanes for x in fields[7:])):
        raise ValueError(f"Invalid scalar counters for {name}, {NAMES[index]}")
    return [int(v) for v in fields[7:]]


def differences(observed, expected):
    """Count bitwise differences independently for each value and gradient column."""
    totals = [0] * WIDTH
    for actual, wanted in zip(observed, expected, strict=True):
        for column, (a, b) in enumerate(zip(actual, wanted, strict=True)):
            totals[column] += a != b
    return totals


def check(path, mode, case, oracle):
    """Validate a whole trace before allowing any partial result into a report."""
    lanes, seed = CASES[case]
    devices = {}
    cpu = None
    raw, warp, cross = [], [], []
    passed = ended = failure = False
    current = None
    with path.open(encoding="utf-8") as stream:
        for line in stream:
            line = line.rstrip("\n")
            if line.startswith(("Scalar mismatch", "Scalar difference", "Device difference")):
                failure = True
                continue
            if line == "Scalar adjoint checks passed":
                if passed or not devices or (mode == "portable" and not ended):
                    raise ValueError("Unexpected scalar success marker")
                passed = True
                continue
            if not line.startswith("PARALLIX_SCALAR"):
                continue
            if ended or passed:
                raise ValueError("Trailing scalar data")
            fields = line.split(",")
            if fields[0] == "PARALLIX_SCALAR_TOTAL":
                expected = [seed, lanes, len(devices), sum(sum(w) for w, _ in devices.values()),
                            sum(sum(c) for _, c in devices.values())]
                if mode != "portable" or fields[1:] != list(map(str, expected)):
                    raise ValueError("Incorrect scalar totals")
                ended = True
                continue
            if fields[0] == "PARALLIX_SCALAR_WORDS":
                if (oracle is None or current or len(fields) != WIDTH + 2 or fields[1] != str(len(raw))
                        or len(raw) >= lanes or not all(v.isdecimal() and int(v) < 2**32 for v in fields[2:])):
                    raise ValueError("Unexpected scalar raw row")
                raw.append(tuple(map(int, fields[2:])))
                continue
            if not current:
                if len(fields) != 11 or not fields[3].isdecimal():
                    raise ValueError("Invalid scalar device")
                current = (fields[2], int(fields[3]))
                allowed = SCALAR["HOSTS"] if mode == "host" else AUDIT["BACKENDS"]
                if (current[0] not in allowed or current in devices
                        or (current[0] in SCALAR["HOSTS"] and current[1] != 0)
                        or (not devices and current != ("CPU", 0))):
                    raise ValueError("Duplicate or unexpected scalar adapter")
            if len(warp) < WIDTH:
                if fields[0] != "PARALLIX_SCALAR_ADJOINT":
                    raise ValueError("Missing Warp counter")
                warp.extend(counters(fields, mode, current, case, len(warp) // 4))
            else:
                if fields[0] != "PARALLIX_SCALAR_CPU":
                    raise ValueError("Missing CPU counter")
                cross.extend(counters(fields, mode, current, case, len(cross) // 4))
            if len(warp) < WIDTH or (mode == "portable" and len(cross) < WIDTH):
                continue
            if oracle is not None:
                if len(raw) != lanes or warp != differences(raw, oracle):
                    raise ValueError("Warp counts disagree with raw scalar words")
                if cpu is None:
                    cpu = raw
                observed = differences(raw, cpu)
                if mode == "portable" and cross != observed:
                    raise ValueError("CPU counts disagree with raw scalar words")
                cross = observed
            if mode == "host" and not cross:
                # Large host runs emit no CPU counters. Agreement follows
                # only when every compared word equals the Warp reference.
                if any(warp):
                    raise ValueError("Unverified host counters")
                cross = [0] * WIDTH
            if not devices and any(cross):
                raise ValueError("CPU anchor compared unequal to itself")
            devices[current] = warp, cross
            current = None
            raw, warp, cross = [], [], []
    if not devices or current or raw or (mode == "portable" and not ended):
        raise ValueError("Incomplete scalar comparison")
    exact = all(not any(w) and not any(c) for w, c in devices.values())
    if exact != passed or (passed and failure):
        raise ValueError("Inconsistent scalar completion marker")
    return devices


def main():
    """Require Warp equality by default. Device agreement is a separate diagnostic."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("logs", nargs="+", type=Path)
    parser.add_argument("--mode", choices=("portable", "host"), default="portable")
    parser.add_argument("--anchor", choices=("warp", "cpu"), default="warp")
    parser.add_argument("--case", choices=CASES, default="fixed")
    parser.add_argument("--reference", type=Path)
    parser.add_argument("--csv", type=Path)
    parser.add_argument("--require", action="append", default=[], help="Require a backend by name")
    args = parser.parse_args()
    try:
        oracle = reference(args.case, args.reference)
        lanes, seed = CASES[args.case]
        rows = []
        failed = False
        seen = set()
        for path in args.logs:
            records = check(path, args.mode, args.case, oracle)
            if args.anchor == "cpu" and len(records) < 2:
                raise ValueError("CPU comparison needs another device")
            for (name, ordinal), (warp, cpu) in records.items():
                seen.add(name)
                print(f"{path.name} {name}[{ordinal}] Warp {sum(warp)}/{lanes * WIDTH}"
                      f" CPU {sum(cpu)}/{lanes * WIDTH} unequal")
                failed |= any(cpu) or (args.anchor == "warp" and any(warp))
                for i, op in enumerate(NAMES):
                    section = slice(i * 4, i * 4 + 4)
                    rows.append([path.name, args.mode, name, ordinal, seed, lanes, op,
                                 *warp[section], *cpu[section]])
        missing = set(args.require) - seen
        if missing:
            raise ValueError(f"Missing scalar adapters {sorted(missing)}")
        if args.csv:
            with args.csv.open("x", encoding="utf-8", newline="") as stream:
                writer = csv.writer(stream)
                writer.writerow(["log", "mode", "adapter", "index", "seed", "lanes", "operator",
                                 "warp_value", "warp_dx", "warp_dy", "warp_dt",
                                 "cpu_value", "cpu_dx", "cpu_dy", "cpu_dt"])
                writer.writerows(rows)
        return int(failed)
    except (ValueError, OSError) as error:
        parser.error(str(error))


if __name__ == "__main__":
    raise SystemExit(main())
