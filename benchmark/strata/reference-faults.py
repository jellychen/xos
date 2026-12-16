"""Stop private writers at observed I/O boundaries and verify the graph or whole spill groups."""

import argparse
from concurrent.futures import ThreadPoolExecutor
import csv
import os
from pathlib import Path
import random
import shutil
import signal
import subprocess
import tempfile

from receipt_io import EVENTS, notice


JOBS = ("republish", "forward", "replace", "rollback", "trim", "compact", "merge")
SPILLS = ("spill", "wide-spill", "sliced-spill", "linked-spill", "timed-spill", "checkpoint-spill",
          "rewrite-spill")


def check(binary, folder, job, environment):
    """Require two consistent opens, a full reference comparison and offline inspection."""
    result = subprocess.run([binary, "fault", "verify", job], cwd=folder, env=environment,
                            capture_output=True, text=True, timeout=90)
    state = result.stdout.strip()
    partial = job in SPILLS and job != "checkpoint-spill"
    allowed = ("old", "first", "second", "new") if partial else ("old", "new")
    if result.returncode or state not in allowed:
        raise ValueError(f"invalid recovery {state!r} {result.stderr[:160]}")
    return state


def exercise(binary, base, job, event, ordinal, env):
    """Kill the child only when its instrumented operation matches the requested ordinal."""
    env = {**env, "STRATA_RECEIPT_POINT": f"{event},{ordinal}"}
    with tempfile.TemporaryDirectory(dir=base.parent) as folder:
        for name in ("data", "expected"):
            shutil.copyfile(base / name, Path(folder) / name)
        with subprocess.Popen([binary, "fault", "write", job], env=env, cwd=folder,
                              stdout=subprocess.PIPE, bufsize=0) as child:
            try:
                trace = notice(child.stdout)
                if event == -1:
                    if len(trace) != 9 or trace[0] != "trace":
                        raise ValueError(f"invalid trace {trace}")
                else:
                    if len(trace) != 4 or trace[:3] != ["cut", str(event), str(ordinal)]:
                        raise ValueError(f"boundary not reached {trace}")
                child.kill()
                if child.wait(timeout=60) != -signal.SIGKILL:
                    raise ValueError("missing SIGKILL")
            finally:
                if child.poll() is None:
                    child.kill()
        state = check(binary, folder, job, env)
        if event == -1 and state != ("old" if job == "compact" else "new"):
            raise ValueError(f"wrong synchronized result {job} {state}")
        return trace, state


def sweep(binary, root, layout, job, env, pool, writer, limit):
    """Count actual calls for one confirmed fixture before replaying the selected boundaries."""
    base = root / f"{layout}-{job}"
    base.mkdir()
    subprocess.run([binary, "fault", "prepare", job], cwd=base, env=env, check=True, timeout=90)
    if check(binary, base, job, env) != "old":
        raise ValueError("incorrect initial state")
    trace, confirmed = exercise(binary, base, job, -1, 0, env)
    writer.writerow((layout, job, "confirmed", 1, 1, "main", confirmed, "pass"))
    counts = list(map(int, trace[1:]))
    if counts[::2] != counts[1::2] or not counts[2] or not counts[4]:
        raise ValueError(f"unpaired or missing operations {trace}")
    counts.append(counts[2])
    print(layout, job, counts, flush=True)

    def run(pair):
        event, ordinal = pair
        prefix = (layout, job, EVENTS[event], ordinal, counts[event])
        try:
            cut, state = exercise(binary, base, job, event, ordinal, env)
            return (*prefix, cut[-1], state, "pass")
        except (OSError, RuntimeError, ValueError, subprocess.SubprocessError) as error:
            return (*prefix, "", "", str(error))

    failures = 0
    cases = []
    for event, total in enumerate(counts):
        ordinals = range(1, total + 1)
        if limit and total > limit:
            # Retain both edges and a reproducible spread of interior events.
            rng = random.Random(f"{layout}:{job}:{event}:20261216")
            ordinals = [1, *sorted(rng.sample(range(2, total), limit - 2)), total]
        cases.extend((event, n) for n in ordinals)
    for row in pool.map(run, cases):
        writer.writerow(row)
        if row[-1] != "pass":
            print(row, flush=True)
            failures += 1
    return failures, len(cases) + 1


def main():
    """Write the complete outcome matrix even when a particular recovery fails."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--workers", type=int, default=3)
    parser.add_argument("--backend", choices=("default", "default-wal"), default="default")
    parser.add_argument("--jobs", choices=(*JOBS, *SPILLS), nargs="+", default=JOBS)
    parser.add_argument("--per-event", type=int, default=0,
                        help="wide-spill only, at least two cuts per event class or zero for all")
    args = parser.parse_args()
    if set(args.jobs).intersection(SPILLS) and (not set(args.jobs).issubset(SPILLS)
                                               or args.backend != "default"):
        parser.error("Use strata_pressure with spill jobs and buffered LOG")
    if args.per_event and (args.per_event < 2 or args.jobs != ["wide-spill"]):
        parser.error("--per-event requires --jobs wide-spill and a limit of at least two")
    binary = args.binary.resolve(strict=True)
    env = {k: v for k, v in os.environ.items() if not k.startswith(("STRATA_TEST_", "STRATA_RECEIPT_"))}
    env["STRATA_TEST_BACKEND"] = args.backend
    failed = tested = 0
    with args.output.open("x", newline="") as stream, tempfile.TemporaryDirectory() as storage:
        writer = csv.writer(stream, lineterminator="\n")
        writer.writerow(("layout", "job", "event", "ordinal", "observed", "file", "state", "result"))
        with ThreadPoolExecutor(max_workers=args.workers) as pool:
            for layout in ("single", "shared"):
                if layout == "shared":
                    env["STRATA_TEST_WORKSPACES"] = "1"
                for job in args.jobs:
                    errors, count = sweep(binary, Path(storage), layout, job, env, pool, writer,
                                          args.per_event)
                    failed += errors
                    tested += count
                    stream.flush()
    print(f"{tested} requested cuts, {failed} failures")
    if failed:
        raise SystemExit(1)


if __name__ == "__main__":
    main()
