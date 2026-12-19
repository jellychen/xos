"""Reproduce the fixed-layout experiment using only two Turbo Shape executables and OBJ fixtures."""

import argparse
import csv
import hashlib
import math
from pathlib import Path
import struct
import subprocess
import tempfile


MEASUREMENTS = {
    "peak": "peak", "rms": "rms", "forward": "forward", "reverse": "reverse",
    "volume": "volume_delta", "run": "run_mean", "turn": "turn_rms_deg",
    "edge_cv": "edge_cv", "area_cv": "area_cv", "angle": "angle_rms_deg",
    "min_jacobian": "min_jacobian", "aspect": "aspect", "split_area_cv": "split_area_cv",
}
FIELDS = ["producer", "case", "input_sha256", "seed_sha256", "output_sha256", "decision",
          "valid", "returned", "changed", "identical", "faces", "ms"]
for metric in MEASUREMENTS:
    FIELDS.extend((metric, metric + "_after"))


def sha(path):
    """Hash the precise OBJ bytes passed to the processes."""
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def command(*args):
    """Never interpret a crash or invalid invocation as an expected rejection."""
    proc = subprocess.run(args, capture_output=True, timeout=120, text=True, check=False)
    if proc.returncode not in (0, 1):
        raise RuntimeError(f"{args} returned {proc.returncode} {proc.stderr}")
    fields = dict(word.split("=", 1) for word in proc.stdout.split() if "=" in word)
    return proc.returncode, fields


def read_mesh(path):
    """Parse positive-index comparison OBJs, rounding positions to the kernel's binary32."""
    vertices, faces = [], []
    with path.open() as stream:
        for line in stream:
            if line.startswith("v "):
                xyz = tuple(map(float, line.split()[1:4]))
                vertices.append(struct.unpack("fff", struct.pack("fff", *xyz)))
            if line.startswith("f "):
                faces.append(tuple(int(i.split("/")[0]) - 1 for i in line.split()[1:]))
    if any(i < 0 or i >= len(vertices) for face in faces for i in face):
        raise ValueError(f"Invalid OBJ index in {path}")
    return vertices, faces


def area(a, b, c):
    """Twice the unsigned area of a triangle."""
    x, y, z = (u - v for u, v in zip(b, a))
    i, j, k = (u - v for u, v in zip(c, a))
    return math.hypot(y * k - z * j, z * i - x * k, x * j - y * i)


def shape(mesh, report):
    """Check worst side ratio and triangulated area independently of vector-area variation."""
    vertices, faces = mesh
    areas = []
    aspect = 1.0
    for face in faces:
        a, b, c, d = (vertices[i] for i in face)
        edges = [math.dist(a, b), math.dist(b, c), math.dist(c, d), math.dist(d, a)]
        aspect = max(aspect, max(edges) / min(edges))
        areas.append(area(a, b, c) + area(a, c, d))
    average = math.fsum(areas) / len(areas)
    report["aspect"] = aspect
    report["split_area_cv"] = math.sqrt(math.fsum((x / average - 1) ** 2 for x in areas) / len(areas))


def verify(before, after):
    """Allow only rounding noise on layout metrics. Shape and connectivity are checked separately."""
    for name in ("runs", "cycles", "irregular", "short_edges", "run_mean", "faces", "vertices"):
        if before[name] != after[name]:
            raise ValueError(f"Topology metric changed at {name}")
    for key in ("peak", "rms", "forward", "reverse", "edge_cv", "area_cv", "split_area_cv",
                "min_jacobian", "angle_rms_deg", "aspect", "turn_rms_deg"):
        a, b = float(before[key]), float(after[key])
        if key == "min_jacobian":
            a, b = b, a
        if not math.isfinite(a + b) or b > a + 1.e-7:
            raise ValueError(f"Regressed {key} from {before[key]} to {after[key]}")


def compare(args, directory, producer):
    """Validate both returned results and the absence of artifacts on rejection."""
    source = directory / "input.obj"
    seed = directory / (producer + ".obj")
    original = read_mesh(seed)
    result = dict(producer=producer, case=directory.name, input_sha256=sha(source),
                  seed_sha256=sha(seed), faces=len(original[1]))
    before = {}
    if original[1]:
        code, before = command(args.evaluate, source, seed)
        if code or "valid" not in before:
            raise ValueError("Nonempty layout could not be measured")
    valid = before.get("valid") == "1"
    result["valid"] = before.get("valid", "")
    if valid:
        shape(original, before)
    with tempfile.TemporaryDirectory(prefix="ts-quad-fit-") as temp:
        output = Path(temp) / "fit.obj"
        code, meta = command(args.refit, source, seed, output)
        if (code == 0) != valid or valid != output.exists():
            raise ValueError(f"Unexpected acceptance or rejection for {seed}")
        result.update(returned=int(valid), ms=meta.get("ms", ""))
        after = {}
        if valid:
            code, after = command(args.evaluate, source, output)
            if code or after.get("valid") != "1":
                raise ValueError("Invalid output")
            mesh = read_mesh(output)
            if mesh[1] != original[1] or len(mesh[0]) != len(original[0]):
                raise ValueError("Vertex count or face stream changed")
            changed = int(mesh[0] != original[0])
            if int(meta["changed"]) != changed:
                raise ValueError("File disagrees with the in-memory vertex test")
            shape(mesh, after)
            verify(before, after)
            result.update(decision="accepted" if changed else "kept",
                          changed=changed, identical=1, output_sha256=sha(output))
        elif not original[1]:
            result["decision"] = "empty_file"
        elif before["faces"] != before["quads"]:
            result["decision"] = "mixed"
        elif float(before["min_jacobian"]) <= .04:
            result["decision"] = "distortion"
        else:
            result["decision"] = "topology"
    for name, key in MEASUREMENTS.items():
        result[name] = before.get(key, "")
        result[name + "_after"] = after.get(key, "")
    return result


def main():
    """Run both layout sources on every original model in the supplied corpus."""
    parser = argparse.ArgumentParser(description=__doc__)
    for arg in ("corpus", "refit", "evaluate", "report"):
        parser.add_argument("--" + arg, type=Path, required=True)
    args = parser.parse_args()
    inputs = sorted(path.parent for path in args.corpus.glob("*/input.obj"))
    if not inputs:
        parser.error("No input.obj cases in the corpus")
    with args.report.open("x", newline="") as stream:
        writer = csv.DictWriter(stream, FIELDS, lineterminator="\n")
        writer.writeheader()
        for producer in ("autoremesher", "ts"):
            for directory in inputs:
                try:
                    writer.writerow(compare(args, directory, producer))
                except Exception as exc:
                    raise RuntimeError(f"Failed on {directory} with {producer}") from exc
                stream.flush()
    print(f"Checked {2 * len(inputs)} fixed layouts")


if __name__ == "__main__":
    main()
