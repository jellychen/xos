"""Recheck r187 pixel evidence and isolate the impact of one changed input per draw."""

import argparse
import json
import runpy
from pathlib import Path

import numpy as np
from PIL import Image


def Read(file):
    """Compare raw RGB8, including low-coverage pixels at object boundaries."""
    with Image.open(file) as image:
        return np.asarray(image.convert("RGB"), dtype=np.int16)


def Error(a, b):
    """Keep precision for determining whether a control moved."""
    return round(float(np.abs(a - b).mean()), 6)


def Exact(pixels, destination=None, device_files=None):
    """Count each differing pixel once, even when multiple devices or channels disagree."""
    reference = pixels["three"].astype(np.int16, copy=False)
    if reference.ndim != 3 or reference.shape[2] != 3 or not reference.size:
        raise ValueError("Expected nonempty RGB images")
    def WriteMask(values, path):
        """Preserve the byte error in the palette index, including a one-level difference."""
        mask = Image.fromarray(values)
        mask.putpalette([10, 15, 24, 72, 203, 255] + [255, 192, 72] * 7 + [255, 74, 91] * 247)
        mask.save(path, compress_level=2)

    peak = np.zeros(reference.shape[:2], dtype=np.uint8)
    counts = {}
    flat = []
    for name, image in pixels.items():
        if image.shape != reference.shape:
            raise ValueError("Mismatched image dimensions for " + name)
        if all(np.ptp(image[:, :, channel]) <= 1 for channel in range(3)):
            flat.append(name)
        if name == "three":
            continue
        delta = np.abs(image - reference)
        error = np.maximum(np.maximum(delta[:, :, 0], delta[:, :, 1]), delta[:, :, 2])
        counts[name] = int(np.count_nonzero(error))
        channel_peak = error.astype(np.uint8)
        if device_files:
            WriteMask(channel_peak, device_files[name])
        np.maximum(peak, channel_peak, out=peak)
    if len(counts) != 4:
        raise ValueError("Expected four native images")
    if destination:
        WriteMask(peak, destination)
    different = int(np.count_nonzero(peak))
    return {"total": peak.size, "different": different, "devices": counts,
            "peak": int(peak.max()), "flat": flat, "passed": different == 0 and not flat}


def Inspect(reference, native):
    """Separate high-contrast contours from smooth interiors without filtering the input."""
    error = np.abs(reference - native)
    failed = error.max(axis=2) > 8
    edge = np.zeros(failed.shape, dtype=bool)
    for rgb in (reference, native):
        vertical = np.abs(rgb[1:] - rgb[:-1]).max(axis=2) > 18
        horizontal = np.abs(rgb[:, 1:] - rgb[:, :-1]).max(axis=2) > 18
        edge[1:] |= vertical
        edge[:-1] |= vertical
        edge[:, 1:] |= horizontal
        edge[:, :-1] |= horizontal
    out = {"count": int(failed.sum()), "edge": int((edge & failed).sum()),
           "edgeArea": round(100 * float(edge.mean()), 2),
           "delta": [round(float(x), 2) for x in (native - reference).mean(axis=(0, 1))]}
    if out["count"]:
        height, width = failed.shape
        ys, xs = np.where(failed)
        out["bounds"] = [int(x) for x in (xs.min(), ys.min(), xs.max(), ys.max())]
        bins = np.bincount(ys * 3 // height * 3 + xs * 3 // width, minlength=9)
        out["region"] = int(bins.argmax())
        out["concentration"] = round(100 * int(bins.max()) / out["count"], 1)
    return out


def Verify(score, paths):
    """Verify every reported pair against the original lossless files before attributing a cause."""
    pixels = {name: Read(path) for name, path in paths.items()}
    for group in ("pairs", "reference"):
        for key, metric in score[group].items():
            a, b = key.split("/") if group == "pairs" else ("three", key)
            delta = np.abs(pixels[a] - pixels[b])
            above = 100 * (delta.max(axis=2) > 8).mean()
            if (abs(delta.mean() - metric["mean"]) > 1.e-6 or
                    abs(above - metric["above8"]) > 1.e-6 or delta.max() != metric["max"]):
                raise ValueError(f"Metric mismatch for {paths[a]} and {paths[b]}")
    result = {"reference": Inspect(pixels["three"], pixels["metal"])}
    for key, pair in score["pairs"].items():
        if not pair["passed"]:
            a, b = key.split("/")
            result[key] = Inspect(pixels[a], pixels[b])
    return result, pixels


def Measure(path, record, pixels):
    """Use controls at both ends. Treat a changed pose as a separate experiment."""
    if not record.get("tests") or not (path / "base.png").is_file():
        return {}
    base = Read(path / "base.png")
    if base.shape != pixels["three"].shape:
        return {"sizeMismatch": True}
    control = max(Error(base, Read(path / (key + ".png"))) for key in ("control", "restored"))
    gap = Error(base, pixels["three"])
    before = Error(base, pixels["metal"])
    effects = {}
    for test in record["tests"]:
        file = path / (test + ".png")
        if not file.exists():
            continue
        frame = Read(file)
        impact = Error(base, frame)
        after = Error(frame, pixels["metal"])
        effects[test] = {"impact": impact, "after": after}
    return {"control": control, "gap": gap, "before": before, "effects": effects}


def Main():
    """Read a complete audit and fail on duplicate, missing or stale evidence."""
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("root", "probe", "shots", "site"):
        parser.add_argument("--" + name, type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    explain = runpy.run_path(str(Path(__file__).with_name("three-scene-reasons.py")))["Explain"]
    matrix = json.loads((args.root / "matrix.json").read_text())
    runs = json.loads((args.probe / "examples.json").read_text())
    if runs["manifestSha256"] != matrix["manifestSha256"]:
        raise ValueError("Mismatched example revisions")
    records = {row["id"]: row for row in runs["results"]}
    output = {}
    for row in matrix["results"]:
        key = row["id"]
        if row["group"] == "webgpu" or row["capture"].get("api") == "webgpu":
            continue
        if key in output:
            raise ValueError("Repeated scene " + key)
        entry = records[key]
        probe = entry.get("sceneCapture", {})
        result = {"probe": probe, "issues": entry["failures"], "status": entry["status"]}
        source = args.site / "examples" / (key + ".html")
        result["source"] = {str(i): text.strip()[:164] for i, text in enumerate(
            source.read_text().splitlines(), 1) if text.strip() and len(text.strip()) < 360}
        if row["diagnostic"]["fourRendered"]:
            paths = {name: args.root / "diagnostics" / key / (name + ".png") for name in row["native"]}
            paths["three"] = args.root / "scene-audit/reference" / (key + ".png")
            result["replay"], pixels = Verify(row["diagnostic"], paths)
            result["experiment"] = Measure(args.shots / key, probe, pixels)
            result["flat"] = {k: pixels[k][0, 0].tolist() for k in row["diagnostic"]["flat"]}
        for frame, score in row.get("strict", {}).get("frames", {}).items():
            paths = {n: args.root / "images/strict" / key / f"frame-{frame}-{n}.png"
                     for n in (*row["native"], "three")}
            result.setdefault("strict", {})[frame] = Verify(score, paths)[0]
        result["note"], result["lines"] = explain(key, result)
        del result["source"]
        output[key] = result
    args.output.write_text(json.dumps(output, ensure_ascii=False))
    print(f"Verified {len(output)} cases")


if __name__ == "__main__":
    Main()
