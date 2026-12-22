"""Compare original and rebuilt faces, edge reports and end-to-end edit timings."""

import argparse
import hashlib
import json
from pathlib import Path
import statistics
import subprocess


def timed(command, data):
    run = subprocess.run(command, input=data, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    if run.returncode:
        raise ValueError(run.stderr.decode())
    return run.stdout, int(run.stderr)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("native", "rust", "out"):
        parser.add_argument("--" + name, type=Path, required=True)
    parser.add_argument("--repeat", type=int, default=3)
    args = parser.parse_args()
    if args.repeat < 1:
        parser.error("positive repeat count required")
    local, original = [], []
    report = {}
    for _ in range(args.repeat):
        frames, ns = timed([args.native, "--emit"], b"")
        result, reference = timed([args.rust], frames)
        fields = dict(item.split("=") for item in result.decode().split())
        current = {k: float(v) if k.startswith("max") else int(v) for k, v in fields.items()}
        current["frames_sha256"] = hashlib.sha256(frames).hexdigest()
        if report and report != current:
            raise ValueError("non-reproducible edit output")
        report = current
        local.append(ns)
        original.append(reference)
    report.update(native_total_ns=local, rust_total_ns=original,
                  speedup=statistics.median(original) / statistics.median(local))
    text = json.dumps(report, sort_keys=True, indent=2)
    print(text)
    args.out.write_text(text + "\n")


if __name__ == "__main__":
    main()
