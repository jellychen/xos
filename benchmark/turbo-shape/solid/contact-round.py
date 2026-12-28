"""Compare Z-cylinder, sleeve and box InteriorsDisjoint verdicts with exact open solids."""

import argparse
from collections import Counter
from concurrent.futures import ThreadPoolExecutor
import csv
from fractions import Fraction
import hashlib
import math
from pathlib import Path
import random
import runpy
import subprocess


CONTACT = runpy.run_path(str(Path(__file__).with_name("contact-body.py")))
FEV = {"C": (3, 3, 2), "T": (4, 6, 4), "B": (6, 12, 8)}
ANSWERS = {"yes", "no"}
STATUSES = ANSWERS | {"undecided", "unsupported"}


def pin(radius=3, x=0, y=0, z=-5, height=20):
    return CONTACT["shape"]("C", (x, y, z), (radius, height, 0))


def sleeve(radius=8, bore=3, x=0, y=0, z=0, height=10):
    return CONTACT["shape"]("T", (x, y, z), (radius, height, bore))


def geometry(text):
    """Recover exact binary64 input values before doing any geometric arithmetic."""
    kind, *numbers = text.split()
    x, y, z, a, b, c = (Fraction(float(v)) for v in numbers)
    if kind == "B" and min(a, b, c) > 0:
        return (z, z+c), (x, x+a, y, y+b)
    if kind in ("C", "T") and b > 0 and a > c >= 0 and (c > 0) == (kind == "T"):
        return (z, z+b), (x, y, a, c)
    raise ValueError(text)


def expected(first, second):
    """Test for positive volume without using either solver's tolerances or counts."""
    if first.startswith("B") and second.startswith("B"):
        raise ValueError("requires a cylinder or sleeve")
    (lo, hi), a = geometry(first)
    (low, high), b = geometry(second)
    if min(hi, high) <= max(lo, low):
        return "yes"
    if first.startswith("B"):
        a, b = b, a
    x, y, radius, bore = a
    if first.startswith("B") or second.startswith("B"):
        left, right, front, back = b
        nearest = max(0, left-x, x-right)**2 + max(0, front-y, y-back)**2
        farthest = max((left-x)**2, (right-x)**2) + max((front-y)**2, (back-y)**2)
        overlap = nearest < radius**2 and farthest > bore**2
    else:
        u, v, outer, inner = b
        distance = (x-u)**2 + (y-v)**2
        # Neither outer disk can fit inside the other hole. Negative radial
        # differences are already safe and must not be squared for this test.
        overlap = (distance < (radius+outer)**2
                   and (inner < radius or (inner-radius)**2 < distance)
                   and (bore < outer or (bore-outer)**2 < distance))
    return "no" if overlap else "yes"


def fixtures(quick):
    """Start with safety-critical situations, then sweep offsets, depths and tangencies."""
    tube = sleeve()
    block = CONTACT["box"]
    side = block(0, -20, 0, (10, 40, 10))
    for r in (2.75, 3, 3.01):
        yield "pin-fit", tube, pin(r)
    yield "eccentric", tube, pin(x=.0005)
    yield "depth", tube, pin(4, z=10)
    yield "depth", tube, pin(4, z=9.75)
    yield "sleeves", tube, sleeve(3, 1)
    yield "cylinders", pin(), pin(x=6)
    yield "box-side", side, pin(x=13)
    yield "box-side", side, pin(x=12.9999)
    yield "box-in-hole", tube, block(-1, -1, 1, (2, 2, 8))
    yield "box-in-hole", tube, block(-1, -1, 1, (4, 2, 8))
    if quick:
        return

    for delta in (2**-12, 2**-24, 2**-32):
        for d in (-delta, delta):
            yield "pin-fit", tube, pin(3+d)
            yield "eccentric", tube, pin(2, y=-1+d)
            yield "depth", tube, pin(4, z=10+d)
            yield "depth", tube, pin(4, z=-4+d, height=4)
            yield "cylinders", pin(), pin(y=6+d)
            yield "box-side", side, pin(x=13+d)
            yield "sleeves", tube, sleeve(4, 1, x=12+d)
    for z, h in ((-11, 1), (-2, 2), (-2, 3), (0, 10), (2, 2), (7, 8), (12, 3)):
        for r in (3, 4):
            yield "depth", tube, pin(r, z=z, height=h)
    for x, y in ((1, 0), (0, 1), (-1, 0), (0, -1), (1, 1), (5, -6), (6, 8),
                 (-6, -8), (9, 9), (0, 10), (10.25, 0)):
        yield "eccentric", tube, pin(2, x=x, y=y)
    for outer, inner in ((2, 1), (4, 1), (10, 8), (10, 9), (10, 7.5)):
        for offset in (0, .5, 6):
            yield "sleeves", tube, sleeve(outer, inner, x=offset)
    for x, y in ((0, 0), (3, 0), (3, 4), (4, -3), (4, 4), (5, 0), (5.25, 0)):
        yield "cylinders", pin(), pin(2, x, y)
    for z in (-3, -2, -1, 4, 10, 11):
        yield "box-depth", tube, block(-5, -5, z, (10, 10, 2))
    for offset in (-.125, 0, .125):
        yield "box-side", tube, block(-1, -10+offset, 0, (2, 2, 10))
        yield "box-corner", pin(5), block(3+offset, 4, 0, (1, 1, 1))
        yield "box-in-hole", sleeve(bore=5), block(-3, -4, 2, (6+offset, 8, 6))
    for scale, shift in ((.25, -32), (4, 1024), (16, -65536)):
        translated = sleeve(8*scale, 3*scale, shift, -shift, shift, 10*scale)
        for fraction in (.75, 1, 1.25):
            yield "translated", translated, pin(3*scale*fraction, shift, -shift,
                                                 shift-5*scale, 20*scale)


def ulp_cases():
    """Probe adjacent binary64 values and offsets whose square can round to zero."""
    tube = sleeve()
    block = CONTACT["box"]
    side = block(0, -20, 0, (10, 40, 10))
    for target in (-math.inf, math.inf):
        yield "ulp-fit", tube, pin(math.nextafter(3., target))
        yield "ulp-eccentric", tube, pin(2, y=math.nextafter(1., target))
        yield "ulp-depth", tube, pin(4, z=math.nextafter(10., target))
        yield "ulp-side", side, pin(x=math.nextafter(13., target))
        yield "ulp-corner", pin(5), block(math.nextafter(3., target), 4, 0, (1, 1, 1))
    for power in (22, 26, 27, 29, 32, 40, 50, 100, 580):
        yield "tiny-orthogonal", tube, pin(2, x=1, y=2**-power)
        yield "tiny-offset", tube, pin(3, x=2**-power)


def shifted_cases():
    """Repeat four tangencies over translated signed coordinates at seven scales."""
    rng = random.Random(0x2E34587E)
    for _ in range(256):
        scale = 2.**rng.choice((-2, -1, 0, 1, 2, 4, 6))
        x, y, z = (scale*rng.choice((-1, 1))*rng.randint(1024, 2048) for _ in range(3))
        shell = sleeve(12*scale, 7*scale, x, y, z, 12*scale)
        for sign in (-1, 0, 1):
            def adjacent(value):
                return math.nextafter(value, sign*math.inf) if sign else value

            yield "shift-fit", shell, pin(2*scale, adjacent(x+3*scale), y+4*scale, z, 12*scale)
            yield "shift-depth", shell, pin(8*scale, x, y, adjacent(z+12*scale), 12*scale)
            yield "shift-sleeves", shell, sleeve(4*scale, scale, adjacent(x+16*scale),
                                                y, z, 12*scale)
            block = CONTACT["box"](adjacent(x+12*scale), y-scale, z, (2*scale, 2*scale, 12*scale))
            yield "shift-box", shell, block


def requests(quick, ulp=False, stress=False):
    """Always keep both query orders adjacent, with identical exact material tests."""
    seen = set()
    source = shifted_cases() if stress else ulp_cases() if ulp else fixtures(quick)
    for group, a, b in source:
        key = tuple(sorted((a, b)))
        if key in seen:
            raise ValueError(("duplicate pair", key))
        seen.add(key)
        verdict = expected(a, b)
        if verdict != expected(b, a):
            raise AssertionError((a, b, "asymmetric analytic test"))
        for left, right in ((a, b), (b, a)):
            yield group, verdict, CONTACT["row"]("I", left, right)


def read(line):
    """Validate the unchanged budget, unused depth bits and both F/E/V triples."""
    status, *fields = line.split()
    values = tuple(map(int, fields))
    if (status not in STATUSES or len(values) != 9 or values[:3] != (100000, 0, 0)
            or min(values[3:]) <= 0):
        raise ValueError(("bad I record", line))
    return status, values[3:6], values[6:]


def archive(path, lines, save):
    raw = ("\n".join(lines)+"\n").encode()
    print(path, "sha256="+hashlib.sha256(raw).hexdigest())
    if save:
        save.write_bytes(raw)


def upstream(binary, lines, jobs, timeout):
    """Keep operand order reversals together and collect results in input order."""
    def run(pair):
        text = "\n".join(pair)+"\n"
        try:
            result = subprocess.check_output([binary.resolve()], input=text.encode(),
                                             timeout=timeout).decode().splitlines()
        except subprocess.TimeoutExpired as error:
            complete = (error.stdout or b"").decode().split("\n")[:-1]
            result = complete + ["timeout"] * (len(pair)-len(complete))
        if len(result) != len(pair):
            raise ValueError(("incomplete reference", pair, result))
        return result

    pairs = [lines[i:i+2] for i in range(0, len(lines), 2)]
    with ThreadPoolExecutor(max_workers=jobs) as pool:
        batches = pool.map(run, pairs)
        return [row for batch in batches for row in batch]


def baseline(path, cases):
    """Read a raw reference run or reuse the checked native fields of a paired report."""
    if path.suffix != ".csv":
        return path.read_text().splitlines()
    with path.open(newline="") as source:
        rows = list(csv.DictReader(source))
    if len(rows) != len(cases):
        raise ValueError(("wrong report size", len(rows), len(cases)))
    result = []
    for i, ((name, expected_answer, line), record) in enumerate(zip(cases, rows)):
        stored = (int(record["id"]), record["scenario"], record["expected"], record["input"])
        if stored != (i, name, expected_answer, line):
            raise ValueError(("mismatched reference input", i))
        if record["native"] == "timeout":
            result.append("timeout")
            continue
        # Only I records with an untouched budget and both unused fields zero
        # are admitted by read(). Restore just these constant wire fields.
        fev = record["native_fev"].replace("/", " ")
        result.append(f'{record["native"]} 100000 0 0 {fev}')
    return result


def audit(cases, outputs, csv_path, strict_native):
    """Always reject a local false certificate and expose native errors separately."""
    records = [{"id": i, "scenario": name, "expected": truth, "input": line}
               for i, (name, truth, line) in enumerate(cases)]
    failed = []
    for solver, rows in outputs.items():
        if len(rows) != len(cases):
            raise ValueError((solver, "record count", len(rows), len(cases)))
        counts = Counter()
        topology = {}
        conflicts = []
        for i, line in enumerate(rows):
            record = records[i]
            if solver == "native" and line == "timeout":
                record.update(native="timeout", native_fev="", native_check="not returned")
                counts["timeout"] += 1
                continue
            answer, a, b = read(line)
            record[solver] = answer
            record[solver+"_fev"] = "/".join(map(str, a))+" "+"/".join(map(str, b))
            counts[answer] += 1
            counts["exact_"+record["expected"]+"_"+answer] += 1
            record[solver+"_check"] = ("unresolved" if answer not in ANSWERS else
                                       "correct" if answer == record["expected"] else "wrong")
            if answer in ANSWERS and answer != record["expected"]:
                counts["wrong_"+answer] += 1
                conflicts.append(i)
                if solver == "local" or strict_native:
                    failed.append((solver, i, "wrong verdict", line, record["input"]))
            if i % 2 and rows[i-1] != "timeout":
                reverse, first, second = read(rows[i-1])
                if answer != reverse:
                    counts["order_changes"] += 1
                    if solver == "local":
                        failed.append((solver, i, "asymmetric verdict", reverse, answer))
                if (a, b) != (second, first):
                    failed.append((solver, i, "asymmetric F/E/V", a, b))
            tokens = record["input"].split()
            for kind, fev in ((tokens[3], a), (tokens[10], b)):
                topology.setdefault(kind, set()).add(fev)
                if fev != FEV[kind]:
                    failed.append((solver, i, "unexpected F/E/V", kind, fev))
        print(solver, dict(counts), "F/E/V", topology)
        if conflicts:
            print(solver, "wrong certified query IDs", conflicts)
    if len(outputs) == 2:
        paired = [r for r in records if r["native"] != "timeout"]
        print("paired", len(paired), "status differences", sum(r["native"] != r["local"]
                                                               for r in paired),
              "topology differences", sum(r["native_fev"] != r["local_fev"] for r in paired))
    if csv_path:
        with csv_path.open("w", newline="") as destination:
            writer = csv.DictWriter(destination, fieldnames=records[0], lineterminator="\n")
            writer.writeheader()
            writer.writerows(records)
    if failed:
        for failure in failed[:8]:
            print(failure)
        raise SystemExit(f"{len(failed)} errors")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    sample = parser.add_mutually_exclusive_group()
    sample.add_argument("--quick", action="store_true")
    sample.add_argument("--ulp", action="store_true", help="switch to binary64 edge cases")
    sample.add_argument("--stress", action="store_true", help="6,144 translated contact queries")
    parser.add_argument("--native", type=Path, help="fixed upstream executable")
    parser.add_argument("--strict-native", action="store_true",
                        help="fail on upstream false certificates too")
    parser.add_argument("--local", type=Path, help="C++ executable")
    parser.add_argument("--jobs", type=int, default=3, help="concurrent upstream processes")
    parser.add_argument("--timeout", type=float, help="seconds per upstream pair, default unlimited")
    parser.add_argument("--write", type=Path, help="export replay requests")
    parser.add_argument("--results", type=Path, help="save or replay raw output, or read paired CSV")
    parser.add_argument("--csv", type=Path, help="write one independent audit row per query")
    args = parser.parse_args()
    if args.native and args.results and args.results.suffix == ".csv":
        parser.error("save raw reference output as .ref and paired results with --csv")
    if args.timeout is not None and not (math.isfinite(args.timeout) and args.timeout > 0):
        parser.error("timeout must be finite and positive")
    cases = list(requests(args.quick, args.ulp, args.stress))
    lines = [line for _, _, line in cases]
    print("rows", len(lines), "exact", dict(Counter(truth for _, truth, _ in cases)))
    archive("input", lines, args.write)
    outputs = {}
    if args.native:
        outputs["native"] = upstream(args.native, lines, args.jobs, args.timeout)
    elif args.results:
        outputs["native"] = baseline(args.results, cases)
    if args.local:
        outputs["local"] = CONTACT["replay"](args.local.resolve(), lines)
    for name, rows in outputs.items():
        archive(name, rows, args.results if name == "native" and args.native else None)
    if outputs:
        audit(cases, outputs, args.csv, args.strict_native)
        if args.local and args.results and args.results.suffix == ".csv":
            with args.results.open(newline="") as stream:
                baseline_rows = list(csv.DictReader(stream))
            for row, line in zip(baseline_rows, outputs["local"], strict=True):
                answer = read(line)[0]
                if row["local"] in ANSWERS and row["local"] != answer:
                    raise AssertionError(("lost certificate", row["id"], row["local"], answer))
    elif args.csv or not args.write:
        parser.error("supply a driver, an upstream result file or --write")


if __name__ == "__main__":
    main()
