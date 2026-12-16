"""Replay identical page selection and media patches on native, Strata and LayerFS."""

import argparse
from bisect import bisect_right
import csv
from contextlib import ExitStack
import hashlib
import math
import os
from pathlib import Path
import random
import re
import runpy
import subprocess
import tempfile


PAGE = 4096
PHASES = ("create", "seq-write", "seq-read", "random-read",
          "random-write", "random-after", "scan-after")


def schedule(rows, count, seed, path):
    """Sample full 4 KiB media pages uniformly, weighting files by their eligible bytes."""
    ends = []
    for row in rows:
        ends.append((ends[-1] if ends else 0) + int(row["bytes"]) // PAGE)
    if not ends or ends[-1] < 2:
        raise ValueError("Two complete blocks required")
    rng = random.Random(seed)

    def position(block):
        """Locate an aligned page in a nonempty file, skipping short tails."""
        index = bisect_right(ends, block)
        return index, (block - (ends[index - 1] if index else 0)) * PAGE

    with path.open("x", newline="\n") as stream:
        print(len(rows), count, file=stream)
        for row in rows:
            print(row["name"], file=stream)
        for _ in range(count):
            block = rng.randrange(ends[-1])
            donor = rng.randrange(ends[-1] - 1)
            print(*position(block), *position(donor + (donor >= block)), file=stream)
    return hashlib.sha256(path.read_bytes()).hexdigest()


def check(text, engine, files, size, requests, revisit=False, reopen=False):
    """Reject missing checks, partial phases and incorrectly labeled transfer rates."""
    lines = list(csv.reader(text.splitlines()))
    phases = PHASES[:2] + ("random-first", "random-repeat") + PHASES[2:] if revisit else PHASES
    if reopen:
        phases = phases[:4] + ("reopen-first", "reopen-repeat", "reopen-scan")
    if (not lines or not all(lines) or lines[-1] != ["verified", str(files), str(size)] or
            [r[0] for r in lines[:-1]] != list(phases)):
        raise ValueError(f"Incomplete {engine} trace")
    samples = []
    for phase, operations, length, elapsed, sync, p50, p99, peak in lines[:-1]:
        random_io = phase.startswith("random-") or phase in ("reopen-first", "reopen-repeat")
        if int(operations) != (requests if random_io else files):
            raise ValueError(phase)
        if int(length) != (requests * PAGE if random_io else 0 if phase == "create" else size):
            raise ValueError(phase)
        seconds = float(elapsed)
        if sync and (not math.isfinite(float(sync)) or float(sync) < 0):
            raise ValueError(sync)
        if not math.isfinite(seconds) or seconds <= 0 or bool(sync) == (engine == "layerfs"):
            raise ValueError(elapsed)
        units = int(operations) if random_io or phase == "create" else int(length) / (1 << 20)
        synced = bool(sync) and phase in {"seq-write", "random-write", "create"}
        samples.append([phase, operations, length, elapsed, sync if synced else "",
                        round(units / seconds, 3),
                        round(units / (seconds + float(sync)), 3) if synced else "",
                        p50, p99, peak])
    return samples


def main():
    """Keep all verified trials and repeat each trace in a rotating provider order."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("corpus", type=Path)
    parser.add_argument("local", type=Path, help="strata_media-io")
    parser.add_argument("checkout", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--probe", type=Path, help="Reuse a compiled layerfs-media probe")
    parser.add_argument("--kinds", nargs="+", help="Default to all original or staged groups")
    parser.add_argument("--baseline", type=Path, help="Previous Strata binary built with this probe")
    parser.add_argument("--revisit", action="store_true", help="Read twice before the full scan")
    parser.add_argument("--traffic", action="store_true", help="Record Strata read traffic separately")
    parser.add_argument("--layer-traffic", action="store_true",
                        help="Count local overlay copies and immutable base requests in the fixture")
    parser.add_argument("--rounds", type=int, default=3)
    parser.add_argument("--requests", type=int, default=8192)
    args = parser.parse_args()
    if min(args.rounds, args.requests) < 1:
        parser.error("Positive round and request counts required")
    corpus = args.corpus.resolve(strict=True)
    local = args.local.resolve(strict=True)
    checkout = args.checkout.resolve(strict=True)
    output = args.output.resolve()
    output.mkdir()
    with (corpus / "manifest.csv").open() as manifest:
        entries = list(csv.DictReader(manifest))
    args.kinds = args.kinds or list(dict.fromkeys(r["kind"] for r in entries))
    if (not args.kinds or len(set(args.kinds)) != len(args.kinds) or
            any(not re.fullmatch(r"[a-z]+(-[0-9]+)*", k) for k in args.kinds)):
        parser.error("Choose distinct media classes or numeric layouts")
    baseline = args.baseline.resolve(strict=True) if args.baseline else None
    env = {k: v for k, v in os.environ.items()
           if not k.startswith("STRATA_") and not k.startswith("MEDIA_")}
    if args.revisit:
        env["MEDIA_REVISIT"] = "1"
    env.update(STRATA_TEST_WORKSPACES="1", STRATA_LAYER_DEFAULTS="1", LAYERFS_CALLER="strata-test")
    with tempfile.TemporaryDirectory(dir=corpus.parent) as root:
        scratch = Path(root)
        if args.probe:
            probe = args.probe.resolve(strict=True)
        else:
            client = runpy.run_path(str(Path(__file__).with_name("compare-layerfs.py")))
            env.update(CARGO_TARGET_DIR=str(scratch / "cache"), TMPDIR=root)
            libs = client["build"](checkout, env)
            probe = client["compile_probe"]("layerfs-media", checkout, scratch, libs, env)
        with ExitStack() as files:
            stream = files.enter_context((output / "trials.csv").open("x", newline=""))
            if args.traffic:
                traffic = files.enter_context((output / "traffic.csv").open("x", newline=""))
                counters = csv.writer(traffic, lineterminator="\n")
                counters.writerow("trial kind engine phase content_reads content_bytes "
                                  "slice_hits groups metadata_bytes".split())
            if args.layer_traffic:
                overlay = files.enter_context((output / "overlay.csv").open("x", newline=""))
                layer = csv.writer(overlay, lineterminator="\n")
                layer.writerow("trial seed kind trace_sha256 phase bytes write_bytes cells partial "
                               "local_copy_bytes base_requests base_hits base_misses "
                               "authenticated_bytes payload_batches payload_bytes".split())
            writer = csv.writer(stream, lineterminator="\n")
            writer.writerow(["trial", "seed", "kind", "engine", "phase", "ops", "bytes",
                             "seconds", "barrier_s", "front", "with_barrier", "p50_us",
                             "p99_us", "max_us", "trace_sha256", "verified"])
            for trial in range(1, args.rounds + 1):
                for number, kind in enumerate(args.kinds):
                    rows = [r for r in entries if r["kind"] == kind]
                    size = sum(int(r["bytes"]) for r in rows)
                    trace = scratch / f"{trial}-{kind}.txt"
                    seed = 6320 + trial
                    sha = schedule(rows, args.requests, seed, trace)
                    engines = ["native", "strata", "layerfs"]
                    if baseline:
                        engines.append("before")
                    first = (number + trial - 1) % len(engines)
                    for engine in engines[first:] + engines[:first]:
                        with tempfile.TemporaryDirectory(dir=scratch) as tmp:
                            work = Path(tmp)
                            binary = baseline if engine == "before" else local
                            backend = "strata" if engine == "before" else engine
                            cmd = ([probe, corpus / kind, trace] if engine == "layerfs" else
                                   [binary, backend, corpus / kind, trace, work / "store"])
                            log = output / f"{kind}-{trial}-{engine}.csv"
                            child = {**env, "TMPDIR": tmp}
                            if args.layer_traffic and backend == "layerfs":
                                child["MEDIA_LAYER_PROFILE"] = "1"
                            if args.traffic and backend == "strata":
                                child["MEDIA_READ_PROFILE"] = "1"
                            with log.open("x") as target, log.with_suffix(".err").open("x") as err:
                                subprocess.run(cmd, env=child, cwd=work, stdout=target, stderr=err,
                                               check=True, timeout=900)
                            data = check(log.read_text(), engine, len(rows), size,
                                         args.requests, args.revisit)
                            if args.traffic and backend == "strata":
                                text = log.with_suffix(".err").read_text()
                                events = list(csv.reader(text.splitlines()))
                                if (any(len(row) != 6 for row in events) or
                                        [row[0] for row in events] != [row[0] for row in data]):
                                    raise ValueError(f"Invalid traffic counters for {log}")
                                for phase, *values in events:
                                    counters.writerow([trial, kind, engine, phase, *map(int, values)])
                                traffic.flush()
                            if args.layer_traffic and backend == "layerfs":
                                text = log.with_suffix(".err").read_text()
                                events = list(csv.reader(text.splitlines()))
                                if (any(len(row) != 11 for row in events) or
                                        [row[0] for row in events] != [row[0] for row in data]):
                                    raise ValueError(f"Missing LayerFS diagnostics for {log}")
                                for sample, (phase, *values) in zip(data, events):
                                    layer.writerow([trial, seed, kind, sha, phase, sample[2],
                                                    *map(int, values)])
                                overlay.flush()
                            for result in data:
                                writer.writerow([trial, seed, kind, engine, *result, sha, "pass"])
                            stream.flush()
                            print(trial, kind, engine, *(r[5] for r in data), flush=True)


if __name__ == "__main__":
    main()
