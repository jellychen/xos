"""Compare process death at the same public write boundaries using independent private volumes."""

import argparse
import csv
import os
import random
import runpy
import select
import signal
import subprocess
import tempfile
import time
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

from receipt_io import compare_native


def receive(stream, expected: str, length: int) -> list[str]:
    """Read one small receipt with a timeout. Writers never emit data file contents."""
    if not select.select([stream], [], [], 30)[0]:
        raise TimeoutError(f"no {expected} from writer")
    parts = stream.readline().decode().split()
    if len(parts) != length + 1 or parts[0] != expected:
        raise RuntimeError(f"expected {expected}, got {parts!r}")
    return parts[1:]


def check(binary: Path, delay: int, folder: Path) -> tuple:
    """Require the full old or new head and every externally acknowledged revision."""
    env = {**os.environ, "TMPDIR": str(folder), "LAYERFS_CALLER": "strata-test"}
    env.pop("STRATA_RECEIPT_JOB", None)
    env.pop("STRATA_RECEIPT_POINT", None)
    with subprocess.Popen([binary, "write", folder], stdin=subprocess.PIPE,
                          stdout=subprocess.PIPE, cwd=folder, env=env, bufsize=0) as child:
        try:
            ids = receive(child.stdout, "ready", 2)
            start = time.monotonic_ns()
            child.stdin.write(b"g")
            if delay < 0:
                ids.extend(receive(child.stdout, "confirmed", 1))
            elif delay:
                time.sleep(delay / 1e6)
            elapsed = (time.monotonic_ns() - start) // 1000
            child.kill()
            if child.wait(timeout=30) != -signal.SIGKILL:
                raise RuntimeError("writer did not die from SIGKILL")
            trailing = child.stdout.read()
            if trailing:
                tokens = trailing.decode().split()
                if len(ids) != 2 or len(tokens) != 2 or tokens[0] != "confirmed":
                    raise RuntimeError(f"invalid trailing receipt {trailing!r}")
                ids.append(tokens[1])
            if len(set(ids)) != len(ids):
                raise RuntimeError("duplicate version ID")
        finally:
            if child.poll() is None:
                child.kill()
    result = subprocess.run([binary, "read", folder, *ids], env=env, cwd=folder,
                            stdout=subprocess.PIPE, text=True, timeout=30, check=True)
    state = result.stdout.strip()
    if state not in ("old", "new") or (len(ids) == 3 and state != "new"):
        raise RuntimeError(f"inconsistent reopened state {state!r}")
    return elapsed, len(ids), state


def compare(args, sdk: Path) -> None:
    """Alternate backend order with identical delays. No failed trial is retried."""
    rng = random.Random(args.seed)
    delays = [rng.choice((0, 50, 250, 500, 1000, 2000, 4000, 8000, 16000, 32000))
              for _ in range(args.count)]
    delays.extend([-1] * args.confirmed)
    binaries = (("strata", args.strata.resolve(strict=True)), ("layerfs", sdk))

    def pair(trial):
        delay = delays[trial]
        rows = []
        for name, binary in binaries[::1 if trial % 2 else -1]:
            with tempfile.TemporaryDirectory(prefix="receipt-") as folder:
                try:
                    values = check(binary, delay, Path(folder).resolve())
                    rows.append((trial + 1, name, delay, *values, "pass"))
                except (OSError, ValueError, RuntimeError, subprocess.SubprocessError) as exc:
                    rows.append((trial + 1, name, delay, "", "", "", str(exc)))
        return rows

    with args.output.open("w", newline="") as output, ThreadPoolExecutor(args.jobs) as pool:
        writer = csv.writer(output, lineterminator="\n")
        writer.writerow(("trial", "backend", "delay_us", "elapsed_us", "receipts", "head", "result"))
        failed = 0
        for rows in pool.map(pair, range(len(delays))):
            writer.writerows(rows)
            output.flush()
            failed += sum(row[-1] != "pass" for row in rows)
        if failed:
            raise SystemExit(f"{failed} failed checks, see {args.output}")


def main() -> None:
    """Compile only the public LayerFS SDK probe if no previously built binary was supplied."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("strata", type=Path)
    source = parser.add_mutually_exclusive_group(required=True)
    source.add_argument("--checkout", type=Path)
    source.add_argument("--sdk", type=Path)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--count", type=int, default=100)
    parser.add_argument("--confirmed", type=int, default=100)
    parser.add_argument("--jobs", type=int, default=1)
    parser.add_argument("--seed", type=int, default=1215)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--native", action="store_true", help="kill inside actual native calls")
    mode.add_argument("--write-sweep", action="store_true", help="tear each write of one replacement")
    args = parser.parse_args()
    if args.count < 0 or args.confirmed < 0 or not args.count + args.confirmed or args.jobs < 1:
        parser.error("positive test volume and worker count required")
    execute = compare_native if args.native or args.write_sweep else compare
    if args.sdk:
        execute(args, args.sdk.resolve(strict=True))
        return
    tools = runpy.run_path(str(Path(__file__).with_name("compare-layerfs.py")))
    with tempfile.TemporaryDirectory(prefix="recovery-") as folder:
        scratch = Path(folder)
        checkout = args.checkout.resolve(strict=True)
        env = {**os.environ, "CARGO_TARGET_DIR": str(scratch / "build")}
        libs = tools["build"](checkout, env)
        sdk = tools["compile_probe"]("layerfs-receipt", checkout, scratch, libs, env)
        execute(args, sdk)


if __name__ == "__main__":
    main()
