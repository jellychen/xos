"""Gate frozen and translated r187 camera runs on image agreement and GPU completion latency."""

import argparse
import csv
import json
import re
import runpy
from pathlib import Path

CHECK = runpy.run_path(str(Path(__file__).with_name("three-scene-compare.py")))
BACKENDS = CHECK["BACKENDS"]
POSES = ("fixed", "moving")


def Timings(path):
    """Reject partial jobs and duplicate records instead of selecting the best timing."""
    times = {}
    current = pose = None
    for line in path.read_text().splitlines():
        if line.startswith("START "):
            if current:
                raise ValueError("Unfinished job in " + str(path))
            current = line.split()[1]
            if current in times:
                raise ValueError("Repeated timing for " + current)
            times[current] = {}
        elif line in ("Fixed camera", "Moving camera"):
            if not current or pose is not None:
                raise ValueError("Missing timing or unexpected pose in " + str(path))
            pose = line.split()[0].lower()
        elif line.startswith("Update to GPU completion"):
            match = re.fullmatch(r"Update to GPU completion p50 ([\d.]+) ms, p95 ([\d.]+) ms \(100 frames\)", line)
            if not match or not current or not pose or pose in times[current]:
                raise ValueError("Unexpected measurement " + line)
            times[current][pose] = tuple(map(float, match.groups()))
            pose = None
        elif line.startswith("OK "):
            if pose or current != line.split()[1] or set(times[current]) != set(POSES):
                raise ValueError("Incomplete timing " + line)
            current = None
    if current or not times:
        raise ValueError("Incomplete job " + str(path))
    return times


def Main():
    """Use raw RGB8 for the two observed poses. Both percentiles must reach the target."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("audit", type=Path)
    parser.add_argument("runs", type=Path, help="One directory and sibling .log per backend")
    parser.add_argument("--compatibility", action="append", choices=BACKENDS, default=[])
    args = parser.parse_args()
    rows = [json.loads(s) for s in (args.audit / "examples.jsonl").read_text().splitlines()]
    timings = {b: Timings(args.runs / (b + ".log")) for b in BACKENDS}
    keys = {row["id"] for row in rows}
    if len(keys) != len(rows) or any(set(times) != keys for times in timings.values()):
        raise ValueError("Browser and native jobs must have identical unique scene IDs")
    results = []
    for row in rows:
        key = row["id"]
        timing = row["sceneCapture"]["timing"]
        for pose in POSES:
            folder = "" if pose == "fixed" else pose
            files = {b: args.runs / b / folder / (key + ".ppm") for b in BACKENDS}
            files["three"] = args.audit / "reference" / folder / (key + ".png")
            score = CHECK["Score"](files)
            for backend in BACKENDS:
                p50, p95 = timings[backend][key][pose]
                web = timing[pose]
                if not 0 < p50 <= p95 or not 0 < web["frameP50"] <= web["frameP95"]:
                    raise ValueError("Invalid latency for " + key)
                image = score["reference"][backend]
                comparable = backend not in args.compatibility
                ratio = (web["frameP50"] / p50, web["frameP95"] / p95)
                results.append(dict(scene=key, pose=pose, backend=backend,
                                    web_p50_ms=round(web["frameP50"], 6), native_p50_ms=p50,
                                    web_p95_ms=round(web["frameP95"], 6), native_p95_ms=p95,
                                    x50=round(ratio[0], 3) if comparable else "",
                                    x95=round(ratio[1], 3) if comparable else "",
                                    mae=image["mean"], percent_above_8=image["above8"],
                                    image_pass=image["passed"] and not score["flat"],
                                    four_consistent=score["consistent"],
                                    qualified=comparable and score["matches"] and min(ratio) >= 3))
    with (args.runs / "frames.csv").open("w", newline="") as stream:
        writer = csv.DictWriter(stream, fieldnames=results[0].keys())
        writer.writeheader()
        writer.writerows(results)
    count = sum(row["qualified"] for row in results)
    comparable = sum(row["backend"] not in args.compatibility for row in results)
    images = sum(row["image_pass"] and row["four_consistent"] for row in results)
    print(f"{images}/{len(results)} image checks passed including all native pairs")
    print(f"{count}/{comparable} comparable runs passed image and both 3x latency gates")
    if comparable < len(results):
        print(f"{len(results) - comparable} compatibility runs are image-only. Release gate incomplete.")
    # A compatibility run cannot certify native performance on the target OS.
    if count != len(results):
        raise SystemExit(1)


if __name__ == "__main__":
    Main()
