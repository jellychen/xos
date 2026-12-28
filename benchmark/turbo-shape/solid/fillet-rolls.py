"""Verify two-radius supports from native rails and the subsequent local contact queries."""

import argparse
from collections import Counter
from concurrent.futures import ThreadPoolExecutor
import hashlib
import json
import math
from pathlib import Path
import struct
import subprocess
import sys
import tempfile



def digest(data):
    return hashlib.sha256(data).hexdigest()


def bits(values):
    """Serialize a native decimal round trip including negative zero."""
    result = []
    for token in values:
        value = float(token)
        if not math.isfinite(value):
            raise ValueError(("nonfinite", token))
        result.append(str(int.from_bytes(struct.pack(">d", value), "big")).encode())
    return result


def packed(values):
    """Keep all 64 bits and use host byte order only for the local replay stream."""
    data = tuple(map(float, values))
    if not all(map(math.isfinite, data)):
        raise ValueError("nonfinite native data")
    return struct.pack(f"={len(data)}d", *data)


def support(patch):
    """Validate the single-span branch and keep only independently stored values."""
    if len(patch) != 69:
        raise ValueError(("unsupported roll layout", len(patch)))
    poles, chart = patch[:24], patch[24:]
    if (any(float(chart[j]) for j in (13, 14, 15, 17, 30)) or
            chart[28] != chart[29] or
            chart[31:33] != chart[17:19] or chart[33:] != poles[:4] + poles[8:12] + poles[16:20]):
        raise ValueError(("unsupported native polar conversion", chart))
    return poles + chart[:13] + [chart[16], chart[18]] + chart[19:29]


def split_trace(trace, ids, failures):
    """Never pass a reference patch, frame, status or solution to the local executable."""
    source, expected, queries, answers = [], [], [], []
    stats = Counter()
    group = []
    visited = set()
    step = None
    for index, row in enumerate(trace.splitlines()):
        if row.startswith(b"uv "):
            if step is not None or len(group) != 2:
                raise ValueError(("unexpected predictor input", index))
            step = row.split()[1:]
            if len(step) != 8:
                raise ValueError(("incomplete predictor", index))
            continue
        request, answer = row.split(b" | ")
        kind, *data = request.split()
        fields = answer.split()
        if kind == b"roll":
            if stats["rolls"] % 2 == 0:
                group.clear()
            if len(data) != 18 or step is not None:
                raise ValueError(("rail inputs", index))
            if len(fields) != 69 + 55 * 3:
                raise ValueError(("incomplete sampled roll", index))
            if fields[36] != fields[52]:
                stats["distinct_polar_radii"] += 1
            points = fields[69:]
            stats["points"] += len(points) // 3
            group.append(fields[:69])
            source.append(b"R" + packed(data))
            expected.append(packed(support(fields[:69]) + points))
            stats["rolls"] += 1
            if ids[(stats["rolls"] - 1) // 2] in failures:
                stats["different_body_rolls"] += 1
            continue

        if kind != b"pair" or len(group) != 2 or len(data) != 150 or step is None:
            raise ValueError(("unexpected trace entry", index))
        native = [data[6:75], data[81:150]]
        if native == group and group[0] != group[1]:
            order = b"0"
        elif native == group[::-1] and group[0] != group[1]:
            order = b"1"
            stats["reversed"] += 1
        else:
            raise ValueError(("query used an unrelated surface", index))
        case = ids[stats["rolls"] // 2 - 1]
        if case in failures:
            visited.add(case)
            stats["different_body_queries"] += 1
        source.append(order + packed(step))
        stats["windows"] += 2
        step = None
        status, *payload = fields
        if status not in (b"0", b"1") or len(payload) != 5 * int(status):
            raise ValueError(("unexpected contact result", index))
        result = b" ".join([status, *bits(payload)])
        expected.append(packed(data[:6] + data[75:81] + fields))
        answers.append(str(len(queries)).encode() + b" " + result)
        queries.append(row)
        stats["found"] += int(status)
    if stats["rolls"] != 2 * len(ids) or not queries or step is not None:
        raise ValueError(("incomplete roll set", stats))
    stats.update(queries=len(queries), different_bodies_with_queries=len(visited),
                 different_bodies_without_queries=len(failures - visited))
    pairs, results = (b"\n".join(data) + b"\n" for data in (queries, answers))
    stats = dict(stats, pair_sha256=digest(pairs), answers_sha256=digest(results))
    return b"".join(source), b"".join(expected), stats


def pack_trace(trace, bodies, failed):
    """Check the exact input order once when constructing an oracle."""
    import radii
    cases = [row[1] for row in radii.cases(24000) if row[0] == "two_distinct"]
    if digest(("\n".join(cases) + "\n").encode()) != bodies["inputs"]:
        raise ValueError("unexpected fillet inputs")
    return split_trace(trace, [int(case.split()[0]) for case in cases], failed)


def prepare(cache, trace, bodies, failed, reference):
    """Cache only immutable native inputs and oracle records. Always rerun every candidate."""
    if cache is None:
        return pack_trace(trace, bodies, failed)
    import blends
    import radii
    key = digest((sys.byteorder + digest(trace) + digest(reference)
                  + digest(Path(__file__).read_bytes()) + digest(Path(blends.__file__).read_bytes())
                  + digest(Path(radii.__file__).read_bytes())).encode())
    if cache.is_file():
        with cache.open("rb") as source:
            header = json.loads(source.readline())
            if header.get("format") != "TS-FilletRoll-1":
                raise ValueError("unrecognized replay cache")
            if header["key"] == key:
                inputs = source.read(header["length"])
                expected = source.read()
                stats = header["stats"]
                if (digest(inputs) != header["inputs"] or digest(expected) != header["output"] or
                        digest(json.dumps(stats, sort_keys=True).encode()) != header["metadata"]):
                    raise ValueError("invalid replay cache")
                return inputs, expected, stats
    inputs, expected, stats = pack_trace(trace, bodies, failed)
    header = dict(format="TS-FilletRoll-1", key=key, length=len(inputs), stats=stats, inputs=digest(inputs),
                  output=digest(expected), metadata=digest(json.dumps(stats, sort_keys=True).encode()))
    with tempfile.NamedTemporaryFile(dir=cache.parent, delete=False) as dest:
        dest.write(json.dumps(header).encode() + b"\n")
        dest.write(inputs)
        dest.write(expected)
    Path(dest.name).replace(cache)
    return inputs, expected, stats


def replay(program, inputs, expected):
    """Fail at the first scalar mismatch instead of accepting a distance threshold."""
    actual = subprocess.run([program], input=inputs, stdout=subprocess.PIPE,
                            timeout=120, check=True).stdout
    if actual != expected:
        for offset, (a, b) in enumerate(zip(actual, expected)):
            if a != b:
                start = offset - offset % 8
                raise ValueError((program, "scalar", start // 8, actual[start:start+8].hex(),
                                  expected[start:start+8].hex()))
        raise ValueError(("incomplete output", program, len(actual), len(expected)))


def check_builds(args, inputs, expected, report):
    """Always execute each supplied build. Equality transfers the verified output hash."""
    with ThreadPoolExecutor(max_workers=3) as pool:
        jobs = {key: pool.submit(replay, getattr(args, key), inputs, expected)
                for key in ("serial", "tbb", "sanitized") if getattr(args, key)}
        for key, job in jobs.items():
            job.result()
            report[key] = report["output_sha256"]
    args.output.write_text(json.dumps(report, indent=2, sort_keys=True) + "\n")


def prepared(args, results):
    """Replay only the locally built kernels against a previously published oracle."""
    record = json.loads((results / "fillet-rolls.json").read_bytes())
    with args.prepared.open("rb") as source:
        header = json.loads(source.readline(4096))
        if (header.get("format") != "TS-FilletRoll-1" or
                header["length"] != record["rolls"] * 145 + record["queries"] * 65):
            raise ValueError("unexpected roll input layout")
        inputs = source.read(header["length"])
        offset = source.tell()
        expected = source.read()
    if digest(inputs) != record["input_sha256"] or digest(expected) != record["output_sha256"]:
        raise ValueError("prepared data does not match the pinned reference")
    report = {key: record[key] for key in ("reference", "rolls", "points", "windows", "queries",
                                           "input_sha256", "output_sha256")}
    def compare(program):
        run = subprocess.run([program, args.prepared, str(offset)], input=inputs,
                             stdout=subprocess.PIPE, timeout=120, check=True)
        if run.stdout.split() != [str(record[k]).encode() for k in ("rolls", "queries")]:
            raise ValueError(("incomplete comparison", program))

    with ThreadPoolExecutor(max_workers=3) as pool:
        jobs = {key: pool.submit(compare, getattr(args, key))
                for key in ("serial", "tbb", "sanitized") if getattr(args, key)}
        for key, job in jobs.items():
            job.result()
            report[key] = report["output_sha256"]
    args.output.write_text(json.dumps(report, indent=2, sort_keys=True) + "\n")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("serial", "tbb", "output"):
        parser.add_argument("--" + name, type=Path, required=True)
    full = ("trace", "reference-bodies", "observed-bodies", "serial-bodies", "tbb-bodies")
    for name in full:
        parser.add_argument("--" + name, type=Path)
    parser.add_argument("--sanitized", type=Path)
    parser.add_argument("--cache", type=Path, help="local binary oracle cache for repeated checks")
    parser.add_argument("--prepared", type=Path, help="retest only the pinned roll and contact records")
    args = parser.parse_args()
    results = Path(__file__).parent / "results/release"
    files = [getattr(args, name.replace("-", "_")) for name in full]
    if args.prepared:
        if any(files) or args.cache:
            parser.error("use --prepared alone for a local replay")
        return prepared(args, results)
    if not all(files):
        parser.error("the full verification needs the trace and all four solid results")
    reference = (results / "surface-pairs.json").read_bytes()
    record = json.loads(reference)
    bodies = record["bodies"]
    failed = {case for name in ("initial", "holdout") for case in bodies[name]["different_curve_ids"]}
    original = args.reference_bodies.read_bytes()
    if (digest(original) != bodies["reference"] or args.observed_bodies.read_bytes() != original):
        raise ValueError("changed native body output or test inputs")
    # Keep the original 152 failure IDs for diagnostic coverage. Compare the build
    # against the current executive, which has since corrected ten of those cases.
    latest = json.loads((results / "mitre-boundary.json").read_bytes())["original"]
    if latest["native"] != bodies["reference"] or latest["inputs"] != bodies["inputs"]:
        raise ValueError("changed executive cohort")
    for path in (args.serial_bodies, args.tbb_bodies):
        if digest(path.read_bytes()) != latest["current"]["sha256"]:
            raise ValueError("full edits changed, rerun mitre-boundary.py before checking rolls")
    trace = args.trace.read_bytes()
    inputs, expected, stats = prepare(args.cache, trace, bodies, failed, reference)
    captured = record["captured"]
    if (stats["pair_sha256"] != captured["trace_sha256"] or
            stats["answers_sha256"] != captured["analytic_sha256"]):
        raise ValueError("changed native contact trace")
    report = dict(reference=record["reference"], bodies=bodies["samples"], different_bodies=len(failed),
                  input_sha256=digest(inputs), trace_sha256=digest(trace),
                  output_sha256=digest(expected), **stats)
    check_builds(args, inputs, expected, report)


if __name__ == "__main__":
    main()
