"""Package deterministic triangle inputs and actual slicer outputs in independent family archives."""

import argparse
from concurrent.futures import ProcessPoolExecutor
import csv
import hashlib
from itertools import combinations
import math
from pathlib import Path
import re
import struct
import subprocess
from zipfile import ZipFile, ZIP_DEFLATED, ZipInfo

FIELDS = ("id family stage code message index layers unresolved_layers contacts "
          "support_mm3 estimated_s gcode_bytes").split()
EXTRA = ("faces width_mm depth_mm height_mm solid_mm3 shape_sha256 stl_sha256 gcode_sha256 "
         "filament_mm retractions deposited_layers").split()
FACE = struct.Struct("<12x9f2x")
FILAMENT = re.compile(rb"^G1 X[^\n]*? E([0-9.]+) ", re.M)
MOVES = re.compile(rb"^G0 Z([0-9.]+)|^G1 X", re.M)


def inspect_mesh(stl):
    """Check oriented edge incidence, distinct faces and strictly positive signed volume."""
    edges = set()
    points = set()
    volume = 0.0
    for face in FACE.iter_unpack(memoryview(stl)[84:]):
        a, b, c = face[:3], face[3:6], face[6:]
        points.update((a, b, c))
        for u, v in ((a, b), (b, c), (c, a)):
            if u == v or (u, v) in edges:
                raise ValueError("Repeated or collapsed edge")
            edges.add((u, v))
        x, y, z = (b[0]-a[0], b[1]-a[1], b[2]-a[2])
        i, j, k = (c[0]-a[0], c[1]-a[1], c[2]-a[2])
        normal = (y*k-z*j, z*i-x*k, x*j-y*i)
        if not any(normal):
            raise ValueError("Degenerate triangle")
        volume += a[0]*normal[0] + a[1]*normal[1] + a[2]*normal[2]
    if not math.isfinite(volume) or volume <= 0 or any((v, u) not in edges for u, v in edges):
        raise ValueError("Open or inconsistently oriented mesh")
    extents = [max(axis)-min(axis) for axis in zip(*points)]
    # Pairwise distances ignore translation, orientation, triangle order and STL headers.
    distances = sorted(round(math.dist(u, v) * 10000) for u, v in combinations(points, 2))
    signature = hashlib.sha256(struct.pack(f"<{len(distances)}I", *distances)).hexdigest()
    return [len(edges)//3, *(round(x, 6) for x in extents), round(volume/6, 8), signature]


def deposited_layers(code):
    """Count distinct deposition heights independently of the writer's layer comments."""
    heights = set()
    current = None
    for move in MOVES.finditer(code):
        if move[1]:
            current = float(move[1])
        elif current is None or current <= 0:
            raise ValueError("Missing first layer height")
        else:
            heights.add(current)
    return len(heights)


def add(archive, name, data):
    """Use fixed metadata to allow exact comparisons across repeated runs."""
    entry = ZipInfo(name)
    entry.create_system = 3
    entry.external_attr = 0o100644 << 16
    archive.writestr(entry, data, compress_type=ZIP_DEFLATED, compresslevel=1)


def package(job):
    """Process one family with bounded memory and no loose STL or G-code files."""
    tool, directory, group, count, no_supports = job
    start = group * 10000
    command = [tool, str(start), str(start + count)]
    if no_supports:
        command.append("--no-supports")
    prefix = directory / f"{group:02d}"
    with (ZipFile(f"{prefix}-stl.zip", "w") as meshes,
          ZipFile(f"{prefix}-gcode.zip", "w") as paths,
          prefix.with_suffix(".csv").open("w", newline="") as rows,
          subprocess.Popen(command, stdout=subprocess.PIPE) as proc):
        writer = csv.writer(rows)
        writer.writerow(FIELDS + EXTRA)
        for number in range(start, start + count):
            metadata = proc.stdout.readline().decode().rstrip("\n").split("\t")
            if len(metadata) != len(FIELDS) or int(metadata[0]) != number:
                raise ValueError(f"Invalid record at {number}")
            header = proc.stdout.read(84)
            size = 50 * struct.unpack_from("<I", header, 80)[0]
            stl = header + proc.stdout.read(size)
            code = proc.stdout.read(int(metadata[-1]))
            if (len(stl) != 84 + size or len(code) != int(metadata[-1])
                    or bool(code) != (metadata[2] == "ok")):
                raise ValueError(f"Incomplete data at {number}")
            stem = f"{number:05d}-{metadata[1]}"
            add(meshes, stem + ".stl", stl)
            stats = [""] * 4
            if code:
                if b"\nM83\n" not in code or not code.endswith(b"M140 S0\n"):
                    raise ValueError(f"Unexpected G-code dialect or ending at {number}")
                add(paths, stem + ".gcode", code)
                stats = [hashlib.sha256(code).hexdigest(),
                         round(math.fsum(map(float, FILAMENT.findall(code))), 7),
                         code.count(b"\nG1 E-"), deposited_layers(code)]
            writer.writerow(metadata + inspect_mesh(stl) + [hashlib.sha256(stl).hexdigest()] + stats)
        if proc.stdout.read(1) or proc.wait():
            raise RuntimeError(f"Generator failed for group {group}")
    return prefix.with_suffix(".csv")


def build(tool, directory, count, workers, no_supports):
    """Reject duplicate geometry and only publish a manifest for a complete run."""
    directory.mkdir(parents=True, exist_ok=False)
    jobs = [(tool.resolve(), directory, group, count, no_supports) for group in range(10)]
    digests = set()
    signatures = set()
    with ProcessPoolExecutor(workers) as pool, (directory / "manifest.tmp").open("w", newline="") as out:
        writer = csv.DictWriter(out, FIELDS + EXTRA)
        writer.writeheader()
        for path in pool.map(package, jobs):
            with path.open(newline="") as source:
                for row in csv.DictReader(source):
                    if row["stl_sha256"] in digests or row["shape_sha256"] in signatures:
                        raise ValueError(f"Duplicate sample {row['id']}")
                    signatures.add(row["shape_sha256"])
                    digests.add(row["stl_sha256"])
                    writer.writerow(row)
            path.unlink()
            print(f"{len(digests)} cases verified", flush=True)
    if len(digests) != 10 * count:
        raise ValueError("Incomplete corpus")
    (directory / "manifest.tmp").rename(directory / "manifest.csv")
    (directory / "support-mode.txt").write_text("off\n" if no_supports else "auto\n")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("tool", type=Path)
    parser.add_argument("directory", type=Path)
    parser.add_argument("--per-family", type=int, default=10000)
    parser.add_argument("--workers", type=int, default=4)
    parser.add_argument("--no-supports", action="store_true", help="Diagnostic mode only")
    args = parser.parse_args()
    if not 1 <= args.per_family <= 10000 or not 1 <= args.workers <= 10:
        parser.error("Expected 1..10000 models per family and 1..10 workers")
    build(args.tool, args.directory, args.per_family, args.workers, args.no_supports)
