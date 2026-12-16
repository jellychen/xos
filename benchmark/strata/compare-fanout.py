"""Replay one exact full-working-set fanout schedule against a local LayerFS checkout."""

import argparse
import csv
import hashlib
import os
from pathlib import Path
import runpy
import subprocess
import tempfile


def main():
    """Build in a temporary tree and keep only the measured trace and checked results."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("checkout", type=Path)
    parser.add_argument("fanout", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--files", type=int, default=1000000)
    parser.add_argument("--requests", type=int, default=262144)
    parser.add_argument("--seed", type=int, default=6321)
    args = parser.parse_args()
    if not 1 <= args.files <= 1000000 or not 1 <= args.requests <= 10000000:
        parser.error("Unsupported file or request count")
    checkout = args.checkout.resolve(strict=True)
    fanout = args.fanout.resolve(strict=True)
    out = args.output.resolve()
    out.mkdir()
    client = runpy.run_path(str(Path(__file__).with_name("compare-layerfs.py")))
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        env = {**os.environ, "TMPDIR": tmp, "CARGO_TARGET_DIR": str(root / "build"),
               "STRATA_LAYER_DEFAULTS": "1", "LAYERFS_CALLER": "strata-test"}
        env.pop("STRATA_TEST_ENTROPY", None)
        libs = client["build"](checkout, env)
        binary = client["compile_probe"]("layerfs-fanout", checkout, root, libs, env)
        trace = root / "schedule.txt"
        with trace.open("xb") as stream:
            subprocess.run([fanout, "trace", "-", str(args.files), str(args.files),
                            str(args.requests), str(args.seed)], stdout=stream, check=True, env=env)
        digest = hashlib.sha256(trace.read_bytes()).hexdigest()
        target = out / "layerfs.csv"
        log = out / "verification.txt"
        with target.open("xb") as data, log.open("xb") as checks:
            subprocess.run([binary, trace], stdout=data, stderr=checks, env=env, check=True)
        with target.open() as data:
            rows = list(csv.DictReader(data))
        phases = ["first-read", "random-read", "random-write", "mixed"]
        expected = f"verified {args.files} live files, {args.files * 4096} bytes"
        if ([r["phase"] for r in rows] != phases or
                not log.read_text().strip().endswith(expected)):
            raise RuntimeError("Incomplete LayerFS run")
        with (out / "trace.csv").open("x", newline="") as info:
            writer = csv.writer(info, lineterminator="\n")
            writer.writerow(("files", "requests", "seed", "trace_sha256"))
            writer.writerow((args.files, args.requests, args.seed, digest))
        print(expected, flush=True)


if __name__ == "__main__":
    main()
