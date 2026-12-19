"""Verify every Layer3D shell stream before accepting any timing from its producer."""

import argparse
import csv
import hashlib
from pathlib import Path
import re
import statistics
import subprocess
import tempfile

# Corner count (zero for mixed patches), samples, byte count and little-endian float32 SHA-256.
STREAMS = (
    (0, 1000, 42906212, "11fcf133491e188b0393c1742a5f394ef523a211856724cff9632e0ba304822b"),
    (2048, 8, 7275104, "bf5bc8d2d40458d231b94ee2bfedf292f76370cbc21d0212f37a6d9bae208402"),
)


def verify(program, stream):
    """Hash the four states incrementally and return microseconds per model for each edit."""
    sides, cases, expected_size, expected_hash = stream
    digest = hashlib.sha256()
    size = 0
    command = [program, str(cases), str(sides)]
    with tempfile.TemporaryFile() as log:
        with subprocess.Popen(command, stdout=subprocess.PIPE, stderr=log) as process:
            for block in iter(lambda: process.stdout.read(1024 * 1024), b""):
                digest.update(block)
                size += len(block)
        log.seek(0)
        report = log.read().decode()
        if process.returncode:
            raise RuntimeError(f"{program} failed on {sides} corners\n{report}")
    if size != expected_size or digest.hexdigest() != expected_hash:
        raise ValueError(f"{program} mismatch in {size} bytes with SHA256 {digest.hexdigest()}")
    match = re.fullmatch(r"cases=(\d+) create_us=([\d.]+) front_us=([\d.]+) back_us=([\d.]+)",
                         report.strip())
    if not match or int(match[1]) != cases:
        raise ValueError(f"Missing timing data from {program}\n{report}")
    return tuple(map(float, match.groups()[1:]))


def main():
    """Rotate the launch order to compare independent builds with identical output."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    parser.add_argument("builds", nargs="+", metavar="NAME=PROGRAM")
    parser.add_argument("--rounds", type=int, default=7)
    args = parser.parse_args()
    programs = {}
    for spec in args.builds:
        name, sep, path = spec.partition("=")
        if not sep or not path or not name or name in programs:
            parser.error("Each program needs a unique label and an executable path")
        programs[name] = Path(path).resolve(strict=True)
    if args.rounds < 1:
        parser.error("At least one round is required")
    rows = []
    for stream in STREAMS:
        sides, count, _, digest = stream
        samples = {name: [] for name in programs}
        names = list(programs)
        for index in range(args.rounds):
            rotate = index % len(names)
            for name in names[rotate:] + names[:rotate]:
                values = verify(programs[name], stream)
                samples[name].append(values)
                rows.append([sides, count, index + 1, name, *values, digest])
        for name, values in samples.items():
            medians = [statistics.median(stage) for stage in zip(*values)]
            print(sides, name, *medians, flush=True)
    with args.output.open("w", newline="") as output:
        writer = csv.writer(output, lineterminator="\n")
        writer.writerow(["sides", "cases", "round", "build", "create_us", "front_us",
                         "back_us", "sha256"])
        writer.writerows(rows)


if __name__ == "__main__":
    main()
