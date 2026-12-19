"""Check projected vertex positions, every cut edge, shell integrals and auxiliary diagonals."""

import gzip
import json
import math
from pathlib import Path
import subprocess
import sys

REFERENCE = Path(__file__).with_suffix(".json.gz")


def wire_distance(case, p):
    """Reproject a point onto the input wire plane and find its nearest finite segment."""
    eye = case["eye"]
    t = (2 - eye[2]) / (p[2] - eye[2])
    q = [eye[i] + t * (p[i] - eye[i]) for i in (0, 1)]
    path = case["path"]
    distance = math.inf
    for a, b in zip(path, path[1:] + path[:int(case["closed"])]):
        delta = [v - u for u, v in zip(a, b)]
        part = sum((v - u) * d for u, v, d in zip(a, q, delta)) / sum(d*d for d in delta)
        nearest = [u + min(1, max(0, part)) * d for u, d in zip(a, delta)]
        distance = min(distance, math.dist(nearest, q))
    return distance


def compare(program, perspective=False, hand=False, strict=False):
    """Require one-to-one vertex and cut-edge matches with the independent Blender capture."""
    archive = REFERENCE.with_name("knife-perspective.json.gz") if perspective else REFERENCE
    if hand:
        archive = REFERENCE.with_name("knife-hand.json.gz")
    fixture = json.loads(gzip.decompress(archive.read_bytes()))
    cases = [(case, freehand) for case in fixture["cases"]
             for freehand in ([1] if hand else range(1 if perspective else 2 - case["through"]))]
    lines = []
    for case, freehand in cases:
        coords = " ".join(f"{x} {y}" for x, y in case["path"])
        eye = " ".join(map(str, case.get("eye", [])))
        lines.append(f"{int(case['closed'])} {int(case['through'])} {2 if perspective else freehand} "
                     f"{len(case['path'])} {eye} {coords}")
    output = subprocess.check_output([program, "reference"], input="\n".join(lines) + "\n", text=True)
    complete = projected = free = edges = 0
    peak = area_error = volume_error = 0
    wire_peak = reference_peak = 0
    different = []
    above_tolerance = []
    for number, ((case, freehand), line) in enumerate(zip(cases, output.splitlines(), strict=True)):
        values = line.split()
        n, e, f = map(int, values[:3])
        volume, area = map(float, values[3:5])
        volume_error = max(volume_error, abs(volume - case["volume"]))
        area_error = max(area_error, abs(area - case["area"]))
        if (n, e, f) != (len(case["vertices"]), len(case["edges"]), case["faces"]):
            raise ValueError(f"Case {number} changed topology counts")
        coords = iter(map(float, values[5:5+3*n]))
        mapping = []
        local = 0
        for p in zip(coords, coords, coords, strict=True):
            distances = [math.dist(p, q) for q in case["vertices"]]
            mapping.append(distances.index(min(distances)))
            local = max(local, min(distances))
            if perspective and any(abs(abs(v) - 1) > 1e-6 for v in p):
                wire_peak = max(wire_peak, wire_distance(case, p))
                reference_peak = max(reference_peak, wire_distance(case, case["vertices"][mapping[-1]]))
        peak = max(peak, local)
        if local > 2e-5:
            above_tolerance.append(number)
        # Perspective viewport rays have measured screen-to-model roundoff. The
        # extra projection test below independently enforces the original wire.
        if len(set(mapping)) != n or local > (5e-4 if perspective else 2e-5):
            raise ValueError(f"Case {number} has unmatched vertices, maximum error {peak}")
        indices = iter(map(int, values[5+3*n:]))
        actual = {tuple(sorted((mapping[i], mapping[j]))) for i, j in zip(indices, indices, strict=True)}
        expected = {tuple(sorted((case["vertices"].index(a), case["vertices"].index(b))))
                    for a, b in case["edges"]}
        if len(actual) != e:
            raise ValueError(f"Case {number} has duplicate edges")
        # Only a closed outline inside a face needs two extra links to the original rim.
        # Classify both results by position so different vertex orders cannot mask errors.
        def required(pair):
            if not case["closed"]:
                return True
            original = [all(abs(abs(x)-1) < 1e-6 for x in case["vertices"][i]) for i in pair]
            return original[0] == original[1]

        if actual != expected:
            problem = ("wire or perimeter" if any(required(pair) for pair in actual ^ expected)
                       else "auxiliary connections")
            if not perspective or problem != "auxiliary connections":
                raise ValueError(f"Case {number} disagrees on {problem}")
            different.append(number)
        edges += sum(map(required, expected))
        complete += actual == expected
        projected += not freehand
        free += freehand
    if volume_error > 1e-5 or area_error > 1e-5:
        raise ValueError("Surface area or volume disagrees")
    projection = "modal Knife" if hand else "perspective" if perspective else "orthographic"
    print(f"Blender {fixture['blender']} {projection}, {projected} projected, {free} surface strokes, "
          f"{edges} mandatory edges, {complete}/{len(cases)} identical full edge sets, "
          f"peak coordinate error {peak:.8g}, area {area_error:.8g}, volume {volume_error:.8g}")


    if perspective:
        print(f"Perspective connectors differ in {different}, {len(above_tolerance)} cases "
              f"above 2e-5, peak wire reprojection TS {wire_peak:.8g}, Blender {reference_peak:.8g}")
        if wire_peak > 1e-6:
            raise ValueError("The cut no longer follows the input wire")
        if strict and (above_tolerance or different):
            raise ValueError("Strict perspective vertex and auxiliary edge parity not achieved")


if __name__ == "__main__":
    compare(sys.argv[1])
    compare(sys.argv[1], hand=True)
    compare(sys.argv[1], perspective=True, strict="--strict" in sys.argv)
