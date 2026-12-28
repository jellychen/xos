"""Check two disjoint cohorts of unequal-radius solid edits against unobserved SMLib."""

import argparse
from collections import Counter
from concurrent.futures import ProcessPoolExecutor
import csv
import hashlib
import json
from pathlib import Path

import mitres
import radii


SIZE = 4000
BATCH = 250
FIELDS = ("case_id", "curve", "mass", "reference_poles", "local_poles",
          "area_rel", "volume_rel", "center_abs", "vertex", "chord_sample",
          "curve_sample", "knot_same_count", "pole_same_count", "input")


def compare(chunk):
    rows, reference, current, sampler = chunk
    samples = mitres.Sampler(sampler) if sampler else mitres.sample_errors
    failures = []
    report = mitres.compare(rows, reference, current, failures, samples)
    return report["groups"], report["maxima"], failures


def collect(pool, rows, native, actual, sampler):
    chunks = ((rows[i:i+BATCH], native[i:i+BATCH], actual[i:i+BATCH], sampler)
              for i in range(0, len(rows), BATCH))
    groups, maxima, failures = Counter(), {}, []
    for counts, peaks, errors in pool.map(compare, chunks):
        groups.update(counts)
        for name, value in peaks.items():
            maxima[name] = max(value, maxima.get(name, 0.))
        failures.extend(errors)
    return dict(groups=groups, maxima=maxima, sha256=mitres.digest(actual),
                different_mass_ids=[e["case_id"] for e in failures if e["mass"] == "mass_different"],
                different_ids=[e["case_id"] for e in failures]), failures


def read(path, rows):
    lines = path.read_text().splitlines()
    for record, (_, source, _) in zip(lines, rows, strict=True):
        if record.partition(" ")[0] != source.partition(" ")[0]:
            raise ValueError(("reordered result", path, source))
    return lines


def check_extra(args, baseline):
    """Require the exact independent input and native output before evaluating a new cohort."""
    paired = args.orders is not None
    path = args.orders if paired else args.continuous
    digest = hashlib.sha256(path.read_bytes()).hexdigest()
    source, target = (
        ("ee8e47461fa55e0951e99c409226e9804d25cf8b61e2d1cfa9727906c97a837a",
         "4b4595e24a2d53e4fc99549bd80f3a08909ae5d2617a83f8a1bf7d66d4b50906")
        if paired else
        ("9068141e155bab88513588f8519f009c82729e0294d013807fad6e295be7ca5b",
         "d3d2bbe3b59cc5b65428735f9fc31c35936841f4349e6b1f713174c206dfbc6f"))
    if digest != source or hashlib.sha256(args.reference.read_bytes()).hexdigest() != target:
        raise ValueError("changed inputs or uninstrumented SMLib output")
    rows = [("two_distinct", line, None) for line in path.read_text().splitlines()]
    native, actual = read(args.reference, rows), read(args.serial, rows)
    with ProcessPoolExecutor(max_workers=args.j) as pool:
        result, failures = collect(pool, rows, native, actual, args.sampler)
    report = dict(reference=baseline["reference"], seed=50313 if paired else 1973271,
                  tolerance=mitres.TOLERANCE, samples=len(rows), inputs=digest, native=target,
                  tbb_equal=True, sanitized_equal=bool(args.sanitized),
                  each_equal=bool(args.each_serial), current=result)
    if paired:
        changes = []
        for i in range(0, len(rows), 2):
            a, b = (float(line.split()[5]) for line in native[i:i+2])
            x, y = (float(line.split()[5]) for line in actual[i:i+2])
            if max(abs(a-b), abs(x-y)) > 1.e-9:
                changes.append(dict(case=int(native[i].split()[0])//2, native=[a, b], local=[x, y]))
        report["order_sensitive"] = changes
    print(result["groups"], flush=True)
    write_report(args, report, failures)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("reference", "serial", "tbb", "output", "differences"):
        parser.add_argument("--" + key, type=Path, required=True)
    extra = parser.add_mutually_exclusive_group()
    extra.add_argument("--orders", type=Path, help="input from solid-mitre-test --orders")
    extra.add_argument("--continuous", type=Path, help="input from rail-seeds.py continuous_stock")
    parser.add_argument("--each-serial", type=Path, help="output of --mitres-each")
    parser.add_argument("--each-tbb", type=Path)
    parser.add_argument("--before", type=Path)
    parser.add_argument("--baseline", type=Path,
                        help="pinned two-cohort report produced by the previous build")
    parser.add_argument("--sanitized", type=Path)
    parser.add_argument("--sampler", type=Path, help="optional local build of mitre-samples.cc")
    parser.add_argument("-j", type=int, default=4)
    args = parser.parse_args()
    baseline = json.loads((mitres.RESULTS / "surface-pairs.json").read_bytes())
    if bool(args.each_serial) != bool(args.each_tbb):
        parser.error("supply both FilletEach runs")
    for program in (args.tbb, args.sanitized, args.each_serial, args.each_tbb):
        if program and program.read_bytes() != args.serial.read_bytes():
            raise ValueError(("candidate outputs differ", program))
    if args.orders or args.continuous:
        if args.before or args.baseline:
            parser.error("only the original two cohorts have a baseline")
        return check_extra(args, baseline)
    rows = [row for row in radii.cases(12 * SIZE) if row[0] == "two_distinct"]
    if len(rows) != 2 * SIZE:
        raise ValueError("changed input generator")
    native = read(args.reference, rows)
    if mitres.digest(native[:SIZE]) != baseline["bodies"]["reference"]:
        raise ValueError("first cohort no longer matches the pinned SMLib run")
    actual = read(args.serial, rows)
    prior = read(args.before, rows) if args.before else None
    previous = json.loads(args.baseline.read_bytes()) if args.baseline else None
    if previous and (not prior or previous["reference"] != baseline["reference"]
                     or previous["tolerance"] != mitres.TOLERANCE or previous["seed"] != radii.SEED):
        raise ValueError("incompatible comparison baseline")
    if prior and not previous and mitres.digest(prior[:SIZE]) != baseline["bodies"]["candidate"]:
        raise ValueError("changed before build")
    report = dict(reference=baseline["reference"], seed=radii.SEED, tolerance=mitres.TOLERANCE,
                  samples=len(rows), tbb_equal=True, sanitized_equal=bool(args.sanitized),
                  each_equal=bool(args.each_serial))
    failures = []
    with ProcessPoolExecutor(max_workers=args.j) as pool:
        for index, name in enumerate(("original", "additional")):
            block = slice(index*SIZE, (index+1)*SIZE)
            data = rows[block]
            result, errors = collect(pool, data, native[block], actual[block], args.sampler)
            failures.extend(errors)
            group = dict(inputs=mitres.digest([r[1] for r in data]),
                         native=mitres.digest(native[block]), current=result)
            if prior:
                old, _ = collect(pool, data, native[block], prior[block], args.sampler)
                if previous:
                    pinned = previous[name]
                    if (pinned["inputs"] != group["inputs"] or pinned["native"] != group["native"]
                            or pinned["current"] != old):
                        raise ValueError(("unmatched baseline, native or inputs", name))
                group["before"] = old
                group["changed_rows"] = sum(a != b for a, b in zip(prior[block], actual[block], strict=True))
                group["fixed"] = sorted(set(old["different_ids"]) - set(result["different_ids"]))
                group["regressions"] = sorted(set(result["different_ids"]) - set(old["different_ids"]))
                if group["regressions"] or set(result["different_mass_ids"]) - set(old["different_mass_ids"]):
                    raise ValueError(("new failure", name, group["regressions"]))
            report[name] = group
            print(name, result["groups"], flush=True)
    write_report(args, report, failures)


def write_report(args, report, failures):
    """Retain every failed input alongside the compact hash and maximum errors."""
    with args.differences.open("w", newline="") as stream:
        writer = csv.DictWriter(stream, fieldnames=FIELDS, lineterminator="\n")
        writer.writeheader()
        writer.writerows(failures)
    report["differences_sha256"] = hashlib.sha256(args.differences.read_bytes()).hexdigest()
    args.output.write_text(json.dumps(report, indent=2, sort_keys=True) + "\n")


if __name__ == "__main__":
    main()
