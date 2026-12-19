"""Rebuild the same scans, then independently check the seven- and 28-point measurements."""

import argparse
import concurrent.futures
import csv
import math
from pathlib import Path
import random
import runpy

# Share the OBJ reader and command exit-code checks with the fixed-layout regression.
COMMON = runpy.run_path(str(Path(__file__).with_name("quad-refit-check.py")))
read_mesh = COMMON["read_mesh"]
sha = COMMON["sha"]
command = COMMON["command"]
METRICS = ("faces", "peak", "forward", "reverse", "rms", "volume_delta", "irregular", "run_mean",
           "turn_rms_deg", "edge_cv", "area_cv", "split_area_cv", "angle_rms_deg", "min_jacobian",
           "aspect", "dense_peak", "dense_forward", "dense_reverse", "dense_rms")


def perturb(source, target, index):
    """Destroy planar contours while preserving the incidence and winding of every triangle."""
    rng = random.Random(73043 + index)
    positions, faces = read_mesh(source)
    links = [set() for _ in positions]
    for face in faces:
        for i, j in zip(face, face[1:] + face[:1]):
            links[i].add(j)
            links[j].add(i)
    with target.open("x") as stream:
        for i, p in enumerate(positions):
            t = rng.uniform(.05, .26)
            q = positions[rng.choice(sorted(links[i]))]
            moved = tuple(x + t * (y - x) for x, y in zip(p, q))
            stream.write("v %.9g %.9g %.9g\n" % moved)
        rng.shuffle(faces)
        for a, b, c in faces:
            stream.write(f"f {a + 1} {b + 1} {c + 1}\n")


def measure(exe, source, path):
    """Run the standalone Doctor and distances, including an independent dense stencil."""
    result = {}
    if path.is_file():
        code, result = command(exe, source, path)
        other, dense = command(exe, source, path, "6")
        if code or other or (result["valid"], dense["valid"]) != ("1", "1"):
            raise ValueError(f"Failed solid check on {path}")
        if int(result["faces"]) > 640:
            raise ValueError(f"Exceeded budget on {path}")
        COMMON["shape"](read_mesh(path), result)
        for name in ("peak", "forward", "reverse", "rms"):
            result["dense_" + name] = dense[name]
        if not all(math.isfinite(float(result[k])) for k in METRICS):
            raise ValueError(f"Nonfinite result from {path}")
    return result


def validate(before, after, identical):
    """Compare direction, volume, local shape and edge flow on each accepted output."""
    if identical:
        COMMON["verify"](before, after)
    elif int(after["runs"]) != int(after["cycles"]) or float(after["irregular"]) != 0:
        raise ValueError("Replaced an existing layout without closing all tracks")
    for key in METRICS:
        if key == "faces":
            continue
        a, b = float(before[key]), float(after[key])
        if key == "volume_delta":
            if abs(b) > max(1.e-6, abs(a)) + 1.e-10:
                raise ValueError(f"Volume drift {a} to {b}")
            continue
        if key in ("run_mean", "min_jacobian"):
            a, b = b, a
        if b > a + (1.e-10 if "dense_" in key or key in ("peak", "rms", "forward", "reverse")
                    else 1.e-7):
            raise ValueError(f"{key} regressed from {before[key]} to {after[key]}")


def build(program, source, target):
    """Keep failed conversions in the dataset and forbid artifacts on their failure path."""
    target.mkdir()
    code, meta = command(program, "file", source, "0", "640", target, ".16")
    mesh = target / "ts.obj"
    if (code == 0) != mesh.is_file() or (code == 0) != (meta["status"] == "1"):
        raise ValueError(f"Contradictory output status on {source}")
    return mesh, meta


def check(args, item):
    """Retain the precise inputs and exported geometry for later inspection."""
    folder, irregular = item
    group = "perturbed" if irregular else "original"
    case = args.output / group / folder.name
    case.mkdir(parents=True)
    source = folder / "input.obj"
    if irregular:
        index = int(folder.name.split("-")[0])
        perturb(source, case / "input.obj", index)
        source = case / "input.obj"
    seed = folder / "ts.obj"
    initial = {"status": "1"}
    if args.previous:
        seed, initial = build(args.previous, source, case / "before")
        if not irregular and sha(seed) != sha(folder / "ts.obj"):
            raise ValueError(f"Unexpected reference binary for {folder}")
    elif irregular:
        seed = args.seeds / folder.name / "before" / "ts.obj"
        if sha(source) != sha(seed.parents[1] / "input.obj"):
            raise ValueError(f"Reference input differs at {folder}")
        initial = {"status": "1" if seed.is_file() else "rejected"}
    result, meta = build(args.sample, source, case / "after")
    before = measure(args.evaluate, source, seed)
    after = measure(args.evaluate, source, result)
    if not after:
        raise ValueError(f"Rejected output for {group}/{folder.name}")
    row = dict(group=group, case=folder.name, input_sha256=sha(source),
               seed_sha256=sha(seed) if before else "", output_sha256=sha(result),
               previous=initial["status"], status=meta["status"], ms=meta["ms"],
               previous_ms=initial.get("ms", ""), identical="", changed="")
    if before:
        a, b = read_mesh(seed), read_mesh(result)
        identical = len(a[0]) == len(b[0]) and a[1] == b[1]
        if not identical and not irregular:
            raise ValueError(f"Original layout changed on {folder}")
        row.update(identical=int(identical), changed=int(a != b))
        validate(before, after, identical)
    for name in METRICS:
        row[name] = before.get(name, "")
        row[name + "_after"] = after[name]
    return row


def main():
    """Run both cohorts on the same release binaries and avoid overwriting older reports."""
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("corpus", "sample", "evaluate", "output"):
        parser.add_argument("--" + name, type=Path, required=True)
    group = parser.add_mutually_exclusive_group(required=True)
    group.add_argument("--previous", type=Path, help="Prior ts-quad-sample executable")
    group.add_argument("--seeds", type=Path, help="Saved perturbed reference directory")
    parser.add_argument("--jobs", type=int, default=1)
    args = parser.parse_args()
    cases = sorted(p.parent for p in args.corpus.glob("*/input.obj"))
    if len(cases) != 240 or args.jobs < 1:
        parser.error("Expected the complete 240-model corpus and a positive worker count")
    tasks = [(folder, False) for folder in cases]
    tasks += [(folder, True) for folder in cases
              if folder.name.endswith(("-ripple.obj", "-coil.obj", "-trefoil.obj"))]
    if len(tasks) != 330:
        parser.error("Missing periodic fixtures")
    args.output.mkdir(parents=True)
    with (args.output / "shape.csv").open("x", newline="") as output:
        with concurrent.futures.ThreadPoolExecutor(args.jobs) as pool:
            for i, row in enumerate(pool.map(lambda task: check(args, task), tasks)):
                if i == 0:
                    writer = csv.DictWriter(output, row.keys(), lineterminator="\n")
                    writer.writeheader()
                writer.writerow(row)
                output.flush()
    print(f"Checked {len(tasks)} watertight quad meshes")


if __name__ == "__main__":
    main()
