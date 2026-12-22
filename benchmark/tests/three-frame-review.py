"""Archive PNGs and generate an offline review from the r187 audit and native fixtures."""

import argparse
import csv
import hashlib
import json
import re
import runpy
import shutil
from collections import Counter
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

import numpy as np
from PIL import Image

HERE = Path(__file__).resolve().parent
PARITY = runpy.run_path(str(HERE / "three-scene-compare.py"))
LABELS = {"gles": "GLES", "metal": "Metal", "d3d12": "D3D12", "vulkan": "Vulkan"}


def read(path):
    return json.loads(path.read_text(encoding="utf8"))


def write(path, data):
    path.write_text(json.dumps(data, ensure_ascii=False, indent=2) + "\n", encoding="utf8")


def archive(source, target, folder, key):
    """Keep reference PNGs byte-for-byte. Encode native RGB without resizing or quantization."""
    if not source.is_file():
        return None, None, False
    dest = target / folder / (key + ".png")
    dest.parent.mkdir(parents=True, exist_ok=True)
    with Image.open(source) as original:
        image = original.convert("RGB")
        if source.suffix == ".png":
            shutil.copyfile(source, dest)
        else:
            image.save(dest, compress_level=2)
        flat = max(high - low for low, high in image.getextrema()) <= 1
        return dest.relative_to(target).as_posix(), np.asarray(image, dtype=np.int16), flat


def tags(key, fixed):
    result = []
    if re.search("robot|michelle|soldier|skinn|skelet|bone|meshopt|draco|fbx.animation", key):
        result.append("skin")
    if re.search("morph|blendshape|robot|meshopt|draco|facecap|vertex.colors", key):
        result.append("morph")
    if result or re.search("animation|keyframe|walking|samba", key):
        result.append("animation")
    if (fixed and not result) or re.search(
            "material|clearcoat|lambert|phong|toon|matcap|sheen|iridescence|transmission|anisotropy|"
            "glass|normalmap|bumpmap|dispersion|roughness|fresnel|opacity|unlit|bsdf|pbr", key):
        result.append("material")
    return result


def process(item, target):
    root, row, fixed, statuses, digests = item
    key = row["id"]
    if not re.fullmatch(r"[a-zA-Z0-9_-]+", key):
        raise ValueError("Unexpected scene name")
    name = ("native-" if fixed else "") + key
    capture = row.get("sceneCapture") or {}
    exported = fixed or bool(capture.get("length"))
    record = dict(id=name, name=key, fixed=fixed, tags=tags(key, fixed), exported=exported,
                  group=row.get("group", "native"), status=row.get("status", "fixture"),
                  pose=row.get("pose", ""), capture=capture, pending=row.get("pendingResources", 0),
                  failures=[str(x)[:320] for x in row.get("failures", [])[:4]], results={})
    if not fixed:
        screenshot = root / "frames" / (key + ".png")
        if screenshot.is_file():
            path = target / "browser" / screenshot.name
            path.parent.mkdir(exist_ok=True)
            shutil.copyfile(screenshot, path)
            record["browser"] = path.relative_to(target).as_posix()
    reference = root / "reference" / (key + (".ppm" if fixed else ".png"))
    ref, flat = None, False
    if exported and (not fixed or statuses["reference"].get(key) == "rendered"):
        record["reference"], ref, flat = archive(reference, target, "three", name)
    record["flat"] = flat
    if not fixed and exported:
        with (root / "scenes" / (key + ".nxr")).open("rb") as stream:
            digest = hashlib.sha256()
            for block in iter(lambda: stream.read(1024 * 1024), b""):
                digest.update(block)
            record["sha256"] = digest.hexdigest()
    for api in statuses:
        if api == "reference":
            continue
        result = record["results"][api] = {}
        status = statuses[api].get(key, "not run")
        if not exported:
            result["state"] = "unavailable"
            continue
        if not fixed and digests[api].get(key) != record["sha256"]:
            status = "missing or stale input digest"
        frame = root / api / (key + ".ppm")
        if status != "rendered":
            result.update(state="error", reason=status)
            # The native runner can emit a complete diagnostic sheet before a
            # validation assertion. Preserve it for review without promoting the run.
            if fixed and status.startswith("exit ") and frame.is_file():
                log = frame.with_suffix(".log")
                if log.is_file():
                    result["reason"] = log.read_text(encoding="utf8", errors="replace").strip()[-400:] or status
                try:
                    path, pixels, blank = archive(frame, target, api, name)
                except (ValueError, OSError):
                    continue
                result.update(path=path, flat=blank)
                if ref is not None and pixels is not None:
                    result["metric"] = PARITY["Compare"](pixels, ref)
            continue
        path, pixels, blank = archive(frame, target, api, name)
        if pixels is None:
            result.update(state="error", reason="missing native frame")
            continue
        result.update(path=path, flat=blank)
        if ref is None:
            result["state"] = "unavailable"
            continue
        metric = PARITY["Compare"](pixels, ref)
        result["metric"] = metric
        result["state"] = ("flat" if flat or blank else
                           "pass" if metric["passed"] else "diff")
    return record


def build(args):
    audit = read(args.work / "examples.json")
    if audit["manifestSha256"] != PARITY["R187"] or audit["scope"] != "nerion":
        raise ValueError("Expected an r187 --nerion-scope run")
    rows = audit["results"]
    if len(rows) != 621 or len({r["id"] for r in rows}) != len(rows):
        raise ValueError("Incomplete or repeated manifest entries")
    excluded = {r["id"]: r["exclusion"] for r in rows if r.get("exclusion")}
    target = args.output
    target.mkdir(parents=True, exist_ok=True)
    tasks = []
    for root, fixed in ((args.fixtures, True), (args.work, False)):
        if root is None:
            continue
        statuses = {api: read(root / api / "results.json") for api in args.backends}
        if fixed:
            statuses["reference"] = read(root / "reference/results.json")
        digests = {} if fixed else {
            api: read(root / api / "inputs.json") for api in args.backends
        }
        for row in read(root / "fixtures.json") if fixed else rows:
            if not row.get("exclusion"):
                tasks.append((root, row, fixed, statuses, digests))
    with ThreadPoolExecutor(max_workers=args.jobs) as pool:
        samples = list(pool.map(lambda task: process(task, target), tasks))
    summary = {}
    for fixed, label in ((False, "official"), (True, "native")):
        items = [s for s in samples if s["fixed"] == fixed]
        summary[label] = dict(count=len(items), exported=sum(s["exported"] for s in items),
                              references=sum(bool(s.get("reference")) for s in items),
                              allPassed=sum(all(r["state"] == "pass" for r in s["results"].values())
                                            for s in items),
                              **{api: dict(Counter(s["results"][api]["state"] for s in items))
                                 for api in args.backends})
    labels = {api: LABELS[api] for api in args.backends}
    if "gles" in labels and args.gles_label:
        labels["gles"] = args.gles_label
    document = dict(platform=args.platform, backends=labels,
                    browser=audit["browser"], manifest=audit["manifestSha256"],
                    exclusions=dict(Counter(excluded.values())), summary=summary, gate=PARITY["GATE"],
                    samples=samples)
    write(target / "skipped.json", excluded)
    write(target / "results.json", document)
    with (target / "metrics.csv").open("w", newline="", encoding="utf-8-sig") as stream:
        table = csv.writer(stream)
        table.writerow(["id", "api", "state", "mean", "above8_percent", "max", "reference", "frame",
                        "reason", "source_status", "capture_notes"])
        for item in samples:
            for api, result in item["results"].items():
                metric = result.get("metric", {})
                table.writerow([item["id"], api, result["state"], metric.get("mean"),
                                metric.get("above8"), metric.get("max"), item.get("reference"),
                                result.get("path"), result.get("reason") or metric.get("error"),
                                item["status"], ", ".join(item["capture"].get("reasons", []))])
    template = (HERE / "three-frame-review.html").read_text(encoding="utf8")
    inline = json.dumps(document, ensure_ascii=False, separators=(",", ":")).replace("<", "\\u003c")
    (target / "index.html").write_text(template.replace("/*DATA*/", inline), encoding="utf8")
    print(json.dumps(summary, indent=2))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("work", "output"):
        parser.add_argument("--" + key, type=Path, required=True)
    parser.add_argument("--fixtures", type=Path)
    parser.add_argument("--backends", nargs="+", choices=tuple(LABELS), required=True)
    parser.add_argument("--platform", default="Nerion")
    parser.add_argument("--gles-label", help="Tested EGL provider and driver, if known")
    parser.add_argument("--jobs", type=int, choices=range(1, 9), default=4)
    options = parser.parse_args()
    if len(set(options.backends)) != len(options.backends):
        parser.error("Duplicate backend")
    build(options)
