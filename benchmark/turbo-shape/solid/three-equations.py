"""Check scaled pivots, status and all solution bits across implementations."""

import argparse
from collections import Counter
import hashlib
import json
from pathlib import Path
import subprocess


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("reference", "serial", "parallel", "report"):
        parser.add_argument(name, type=Path)
    parser.add_argument("--order", type=int, choices=(3, 4, 5), default=3)
    args = parser.parse_args()
    emit = {3: "--emit", 4: "--emit-four", 5: "--emit-five"}[args.order]
    rows = {}
    hashes = {}
    for name in ("reference", "serial", "parallel"):
        output = subprocess.check_output([getattr(args, name), emit])
        hashes[name] = hashlib.sha256(output).hexdigest()
        rows[name] = output.splitlines()
        if len(rows[name]) != 100000:
            raise ValueError(f"unexpected system count for {name}")
    counts = Counter()
    for i, (original, local, parallel) in enumerate(zip(*rows.values(), strict=True)):
        code, *bits = original.split()
        if code not in (b"0", b"1", b"2") or len(bits) != args.order:
            raise ValueError(f"invalid reference record {i}")
        counts[("regular", "warning", "rejected")[int(code)]] += 1
        if original != local or original != parallel:
            raise ValueError(f"system {i}: {original}, {local}, {parallel}")
    report = dict(method="SmMatrix::SolveLinearSystem", seed=219419,
                  count=sum(counts.values()), statuses=counts, sha256=hashes)
    if args.order != 3:
        report["order"] = args.order
    text = json.dumps(report, indent=2)
    args.report.write_text(text + "\n", encoding="utf8")
    print(text)


if __name__ == "__main__":
    main()
