"""Interrupt a private group of compressed and plain overwrites at publication boundaries."""

import argparse
import csv
import os
from pathlib import Path
import random
import signal
import subprocess
import tempfile
import time


def probe(binary, seed, target, delay, timed):
    """Kill only our own writer. Require the same complete result across both reopens."""
    with tempfile.TemporaryDirectory(dir=seed.parent) as directory:
        root = Path(directory)
        os.link(seed / "volume", root / "volume")
        suffix = "-timed" if timed else ""
        with subprocess.Popen([binary, "publish" + suffix, root, "17000"], stdin=subprocess.PIPE,
                              stdout=subprocess.PIPE, text=True) as child:
            try:
                if child.stdout.readline().strip() != "pending":
                    raise RuntimeError("Writer failed before staging")
                if target != "pending":
                    child.stdin.write("f")
                    child.stdin.flush()
                    if timed and child.stdout.readline().strip() != "slice":
                        raise RuntimeError("Writer failed before the first timer slice")
                    if target == "durable":
                        if child.stdout.readline().strip() != "durable":
                            raise RuntimeError("Writer failed before Flush")
                    else:
                        time.sleep(delay / 1e6)
            finally:
                child.kill()
                code = child.wait(timeout=30)
            if code != -signal.SIGKILL:
                raise RuntimeError(f"Writer exited unexpectedly with {code}")
            confirmed = target == "durable" or "durable" in child.stdout.read()
        state = subprocess.check_output([binary, "recover" + suffix, root, "17000"],
                                        text=True).strip()
        allowed = {"old", "new"}
        if timed:
            allowed.update(f"prefix-{i}" for i in range(4096, 17000, 4096))
            if target != "pending":
                allowed.discard("old")
        if state not in allowed or (confirmed and state != "new") or (
                target == "pending" and state != "old"):
            raise RuntimeError(f"Unexpected state {state} at {target}")
        return int(confirmed), state


def main():
    """Create a new seed and report the observed outcome of each interruption."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=Path)
    parser.add_argument("report", type=Path)
    parser.add_argument("--rounds", type=int, default=4)
    parser.add_argument("--timed", action="store_true",
                        help="Interrupt timer slices containing interleaved rewrites")
    args = parser.parse_args()
    binary = args.binary.resolve(strict=True)
    if args.rounds < 1:
        parser.error("rounds must be positive")
    randomizer = random.Random(6321)
    with tempfile.TemporaryDirectory() as directory, args.report.open("x", newline="") as stream:
        writer = csv.writer(stream, lineterminator="\n")
        writer.writerow(("round", "target", "delay_us", "confirmed", "recovered"))
        seed = Path(directory) / "seed"
        subprocess.run([binary, "seed", seed, "17000"], check=True, stdout=subprocess.DEVNULL)
        for trial in range(args.rounds):
            mid = ("slice", "delayed") if args.timed else ("flush", "flush")
            for target in ("pending", *mid, "durable"):
                delay = randomizer.randrange(300000) if target in ("delayed", "flush") else 0
                result = probe(binary, seed, target, delay, args.timed)
                writer.writerow((trial, target, delay, *result))
                stream.flush()


if __name__ == "__main__":
    main()
