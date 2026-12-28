"""Compare rational fillet charts and all native face integrals on unequal box rolls."""

import argparse
from collections import Counter
from concurrent.futures import ThreadPoolExecutor
import json
import math
import subprocess
from pathlib import Path

import mitres
import radii


def decode(record):
    """Identify each side by actual loop size, retaining curve direction and native units."""
    values = record.split()
    key = int(values[0])
    if not all(math.isfinite(float(v)) for v in values):
        raise ValueError(("nonfinite result", key))
    stream = iter(values[1:])

    def take(count):
        return tuple(float(next(stream)) for _ in range(count))

    faces = {}
    for _ in range(2):
        size = int(next(stream))
        bounds, poles = take(2), take(24)
        count = int(next(stream))
        if size not in (4, 5) or size in faces or count < 4 or count % 3 != 1:
            raise ValueError(("bad face or cubic", key, size, count))
        knots, uv, moments = take(count + 4), take(4 * count), take(26)
        if (not bounds[0] < bounds[1] or not min(poles[3::4]) > 0 or
                knots[0] != 0 or knots[-1] <= 0 or tuple(sorted(knots)) != knots or
                any(n != (4 if t in (0., knots[-1]) else 3) for t, n in Counter(knots).items()) or
                any(uv[i:i+2] != (0., 1.) for i in range(2, len(uv), 4)) or moments[0] <= 0):
            raise ValueError(("invalid chart", key, size))
        faces[size] = dict(support=bounds+poles, knots=knots, uv=uv, integrals=moments)
    if next(stream, None) is not None:
        raise ValueError(("trailing data", key))
    return key, faces


def compare(rows, native, local):
    """Test absolute differences in net and UV data, and scaled differences for moments."""
    groups, worst, maxima = Counter(), {}, {}
    failed = {}
    columns = [0]*26
    for row, left, right in zip(rows, native, local, strict=True):
        key, reference = decode(left)
        index, candidate = decode(right)
        if key != index or int(row[1].split()[0]) != key:
            raise ValueError(("chart input mismatch", key, index))
        for size in (4, 5):
            mismatches = []
            for name, expected in reference[size].items():
                actual = candidate[size][name]
                if len(expected) != len(actual):
                    status = "count_different"
                else:
                    error = [abs(a-b)/(max(1., abs(a)) if name == "integrals" else 1.)
                             for a, b in zip(expected, actual)]
                    if name == "integrals":
                        for j, value in enumerate(error):
                            columns[j] += int(value > mitres.TOLERANCE)
                    peak = max(error)
                    if peak > maxima.get(name, -1.):
                        maxima[name] = peak
                        worst[name] = dict(input=row[1], loop=size, column=error.index(peak),
                                           smlib=expected, local=actual)
                    status = ("exact" if mitres.identical(actual, expected) else
                              "close" if peak <= mitres.TOLERANCE else "different")
                groups[name+"_"+status] += 1
                if status not in ("exact", "close"):
                    mismatches.append(name)
            if mismatches:
                failed[f"{key}/{size}"] = mismatches
            else:
                groups["all_close_or_exact"] += 1
    return dict(samples=len(rows), faces=2*len(rows), groups=dict(groups), maxima=maxima, worst=worst,
                failed=failed, failed_integrals_by_column=columns,
                tolerance=mitres.TOLERANCE, seed=radii.SEED)


def fixed_intervals(rows, native, programs):
    """Supply only the SMLib interval to distinguish generator errors from UV trimming errors."""
    inputs, expected = [], []
    for (_, line, _), record in zip(rows, native, strict=True):
        key, faces = decode(record)
        fields = line.split()
        if key != int(fields[0]) or len(fields) != 16 or fields[5:8] != ["1", "0", "2"]:
            raise ValueError(("unexpected paired stock", key))
        values = [fields[0], *fields[2:5], *fields[8:]]
        for count in ((4, 5) if float(fields[11]) < float(fields[15]) else (5, 4)):
            low, high, *net = faces[count]["support"]
            values.extend((repr(low), repr(high)))
            expected.append((key, count, net))
        inputs.append(" ".join(values))
    outputs = []
    for program in programs:
        lines = subprocess.check_output([program], input="\n".join(inputs)+"\n",
                                        text=True, timeout=180).splitlines()
        for (key, count, net), line in zip(expected, lines, strict=True):
            i, n, *coords = line.split()
            if (int(i), int(n)) != (key, count) or not mitres.identical(net, list(map(float, coords))):
                raise ValueError(("changed clipped support", key, count))
        outputs.append(mitres.digest(lines))
    if len(set(outputs)) != 1:
        raise ValueError("different fixed-interval control nets")
    return dict(inputs=mitres.digest(inputs), outputs=outputs, exact_faces=len(expected),
                exact_components=24*len(expected))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("smlib", "serial", "tbb", "output"):
        parser.add_argument(name, type=Path)
    parser.add_argument("--jobs", type=int, default=3)
    parser.add_argument("--fixed-intervals", type=Path, nargs=3,
                        metavar=("SERIAL", "TBB", "SANITIZED"), help="isolated mitre-trim drivers")
    args = parser.parse_args()
    rows = [row for row in radii.cases(12000) if row[0] == "two_distinct"]
    commands = {key: [getattr(args, key), "--mitre-charts"] for key in ("smlib", "serial", "tbb")}
    with ThreadPoolExecutor(max_workers=args.jobs) as pool:
        results = mitres.replay_batches(pool, commands, rows, args.jobs, timeout=1200)
        native, local, parallel = (output for _, output in results)
    if local != parallel:
        raise ValueError("changed charts or integrals with parallel build")
    report = compare(rows, native, local)
    report["hashes"] = dict(inputs=mitres.digest(row[1] for row in rows),
                            smlib=mitres.digest(native), serial=mitres.digest(local),
                            tbb=mitres.digest(parallel))
    if args.fixed_intervals:
        report["fixed_intervals"] = fixed_intervals(rows, native, args.fixed_intervals)
    print(report["groups"], report["maxima"])
    args.output.write_text(json.dumps(report, sort_keys=True, indent=2)+"\n")


if __name__ == "__main__":
    main()
