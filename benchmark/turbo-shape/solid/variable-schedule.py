"""Compare an independent drop schedule, Hermite spans and assembled UV trim with SMLib."""

import argparse
from collections import Counter
from concurrent.futures import ThreadPoolExecutor
import csv
import hashlib
import math
import os
from pathlib import Path
import runpy
import struct
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
ACCURACY = runpy.run_path(str(HERE / "variable-accuracy.py"))
DROP = ACCURACY["DROP"]


def build(args, folder):
    code = (args.source / "src/SmSurfaceDropLib.cpp").read_bytes()
    if hashlib.sha256(code).hexdigest() != DROP["SOURCE"]:
        raise ValueError("Expected fixed surface drop revision")
    text = code.decode()
    start = ACCURACY["PROBE"].split("        auto lo=")[0] + r"""
        if (!announced) {
            const auto lo=sUVDomain.GetMin(), hi=sUVDomain.GetMax();
            std::fprintf(stderr,"run %.17g %.17g %.17g %.17g %.17g %.17g %.17g %.17g %.17g\n",
                         lo.x,lo.y,hi.x,hi.y,dUVTolX,dUVTolY,sInterval.GetMin(),sInterval.GetMax(),
                         double(sApproxTol3d));
            announced=true;
        }
    }
"""
    start = start.replace('"net %u %u",', '"net %u %u %u", unsigned(band->IsRational()),')
    trial = r"""
    if (crSurface.GetType() == SmBSplineSurface_TYPE)
        std::fprintf(stderr,"trial %.17g %.17g %.17g %.17g %.17g %.17g\n",
                     rStart.m_dT,rEnd.m_dT,rEnd.m_UVPD[0].x,rEnd.m_UVPD[0].y,
                     sSolution.m_vStart[0],sSolution.m_vStart[1]);
"""
    test = ACCURACY["PROBE"].split("        auto lo=")[1]
    test = "if (GetType() == SmBSplineSurface_TYPE) { auto lo=" + test.replace('"span ', '"test ')
    marker = "  // MINIMIZE should always find some solution."
    if marker not in text.split("SmStatus SmDropPt::GetNextPoint")[1].split("} // end SmDropPt::GetNextPoint")[0]:
        raise ValueError("Review trial probe")
    text = text.replace(marker, trial + marker, 1)
    for marker, probe in [("      SmBoolean  bHaveStartUVTan  = FALSE ;", "      bool logged=false, announced=false;\n"),
                          ("\n          eRetStatus = sStart.GetNextPoint", start),
                          ("// GWC: REMOVED BLOCK - This was an idea", test),
                          ("  // Clamp points into parameter space", DROP["SPAN"]),
                          ("  crCurves.Add( pNewBSP ) ;", DROP["FLUSH"])]:
        if text.count(marker) != 1:
            raise ValueError(("Review probe", marker))
        text = text.replace(marker, probe + marker)
    for site, name, value in [("              rbSpanPassesTest = FALSE;", "domain",
                               "sPtFromUV.DistanceBetween(sPtFromClampUV)"),
                              ("          rbSpanPassesTest = FALSE;\n          break ;", "normal",
                               "eStat == SM_SUCCESS ? dApproxDev : -1.")]:
        if text.count(site) != 1:
            raise ValueError(("Review accuracy failure", site))
        probe = r"""
          if (crSurface.GetType() == SmBSplineSurface_TYPE)
              std::fprintf(stderr,"miss %s %.17g %.17g %.17g %.17g\n",
                           "REASON",dNormalizedT,sUV.x,sUV.y,VALUE);
"""
        text = text.replace(site, probe.replace("REASON", name).replace("VALUE", value) + site)
    (folder / "drop.cpp").write_text(text)
    main = (HERE / "variable-smlib.cc").read_text()
    marker = "        std::cout << row.id_;"
    if main.count(marker) != 1:
        raise ValueError("Review driver")
    (folder / "main.cc").write_text(main.replace(marker, r'std::cerr << "id " << row.id_ << "\n";' + marker))
    subprocess.run([os.environ.get("CXX", "clang++"), "-std=c++20", "-DNDEBUG", "-O3",
                    "-ffp-contract=off", "-isystem", args.source / "inc", "-I", args.source / "src",
                    "-I", HERE, folder / "main.cc", folder / "drop.cpp", args.archive, "-lz",
                    "-o", folder / "observed"], check=True)


def records(logs):
    """Pair attempts with their native leaves, including runs abandoned before flush."""
    record = None
    lines = iter(logs.splitlines())
    for line in lines:
        tag, value = line.split(b" ", 1)
        if tag in (b"id", b"net") and record is not None:
            yield record
            record = None
        if tag == b"id":
            index = int(value)
            ordinal = 0
        elif tag == b"net":
            if not value.startswith(b"0 "):
                raise ValueError("Unexpected rational chart")
            ordinal += 1
            run = next(lines).split()
            if run[0] != b"run" or len(run) != 10:
                raise ValueError("Missing domain")
            anomaly = ACCURACY["backward"](value)
            if anomaly and anomaly[0] != "u":
                raise ValueError("Review malformed knot vector")
            record = dict(index=index, ordinal=ordinal, invalid=bool(anomaly), trials=[], tests=[],
                          spans=[], misses={}, curve=None, payload=b" ".join([*run[1:], value]))
        elif tag == b"trial":
            record["trials"].append(tuple(map(float, value.split())))
        elif tag == b"miss":
            reason, *values = value.split()
            record["misses"][len(record["tests"])] = [reason.decode(), *map(float, values)]
        elif tag == b"test":
            data = value.split()
            if len(data) != 19 or data[4:8] != run[1:5] or data[8] != run[9]:
                raise ValueError("Changed domain or tolerance")
            record["tests"].append(tuple(map(float, data[:4] + data[9:])))
        elif tag == b"span":
            data = value.split()
            if data[1] != b"0":
                raise ValueError("Unexpected dogleg")
            record["spans"].append(tuple(map(float, data[2:])))
        elif tag == b"flush":
            if record["curve"] is not None or int(value.split()[0]) != len(record["spans"]):
                raise ValueError("Unexpected curve count")
            record["curve"] = tuple(map(float, next(lines).split()))
        else:
            raise ValueError(line[:70])
    if record is not None:
        yield record


def replay(local, logs):
    batch = list(records(logs))
    payload = b"".join(r["payload"] + b"\n" for r in batch)
    output = iter(subprocess.check_output([local], input=payload, timeout=240).splitlines())
    for r in batch:
        trials, tests, curve = [], [], None
        for line in output:
            tag, *data = line.split()
            if tag == b"trial":
                trials.append(tuple(map(float, data)))
            elif tag == b"test":
                tests.append(tuple(map(float, data)))
            else:
                if r["invalid"] != (tag == b"invalid-u") or tag not in (b"invalid-u", b"refused", b"curve", b"shortfall"):
                    raise ValueError(("Unexpected local status", tag))
                if tag == b"curve":
                    curve = tuple(map(float, data))
                break
        else:
            raise ValueError("Missing local result")
        yield r, trials, tests, curve, tag
    if next(output, None) is not None:
        raise ValueError("Trailing local curves")


FIELDS = ("nets", "trials", "tests", "curves", "invalid", "invalid_curves", "invalid_trials",
          "invalid_tests", "interval_bits", "step_bits", "span_bits", "accuracy_bits", "splits",
          "both_refused", "shortfall", "curve_bits", "curve_fields")


def packed(values):
    if not all(map(math.isfinite, values)):
        raise ValueError("Nonfinite projection data")
    return struct.pack(f"{len(values)}d", *values)


def compare(local, seed, status, logs, failures):
    results = {}
    for line in status.splitlines():
        index, state = line.decode().split()[:2]
        results[int(index)] = (state, Counter())
    for r, trials, tests, curve, tag in replay(local, logs):
        index, ordinal = r["index"], r["ordinal"]
        row = results[index][1]
        key = (f"0x{seed:X}", index, ordinal)
        expected = r["curve"]
        row.update(nets=1, trials=len(r["trials"]), tests=len(r["tests"]), curves=int(bool(expected)))
        if r["invalid"]:
            if trials or tests or curve:
                raise ValueError(("Invalid knots produced data", key))
            row.update(invalid=1, invalid_curves=int(bool(expected)), invalid_trials=len(r["trials"]),
                       invalid_tests=len(r["tests"]))
            continue
        if len(trials) != len(r["trials"]) or len(tests) != len(r["tests"]):
            raise ValueError(("Schedule length", key, len(trials), len(r["trials"]), len(tests), len(r["tests"])))
        for pos, (a, b) in enumerate(zip(trials, r["trials"], strict=True)):
            if len(a) != 6 or packed(a) != packed(b):
                raise ValueError(("Trial mismatch", key, pos, a, b))
            row.update(interval_bits=1, step_bits=1)
        lo, hi, tolerance = map(float, r["payload"].split(maxsplit=9)[6:9])
        short = False
        accepted = []
        for pos, (a, b) in enumerate(zip(tests, r["tests"], strict=True)):
            if len(a) != 14 or packed(a) != packed(b):
                raise ValueError(("Test mismatch", key, pos, a, b))
            row.update(span_bits=1, accuracy_bits=1)
            if a[0]:
                accepted.append(a[4:])
            elif a[9] - a[4] < (hi - lo) / 8000.:
                short = True
                miss = r["misses"][pos]
                if len(miss) != 5 or not miss[-1] > tolerance:
                    raise ValueError(("Review short span", key, miss))
                failures.append([*key, pos, lo, hi, tolerance, *b, *miss])
                accepted.append(a[4:])
            else:
                row["splits"] += 1
        if len(accepted) != len(r["spans"]) or any(packed(a) != packed(b) for a, b in zip(accepted, r["spans"])):
            raise ValueError(("Assembly input mismatch", key))
        if short:
            if not expected or tag != b"shortfall":
                raise ValueError(("Unsafe short span", key, tag))
            row["shortfall"] += 1
        elif expected is None:
            if tag != b"refused":
                raise ValueError(("Unexpected local curve", key, tag))
            row["both_refused"] += 1
        else:
            if not curve or len(curve) != 11 + 15 * len(accepted) or packed(curve) != packed(expected):
                raise ValueError(("UV curve mismatch", key, tag))
            row.update(curve_bits=1, curve_fields=len(curve))
    return [[f"0x{seed:X}", i, state, *(row[k] for k in FIELDS)] for i, (state, row) in results.items()]


def report(path, rows, failures):
    with (HERE / "variable-frame.csv").open() as frames, (HERE / "variable-drop.csv").open() as curves:
        for r, f, c in zip(rows, csv.DictReader(frames), csv.DictReader(curves), strict=True):
            if (r[:5] != [f["seed"], int(f["id"]), f["native"], int(f["nets"]), int(f["tested"])] or
                    r[6] != int(c["curves"])):
                raise ValueError(("Reference coverage changed", r))
    with path.open("w", newline="") as stream:
        writer = csv.writer(stream, lineterminator="\n")
        writer.writerow(["seed", "id", "native", *FIELDS])
        writer.writerows(rows)
    with path.with_name(path.stem + "-short.csv").open("w", newline="") as stream:
        writer = csv.writer(stream, lineterminator="\n")
        writer.writerow(["seed", "id", "net", "test", "low", "high", "tolerance", "accepted", "distance",
                         "parameter", "deviation", *(f"{side}_{k}" for side in ("start", "end")
                                                   for k in ("t", "u", "v", "du", "dv")),
                         "reason", "fraction", "failed_u", "failed_v", "failed_error"])
        writer.writerows(sorted(failures))
    print(dict(zip(FIELDS, map(sum, zip(*(r[3:] for r in rows))))), flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("local", "smlib", "source", "archive", "output"):
        parser.add_argument(name, type=Path)
    parser.add_argument("--jobs", type=int, default=4)
    parser.add_argument("--strict", action="store_true")
    args = parser.parse_args()
    if args.jobs < 1:
        parser.error("--jobs must be positive")
    with tempfile.TemporaryDirectory(prefix="ts-schedule-") as tmp:
        folder = Path(tmp)
        build(args, folder)
        rows, failures = [], []
        for seed in (0x5EED031, 0x5EED032):
            cases = list(enumerate(DROP["SWEEPS"]["generate"](seed)))

            def batch(start):
                notes = []
                status, logs = DROP["collect"](folder, args.smlib, cases[start:start + 32])
                return compare(args.local, seed, status, logs, notes), notes

            with ThreadPoolExecutor(args.jobs) as pool:
                for group, notes in pool.map(batch, range(0, len(cases), 32)):
                    rows.extend(group)
                    failures.extend(notes)
        report(args.output, rows, failures)
        if args.strict and any(r[7] or r[-3] for r in rows):
            raise SystemExit("Unordered knots or forced short spans present")
