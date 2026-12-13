"""Compare every lighting-sweep fixture at both quality levels, with Cycles as the common reference."""

import argparse
import hashlib
import json
from pathlib import Path
import runpy
import subprocess

import numpy as np
from PIL import Image, ImageDraw, ImageFont

metrics = runpy.run_path(str(Path(__file__).with_name("compare-material-light.py")))
BACKENDS = ("metal", "gles", "vulkan", "d3d12")
SCENES = ("metal", "glass", "mixed", "side-panel", "low-sun", "warm-point", "blue-spot",
          "steps", "steps-sun", "studio", "interior", "forest", "night", "sunrise", "courtyard")
ENVIRONMENTS = {"studio", "interior", "forest", "night", "sunrise", "courtyard"}


def Capture(runner, reference, output, backend, angle, film):
    """Capture the same authored shot on one machine. Merge the lossless outputs for comparison."""
    output.mkdir(parents=True, exist_ok=True)
    command = [runner, f"--backend={backend}", f"--output={output}"]
    if backend == "gles" and angle:
        command.append(f"--angle-dir={angle}")
    for name in SCENES:
        flag = "--lighting-hdr-case" if name in ENVIRONMENTS else "--lighting-case"
        command.append(f"{flag}={reference / name}.glb")
    subprocess.run(command, check=True)
    if film:
        subprocess.run([*command, "--material-light-taa"], check=True)


def EdgeMetrics(frames):
    """Select high-contrast boundaries from Cycles alone, before examining any candidates."""
    reference = np.asarray(frames["cycles"], dtype=np.float64)
    intensity = reference.mean(axis=2)
    horizontal = abs(intensity[1:-1, 2:] - intensity[1:-1, :-2])
    vertical = abs(intensity[2:, 1:-1] - intensity[:-2, 1:-1])
    mask = horizontal + vertical > 65
    if not mask.any():
        raise ValueError("No reference edge samples")
    result = {"pixels": int(mask.sum()), "mae": {}}
    for key, image in frames.items():
        error = abs(np.asarray(image, dtype=np.float64) - reference)
        result["mae"][key] = round(float(error[1:-1, 1:-1][mask].mean()), 4)
    return result


def StudioDetail(frames, images):
    """Show native pixel boundaries with integer nearest-neighbor magnification."""
    keys = ("metal", "taa-metal", "cycles")
    titles = ("Nerion High   /   realtime", "Nerion High   /   32 samples", "Cycles")
    font = ImageFont.load_default(size=19)
    detail = Image.new("RGB", (3 * 510, 564), "#151b25")
    draw = ImageDraw.Draw(detail)
    for column, (key, title) in enumerate(zip(keys, titles)):
        x = column * 510
        draw.text((x + 15, 11), title, font=font, fill="#e9f3ff")
        patch = frames[key].crop((418, 124, 588, 298))
        detail.paste(patch.resize((510, 522), Image.Resampling.NEAREST), (x, 42))
    detail.save(images / "studio-edges.png")


def CheckRegression(previous, name, frames, areas, scores):
    """Rescore the original images against the same Cycles pixels and preserve each passing region."""
    baseline = {key: frames[key] for key in ("cycles", "eevee")}
    normal_changed = {}
    for backend in BACKENDS:
        baseline[backend] = metrics["Read"](previous, name, f"high-{backend}", unique=True)
        normal = metrics["Read"](previous, name, f"normal-{backend}", unique=True)
        different = np.asarray(normal) != np.asarray(frames[f"normal-{backend}"])
        normal_changed[backend] = int(different.any(axis=2).sum())
    old = metrics["CheckHighQuality"](name, baseline, BACKENDS)
    lost, worse = [], []
    for backend in BACKENDS:
        # A tie passes a regional check, but the full frame must beat Eevee strictly.
        target = scores["eevee"]["mean"]
        if old["frame"]["backends"][backend]["mae"] < target <= scores[backend]["mean"]:
            lost.append(["lower_frame_mae", backend])
    for region, result in areas.items():
        for backend, score in result["backends"].items():
            prior = old[region]["backends"][backend]
            if prior["passed"] and not score["passed"]:
                lost.append([region, backend])
            if score["mae"] > prior["mae"] or score["p95"] > prior["p95"]:
                worse.append([region, backend])
    return {"previous_areas": old, "lost_passes": lost, "higher_mae_or_p95": worse,
            "normal_changed_pixels": normal_changed,
            "preserved": not lost and not any(normal_changed.values())}


def Compare(reference, captures, output, film=False, previous=None):
    """Require all four backends. Never select a preferred mode or discard a failing case."""
    images = output / "images"
    images.mkdir(parents=True, exist_ok=True)
    font = ImageFont.load_default(size=16)
    report = {"metric": "Display RGB 0..255, native 640x400, no alignment or exposure fitting",
              "policy": "Require lower frame MAE and no higher P95 than Eevee on each HIGH backend. "
                        "Also test both metrics in every named region.",
              "scenes": {}, "failed": []}
    if film:
        report["edge_mask"] = "Cycles mean RGB, absolute centered X and Y differences summed > 65"
    for row, name in enumerate(SCENES):
        if row % 5 == 0:
            sheet = Image.new("RGB", (1280, 5 * 250), "#151b25")
            draw = ImageDraw.Draw(sheet)
        frames = {key: metrics["Read"](reference, name, key, unique=True)
                  for key in ("cycles", "eevee")}
        for quality in ("normal", "high"):
            for backend in BACKENDS:
                key = backend if quality == "high" else f"normal-{backend}"
                frames[key] = metrics["Read"](captures, name, f"{quality}-{backend}", unique=True)
        if film:
            for backend in BACKENDS:
                key = f"taa-{backend}"
                frames[key] = metrics["Read"](captures, name, key, unique=True)
            if name == "studio":
                StudioDetail(frames, images)
        areas = metrics["CheckHighQuality"](name, frames, BACKENDS)
        scores = {key: metrics["Differences"](value, frames["cycles"])
                  for key, value in frames.items() if key != "cycles"}
        prefixes = ("", "normal-", "taa-") if film else ("", "normal-")
        parity = {key: metrics["Differences"](frames[key], frames[prefix + "metal"])
                  for prefix in prefixes for key in (prefix + b for b in BACKENDS[1:])}
        inputs = [reference / f"{name}.glb"]
        if name in ENVIRONMENTS:
            inputs.append(reference / f"{name}.hdr")
        passed = all(score["passed"] for score in areas.values()) and all(
            scores[b]["mean"] < scores["eevee"]["mean"] for b in BACKENDS)
        report["scenes"][name] = {
            "inputs_sha256": {path.name: hashlib.sha256(path.read_bytes()).hexdigest() for path in inputs},
            "vs_cycles": scores, "vs_metal": parity, "areas": areas, "passed": passed}
        if previous:
            report["scenes"][name]["regression"] = CheckRegression(previous, name, frames, areas, scores)
        if film:
            report["scenes"][name]["edges"] = EdgeMetrics(frames)
        if not passed:
            report["failed"].append(name)
        y = row % 5 * 250
        draw.text((8, y + 3), name, font=font, fill="#f4f7fa")
        for column, key in enumerate(("cycles", "eevee", "metal", "normal-metal")):
            label = {"metal": "Nerion High", "normal-metal": "Nerion Normal",
                     "cycles": "Cycles", "eevee": "Eevee"}[key]
            if key != "cycles":
                label += f"   MAE {scores[key]['mean']:.2f}"
            draw.text((8 + 320 * column, y + 25), label, font=font, fill="#b7d8ef")
            sheet.paste(frames[key].resize((320, 200), Image.Resampling.BOX), (320 * column, y + 48))
        if row % 5 == 4 or row + 1 == len(SCENES):
            sheet.save(images / f"lighting-{row // 5 + 1}.png")
    report["passed"] = not report["failed"]
    if previous:
        report["regressions"] = [name for name, scene in report["scenes"].items()
                                 if not scene["regression"]["preserved"]]
        report["passed"] &= not report["regressions"]
        print("Lost regional passes or changed NORMAL pixels", report["regressions"])
    report["lower_frame_mae"] = [name for name, scene in report["scenes"].items()
        if all(scene["vs_cycles"][b]["mean"] < scene["vs_cycles"]["eevee"]["mean"] for b in BACKENDS)]
    if film:
        report["improved_edges"] = {
            backend: [name for name, data in report["scenes"].items()
                      if data["edges"]["mae"][f"taa-{backend}"] < data["edges"]["mae"][backend]]
            for backend in BACKENDS}
    output.mkdir(parents=True, exist_ok=True)
    (output / "lighting-sweep.json").write_text(json.dumps(report, indent=2) + "\n")
    print("Lower frame MAE on all backends", report["lower_frame_mae"])
    print("Failed full policy", report["failed"])
    return report["passed"]


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("reference", type=Path)
    parser.add_argument("captures", type=Path)
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument("--compare", type=Path, metavar="OUTPUT")
    mode.add_argument("--capture", choices=BACKENDS)
    parser.add_argument("--runner", type=Path)
    parser.add_argument("--previous", type=Path,
                        help="Check matching pre-change HIGH and NORMAL captures on every backend")
    parser.add_argument("--angle-dir", type=Path)
    parser.add_argument("--film", action="store_true",
                        help="also capture or compare separate 32-sample progressive stills")
    args = parser.parse_args()
    if args.previous and (args.capture or args.previous.resolve() == args.captures.resolve()):
        parser.error("--previous requires --compare and a separate baseline capture directory")
    if args.capture:
        if not args.runner:
            parser.error("--capture requires --runner")
        Capture(args.runner, args.reference, args.captures, args.capture, args.angle_dir, args.film)
    else:
        raise SystemExit(0 if Compare(args.reference, args.captures, args.compare, args.film, args.previous) else 1)
