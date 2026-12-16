"""Count LayerFS independent payload encodings and validate cache-free range decodes."""

import argparse
import csv
import os
from pathlib import Path
import runpy
import subprocess
import tempfile


def main():
    """Use the exact page requests from the media I/O benchmark, without a filesystem."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("corpus", type=Path)
    parser.add_argument("checkout", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--probe", type=Path)
    parser.add_argument("--rounds", type=int, default=3)
    parser.add_argument("--requests", type=int, default=8192)
    args = parser.parse_args()
    if min(args.rounds, args.requests) < 1:
        parser.error("Positive round and request counts required")
    corpus = args.corpus.resolve(strict=True)
    checkout = args.checkout.resolve(strict=True)
    here = Path(__file__).parent
    client = runpy.run_path(str(here / "compare-layerfs.py"))
    schedule = runpy.run_path(str(here / "compare-media-io.py"))["schedule"]
    with (corpus / "manifest.csv").open() as manifest:
        entries = list(csv.DictReader(manifest))
    with tempfile.TemporaryDirectory(dir=corpus.parent) as temp:
        scratch = Path(temp)
        env = dict(os.environ, CARGO_TARGET_DIR=str(scratch / "cargo"), TMPDIR=temp)
        if args.probe:
            probe = args.probe.resolve(strict=True)
        else:
            libs = client["build"](checkout, env)
            probe = client["compile_probe"]("layerfs-codec", checkout, scratch, libs, env)
        with args.output.open("x", newline="") as output:
            writer = csv.writer(output, lineterminator="\n")
            writer.writerow(("trial seed kind trace_sha256 files bytes objects stored "
                             "stored_bytes frame_bytes requests compressed_requests "
                             "decode_calls decoded_bytes verified").split())
            for trial in range(1, args.rounds + 1):
                seed = 6320 + trial
                for kind in ("image", "audio", "video"):
                    rows = [r for r in entries if r["kind"] == kind]
                    trace = scratch / f"{kind}-{seed}"
                    digest = schedule(rows, args.requests, seed, trace)
                    result = subprocess.check_output([probe, corpus / kind, trace], env=env,
                                                     cwd=temp, text=True, timeout=1200)
                    values = list(map(int, result.strip().split(",")))
                    if (len(values) != 10 or values[0] != len(rows) or
                            values[1] != sum(int(r["bytes"]) for r in rows) or
                            values[6] != args.requests or min(values) < 0 or
                            values[3] > values[2] or not values[4] <= values[5] <= values[1] or
                            values[7] > min(values[6], values[8])):
                        raise ValueError(result)
                    writer.writerow([trial, seed, kind, digest, *values, "pass"])
                    output.flush()


if __name__ == "__main__":
    main()
