"""Count full inspectors inside timed entry points using an isolated serial test executable."""

import argparse
import csv
import runpy
import subprocess
from collections import defaultdict
from pathlib import Path
from tempfile import TemporaryDirectory

HERE = Path(__file__).resolve().parent
BUILD = runpy.run_path(str(HERE / "build-surface-pairs.py"))
KERNEL = BUILD["KERNEL"]
PROBES = (
    ("inspector-troubleshoot.cc", "void TroubleshootInspector::Check(", "full_mesh"),
    ("inspector-troubleshoot.cc", "bool TroubleshootInspector::IsValidUpdate(", "update"),
    ("doctor/diagnose.cc", "Report Inspect(", "doctor"),
    ("algorithms/intersections.cc", "bool Detail::ScanContacts(", "contacts"),
    ("algorithms/collapse-guard.cc", "CollapseGuard::CollapseGuard(", "collapse_index"),
    ("mesh.cc", "bool Mesh::IsTriangleMesh(", "triangle_query"),
    ("mesh.cc", "bool Mesh::IsQuadMesh(", "quad_query"),
    ("mesh.cc", "std::shared_ptr<Mesh> Mesh::MakeSnapshot(", "snapshots"),
    ("mesh.cc", "Mesh& Mesh::operator=(const Mesh&", "mesh_copies"),
    ("mesh.cc", "void Mesh::SwapState(", "state_swaps"),
    ("mesh.cc", "Halfedge Mesh::SplitSide(Halfedge", "split_sides"),
    ("mesh.cc", "Halfedge Mesh::InsertEdge(Halfedge", "chords"),
    ("mesh.cc", "Face Mesh::AddFace(const std::vector", "added_faces"),
)


def instrument(work):
    """Insert counters into temporary copies, keeping production builds free of probes."""
    units = {}
    for index, (path, signature, _) in enumerate(PROBES):
        source = KERNEL / "surface" / path
        code = units.setdefault(source, source.read_text())
        if code.count(signature) != 1:
            raise ValueError(f"Probe location changed in {path}")
        body = code.index("{", code.index(signature)) + 1
        units[source] = code[:body] + f"\n++tsInspectionCounts[{index}];" + code[body:]
    for source, code in units.items():
        copy = work / source.name
        copy.write_text("extern unsigned tsInspectionCounts[];\n" + code)
        yield copy, source.parent

    driver = HERE / "surface-operator-audit.cc"
    code = driver.read_text()
    start = "const auto start = Clock::now();"
    end = "sample.second = Clock::now() - start;"
    if code.count(start) != 1 or code.count(end) != 2:
        raise ValueError("Check the audit timer boundaries")
    code = code.replace(start, "for (auto& n : tsInspectionCounts) n = 0;\n" + start)
    code = code.replace(end, end + r"""
        std::fprintf(stderr, "probe,%.*s", int(name.size()), name.data());
        for (auto n : tsInspectionCounts) std::fprintf(stderr, ",%u", n);
        std::fputc('\n', stderr);
    """)
    copy = work / driver.name
    copy.write_text(f"unsigned tsInspectionCounts[{len(PROBES)}]{{}};\n" + code)
    yield copy, HERE


def check(work, args):
    """Require two identical passes and a known invocation of the standalone shell diagnostic."""
    libraries = args.serial.resolve()
    flags = [*BUILD["FLAGS"], "-DTS_SERIAL=1", "-DEIGEN_DONT_PARALLELIZE=1",
             f"-I{KERNEL}", f"-I{HERE}"]
    for include in args.includes:
        flags.extend(["-isystem", str(include.resolve())])
    objects = []
    for source, directory in instrument(work):
        target = source.with_suffix(".o")
        subprocess.run([args.cxx, *flags, "-iquote", directory, "-c", source, "-o", target],
                       check=True)
        objects.append(target)
    binary = work / "probe"
    subprocess.run([args.cxx, *objects, libraries / "libturbo-shape.a",
                    libraries / "libts-uv-unfold.a", "-o", binary], check=True)
    manifest = work / "audit.csv"
    run = subprocess.run([binary, manifest, "1"], stdout=subprocess.DEVNULL,
                         stderr=subprocess.PIPE, text=True)
    if run.returncode:
        raise RuntimeError(run.stderr[-2000:])
    entries = defaultdict(list)
    for line in run.stderr.splitlines():
        if line.startswith("probe,"):
            _, name, *values = line.split(",")
            entries[name].append(tuple(map(int, values)))
    with manifest.open() as stream:
        expected = {row["entry"] for row in csv.DictReader(stream)}
    if entries.keys() != expected or "Shell.AcceptShell" not in entries:
        raise ValueError("Incomplete call coverage")
    errors = []
    with args.output.open("w", newline="") as out:
        writer = csv.writer(out, lineterminator="\n")
        writer.writerow(["entry", *(name for _, _, name in PROBES)])
        for name, passes in sorted(entries.items()):
            if len(passes) != 2 or passes[0] != passes[1]:
                raise ValueError(f"Unstable counters for {name}")
            writer.writerow([name, *passes[0]])
            # The explicit Doctor benchmark must trip the full topology probe.
            wanted = (int(name == "Shell.AcceptShell"), 0, 0, 0, 0)
            if "Context." in name and any(passes[0][7:]):
                errors.append((name, "unexpected mesh copy or topology work", passes[0]))
            if passes[0][:5] != wanted:
                errors.append((name, passes[0]))
    if not entries["EdgeOps.RingCut"][0][10] or not entries["EdgeOps.RingCut"][0][11]:
        raise ValueError("Missing positive control for ring construction")
    if not any(values[0][7] and values[0][8] for values in entries.values()):
        raise ValueError("Missing positive control for snapshot copies")
    if errors:
        raise ValueError(f"Unexpected diagnostics, copies or topology work: {errors}")
    print(f"Verified {len(entries)} entries across warmup and measured passes")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("serial", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("-I", dest="includes", type=Path, action="append", default=[])
    parser.add_argument("--cxx", default="clang++")
    args = parser.parse_args()
    with TemporaryDirectory(prefix="ts-surface-probes-") as temp:
        check(Path(temp), args)


if __name__ == "__main__":
    main()
