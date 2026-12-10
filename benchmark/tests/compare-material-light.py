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


def Read(directory, stage, engine):
    """Read the original pixel grid, accepting render_tests PPM or a lossless PNG copy."""
    name = f"{stage}-{engine}"
    for suffix in (".png", ".ppm"):
        file = directory / (name + suffix)
        if file.exists():
            with Image.open(file) as image:
                if image.size != (640, 400):
                    raise ValueError(f"Unexpected raster in {file}")
                return image.convert("RGB")
    raise FileNotFoundError(name)


def Differences(lhs, rhs):
    """Measure absolute error over individual sRGB channels in their native 8-bit scale."""
    delta = np.abs(np.asarray(lhs, dtype=np.int16) - np.asarray(rhs, dtype=np.int16))
    return {"mean": round(float(delta.mean()), 4), "p95": int(np.percentile(delta, 95)),
            "max": int(delta.max()), "pixel_fraction_above_8": round(float((delta.max(2) > 8).mean()), 6)}


def Compare(directory):
    """Retain original framing in each preview and report full-resolution differences."""
    sheet = Image.new("RGB", (1152, 860), "#18202b")
    draw = ImageDraw.Draw(sheet)
    font = ImageFont.load_default(size=18)
    for column, name in enumerate(ENGINES.values()):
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
        frames = {name: Read(directory, stage, name) for name in (*ENGINES, "gles", "vulkan")}
        for column, name in enumerate(ENGINES):
            sheet.paste(frames[name].resize((384, 240), Image.Resampling.LANCZOS),
                        (384 * column, y + 26))
        report["scenes"][stage] = {
            "asset_sha256": hashlib.sha256((directory / (stage + ".glb")).read_bytes()).hexdigest(),
            "native_vs_reference": {backend: {ref: Differences(frames[backend], frames[ref])
                                              for ref in ("eevee", "cycles")}
                                    for backend in ("metal", "gles", "vulkan")},
            "backend_vs_metal": {backend: Differences(frames[backend], frames["metal"])
                                 for backend in ("gles", "vulkan")}}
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
    sheet.save(directory / "material-light-comparison.png")
    (directory / "material-light-evidence.json").write_text(json.dumps(report, indent=2) + "\n")


def RankCycles(reference, captures, output):
    """Rank matched modes by mean RGB error to Cycles and show the winning native mode."""
    backends = ("metal", "gles", "vulkan")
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
        # Each Nerion mode must work across the three backends. Rank their average rather than
        # taking the most favorable backend. Show Metal as a consistent preview across scenes.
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
    parser.add_argument("--rank-cycles", nargs=2, type=Path, metavar=("CAPTURES", "OUTPUT"))
    arguments = parser.parse_args()
    if arguments.rank_cycles:
        RankCycles(arguments.directory, *arguments.rank_cycles)
    else:
        Compare(arguments.directory)
