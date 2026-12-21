"""Send generated, analytically checked solids to an independent SolidCore process."""

import argparse
import io
import json
import math
from pathlib import Path
import subprocess
import tempfile


def cylinder_fields(wall):
    """Read the pinned kernel's axis, limits, material side and chart orientation."""
    return [*wall["origin"], *wall["axis"], wall["radius"], *wall["range"],
            int(wall["inward"]), int(wall["angle_in_v"])]


def compare(index, frame, source, reference, topology, walls, tapered):
    """Read precisely one C++ record and compare the original geometry at full precision."""
    fields = frame.readline().split()
    if len(fields) != 22 + topology[2] + 11 * walls or int(fields[0]) != index:
        raise ValueError(("Invalid measurement frame", index))
    size = int(fields[1])
    step = frame.read(size)
    if not 0 < len(step) == size <= 64 << 20:
        raise ValueError(("Incomplete STEP document", index))
    source.write_bytes(step)
    record = json.loads(subprocess.check_output([reference, "--patch-record", source]))
    for stage in ("record", "prepared"):
        body = record[stage]
        counts = [len(body[key]) for key in ("vertices", "edges", "faces")]
        if counts != topology or len(body["shells"]) != 1:
            raise ValueError(("Topology", stage, index, counts))

        if tapered or walls:
            supports = ["cone"] * 2 if tapered else ["cylinder"] * walls
            if [f["surface"]["kind"] for f in body["faces"]] != ["plane"] * 2 + supports:
                raise ValueError(("Lost analytic support", stage, index))
            for position, face in enumerate(body["faces"]):
                loops = face["loops"]
                rings, size = (len(supports) // 2, 2) if position < 2 else (1, 4)
                if (len(loops) != rings or any(len(loop["edges"]) != size for loop in loops) or
                        len({u["edge"] for loop in loops for u in loop["edges"]}) != size * rings):
                    raise ValueError(("Wrong wall ring", stage, index))
    if tapered and any(record["cylinders"]):
        raise ValueError(("Taper classified as a cylinder", index))
    if len(record["face_areas"]) != topology[2]:
        raise ValueError(("Missing face area", index))
    values = [record["area"], record["volume"], *record["centroid"]]
    values.extend(x for row in record["inertia"] for x in row)
    values.extend(record["face_areas"])
    values.extend(x for corner in record["bounds"] for x in corner)
    if walls:
        if [bool(w) for w in record["cylinders"]] != [False] * 2 + [True] * walls:
            raise ValueError(("Cylinder recognition", index))
        for wall in record["cylinders"][2:]:
            values.extend(cylinder_fields(wall))
    if len(values) != len(fields) - 2:
        raise ValueError(("Unexpected measurement count", index))
    errors = []
    for column, (actual, expected) in enumerate(zip(map(float, fields[2:]), values)):
        error = abs(actual - expected)
        if not math.isfinite(error) or error > 1.e-8:
            raise ValueError((index, column, actual, expected))
        errors.append(error)
    end = 14 + topology[2]
    row = dict(area_mm2=errors[0], volume_mm3=errors[1], centroid_component_mm=max(errors[2:5]),
               inertia_mm5=max(errors[5:14]), face_area_mm2=max(errors[14:end]),
               bounds_component_mm=max(errors[end:end+6]))
    if walls:
        for name, a, b in (("axis_point_mm", 0, 3), ("axis_direction", 3, 6),
                           ("radius_mm", 6, 7), ("extent_mm", 7, 9), ("orientation", 9, 11)):
            row[name] = max(max(errors[offset+a:offset+b]) for offset in range(end+6, len(errors), 11))
    return row


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("reference", type=Path)
    parser.add_argument("generator", type=Path)
    parser.add_argument("output", type=Path)
    shape = parser.add_mutually_exclusive_group()
    shape.add_argument("--cylinders", action="store_true")
    shape.add_argument("--tubes", action="store_true")
    shape.add_argument("--frustums", action="store_true")
    args = parser.parse_args()
    topology = [4, 6, 4] if args.cylinders or args.frustums else [8, 12, 6]
    walls = 2 if args.cylinders else 4 if args.tubes else 0
    mode = "--cylinders" if args.cylinders else "--tubes" if args.tubes else "--samples"
    if args.frustums:
        mode = "--frustums"
    worst = {}
    frames = io.BytesIO(subprocess.check_output([args.generator, mode]))
    with tempfile.TemporaryDirectory() as work:
        path = Path(work) / "roof.step"
        for index in range(1024):
            row = compare(index, frames, path, args.reference, topology, walls, args.frustums)
            for name, error in row.items():
                if name not in worst or error > worst[name]["absolute"]:
                    worst[name] = dict(absolute=error, index=index)
    if frames.read(1):
        raise ValueError("Unexpected trailing data")
    report = dict(count=1024, absolute_limit=1.e-8, maxima=worst)
    if walls or args.frustums:
        report["model"] = mode[2:-1]
        report["topology"] = topology
    args.output.write_text(json.dumps(report, indent=2, allow_nan=False) + "\n", encoding="utf8")
    print(report)


if __name__ == "__main__":
    main()
