"""Run the upstream MeshFix executable on exactly the stress runner's polygon OFF files."""

import argparse
import csv
from pathlib import Path
import subprocess
import sys
import tempfile


def evaluate(program, executable, seed, sites):
    """Pair each output with the analytic reference without timing process startup as repair."""
    with tempfile.TemporaryDirectory() as work:
        source = Path(work) / "input.off"
        repaired = Path(work) / "fixed.off"
        args = [program, "1", str(seed)]
        subprocess.run([*args, "--export", sites, source], check=True, capture_output=True)
        with source.open(encoding="ascii") as stream:
            next(stream)
            faces = int(next(stream).split()[1])
        try:
            subprocess.run([executable, source, repaired], cwd=work, timeout=90,
                           check=True, capture_output=True)
            check = subprocess.run([*args, "--external", sites, repaired],
                                   timeout=90, text=True, capture_output=True)
            row = list(csv.DictReader(check.stdout.splitlines()))[0]
            if check.returncode not in (0, 1) or row["status"] not in {"invalid", "clean", "deviated"}:
                raise ValueError("incomplete external audit")
            return [seed, row["family"], faces, row["status"], row["output"], row["lost"],
                    row["added"], row["shape"], row["volume"]]
        except (subprocess.SubprocessError, IndexError, ValueError):
            return [seed, "", faces, "failed", "", "", "", "", ""]


def main():
    """Write one row per submitted mesh, including any upstream failures."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("runner", type=Path)
    parser.add_argument("meshfix", type=Path)
    parser.add_argument("--count", type=int, default=10)
    parser.add_argument("--first", type=int, default=0)
    parser.add_argument("--sites", default="0")
    args = parser.parse_args()
    writer = csv.writer(sys.stdout, lineterminator="\n")
    writer.writerow(["seed", "family", "faces", "status", "output", "lost", "added",
                     "shape", "volume"])
    for seed in range(args.first, args.first + args.count):
        writer.writerow(evaluate(args.runner.resolve(), args.meshfix.resolve(), seed, args.sites))
        sys.stdout.flush()


if __name__ == "__main__":
    main()
