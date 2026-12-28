"""Replay a Blender fixture archive with separate path, kernel and pressure controls."""
import argparse
import csv
import json
import math
from pathlib import Path
import runpy
import subprocess
from tempfile import TemporaryDirectory
from zipfile import ZipFile

COMMON = runpy.run_path(str(Path(__file__).with_name("compare-sculpt.py")))
CHANNELS = COMMON["channels"]
EPS = COMMON["EPS"]
SCENARIOS = [
    ("原间距", "ortho", "native", ""),
    ("五点对齐", "ortho", "native", "--matched"),
    ("单印", "one", "one", "--single"),
    ("反向单印", "inverted", "inverted", "--inverse"),
    ("半压单印", "pressure", "pressure", "--pressure"),
]


def measure(base, reference, actual):
    """Compare changes in the selected attribute, excluding empty denominators."""
    if not len(base) == len(reference) == len(actual):
        raise ValueError("Topology differs, cannot compare by index")
    a = [math.dist(p, q) for p, q in zip(base, reference, strict=True)]
    b = [math.dist(p, q) for p, q in zip(base, actual, strict=True)]
    err = [math.dist(p, q) for p, q in zip(reference, actual, strict=True)]
    if not all(map(math.isfinite, a + b + err)):
        raise ValueError("Non-finite reference or output")
    count = sum(v > EPS for v in a)
    relative = math.hypot(*err) / math.hypot(*a) if count else None
    return count, sum(v > EPS for v in b), relative, max(err)


def native(path):
    rows = list(COMMON["read_native"](path))
    if [r[0] for r in rows] != list(range(63)):
        raise ValueError("Incomplete native brush shelf")
    return rows


def percentage(value):
    return "" if value is None else f"{100 * value:.4f}"


def compare(archive, executable, folder):
    """Read only the known data members. Do not execute code from an archive."""
    for label, fixture, past, flag in SCENARIOS:
        data = json.loads(archive.read(fixture + ".json"))
        current, prior = folder / "current.csv", folder / "before.csv"
        prior.write_bytes(archive.read(past + ".csv"))
        with current.open("wb") as stream:
            subprocess.run([executable] + ([flag] if flag else []), stdout=stream, check=True)
        tested = set()
        for previous, record in zip(native(prior), native(current), strict=True):
            idx, name, family, strength, ui, spacing, result = record
            if name not in data["results"]:
                continue
            ref = data["results"][name]
            if previous[:3] != record[:3] or ref.get("status") != ["FINISHED"]:
                raise ValueError((fixture, name))
            preset = data["presets"][name]
            if (family != preset["sculpt_brush_type"] or
                    abs(strength - preset["strength"]) > 1e-6 or
                    int(ui) != int(strength * 100 + .5) or
                    int(spacing) != preset["spacing"] * 2):
                raise ValueError(("Preset mismatch", name))
            domain, base, ideal = CHANNELS(idx, ref)
            old = measure(base, ideal, CHANNELS(idx, previous[-1])[2])
            new = measure(base, ideal, CHANNELS(idx, result)[2])
            tested.add(name)
            yield [label, idx, name, domain, new[0], old[1], new[1], percentage(old[2]),
                   percentage(new[2]), format(new[3], ".8g"), ui, spacing]
        if len(tested) != (63 if fixture == "ortho" else 17):
            raise ValueError(("Unexpected fixture size", label, len(tested)))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", type=Path)
    parser.add_argument("executable", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    with ZipFile(args.archive) as archive, TemporaryDirectory() as folder:
        rows = list(compare(archive, args.executable.resolve(), Path(folder)))
    with args.output.open("w", encoding="utf-8-sig", newline="") as stream:
        writer = csv.writer(stream)
        writer.writerow(["条件", "工具编号", "工具", "数据域", "Blender变化数", "旧版变化数",
                         "新版变化数", "旧版相对误差%", "新版相对误差%", "新版最大逐元素偏差",
                         "界面预设强度%", "界面预设间距%半径"])
        writer.writerows(rows)
    print(f"Compared {len(rows)} brush cases")


if __name__ == "__main__":
    main()
