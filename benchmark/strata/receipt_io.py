"""Kill isolated Strata and LayerFS writers at equivalent native I/O boundaries."""

import csv
import os
import select
import signal
import subprocess
import tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path


JOBS = ("write", "create", "mkdir", "rename", "delete", "copy", "shrink", "zero",
        "batch", "read", "compact")
EVENTS = ("before-read", "after-read", "before-write", "after-write",
          "before-sync", "after-sync", "before-truncate", "after-truncate", "half-write")


def notice(stream):
    """Wait for exactly one small, flushed synchronization message."""
    if not select.select([stream], [], [], 30)[0]:
        raise TimeoutError("no native event from writer")
    parts = stream.readline().decode().split()
    if not parts:
        raise RuntimeError("writer terminated without a result")
    return parts


def exercise(binary, job, event, position, folder):
    """Calibrate or kill one mutation, then inspect it through a fresh process."""
    env = {**os.environ, "STRATA_RECEIPT_JOB": job, "STRATA_RECEIPT_POINT": f"{event},{position}",
           "TMPDIR": str(folder), "LAYERFS_CALLER": "strata-test"}
    with subprocess.Popen([binary, "write", folder], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                          cwd=folder, env=env, bufsize=0) as process:
        try:
            try:
                ready = notice(process.stdout)
            except RuntimeError as exc:
                raise RuntimeError("failed before ready") from exc
            if len(ready) != 3 or ready[0] != "ready":
                raise RuntimeError(f"invalid ready message {ready}")
            process.stdin.write(b"g")
            report = notice(process.stdout)
            if report[0] == "cut":
                if len(report) != 4 or report[1:3] != [str(event), str(position)]:
                    raise RuntimeError(f"wrong native boundary {report}")
                process.kill()
                if process.wait(timeout=30) != -signal.SIGKILL:
                    raise RuntimeError("writer was not killed")
            elif report[0] != "trace" or len(report) != 9 or process.wait(timeout=30):
                raise RuntimeError(f"invalid trace {report}")
        finally:
            if process.poll() is None:
                process.kill()
    reader = subprocess.run([binary, "read", folder, *ready[1:]], env=env, cwd=folder,
                            capture_output=True, text=True, timeout=30)
    if reader.returncode:
        raise RuntimeError(f"{job} reopen failed {reader.stderr[:220]}")
    state = reader.stdout.strip()
    if state not in ("old", "new"):
        raise RuntimeError(f"unrecognized recovered state {state}")
    if report[0] == "trace" and (state == "new") != (job not in ("read", "compact")):
        raise RuntimeError(f"completed {job} returned {state}")
    return report, state


def compare_native(args, sdk: Path) -> None:
    """Match first, middle and last actual events, including non-overlapping cases separately."""
    binaries = {"strata": args.strata.resolve(strict=True), "layerfs": sdk}

    def run(case):
        name, job, event, position = case
        with tempfile.TemporaryDirectory(prefix="receipt-io-") as folder:
            return exercise(binaries[name], job, event, position, Path(folder).resolve())

    with ThreadPoolExecutor(args.jobs) as pool, args.output.open("w", newline="") as output:
        writer = csv.writer(output, lineterminator="\n")
        writer.writerow(("backend", "operation", "event", "ordinal", "available", "role",
                         "state", "result"))
        jobs = ("write",) if args.write_sweep else JOBS
        calibration = [(name, job, -1, 0) for job in jobs for name in binaries]
        cases = []
        for case, (report, state) in zip(calibration, pool.map(run, calibration)):
            name, job, *_ = case
            counts = [int(item) for item in report[1:]]
            if not sum(counts):
                raise RuntimeError(f"{name} observed no events in {job}")
            # Torn writes share the same ordinal space as native writes.
            counts.append(counts[2])
            for event, count in enumerate(counts):
                writer.writerow((name, job, EVENTS[event], 0, count, "", state, "calibration"))
                if not count or (args.write_sweep and EVENTS[event] != "half-write"):
                    continue
                positions = range(1, count + 1) if args.write_sweep else sorted({1, (count + 1) // 2, count})
                for position in positions:
                    cases.append(((name, job, event, position), count))
            output.flush()

        def cut(item):
            case, count = item
            name, job, event, position = case
            key = name, job, EVENTS[event], position, count
            try:
                report, state = run(case)
                if report[0] == "trace":
                    return (*key, "", state, "not-reached")
                return (*key, report[3], state, "pass")
            except (OSError, ValueError, RuntimeError, subprocess.SubprocessError) as exc:
                return (*key, "", "", str(exc))

        failed = 0
        for row in pool.map(cut, cases):
            writer.writerow(row)
            output.flush()
            failed += row[-1] not in ("pass", "not-reached")
        if failed:
            raise SystemExit(f"{failed} failing native boundary tests, see {args.output}")
