"""Export native single-seam SolidCore primitives and check split C++ bodies in both kernels."""

import argparse
import io
import json
import math
from pathlib import Path
import subprocess
import tempfile

from cylinders import SEED, cases
from patches import check, run


def primitives(reference, count, tapered):
    """Send independent inputs in bounded batches without holding the entire corpus in memory."""
    rows = cases(count)[1:count+1]
    option = "--write-frustums" if tapered else "--write-cylinders"
    for start in range(0, count, 32):
        batch = []
        for i, (x, y, z, radius, height) in enumerate(rows[start:start+32], start):
            top = radius * (.55 if i % 2 else 1.25)
            dims = (radius, top, height) if tapered else (radius, height)
            batch.append((x, y, z, *dims))
        payload = "".join(" ".join(map(str, row)) + "\n" for row in batch).encode()
        stream = io.BytesIO(subprocess.check_output([reference, option], input=payload))
        for row in batch:
            size = int.from_bytes(stream.read(4), "little")
            if not 0 < size < (64 << 20):
                raise ValueError(("length", size))
            data = stream.read(size)
            if len(data) != size:
                raise ValueError("incomplete frame")
            yield row, data
        if stream.read(1):
            raise ValueError("trailing frames")


def measure(reference, candidate, source, destination, row, tapered):
    """Check each stage against disk and frustum formulas before comparing the implementations."""
    x, y, z, r, *rest = row
    top, height = rest if tapered else (r, rest[0])
    span = max(r, top)
    area = math.pi * (r*r + top*top + (r+top)*math.hypot(height, r-top))
    volume = math.pi * height * (r*r + top*top + r*top) / 3.
    truth = [area, volume, x-span, y-span, z, x+span, y+span, z+height]
    exported = run(candidate, "--inspect-step", source, destination).splitlines()
    if len(exported) != 2 or exported[0] != "ok 1 0":
        raise ValueError(("C++ read", row, exported))
    name = "CONICAL_SURFACE(" if tapered else "CYLINDRICAL_SURFACE("
    if source.read_text().count(name) != 1 or destination.read_text().count(name) != 2:
        raise ValueError(("analytic support", row))
    reloaded = run(candidate, "--inspect-step", destination,
                   destination.with_suffix(".again.step")).splitlines()
    if len(reloaded) != 2 or reloaded[0] != "ok 1 0":
        raise ValueError(("C++ reimport", row, reloaded))
    original = run(reference, "--measure-step", source)
    restored = run(reference, "--measure-step", destination)
    maxima = [0.] * 8
    for i, result in enumerate((original, exported[1], restored, reloaded[1])):
        fields = result.split()
        if len(fields) != 12 or fields[:4] != (["body", "2", "3", "3"] if not i
                                              else ["body", "4", "6", "4"]):
            raise ValueError(("topology", row, i, fields))
        for j, (a, b) in enumerate(zip(fields[4:], truth)):
            delta = abs(float(a) - b)
            check(delta, 1.e-8, (i, j, row))
            maxima[j] = max(maxima[j], delta)
    return dict(area_mm2=maxima[0], volume_mm3=maxima[1], bound_mm=max(maxima[2:]))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("reference", type=Path)
    parser.add_argument("candidate", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--count", type=int, default=1024)
    args = parser.parse_args()
    if not 1 <= args.count <= 100000:
        parser.error("Invalid sample count")
    report = dict(seed=SEED, count_per_shape=args.count, absolute_limit=1.e-8)
    with tempfile.TemporaryDirectory() as work:
        source = Path(work) / "native.step"
        dest = Path(work) / "split.step"
        for tapered in (False, True):
            worst = {}
            for index, (row, data) in enumerate(primitives(args.reference, args.count, tapered)):
                source.write_bytes(data)
                try:
                    delta = measure(args.reference, args.candidate, source, dest, row, tapered)
                except Exception as error:
                    raise ValueError((index, row)) from error
                for name, value in delta.items():
                    worst[name] = max(worst.get(name, 0.), value)
            report["frustum" if tapered else "cylinder"] = worst
    args.output.write_text(json.dumps(report, indent=2, allow_nan=False) + "\n", encoding="utf8")
    print(report)


if __name__ == "__main__":
    main()
