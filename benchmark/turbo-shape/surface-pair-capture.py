"""Measure isolated Layer3D and Turbo Shape executables in counterbalanced order."""

import argparse
import csv
import gzip
import io
from itertools import permutations
import re
from pathlib import Path
import runpy
import subprocess
from tempfile import TemporaryDirectory


HERE = Path(__file__).resolve().parent
CHECK_DUMP = runpy.run_path(str(HERE / "surface-operator-audit.py"))["check_dump"]
BUILDS = ("layer3d", "serial", "parallel")
PASSES = 41
LARGE_ORDERS = tuple(permutations(BUILDS))
SMALL_ORDERS = LARGE_ORDERS * 2
SCALE_PASSES = 3
FIELDS = ("build", "round", "pass", "entry", "batch", "ns", "status", "input", "output")
LARGE_FIELDS = ("build", "round", "entry", "sample", "ns", "vertices", "edges", "faces", "digest")


def verify_export(text, build):
    """Validate the current export and retain the observed 256-corner overflow in the reference."""
    if build != "layer3d":
        CHECK_DUMP(text, PASSES + 1)
        return "checked"
    buffers = re.findall(r"const (\w+) (\w+)\[\] = \{\s*([^}]+)\};", text)
    if len(buffers) != 6 * (PASSES + 1):
        raise ValueError("Missing reference buffers")
    counts = [(kind, list(map(int, data.replace(",", " ").split())))
              for kind, field, data in buffers if field == "fv"]
    if counts == [("uint8_t", [4]), ("uint8_t", [0])] * (PASSES + 1):
        return "Polygon valence overflow"
    CHECK_DUMP(text, PASSES + 1)
    return "checked"


def write_compressed(path, fields, records):
    """Write a reproducible archive without embedding the workspace path or current time."""
    with gzip.GzipFile(filename=str(path), mode="wb", mtime=0) as raw:
        with io.TextIOWrapper(raw, encoding="utf-8", newline="") as stream:
            writer = csv.DictWriter(stream, fieldnames=fields, lineterminator="\n")
            writer.writeheader()
            writer.writerows(records)


def collect(programs, workspace):
    """Capture the actual geometry once per distinct serialized model, retaining every timing."""
    models = {}
    for number, order in enumerate(SMALL_ORDERS, 1):
        for build in order:
            print(f"Operator round {number} {build}", flush=True)
            csv_path = workspace / f"{number}-{build}.csv"
            result = subprocess.run([programs / f"{build}-audit", csv_path, str(PASSES)],
                                    cwd=workspace, check=True, text=True, stdout=subprocess.PIPE)
            export = verify_export(result.stdout, build)
            with csv_path.open() as stream:
                for row in csv.DictReader(stream):
                    if row["entry"] == "MiscOps.DumpCxxCode":
                        row["status"] = export
                    for name in ("input", "output"):
                        value = row[name]
                        row[name] = models.setdefault(value, len(models) + 1) if value else ""
                    yield dict(row, build=build, round=number)
            csv_path.unlink()
    write_compressed(workspace / "models.csv.gz", ("id", "geometry"),
                     ({"id": key, "geometry": value} for value, key in models.items()))


def capture(programs, workspace):
    """Run independent processes for the checked small fixtures and the 102400-face surface."""
    write_compressed(workspace / "timings.csv.gz", FIELDS, collect(programs, workspace))
    with (workspace / "large-samples.csv").open("w") as stream:
        writer = csv.DictWriter(stream, fieldnames=LARGE_FIELDS, lineterminator="\n")
        writer.writeheader()
        for number, order in enumerate(LARGE_ORDERS, 1):
            for build in order:
                print(f"Large round {number} {build}", flush=True)
                result = subprocess.run([programs / f"{build}-scale", str(SCALE_PASSES)],
                                        cwd=workspace, check=True, text=True, stdout=subprocess.PIPE)
                writer.writerows(dict(row, build=build, round=number)
                                 for row in csv.DictReader(io.StringIO(result.stdout)))


def repeat(programs, destination):
    """Run the full large corpus again with just the two serial builds in alternating order."""
    reference = destination / "large-samples.csv"
    if not reference.exists():
        raise ValueError("Run the three-program comparison first")
    with TemporaryDirectory(dir=destination, prefix="repeat-") as temp:
        work = Path(temp)
        for file in ("large.csv", "large-samples.csv"):
            (work / file).write_bytes((destination / file).read_bytes())
        with (work / "repeat.csv").open("w") as stream:
            columns = ("round", "order", "build", *LARGE_FIELDS[2:])
            writer = csv.DictWriter(stream, fieldnames=columns, lineterminator="\n")
            writer.writeheader()
            for number in range(1, 7):
                order = ("layer3d", "serial") if number % 2 else ("serial", "layer3d")
                for slot, build in enumerate(order, 1):
                    print(f"Repeat {number} {slot} {build}", flush=True)
                    result = subprocess.run([programs / f"{build}-scale", "7"], cwd=work,
                                            text=True, stdout=subprocess.PIPE, check=True)
                    writer.writerows(dict(row, build=build, round=number, order=slot)
                                     for row in csv.DictReader(io.StringIO(result.stdout)))
        compare = runpy.run_path(str(HERE / "surface-operator-delta.py"))["repeat_check"]
        (work / "repeat.md").write_text(compare(work))
        for file in ("repeat.csv", "repeat.md"):
            (work / file).replace(destination / file)


def main():
    """Publish only complete runs whose counts, comparisons and outcomes have been verified."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("programs", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--repeat-only", action="store_true",
                        help="Independently repeat all large serial trials after the first capture")
    args = parser.parse_args()
    if args.repeat_only:
        repeat(args.programs.resolve(), args.output.resolve())
        return
    args.output.mkdir(exist_ok=True, parents=True)
    with TemporaryDirectory(dir=args.output, prefix="capture-") as temp:
        workspace = Path(temp)
        capture(args.programs.resolve(), workspace)
        report = runpy.run_path(str(HERE / "surface-pair-report.py"))
        report["generate"](workspace, True)
        for path in workspace.iterdir():
            path.replace(args.output / path.name)


if __name__ == "__main__":
    main()
