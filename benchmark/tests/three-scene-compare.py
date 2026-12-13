"""Compare each native backend to the reference and all six native pairs independently."""

import argparse
import concurrent.futures
import csv
import itertools
import json
import re
from pathlib import Path

import numpy as np
from PIL import Image


BACKENDS = ("metal", "gles", "vulkan", "d3d12")
PAIRS = tuple(itertools.combinations(BACKENDS, 2))
R187 = "5e518c4631e06ba21da8d491833e3c0b5e027959d194d32db1bb57e4269beb8b"
GATE = {"maxMeanRgb": 0.35, "maxPercentAbove8": 0.5, "rejectFlat": True}


def Compare(a, b):
    """Use full-resolution RGB8 data. Never rescale or align the inputs to improve a score."""
    if a.shape != b.shape:
        return {"passed": False, "error": "dimension mismatch"}
    error = np.abs(a - b)
    peak = np.maximum(np.maximum(error[:, :, 0], error[:, :, 1]), error[:, :, 2])
    mean = float(error.mean())
    outliers = float(100 * np.count_nonzero(peak > 8) / peak.size)
    return {"mean": round(mean, 6), "above8": round(outliers, 6), "max": int(peak.max()),
            "exact": not bool(peak.any()),
            "passed": mean <= GATE["maxMeanRgb"] and outliers <= GATE["maxPercentAbove8"]}


def CompareBaseline(records, path):
    """Count changes only for identical inputs. A net gain must never hide a regression."""
    baseline = json.loads(path.read_text())
    if baseline.get("manifestSha256") != R187 or baseline.get("gate") != GATE:
        raise ValueError("Baseline uses another manifest or different thresholds")
    previous = {row["id"]: row for row in baseline["results"]}
    if len(previous) != len(records) or len(previous) != len(baseline["results"]):
        raise ValueError("Incomplete or duplicate baseline identifiers")
    changes = {"compared": 0, "previous": 0, "improved": [], "regressed": [],
               "lostFrames": [], "lostPairs": [], "lostReferenceMatches": []}
    for record in records:
        key = record["id"]
        before = previous[key]
        if record["inputSha256"] != before["inputSha256"]:
            raise ValueError("Different scene inputs in baseline for " + key)
        if not record["inputSha256"]:
            continue
        old, new = before["diagnostic"], record["diagnostic"]
        changes["compared"] += 1
        changes["previous"] += int(old["consistent"])
        if old["consistent"] != new["consistent"]:
            changes["improved" if new["consistent"] else "regressed"].append(key)
        if ((old["fourRendered"] and not new["fourRendered"]) or
                (old["nonempty"] and not new["nonempty"])):
            changes["lostFrames"].append(key)
        if old["matches"] and not new["matches"]:
            changes["lostReferenceMatches"].append(key)
        if not old["nonempty"] or not new["nonempty"]:
            continue
        for pair, metric in new["pairs"].items():
            original = old["pairs"][pair]
            if original["passed"] and not metric["passed"]:
                changes["lostPairs"].append([key, pair])
            if "mean" in original and any(metric.get(k) != original[k] for k in ("mean", "above8", "passed")):
                metric["previous"] = {field: original[field] for field in ("mean", "above8", "passed")}
    return changes


def Score(files, destination=None, differences=None):
    """Reject a constant image even when all four devices return the same clear color."""
    pixels = {}
    flat = []
    for name, file in files.items():
        if not file.is_file():
            continue
        with Image.open(file) as image:
            rgb = image.convert("RGB")
            if destination and name != "three":
                destination.mkdir(exist_ok=True, parents=True)
                rgb.save(destination / (name + ".png"), compress_level=2)
            pixels[name] = np.asarray(rgb, dtype=np.int16)
            if max(high - low for low, high in rgb.getextrema()) <= 1:
                flat.append(name)
    pairs = {a + "/" + b: Compare(pixels[a], pixels[b]) for a, b in PAIRS if a in pixels and b in pixels}
    errors = {key: Compare(pixels[key], pixels["three"]) for key in BACKENDS
              if key in pixels and "three" in pixels}
    full = len(pairs) == len(PAIRS)
    nonempty = full and not any(key in flat for key in BACKENDS)
    if nonempty and differences:
        # Only export failing pairs. Keep the originals and quantitative scores unchanged.
        for a, b in PAIRS:
            result = pairs[a + "/" + b]
            if result["passed"] or "error" in result:
                continue
            differences.parent.mkdir(exist_ok=True, parents=True)
            filename = f"{differences.name}-{a}-{b}.png"
            delta = np.minimum(255, 8 * np.abs(pixels[a] - pixels[b])).astype(np.uint8)
            Image.fromarray(delta).save(differences.parent / filename)
            result["differenceX8"] = filename
    same = nonempty and all(x["passed"] for x in pairs.values())
    return {"flat": flat, "pairs": pairs, "reference": errors, "fourRendered": full, "nonempty": nonempty,
            "consistent": same, "identical": same and all(x.get("exact") for x in pairs.values()),
            "matches": same and not flat and len(errors) == 4 and all(x["passed"] for x in errors.values())}


def WriteMatrix(records, destination):
    """Keep every scoped row. Leave missing measurements blank instead of substituting zero."""
    pairs = [a + "/" + b for a, b in PAIRS]
    fields = ["id", "browser", "compared", "informative", "fixed_poses", "fixed_passed", "replay_status", "reason"]
    for key in [*BACKENDS, *pairs]:
        label = key if "/" in key else "three/" + key
        fields.extend(label + "_" + metric for metric in ("mean", "above8_percent", "max"))
    with destination.open("w", newline="", encoding="utf-8-sig") as output:
        writer = csv.writer(output)
        writer.writerow(fields)
        for item in records:
            replay = item["diagnostic"]
            fixed = item.get("strict")
            status = ("missing_input" if not item["inputSha256"] else
                      "incomplete" if not replay["fourRendered"] else
                      "flat" if replay["flat"] else
                      "no_reference" if len(replay["reference"]) != 4 else
                      "matched" if replay["matches"] else
                      "reference_diff" if replay["consistent"] else "backend_diff")
            notes = [item["capture"].get("error", ""), *item["capture"].get("reasons", [])]
            notes.extend(api + " " + value for api, value in item["native"].items()
                         if value not in ("rendered", "no scene"))
            row = [item["id"], item["browser"], item["compared"], item["informative"],
                   len(fixed["frames"]) if fixed else 0,
                   fixed["passed"] and fixed["consistent"] if fixed else "", status,
                   " / ".join(note for note in notes if note)]
            for key in [*BACKENDS, *pairs]:
                table = replay["pairs"] if "/" in key else replay["reference"]
                row.extend(table.get(key, {}).get(metric, "") for metric in ("mean", "above8", "max"))
            writer.writerow(row)


def Main():
    """Keep the original fixed-pose gate and the diagnostic scene replays in different tables."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--work", type=Path, required=True)
    parser.add_argument("--save", action="store_true")
    parser.add_argument("--compact", action="store_true", help="read lossless PNG from three-scene-stream")
    parser.add_argument("--baseline", type=Path, help="earlier matrix.json from the exact same captured inputs")
    parser.add_argument("--d3d12-runtime", choices=["windows", "wine"], help="actual Windows runner environment")
    parser.add_argument("--strict", action="store_true", help="fail unless every example passes the full gate")
    options = parser.parse_args()
    root = options.output
    browser = json.loads((root / "browser/examples.json").read_text())
    replay = json.loads((root / "scene-audit/examples.json").read_text())
    strict = json.loads((root / "strict.json").read_text())
    rows = [x for x in browser["results"] if not x.get("exclusion")]
    captures = {x["id"]: x.get("sceneCapture") or {} for x in replay["results"]}
    if (any(x["manifestSha256"] != R187 for x in (browser, replay, strict)) or
            len(rows) != 588 or len({x["id"] for x in rows}) != 588 or
            any(not re.fullmatch("[a-zA-Z0-9_-]+", x["id"]) or x["id"] not in captures for x in rows)):
        parser.error("Expected a complete matching r187 audit and scene inventory")
    results = {key: json.loads((options.work / key / "results.json").read_text()) for key in BACKENDS}
    inventories = [json.loads((options.work / key / "inputs.json").read_text()) for key in BACKENDS]
    if any(data != inventories[0] for data in inventories[1:]):
        parser.error("Backends used different scene inputs")
    if options.compact and json.loads((options.work / "completed.json").read_text()) != inventories[0]:
        parser.error("Streaming did not finish the same inputs on every backend")
    suffix = ".png" if options.compact else ".ppm"
    fixed = {x["id"]: x for x in strict["results"] if x.get("native")}

    def Process(row):
        """Load only frames backed by a successful process result for the same identifier."""
        key = row["id"]
        capture = captures[key]
        status = {backend: data.get(key, "no scene") for backend, data in results.items()}
        if bool(capture.get("length")) != (key in inventories[0]):
            raise ValueError("Mismatch between capture and replay inventories for " + key)
        inputs = {name: options.work / name / (key + suffix) for name in BACKENDS if status[name] == "rendered"}
        if inputs:
            inputs["three"] = root / "scene-audit/reference" / (key + ".png")
        differences = root / "differences" / key
        details = Score(inputs, root / "diagnostics" / key if options.save else None,
                        differences / "replay" if options.save else None)
        passed = (row["status"] in ("rendered", "dom-rendered", "worker-canvas", "video-rendered") and
                  bool(row.get("screenshot")) and (root / "browser/frames" / (key + ".jpg")).is_file()
                  and not row["failures"])
        record = {"id": key, "group": row["group"], "browser": passed, "capture": capture,
                  "browserStatus": row["status"], "issues": row["failures"],
                  "inputSha256": inventories[0].get(key), "native": status, "diagnostic": details}
        if key in fixed:
            folder = root / "images/strict" / key
            frames = {}
            for pose in (fixed[key]["native"].get("images") or {}).get("frames", []):
                frame = str(int(pose["frame"]))
                files = {name: folder / f"frame-{frame}-{name}.png" for name in (*BACKENDS, "three")}
                frames[frame] = Score(files, differences=differences / ("frame-" + frame) if options.save else None)
            complete = bool(frames) and all(len(x["reference"]) == 4 for x in frames.values())
            record["strict"] = {"passed": passed and complete and fixed[key]["passed"], "frames": frames,
                                "consistent": bool(frames) and all(x["consistent"] for x in frames.values()),
                                "identical": bool(frames) and all(x["identical"] for x in frames.values())}
        return record

    with concurrent.futures.ThreadPoolExecutor(max_workers=4) as executor:
        records = list(executor.map(Process, rows))
    summary = {"scoped": len(records), "browser": sum(x["browser"] for x in records),
               "inputs": sum(bool(x["capture"].get("length")) for x in records)}
    for field in ("fourRendered", "nonempty", "consistent", "identical", "matches"):
        summary[field] = sum(x["diagnostic"][field] for x in records)
    for field in ("passed", "consistent", "identical"):
        summary["strict_" + field] = sum(x.get("strict", {}).get(field, False) for x in records)
    summary["strict_both"] = sum(x.get("strict", {}).get("passed") and x["strict"]["consistent"]
                                 for x in records if "strict" in x)
    summary["strict_frames"] = sum(len(x.get("strict", {}).get("frames", {})) for x in records)
    summary["pairs"] = {a + "/" + b: sum(x["diagnostic"]["nonempty"] and
                         x["diagnostic"]["pairs"][a + "/" + b]["passed"] for x in records) for a, b in PAIRS}
    valid = [x["diagnostic"] for x in records if x["diagnostic"]["nonempty"] and
             not x["diagnostic"]["flat"] and len(x["diagnostic"]["reference"]) == 4]
    for item in records:
        scores = [item["diagnostic"], *item.get("strict", {}).get("frames", {}).values()]
        item["compared"] = any(len(row["reference"]) == 4 and len(row["pairs"]) == 6 and
                               all("mean" in x for x in (*row["reference"].values(), *row["pairs"].values()))
                               for row in scores)
        item["informative"] = any(not row["flat"] and len(row["reference"]) == 4 and
                                  all("mean" in x for x in row["reference"].values()) for row in scores)
    summary["compared"] = sum(row["compared"] for row in records)
    summary["informative"] = sum(row["informative"] for row in records)
    summary["missing"] = [row["id"] for row in records if not row["compared"]]
    summary["validReferences"] = len(valid)
    summary["referenceByBackend"] = {
        backend: sum(row["reference"][backend]["passed"] for row in valid) for backend in BACKENDS}
    summary["allReferences"] = sum(all(cell["passed"] for cell in row["reference"].values())
                                   for row in valid)
    WriteMatrix(records, root / "replay.csv")
    with (root / "poses.csv").open("w", newline="", encoding="utf-8-sig") as destination:
        writer = csv.writer(destination)
        writer.writerow(["id", "frame", "comparison", "mean", "above8_percent", "max"])
        for row in records:
            for tick, frame in row.get("strict", {}).get("frames", {}).items():
                for source in ("reference", "pairs"):
                    for key, score in frame[source].items():
                        label = "three/" + key if source == "reference" else key
                        writer.writerow([row["id"], tick, label, score.get("mean", ""),
                                         score.get("above8", ""), score.get("max", "")])
    if options.baseline:
        summary["changes"] = CompareBaseline(records, options.baseline)
    print(json.dumps(summary, indent=2))
    report = {"manifestSha256": browser["manifestSha256"], "d3d12Runtime": options.d3d12_runtime, "summary": summary,
              "gate": GATE, "results": records}
    (root / "matrix.json").write_text(json.dumps(report, indent=2) + "\n")
    if options.strict and summary["strict_both"] != len(records):
        raise SystemExit(1)
    if options.baseline and any(summary["changes"][key] for key in
                                ("regressed", "lostFrames", "lostPairs", "lostReferenceMatches")):
        raise SystemExit(1)


if __name__ == "__main__":
    Main()
