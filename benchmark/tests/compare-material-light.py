"""Compare the shared 640x400 room captures and produce a contact sheet and numeric evidence."""

import argparse
import hashlib
import json
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFont


STAGES = {"metal": "Copper  /  roughness 0.10, 0.30, 0.60",
          "glass": "Glass  /  roughness 0.02, 0.20, 0.45",
          "mixed": "Matte ceramic  /  sun and blue spot"}
ENGINES = {"metal": "Nerion High  /  Metal", "eevee": "Blender Eevee", "cycles": "Blender Cycles"}
DESKTOP_BACKENDS = ("metal", "gles", "vulkan")


def Read(directory, stage, engine, *, unique=False):
    """Read the original pixel grid, accepting render_tests PPM or a lossless PNG copy."""
    name = f"{stage}-{engine}"
    files = [file for suffix in (".png", ".ppm") if (file := directory / (name + suffix)).is_file()]
    if not files:
        raise FileNotFoundError(directory / name)
    if unique and len(files) != 1:
        raise ValueError(f"Ambiguous capture for {name}: {files}")
    with Image.open(files[0]) as image:
        if image.size != (640, 400):
            raise ValueError(f"Unexpected raster in {files[0]}")
        return image.convert("RGB")


def Differences(lhs, rhs):
    """Measure absolute error over individual sRGB channels in their native 8-bit scale."""
    delta = np.abs(np.asarray(lhs, dtype=np.int16) - np.asarray(rhs, dtype=np.int16))
    return {"mean": round(float(delta.mean()), 4), "p95": int(np.percentile(delta, 95)),
            "max": int(delta.max()), "pixel_fraction_above_8": round(float((delta.max(2) > 8).mean()), 6)}


def CheckHighQuality(stage, frames, backends):
    """Check each backend and feature against Eevee's error to the same Cycles pixels."""
    regions = {"frame": (0, 0, 640, 400), "floor": (24, 316, 616, 390)}
    if stage in ("glass", "metal"):
        for index, x in enumerate((135, 320, 505), start=1):
            regions[f"sphere_{index}"] = (x - 30, 185, x + 30, 236)
        if stage == "metal":
            # Separate the contact and penumbra band from the unobstructed foreground.
            regions["contacts"] = (42, 282, 600, 316)
            # The third copper sphere receives the area highlight above and the floor
            # reflection below. A center patch alone misses the dark lower hemisphere.
            regions["rough_copper_upper"] = (480, 162, 530, 183)
            regions["rough_copper_lower"] = (465, 251, 545, 275)
    else:
        regions["cast_shadows"] = (80, 250, 560, 312)

    def Score(candidate, reference):
        """Compare exact sums and the nearest-rank 95th percentile before rounding for display."""
        errors = np.abs(candidate - reference)
        rank = (95 * errors.size + 99) // 100 - 1
        return int(errors.sum()), int(np.partition(errors.ravel(), rank)[rank])

    pixels = {name: np.asarray(image, dtype=np.int16) for name, image in frames.items()}
    result = {}
    for name, (left, top, right, bottom) in regions.items():
        patch = np.s_[top:bottom, left:right]
        reference = pixels["cycles"][patch]
        eevee_sum, eevee_p95 = Score(pixels["eevee"][patch], reference)
        checks = {}
        for backend in backends:
            error_sum, p95 = Score(pixels[backend][patch], reference)
            checks[backend] = {"mae": round(error_sum / reference.size, 4), "p95": p95,
                               "passed": error_sum <= eevee_sum and p95 <= eevee_p95}
        result[name] = {"box_xyxy_exclusive": [left, top, right, bottom],
                        "eevee": {"mae": round(eevee_sum / reference.size, 4), "p95": eevee_p95},
                        "backends": checks, "passed": all(check["passed"] for check in checks.values())}
    return result


def Compare(directory, backends=DESKTOP_BACKENDS, *, high_captures=None, output=None):
    """Retain original framing in each preview and report full-resolution differences."""
    previews = ENGINES
    if "d3d12" in backends:
        previews = {"metal": ENGINES["metal"], "gles": "Nerion High  /  GLES",
                    "vulkan": "Nerion High  /  Vulkan", "d3d12": "Nerion High  /  D3D12",
                    "eevee": ENGINES["eevee"], "cycles": ENGINES["cycles"]}
    sheet = Image.new("RGB", (384 * len(previews), 860), "#18202b")
    draw = ImageDraw.Draw(sheet)
    font = ImageFont.load_default(size=18)
    for column, name in enumerate(previews.values()):
        draw.text((column * 384 + 12, 10), name, font=font, fill="#ffffff")
    report = {"metric": "Absolute display-referred RGB error in 0..255, no image registration",
              "geometry": "One GLB per scene. Imported mounted camera. ACES at exposure 1.",
              "lighting": "Black world. Blender COMPAT radiometric punctual conversion. "
                          "2x1 rectangle reconstructed from named spot pose and power. "
                          "Screen-space, path traced, and shadow-map visibility can differ.",
              "settings": "640x400; native HIGH after 12 updates, Eevee 64 samples, "
                          "Cycles 96 samples with denoising and up to 12 bounces.",
              "scenes": {}}
    for row, (stage, label) in enumerate(STAGES.items()):
        y = 44 + 273 * row
        draw.text((12, y), label, font=font, fill="#dee5ee")
        frames = {name: Read(directory, stage, name, unique=high_captures is not None)
                  for name in ("eevee", "cycles")}
        for backend in backends:
            frames[backend] = (Read(high_captures, stage, f"high-{backend}", unique=True) if high_captures
                               else Read(directory, stage, backend))
        for column, name in enumerate(previews):
            sheet.paste(frames[name].resize((384, 240), Image.Resampling.LANCZOS),
                        (384 * column, y + 26))
        eevee_vs_cycles = Differences(frames["eevee"], frames["cycles"])
        native = {backend: {ref: Differences(frames[backend], frames[ref])
                            for ref in ("eevee", "cycles")} for backend in backends}
        closest = {}
        for backend, result in native.items():
            nerion_error = result["cycles"]["mean"]
            eevee_error = eevee_vs_cycles["mean"]
            if nerion_error == eevee_error:
                closest[backend] = "tie"
            elif nerion_error < eevee_error:
                closest[backend] = "nerion"
            else:
                closest[backend] = "eevee"
        report["scenes"][stage] = {
            "asset_sha256": hashlib.sha256((directory / (stage + ".glb")).read_bytes()).hexdigest(),
            "native_vs_reference": native,
            "eevee_vs_cycles": eevee_vs_cycles,
            "closer_to_cycles": closest,
            "backend_vs_metal": {backend: Differences(frames[backend], frames["metal"])
                                 for backend in backends if backend != "metal"}}
        if high_captures:
            report["scenes"][stage]["high_quality"] = CheckHighQuality(stage, frames, backends)
            report["scenes"][stage]["rgb_sha256"] = {
                name: hashlib.sha256(image.tobytes()).hexdigest() for name, image in frames.items()}
        # Center patches remain inside the silhouette and isolate the transmitted stripe
        # pattern or reflected highlight from the surrounding wall and floor.
        if stage in ("metal", "glass"):
            patches = {}
            for x in (135, 320, 505):
                box = (x - 30, 185, x + 30, 236)
                patches[str(x)] = {"box_xyxy_exclusive": box, **{
                    ref: Differences(frames["metal"].crop(box), frames[ref].crop(box))
                    for ref in ("eevee", "cycles")}}
            report["scenes"][stage]["sphere_centers_left_to_right"] = patches
    if high_captures:
        failed = [f"{stage}/{region}/{backend}" for stage, scene in report["scenes"].items()
                  for region, scores in scene["high_quality"].items()
                  for backend, check in scores["backends"].items() if not check["passed"]]
        report["high_quality"] = {
            "policy": "Each HIGH backend must match or improve Eevee's MAE and nearest-rank P95 "
                      "to Cycles in the full frame and every named region.",
            "passed": not failed, "failed_checks": failed}
    output = output or directory
    output.mkdir(parents=True, exist_ok=True)
    image_directory = output / "images" if high_captures else output
    image_directory.mkdir(exist_ok=True)
    sheet.save(image_directory / "material-light-comparison.png")
    (output / "material-light-evidence.json").write_text(json.dumps(report, indent=2) + "\n")
    return report


def RankCycles(reference, captures, output, backends=DESKTOP_BACKENDS):
    """Rank matched modes by mean RGB error to Cycles and show the winning native mode."""
    modes = ("normal", "high")
    output.mkdir(parents=True, exist_ok=True)
    sheet = Image.new("RGB", (1280, 856), "#18202b")
    draw = ImageDraw.Draw(sheet)
    font = ImageFont.load_default(size=18)
    for column, engine in enumerate(("Cycles reference", "Selected Nerion", "Three.js r187", "Eevee")):
        draw.text((column * 320 + 8, 8), engine, font=font, fill="white")
    report = {
        "metric": "Mean per-channel absolute error to Cycles, display RGB code values (0..255)",
        "policy": "Equal weight per scene and per backend. Smaller mean error ranks first.",
        "scenes": {},
    }
    totals = {name: [] for name in (*modes, "three", "eevee")}

    for row, (stage, label) in enumerate(STAGES.items()):
        reference_image = Read(reference, stage, "cycles")
        browser = Read(captures, stage, "three")
        eevee = Read(reference, stage, "eevee")
        frames = {(mode, backend): Read(captures, stage, f"{mode}-{backend}")
                  for mode in modes for backend in backends}
        # Average the requested backends with equal weight. Show Metal in every scene preview.
        native = {mode: {backend: Differences(frames[mode, backend], reference_image)
                         for backend in backends} for mode in modes}
        means = {mode: float(np.mean([result["mean"] for result in native[mode].values()]))
                 for mode in modes}
        selected = min(modes, key=means.get)
        comparison = {"three": Differences(browser, reference_image),
                      "eevee": Differences(eevee, reference_image)}
        scores = {**means, **{key: value["mean"] for key, value in comparison.items()}}
        for name, score in scores.items():
            totals[name].append(score)
        report["scenes"][stage] = {
            "asset_sha256": hashlib.sha256((reference / (stage + ".glb")).read_bytes()).hexdigest(),
            "native": native, "other_renderers": comparison, "mean_error": scores,
            "closest_to_cycles": min(scores, key=scores.get), "selected_nerion_mode": selected,
        }
        y = 38 + row * 270
        draw.text((8, y), label, font=font, fill="white")
        review = (reference_image, frames[selected, "metal"], browser, eevee)
        names = ("Reference", f"{selected}  {scores[selected]:.3f}/255",
                 f"{scores['three']:.3f}/255", f"{scores['eevee']:.3f}/255")
        for column, (image, name) in enumerate(zip(review, names)):
            x = column * 320
            sheet.paste(image.resize((320, 200), Image.Resampling.BOX), (x, y + 30))
            draw.text((x + 8, y + 236), name, font=font, fill="white")

    report["mean_error"] = {name: float(np.mean(values)) for name, values in totals.items()}
    report["closest_to_cycles"] = min(report["mean_error"], key=report["mean_error"].get)
    report["selected_nerion_mode"] = min(modes, key=report["mean_error"].get)
    sheet.save(output / "cycles-comparison.png")
    (output / "cycles-ranking.json").write_text(json.dumps(report, indent=2) + "\n")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--rank-cycles", nargs=2, type=Path, metavar=("CAPTURES", "OUTPUT"))
    mode.add_argument("--check-high", nargs=2, type=Path, metavar=("CAPTURES", "OUTPUT"),
                      help="Require Eevee-level quality for HIGH on all four backends.")
    parser.add_argument("--include-d3d12", action="store_true",
                        help="Require D3D12 captures for every scene and requested mode.")
    arguments = parser.parse_args()
    requested_backends = (*DESKTOP_BACKENDS, "d3d12") if arguments.include_d3d12 else DESKTOP_BACKENDS
    if arguments.check_high:
        captures, output = arguments.check_high
        result = Compare(arguments.directory, (*DESKTOP_BACKENDS, "d3d12"),
                         high_captures=captures, output=output)
        failures = result["high_quality"]["failed_checks"]
        print(f"HIGH quality checks failed: {len(failures)}. Report: {output / 'material-light-evidence.json'}")
        raise SystemExit(1 if failures else 0)
    elif arguments.rank_cycles:
        RankCycles(arguments.directory, *arguments.rank_cycles, backends=requested_backends)
    else:
        Compare(arguments.directory, backends=requested_backends)
