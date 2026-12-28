"""Locate changes of the first physical interval and rejected UV ends on split fillets."""

import argparse
import csv
import os
from pathlib import Path
import runpy
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
LIMITS = runpy.run_path(str(HERE / "variable-limits.py"))
ROOT = LIMITS["ROOT"]
CHART = r"""
        if (!face && side == 1) {
            const auto& line = trims[j]->Controls();
            std::fprintf(stderr,"rail %.17g %.17g %.17g %.17g %.17g %.17g %.17g\n",
                         chart.contacts_.x,chart.contacts_.y,u.x,u.y,net.basis_[0].Range().x,
                         line.front().x,line.back().x);
        }
"""


def probe(folder, args, mode, data):
    def insert(path, marker, observation):
        text = path.read_text()
        if text.count(marker) != 1:
            raise ValueError(path)
        target = folder / path.name
        target.write_text(text.replace(marker, observation + marker))
        return target

    mass = insert(ROOT / "solid/topo/patch-mass.cc", "        uses[j] =", CHART)
    loop = insert(ROOT / "solid/query/drop-loop.cc", "        const auto gap   = *start - *previous;",
                  LIMITS["GAP"])
    driver = insert(HERE.parent / "solid-variable-compare.cc", "    const auto out     = [&]() -> Body {",
                    r'std::cerr << "id " << row.id_ << "\n";')
    flags = [os.environ.get("CXX", "clang++"), "-std=c++20", "-O3", "-DNDEBUG",
                    "-DGLM_ENABLE_EXPERIMENTAL", "-DTS_SERIAL=1",
                    "-I", ROOT, "-I", ROOT / "solid/topo", "-I", ROOT / "solid/query",
                    "-I", HERE.parent, "-isystem", args.glm, "-include", "cstdio"]
    subprocess.run([*flags, "-c", mass, "-o", folder / "mass.o"], check=True)
    subprocess.run([*flags, "-ffp-contract=off", driver, folder / "mass.o", loop, getattr(args, mode + "_kernel"), "-o", folder / "fit"], check=True)
    result = subprocess.run([folder / "fit", "--sections"], input=data, capture_output=True, check=True)
    if result.stdout != subprocess.check_output([getattr(args, mode), "--sections"], input=data):
        raise ValueError("Changed local grid")
    events = {}
    for line in result.stderr.decode().splitlines():
        tag, *fields = line.split()
        if tag == "id":
            key, = fields
            if key in events:
                raise ValueError(key)
            events[key] = {}
        elif tag in ("gap", "rail"):
            events[key].setdefault(tag, fields)
        else:
            raise ValueError(line)
    for line in result.stdout.splitlines():
        key, status, *_ = line.decode().split()
        entry = events[key]
        if status == "ok" and "gap" in entry:
            raise ValueError(key)
        yield [key, status, *entry.get("rail", [""] * 7), *entry.get("gap", [""] * 4)]


def cases():
    with (HERE / "variable-closure.csv").open() as stream:
        source = iter(csv.DictReader(stream))
        for group in ("sweeps", "holdout"):
            with (HERE / f"variable-limits-{group}.csv").open() as table:
                for old in csv.DictReader(table):
                    row = next(source)
                    if row["id"] != old["id"]:
                        raise ValueError(row)
                    focus = (row["native"] == "ok" and row["local_start_u"] and
                             float(row["ratio"]) <= 1. and float(old["native_join"]) <= 1.e-7)
                    if focus or int(row["id"]) in ((843, 869, 882, 885) if group == "sweeps" else (831, 951, 964)):
                        yield row["seed"], row["id"], old["input"], int(bool(focus))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("glm", "before_kernel", "before", "after_kernel", "after", "output"):
        parser.add_argument(name, type=Path)
    args = parser.parse_args()
    selected = list(cases())
    data = "".join(r[2] + "\n" for r in selected).encode()
    rows = []
    with tempfile.TemporaryDirectory() as folder:
        for mode in ("before", "after"):
            for (seed, i, _, focus), row in zip(selected, probe(Path(folder), args, mode, data), strict=True):
                if i != row[0] or len(row) != 13:
                    raise ValueError((seed, i, row))
                rows.append((mode, seed, focus, *row))
    with args.output.open("w", newline="") as out:
        writer = csv.writer(out, lineterminator="\n")
        writer.writerow("phase seed focus id local contact_low contact_high low high natural_low rail_start "
                        "rail_end previous_u previous_v start_u start_v".split())
        writer.writerows(rows)
