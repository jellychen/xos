"""Replay point/radius pairs and separate arrays against the SMLib fillet executive."""

import argparse
from collections import Counter
from concurrent.futures import ThreadPoolExecutor
from hashlib import sha256
import json
import math
from pathlib import Path
import random
import subprocess

import blends


SEED = 711309
KINDS = ("single", "parallel", "two_equal", "three_equal", "two_distinct", "three_distinct")


def cases(count):
    """Permute the edge directions, box corner, radii and selection order independently."""
    rng = random.Random(SEED)
    for i in range(count):
        kind = KINDS[i % len(KINDS)]
        dims = [rng.randint(120, 320)/8 for _ in range(3)]
        corner = rng.choice(blends.CORNERS)
        axes = rng.sample(range(3), 3)
        if kind == "parallel":
            edges = [(j, p) for j, p in blends.EDGES if j == axes[0]]
            rng.shuffle(edges)
            edges = edges[:rng.randint(2, 4)]
        else:
            n = 1 if kind == "single" else 2 if kind.startswith("two") else 3
            edges = [(axis, tuple(0 if j == axis else corner[j] for j in range(3)))
                     for axis in axes[:n]]
        radii = [x/8 for x in rng.sample(range(4, 32), len(edges))]
        if kind.endswith("_equal"):
            radii = [radii[0]] * len(edges)
        stock = [i, 5, *dims, 1, 0, len(edges)]
        for (axis, pt), radius in zip(edges, radii):
            stock.extend(dims[j]*(.5 if j == axis else pt[j]) for j in range(3))
            stock.append(radius)
        expected = None if kind.endswith("_distinct") else blends.box(dims, edges, radii, 5, 0.)
        yield kind, " ".join(map(str, stock)), expected


def replay(command, rows, timeout=300):
    """Require a complete, ordered answer stream even for cases refused by both kernels."""
    data = "".join(row[1]+"\n" for row in rows)
    run = subprocess.run(command, input=data, capture_output=True, text=True, timeout=timeout)
    lines = run.stdout.splitlines()
    if run.returncode or len(lines) != len(rows):
        raise RuntimeError((command, run.returncode, rows[min(len(lines), len(rows)-1)],
                            run.stderr[-500:]))
    for line, (_, source, _) in zip(lines, rows):
        if line.partition(" ")[0] != source.partition(" ")[0]:
            raise RuntimeError(("out of order", source, line))
    return lines


def reference(command, rows):
    """Keep completed answers. A stalled item must also time out on its own to be skipped."""
    try:
        return replay(command, rows, 2)
    except subprocess.TimeoutExpired as exc:
        complete = (exc.stdout or b"").decode().split("\n")[:-1]
        if len(complete) >= len(rows):
            raise
        for output, (_, row, _) in zip(complete, rows):
            if output.partition(" ")[0] != row.partition(" ")[0]:
                raise RuntimeError(("unordered reference", row, output)) from exc
        current = rows[len(complete)]
        try:
            answer = replay(command, [current], 2)
        except subprocess.TimeoutExpired:
            print("SMLib timeout", current[1], flush=True)
            answer = [current[1].partition(" ")[0]+" timeout"]
        tail = rows[len(complete)+1:]
        return complete + answer + (reference(command, tail) if tail else [])


def read(line, local):
    """Validate solid incidence counts and positive mass before comparing measurements."""
    fields = line.split()[1:]
    if fields in (["refused"], ["nonmanifold"], ["mass"], ["empty"], ["timeout"]):
        return fields[0], None
    if local and fields.pop() != "1":
        raise ValueError(("expected one solid", line))
    v, e, f = map(int, fields[:3])
    metrics = tuple(map(float, fields[3:]))
    if (v-e+f != 2 or min(v, e, f) < 4 or len(metrics) != 5 or min(metrics[:2]) <= 0.
            or not all(map(math.isfinite, metrics))):
        raise ValueError(("invalid solid", line))
    return (v, e, f), metrics


def compare(measured, target):
    """Use relative area and volume errors and absolute model units for the centroid."""
    return dict(area_rel=abs(measured[0]-target[0])/target[0],
                volume_rel=abs(measured[1]-target[1])/target[1],
                center_abs=max(abs(x-y) for x, y in zip(measured[2:], target[2:])))


def test(args):
    commands = {"smlib": [args.smlib], "serial": [args.serial, "--radii"],
                "tbb": [args.tbb, "--radii"], "arrays": [args.serial], "arrays_tbb": [args.tbb]}
    groups = {k: Counter() for k in KINDS}
    maxima, examples, worst, timeouts = {}, {}, {}, []
    hashes = {k: sha256() for k in ("inputs", *commands)}
    source = cases(args.samples)
    with ThreadPoolExecutor(max_workers=4) as pool:
        for start in range(0, args.samples, 1024):
            rows = [next(source) for _ in range(min(args.samples-start, 1024))]
            tasks = {k: pool.submit(replay, cmd, rows) for k, cmd in commands.items() if k != "smlib"}
            originals = [pool.submit(reference, commands["smlib"], rows[j:j+32])
                         for j in range(0, len(rows), 32)]
            answers = {k: t.result() for k, t in tasks.items()}
            answers["smlib"] = [line for job in originals for line in job.result()]
            if len(answers["smlib"]) != len(rows):
                raise RuntimeError("missing reference output")
            print("replayed", start+len(rows), flush=True)
            for i, (kind, line, analytic) in enumerate(rows):
                raw = {k: data[i] for k, data in answers.items()}
                for k, value in (("inputs", line), *raw.items()):
                    hashes[k].update((value+"\n").encode())
                ref = raw["smlib"]
                ts = raw["serial"]
                fixture = dict(input=line, smlib=ref, local=ts, analytic=analytic)
                if any(raw[k] != ts for k in ("arrays", "arrays_tbb", "tbb")):
                    raise RuntimeError(("local variants disagree", line, raw))
                topology, target = read(ref, False)
                counts, measured = read(ts, True)
                if topology == "timeout":
                    timeouts.append(dict(input=line, local=ts))
                if measured is None and target is None:
                    status = "both_"+counts if topology == counts else "smlib_"+topology+"_local_"+counts
                elif measured is None:
                    status = "local_"+counts
                elif target is None:
                    status = "smlib_"+topology
                elif topology != counts:
                    status = "counts_differ"
                elif ref.split()[1:] == ts.split()[1:-1]:
                    status = "metrics_exact"
                elif max(compare(measured, target).values()) <= 1.e-9:
                    status = "metrics_within_1e_9"
                else:
                    status = "metrics_differ"
                groups[kind][status] += 1
                examples.setdefault(kind+"/"+status, fixture)
                for name, values, expected in (("local_smlib", measured, target),
                                               ("local_formula", measured, analytic),
                                               ("smlib_formula", target, analytic)):
                    if values is None or expected is None:
                        continue
                    for metric, error in compare(values, expected).items():
                        key = "/".join((name, kind, metric))
                        if error > maxima.get(key, -1.):
                            maxima[key] = error
                            worst[key] = fixture
    return dict(seed=SEED, samples=args.samples, groups=groups, maxima=maxima, timeouts=timeouts,
                examples=examples, worst=worst, hashes={k: h.hexdigest() for k, h in hashes.items()})


def topology(args):
    """Separate native fillet construction and manifold checks from mass integration."""
    groups = {kind: Counter() for kind in KINDS}
    names = ("inputs", "smlib", "serial", "tbb")
    hashes = {key: sha256() for key in names}
    exceptions = []
    source = cases(args.samples)
    with ThreadPoolExecutor(max_workers=4) as pool:
        for start in range(0, args.samples, 1024):
            rows = [next(source) for _ in range(min(args.samples-start, 1024))]
            serial = pool.submit(replay, [args.serial, "--radii"], rows)
            tbb = pool.submit(replay, [args.tbb, "--radii"], rows)
            jobs = [pool.submit(reference, [args.smlib, "--fillet-topology"], rows[i:i+64])
                    for i in range(0, len(rows), 64)]
            local = serial.result()
            other = tbb.result()
            original = [line for job in jobs for line in job.result()]
            if local != other or len(rows) != len(original):
                raise RuntimeError("different local variants or missing reference values")
            for (kind, line, _), ref, ts, parallel in zip(rows, original, local, other):
                for key, value in zip(names, (line, ref, ts, parallel)):
                    hashes[key].update((value+"\n").encode())
                counts = ref.split()[1:]
                native, _ = read(ts, True)
                if len(counts) != 3:
                    status = ref.partition(" ")[2]
                    exceptions.append(dict(input=line, smlib=ref, local=ts))
                else:
                    v, e, f = map(int, counts)
                    if v-e+f != 2 or min(v, e, f) < 4:
                        raise ValueError((line, ref))
                    status = "v{}_e{}_f{}".format(v, e, f)
                    if native == "refused":
                        status += "_local_refused"
                    elif native != (v, e, f):
                        status += "_counts_differ"
                        exceptions.append(dict(input=line, smlib=ref, local=ts))
                groups[kind][status] += 1
    result = dict(seed=SEED, samples=args.samples, groups=groups, exceptions=exceptions,
                  hashes={k: h.hexdigest() for k, h in hashes.items()})
    args.output.write_text(json.dumps(result, sort_keys=True, indent=2)+"\n")
    print(groups)


def retry(smlib, report, output):
    """Recheck each stalled case in a fresh process with a larger time allowance."""
    data = json.loads(report.read_text())
    blocked = {row["input"] for row in data["timeouts"]}
    selected = [row for row in cases(data["samples"]) if row[1] in blocked]
    if len(selected) != len(blocked) or data["seed"] != SEED:
        raise ValueError("could not regenerate timeout cases")

    def isolate(row):
        try:
            result = replay([smlib], [row], 5)[0]
        except subprocess.TimeoutExpired:
            result = None
        return dict(input=row[1], output=result)

    with ThreadPoolExecutor(max_workers=3) as pool:
        answers = list(pool.map(isolate, selected))
    record = dict(seconds=5, samples=len(answers), source=sha256(report.read_bytes()).hexdigest(),
                  timeouts=sum(row["output"] is None for row in answers), answers=answers)
    output.write_text(json.dumps(record, sort_keys=True, indent=2)+"\n")
    print("Unresolved after isolated retry", record["timeouts"], "of", len(answers))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("smlib", "serial", "tbb", "output"):
        parser.add_argument(name, type=Path)
    parser.add_argument("--samples", type=int, default=12000)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--retry-from", type=Path, help="replay only saved SMLib timeouts")
    mode.add_argument("--topology", action="store_true", help="isolate construction from integration")
    args = parser.parse_args()
    if args.retry_from:
        retry(args.smlib, args.retry_from, args.output)
        return
    if args.samples < 1:
        parser.error("positive sample count required")
    if args.topology:
        topology(args)
        return
    record = test(args)
    print(record["groups"])
    args.output.write_text(json.dumps(record, sort_keys=True, indent=2)+"\n")
    if any(error > 1.e-9 for key, error in record["maxima"].items() if key.startswith("local_formula/")):
        raise SystemExit("local measurement disagrees with analytic strips")


if __name__ == "__main__":
    main()
