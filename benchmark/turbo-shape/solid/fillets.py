"""Compare a complete trimmed fillet, its split STEP export and the independent section volume."""

import argparse
import json
import math
from pathlib import Path
import re
import statistics
import tempfile

from patches import SEED, check, rotations, run
from tapers import rotated


FILE = "discord-2026-10-30-fillet.step"


def section_volume(n):
    """Integrate the overlap of two disks through the ideal quarter-circle fillet."""
    radius, offset = 304.8, 304.8000037670136
    wide, small = 89.3886196039433, 37.63285973889772
    level, height = 241.50994792771934, 458.266019821167
    tube = wide - small

    def lens(r):
        x = (offset**2 + radius**2 - r**2) / (2 * offset)
        return (math.acos(x / radius) * radius**2 + math.acos((offset - x) / r) * r**2
                - offset * math.sqrt(radius**2 - x**2))

    def slice_area(theta):
        rise = tube * math.cos(theta)
        return lens(small + rise) * rise

    step = math.pi / (2 * n)
    turn = math.fsum(slice_area((i + .5) * step) for i in range(n)) * step
    return math.pi * radius**2 * height - 4 * ((height - level) * lens(wide) + turn)


def record(program, source, split):
    """Retain the upstream seam topology on input and check independent faces on export."""
    data = json.loads(run(program, "--fitted-record", source))
    for key in ("record", "prepared"):
        body = data[key]
        counts = [len(body[k]) for k in ("vertices", "edges", "faces", "shells")]
        if counts != ([28, 42, 16, 1] if split else [26, 39, 15, 1]):
            raise ValueError((key, counts))
        if any(len(edge["uses"]) != 2 or
               (split and edge["uses"][0]["face"] == edge["uses"][1]["face"])
               for edge in body["edges"]):
            raise ValueError("Unpaired or self-incident export")
    return data


def measure(program, source, target):
    """Revalidate the complete solid and default preview before reading the tight bounds."""
    status, row = run(program, "--inspect-step", source, target).splitlines()
    if status != "ok 1 0" or row.split()[:4] != ["body", "28", "42", "16"]:
        raise ValueError(("changed incidence", source, status, row))
    return list(map(float, row.split()[4:]))


def compare(reference, candidate, source, target):
    """Compare all face areas, integrals and both round-trip paths."""
    summary = measure(candidate, source, target)
    exported = measure(candidate, target, target.with_suffix(".again.step"))
    for a, b in zip(summary, exported, strict=True):
        check(a - b, 2e-7, "reimport")
    metrics = {}
    grids = []
    for split, path in enumerate((source, target)):
        data = record(reference, path, split)
        text = run(candidate, "--patch-dense", path)
        lines = [line.split() for line in text.splitlines()]
        values, tensor, areas = [list(map(float, row[1:])) for row in lines[:3]]
        meshes = [list(map(float, r[1:])) for r in lines if r[0] == "mesh"]
        if len(meshes) != 6 or meshes[-1][1] < 100000:
            raise ValueError(("incomplete meshes", meshes))
        grids.append(meshes)
        if not split:
            areas[5:7] = [sum(areas[5:7])]
        groups = [
            ("area_mm2", [values[0]], [data["area"]], .0004),
            ("volume_mm3", [values[1]], [data["volume"]], 2e-7),
            ("centroid_mm", values[2:5], data["centroid"], 5e-10),
            ("gap_mm", values[5:], [data["gap"]], 1e-10),
            ("inertia_mm5", tensor, sum(data["inertia"], []), .1),
            ("face_mm2", areas, data["face_areas"], .0004),
            ("bounds_mm", summary[2:], sum(data["bounds"], []), 1e-9),
        ]
        for label, actual, expected, limit in groups:
            for a, b in zip(actual, expected, strict=True):
                check(a - b, limit, label)
                metrics[label] = max(metrics.get(label, 0.), abs(a - b))
    ideal = section_volume(32768)
    check(ideal-section_volume(16384), .0002, "section convergence")
    check(ideal-summary[1], .01, "independent lens volume")
    return dict(errors=metrics, area_mm2=summary[0], volume_mm3=summary[1],
                ideal_volume_mm3=ideal, meshes=grids)


def heights(reference, candidate, text, path, target, report):
    """Move the crown while leaving the four fitted bands fixed. Check area and volume slopes."""
    radius, d, r = 304.8, 304.8000037670136, 89.3886196039433
    stock = math.acos((d*d + radius*radius - r*r) / (2*d*radius))
    cut = math.acos((d*d + r*r - radius*radius) / (2*d*r))
    section = math.pi*radius**2 - 4*(stock*radius**2 + cut*r**2 - d*radius*math.sin(stock))
    perimeter = (math.tau-8*stock)*radius + 8*cut*r
    maxima = [0., 0.]
    for i in range(32):
        height = 250. + 17.*i
        delta = height - 458.266019821167
        changed = re.sub(r"458\.2660198211\d+", str(height), text)
        path.write_text(re.sub(r"216\.7560718934\d+", str(height - 241.50994792771934), changed))
        values = measure(candidate, path, target)
        for j, (key, slope) in enumerate((("area_mm2", perimeter), ("volume_mm3", section))):
            error = values[j] - report[key] - delta*slope
            check(error, 1e-5, key)
            maxima[j] = max(maxima[j], abs(error))
        if i % 8 == 0 or i == 31:
            data = record(reference, path, False)
            check(values[0]-data["area"], .0004, "height area")
            check(values[1]-data["volume"], 2e-6, "height volume")
    return dict(count=32, first_mm=250., step_mm=17., max_errors=maxima, rust_cases=5)


def damaged(candidate, text, path):
    """Exercise invalid endpoints, wrong supports and unpaired or misoriented uses."""
    changes = {
        "off_rail": ("-292.9245297206039", "-293.9245297206039"),
        "wrong_height": ("234.47065302170282", "244.47065302170282"),
        "bad_corner": ("37.561080705930294", "37.562080705930294"),
        "off_circle": ("#78,37.63285973889772", "#78,37.63385973889772"),
        "off_support": ("84.03053470580747", "84.33053470580747"),
        "reverse_face": ("(#144),#110,.T.", "(#144),#110,.F."),
        "reverse_edge": ("*,*,#125,.T.", "*,*,#125,.F."),
        "missing_side": ("(#111,#126,#127,#142)", "(#111,#126,#127)"),
        "duplicate_use": ("(#111,#126,#127,#142)", "(#111,#126,#127,#126)"),
        "zero_weight": ("(0.7286063851636468,0.5152025157650321", "(0.,0.5152025157650321"),
    }
    for key, (a, b) in changes.items():
        if a not in text:
            raise ValueError(("fixture changed", key))
        path.write_text(text.replace(a, b, 1))
        if run(candidate, "--inspect-step", path).strip() not in ("invalid 0 0", "unsupported 0 0"):
            raise ValueError(("accepted damage", key))
    return list(changes)


def timed(reference, candidate, path):
    """Read in memory, validate each manifold and compute every mass property."""
    samples = {"rust": [], "cpp": []}
    for i in range(5):
        jobs = [(reference, "--fitted-time", "rust"), (candidate, "--patch-time", "cpp")]
        checks = {}
        for program, command, label in jobs[::1 if i % 2 else -1]:
            ms, checks[label] = map(float, run(program, command, path, 4).split())
            if not math.isfinite(ms) or ms <= 0.:
                raise ValueError("invalid measurement")
            samples[label].append(ms)
        check(checks["rust"] - checks["cpp"], .0004, "mass checksum")
    return dict(iterations=4, ms=samples,
                ratio=statistics.median(samples["rust"]) / statistics.median(samples["cpp"]))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("solidcore", "reference", "candidate", "report"):
        parser.add_argument(name, type=Path)
    parser.add_argument("--rotations", type=int, default=64)
    args = parser.parse_args()
    source = args.solidcore / "crates/solidcore-step/tests/fixtures" / FILE
    text = source.read_text()
    with tempfile.TemporaryDirectory() as temporary:
        path = Path(temporary) / "part.step"
        target = path.with_suffix(".out.step")
        report = compare(args.reference, args.candidate, source, target)
        report.update(seed=SEED, rejected=damaged(args.candidate, text, path))
        report["heights"] = heights(args.reference, args.candidate, text, path, target, report)
        maxima = [0., 0.]
        for n, matrix in enumerate(rotations(args.rotations), 1):
            path.write_text(rotated(text, matrix))
            result = measure(args.candidate, path, target)
            for i, label in enumerate(("area_mm2", "volume_mm3")):
                delta = result[i] - report[label]
                check(delta, 2e-6, label)
                maxima[i] = max(maxima[i], abs(delta))
        report.update(rotations=n, max_rotation_errors=maxima)
    report["timing"] = timed(args.reference, args.candidate, source)
    args.report.write_text(json.dumps(report, indent=2) + "\n")
    print(report["errors"], report["timing"])


if __name__ == "__main__":
    main()
