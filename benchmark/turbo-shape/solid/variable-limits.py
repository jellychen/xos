"""Compare actual fitted station ranges and retain rejected parameter gaps on the split stock."""

import argparse
import csv
import math
import os
from pathlib import Path
import runpy
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2] / "components/turbo-shape"
STATIONS = runpy.run_path(str(HERE / "variable-stations.py"))
SWEEPS = runpy.run_path(str(HERE / "variable-sweeps.py"))
CASES = {0x5EED031: (194, 445, 600, 703, 754, 885), 0x5EED032: (377, 663, 697, 891)}
BAND = r"""
    std::fprintf(stderr, "fit %zu %.17g %.17g %.17g\n", trace.size(),
                 end->parameter_ - start->parameter_,
                 trace.back().parameter_ - trace[trace.size() - 2].parameter_,
                 trace.back().point_.y);
"""
GAP = r"""
        if (!SameAbscissa(previous->x, start->x) || !SameAbscissa(previous->y, start->y))
            std::fprintf(stderr, "gap %.17g %.17g %.17g %.17g\n",
                         previous->x, previous->y, start->x, start->y);
"""


def build(folder, args):
    def insert(source, marker, probe):
        text = source.read_text()
        if text.count(marker) != 1:
            raise ValueError(source)
        dest = folder / source.name
        dest.write_text(text.replace(marker, probe + marker))
        return dest

    band = insert(ROOT / "solid/blend/variable-band.cc", "    auto rail = Hermite(trace);", BAND)
    loop = insert(ROOT / "solid/query/drop-loop.cc", "        const auto gap   = *start - *previous;", GAP)
    driver = insert(HERE.parent / "solid-variable-compare.cc", "    const auto out     = [&]() -> Body {",
                    r'std::cerr << "id " << row.id_ << "\n";')
    subprocess.run([os.environ.get("CXX", "clang++"), "-std=c++20", "-O3", "-DNDEBUG",
                    "-ffp-contract=off", "-DGLM_ENABLE_EXPERIMENTAL", "-DTS_SERIAL=1",
                    "-I", ROOT, "-I", ROOT / "solid/blend", "-I", ROOT / "solid/query",
                    "-I", HERE.parent, "-isystem", args.glm, "-include", "cstdio",
                    driver, band, loop, args.kernel, "-o", folder / "fit"], check=True)


def compare(args, folder):
    keys, cases = [], []
    for seed, ids in CASES.items():
        laws = list(SWEEPS["generate"](seed))
        for i in ids:
            keys.append((seed, i))
            cases.append((i, laws[i]))
    data = SWEEPS["encode"](cases).encode()
    _, log = STATIONS["observe"](args, data)
    native = STATIONS["traces"](log)
    result = subprocess.run([folder / "fit", "--sections"], input=data, capture_output=True, check=True)
    if result.stdout != subprocess.check_output([args.local, "--sections"], input=data):
        raise ValueError("Changed local result")
    events = iter(result.stderr.decode().splitlines())
    for (seed, i), status in zip(keys, result.stdout.splitlines(), strict=True):
        if next(events) != f"id {i}" or int(status.split()[0]) != i or len(native[i]) != 2:
            raise ValueError(i)
        fits = []
        for side, (_, stations) in enumerate(native[i]):
            tag, count, span, tail, radius = next(events).split()
            if tag != "fit" or not all(math.isfinite(float(v)) for v in (span, tail, radius)):
                raise ValueError(i)
            lo, hi = (0., 6.) if not side else (6., 20.)
            a, b = (min(stations, key=lambda p: abs(p[1] - z)) for z in (lo, hi))
            if abs(a[1] - lo) > 1.e-9 or abs(b[1] - hi) > 1.e-9:
                raise ValueError("Missing native through point")
            fits.append([hex(seed), i, side, len(stations), count, b[0] - a[0], span,
                         stations[-1][0] - stations[-2][0], tail, stations[-1][2], radius])
        gap = [""] * 4
        if status.split()[1] == b"refused":
            tag, *gap = next(events).split()
            if tag != "gap" or len(gap) != 4:
                raise ValueError(i)
        for fit in fits:
            yield fit + gap
    if next(events, None) is not None:
        raise ValueError("Unpaired observation")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("local", "smlib", "source", "archive", "glm", "kernel", "output"):
        parser.add_argument(name, type=Path)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as tmp:
        build(Path(tmp), args)
        rows = list(compare(args, Path(tmp)))
    with args.output.open("w", newline="") as stream:
        writer = csv.writer(stream, lineterminator="\n")
        writer.writerow("seed id band native_count local_count native_span local_span native_tail local_tail "
                        "native_last_x local_last_x previous_u previous_v start_u start_v".split())
        writer.writerows(rows)
