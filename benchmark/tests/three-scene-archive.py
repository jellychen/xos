"""Archive the review and verify every RGB comparison against the packaged PNGs."""

import argparse
import csv
import json
import runpy
from pathlib import Path
from zipfile import ZipFile

import numpy as np
from PIL import Image

TOOLS = runpy.run_path(str(Path(__file__).with_name("three-scene-measure.py")))


def Main():
    """Require all five images for each pose, including the original reference."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root", type=Path)
    args = parser.parse_args()
    root = args.root.resolve()
    data = json.loads((root / "review.json").read_text())
    files = {"review.json", "index.html", "review.csv", "exact.csv", "evidence.json"}
    if any("reviewOrder" in item for item in data):
        files.update({"focus.csv", "focus.html"})
    if any("sameInput" in item for item in data):
        files.add("same-input.csv")
    rows = []
    for item in data:
        name = item["id"]
        if "initialReview" in item:
            prior = item["initialReview"]
            paths = {n: root / path for n, path in prior["src"].items()}
            _, original = TOOLS["Verify"](prior["score"], paths)
            if TOOLS["Exact"](original) != prior["exact"]:
                raise ValueError("Changed marked image for " + name)
            files.update(prior["src"].values())
            files.update({prior["page"], "marks.csv", "flagged.html", "overview.html",
                          "marks-baseline.json", "review-marks.json"})
            if (root / "compile-retry.log").is_file():
                files.add("compile-retry.log")
        if not item["frames"]:
            raise ValueError("Missing all views for " + name)
        if item["allFramesExact"] != all(frame["exact"]["passed"] for frame in item["frames"]):
            raise ValueError("Incorrect aggregate verdict for " + name)
        files.add(item["page"])
        for frame in item["frames"]:
            paths = {n: (root / path).resolve() for n, path in frame["src"].items()}
            score = frame["score"]
            if len(paths) != 5 or len(score["pairs"]) != 6 or len(score["reference"]) != 4:
                raise ValueError("Incomplete comparison for " + name)
            _, pixels = TOOLS["Verify"](score, paths)
            if TOOLS["Exact"](pixels) != frame["exact"]:
                raise ValueError("Incorrect exact pixel counts for " + name)
            with Image.open(root / frame["mask"]) as mask:
                # Palette indices retain the unscaled maximum channel error.
                peak = np.zeros(pixels["three"].shape[:2], dtype=np.uint8)
                for device, rgb in pixels.items():
                    if device != "three":
                        delta = np.abs(rgb - pixels["three"])
                        if "reviewOrder" in item:
                            path = frame["deviceMasks"][device]
                            with Image.open(root / path) as single:
                                if single.mode != "P" or not np.array_equal(delta.max(axis=2), np.asarray(single)):
                                    raise ValueError("Incorrect device mask for " + path)
                            files.add(path)
                        for channel in range(3):
                            np.maximum(peak, delta[:, :, channel].astype(np.uint8), out=peak)
                if mask.mode != "P" or not np.array_equal(peak, np.asarray(mask)):
                    raise ValueError("Incorrect difference mask for " + name)
            files.add(frame["mask"])
            files.update(frame["src"].values())
            for group in ("reference", "pairs"):
                for pair, measurement in score[group].items():
                    left, right = pair.split("/") if "/" in pair else ("three", pair)
                    rows.append([name, frame["label"], left, right, measurement["mean"],
                                 measurement["above8"], measurement["max"], measurement["exact"],
                                 measurement["passed"], ",".join(score["flat"])])
    with (root / "pairs.csv").open("w", encoding="utf-8-sig", newline="") as csvfile:
        writer = csv.writer(csvfile)
        writer.writerow(["样例", "帧", "左图", "右图", "RGB 平均差", "超差比例 %", "最大差",
                         "像素完全相同", "数值过线", "近纯色图像"])
        writer.writerows(rows)
    files.add("pairs.csv")
    if "overview.html" in files and (root / "latest.html").exists():
        files.add("latest.html")
    with ZipFile(root / "nerion-r187.zip", "w") as archive:
        for rel in sorted(files):
            path = (root / rel).resolve()
            relative = path.relative_to(root.parent)
            if relative.parts[0] not in (root.name, "images"):
                raise ValueError("Unexpected path in review")
            if path.suffix == ".png":
                with Image.open(path) as png:
                    png.verify()
            archive.write(path, str(relative))
        archive.writestr("README.txt", ("已标记的样例请打开 diagnosis/overview.html。\n" if "overview.html" in files else "") +
                         "解压后打开 diagnosis/index.html。请保留同级 images 目录。\n"
                         "原页截图为独立时刻，单次提交不能替代完整页面验收。D3D12 经 Wine 运行。\n")
    with ZipFile(root / "nerion-r187.zip") as archive:
        if archive.testzip():
            raise ValueError("Failed archive checksum")
    print(f"{len(data)} examples, {len(rows)} pairs verified, "
          f"{sum(path.endswith('.png') for path in files)} lossless images including masks")


if __name__ == "__main__":
    Main()
