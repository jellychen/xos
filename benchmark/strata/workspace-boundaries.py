"""Interrupt workspace writes at actual host events, including partial physical writes."""

import argparse
import csv
import os
import tempfile
from pathlib import Path

from receipt_io import EVENTS, JOBS, exercise


def main():
    """Reject missing boundaries, partial logical files and lost confirmed historical bytes."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("program", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--compact-history", action="store_true",
                        help="Probe up to 17 positions per event in strata_compact-history")
    args = parser.parse_args()
    os.environ["STRATA_TEST_WORKSPACES"] = "1"
    binary = args.program.resolve(strict=True)

    def run(job, event, position):
        with tempfile.TemporaryDirectory(prefix="strata-workspace-io-") as folder:
            return exercise(binary, job, event, position, Path(folder).resolve())

    with args.output.open("w", newline="") as stream:
        writer = csv.writer(stream, lineterminator="\n")
        writer.writerow(("job", "event", "ordinal", "available", "state", "role"))
        for job in (("compact",) if args.compact_history else JOBS):
            trace, _ = run(job, -1, 0)
            counts = [int(value) for value in trace[1:]]
            counts.append(counts[2])
            for event, count in enumerate(counts):
                positions = range(1, count + 1)
                if args.compact_history:
                    if not count:
                        raise RuntimeError(f"missing event {EVENTS[event]}")
                    positions = sorted({1 + k * (count - 1) // 16 for k in range(17)})
                for position in positions:
                    report, state = run(job, event, position)
                    if report[0] != "cut":
                        raise RuntimeError((job, event, position, report))
                    writer.writerow((job, EVENTS[event], position, count, state, report[3]))
                    stream.flush()


if __name__ == "__main__":
    main()
