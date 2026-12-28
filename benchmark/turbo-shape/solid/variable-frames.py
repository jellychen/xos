"""Isolate SMLib cross-section selection from center and rail tracing on split sweeps."""

import argparse
import csv
import hashlib
import math
import os
from pathlib import Path
import runpy
import struct
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
CHECK = runpy.run_path(str(HERE / "variable-check.py"))
SOLVER = "14837a8f3a279906470ab9c67478dc2fba316952c8ee41043ec67d8662af175f"


def instrument(args, data):
    """Observe first-pass radial gaps and final cubic counts only in the independent driver."""
    src = args.source / "src"
    source = (src / "SmFilletStandardSolver.cpp").read_bytes()
    if hashlib.sha256(source).hexdigest() != SOLVER:
        raise ValueError("Expected the pinned SMLib solver")
    solver = source.decode()
    driver = (HERE / "variable-smlib.cc").read_text()

    def before(text, marker, code):
        if text.count(marker) != 1:
            raise ValueError(("ambiguous reference site", marker))
        return text.replace(marker, code + "\n" + marker)

    solver = before(solver, "  // track max/min number of knots in cross-section curves",
                    '  fprintf(stderr,"band\\n");')
    solver = before(solver, "                      // track max/min number of unique knots",
                    '  fprintf(stderr,"gap %.17g %.17g %.17g %.17g %.17g %.17g\\n",'
                    'sP1.x-sCentPV[0].x,sP1.y-sCentPV[0].y,sP1.z-sCentPV[0].z,'
                    'sP2.x-sCentPV[0].x,sP2.y-sCentPV[0].y,sP2.z-sCentPV[0].z);')
    solver = before(solver, "  // arrive here when all cross section curves and their params are stored in",
                    '  for (ULONG k=0;k<sCrossSections.GetSize();++k) if(sCrossSections[k]) '
                    'fprintf(stderr,"profile %lu\\n",(unsigned long)sCrossSections[k]->GetNumberControlPoints());')
    # Read the raw fit before endpoint corrections. The second pass only replaces
    # arcs whose first-pass knot count is smaller than the common count.
    capture = r"""
    {
        fprintf(stderr, "arc %lu %lu %.17g %.17g %.17g %.17g",
                (unsigned long)kkk, (unsigned long)lKnotIndex,
                sCentPV[0].x, sCentPV[0].y, sCentPV[0].z, dAngle*180./SM_PI);
        for (unsigned k=0; k<pArc->GetNumberControlPoints(); ++k) {
            SmPoint3d point;
            double weight;
            if (pArc->GetControlPoint(SM_CP_NON_RATIONAL,k,point,weight)!=SM_SUCCESS) {
                abort();
            }
            fprintf(stderr, " %.17g %.17g %.17g", point.x, point.y, point.z);
        }
        fprintf(stderr, "\n");
    }"""
    if args.contacts_csv:
        solver = before(solver, "                      // track max/min number of unique knots", capture)
        solver = before(solver, "                          SM_ASSERT(sCrossSections[lKnotIndex] != NULL)", capture)
    driver = before(driver, "        std::cout << row.id_;",
                    '        std::cerr << "case " << row.id_ << "\\n";')
    driver = before(driver, '        std::cout << " grid";',
                    '        std::cerr << "count " << m-4 << "\\n";')
    with tempfile.TemporaryDirectory(prefix="ts-frames-") as tmp:
        folder = Path(tmp)
        probe = folder / "probe"
        (folder / "probe.cc").write_text(driver)
        (folder / "solver.cc").write_text(solver)
        subprocess.run([os.environ.get("CXX", "clang++"), "-std=c++20", "-O3", "-DNDEBUG",
                        "-ffp-contract=off", "-isystem", args.source / "inc", "-I", src,
                        "-I", HERE, folder / "probe.cc", folder / "solver.cc", args.archive,
                        "-lz", "-o", probe], check=True)
        observed = subprocess.run([probe, "--dense"], input=data, capture_output=True,
                                  check=True, timeout=180)
    original = subprocess.check_output([args.smlib, "--dense"], input=data, timeout=180)
    if original != observed.stdout:
        raise ValueError("Probe changed the original results")
    frames, counts, curves = {}, {}, {}
    arcs = {}
    for line in observed.stderr.decode().splitlines():
        tag, *values = line.split()
        if tag == "case":
            case = int(values[0])
            if case in frames:
                raise ValueError(("duplicate case", case))
            frames[case], counts[case], curves[case] = [], [], []
        elif tag == "band":
            frames[case].append([])
            curves[case].append([])
        elif tag == "arc":
            stage, index = map(int, values[:2])
            key = (case, len(frames[case]) - 1, index)
            if stage not in (0, 1) or (key, stage) in arcs or (len(values) - 6) % 3:
                raise ValueError(("bad reference arc", key, stage))
            arcs[key, stage] = values[2:]
        elif tag == "profile":
            curves[case][-1].append(int(values[0]))
        elif tag == "gap" and len(values) == 6 and all(map(math.isfinite, map(float, values))):
            frames[case][-1].append(" ".join(values))
        elif tag == "count":
            counts[case].append(int(values[0]))
        else:
            raise ValueError(("reference diagnostic", line))
    return original.decode().splitlines(), frames, counts, curves, arcs


def contacts(args, sample, frames, arcs):
    """Check every raw first fit and the common-width refits without supplying target angles."""
    requests = []
    expected = []
    grouped = {}
    for key, stage in arcs:
        if stage == 0:
            grouped.setdefault(key[:2], []).append(key)
    for case in sample:
        for edge in range(2):
            keys = sorted(grouped[case, edge])
            group = [str(len(requests)), str(len(keys))]
            for key, gap in zip(keys, frames[case][edge], strict=True):
                first = arcs[key, 0]
                last = arcs.get((key, 1), first)
                if first[:4] != last[:4]:
                    raise ValueError(("changed station", key))
                group.extend([*first[:3], gap])
            expected.append(keys)
            requests.append(" ".join(group) + "\n")
    outputs = CHECK["stream"]([args.local, "--contacts"], "".join(requests))
    rows = []
    for i, (keys, fields) in enumerate(zip(expected, outputs, strict=True)):
        tokens = iter(fields)
        if int(next(tokens)) != i:
            raise ValueError(("identity", i))
        for key in keys:
            first = arcs[key, 0]
            last = arcs.get((key, 1), first)
            row = dict(id=key[0], edge=key[1], station=key[2], z=float(first[2]),
                       degrees=float(first[3]), refit=int((key, 1) in arcs))
            for name, ref in (("initial", first), ("common", last)):
                count = int(next(tokens))
                if 3 * count != len(ref) - 4:
                    raise ValueError((key, "width", count, (len(ref)-4)//3))
                actual = [int(next(tokens)) for _ in range(3 * count)]
                target = [struct.unpack(">Q", struct.pack(">d", float(x)))[0] for x in ref[4:]]
                if any(not math.isfinite(CHECK["value"](v)) for v in actual + target):
                    raise ValueError(("nonfinite arc", key))
                row[name] = count
                row[name + "_different"] = sum(x != y for x, y in zip(actual, target, strict=True))
                row[name + "_max"] = max(abs(CHECK["value"](x) - CHECK["value"](y))
                                         for x, y in zip(actual, target, strict=True))
            rows.append(row)
        if next(tokens, None) is not None:
            raise ValueError(("extra results", i))
    with args.contacts_csv.open("w", newline="") as out:
        writer = csv.DictWriter(out, fieldnames=rows[0], lineterminator="\n")
        writer.writeheader()
        writer.writerows(rows)
    if (len(rows) != 3080 or sum(r["refit"] for r in rows) != 698 or
            any(r["initial_different"] or r["common_different"] for r in rows)):
        raise ValueError("World-coordinate arc controls changed")
    print("stations", len(rows), "refits", sum(r["refit"] for r in rows))
    for name in ("initial", "common"):
        print(name, sum(r[name] for r in rows), "different components",
              sum(r[name + "_different"] for r in rows), "max", max(r[name + "_max"] for r in rows))


def replay(args):
    """Pass only the original input and measured gaps. Keep counts and output lattices private."""
    cases = {i: " ".join(map(str, (i, *row))) for i, row in enumerate(CHECK["generate"]())
             if row[0] in ("C", "D")}
    data = "".join(row + "\n" for row in cases.values()).encode()
    reference, frames, counts, curves, arcs = instrument(args, data)
    sample, requests = {}, []
    shape = (129, 17)
    for i, line in zip(cases, reference, strict=True):
        identity, *fields = line.split()
        if i != int(identity):
            raise ValueError(("reference identity", i))
        if fields == ["refused", "1001"]:
            continue
        if fields[0] != "ok" or len(frames[i]) != 2 or len(counts[i]) != 2:
            raise ValueError(("missing band", i))
        sample[i] = CHECK["chain_grid"](fields, shape)[1]
        gaps = [" ".join([str(len(group)), *group]) for group in frames[i]]
        requests.append(" ".join([cases[i], *gaps]) + "\n")
    if args.contacts_csv:
        contacts(args, sample, frames, arcs)
    result = CHECK["stream"]([args.local, "--frames"], "".join(requests))
    rows = []
    for i, fields in zip(sample, result, strict=True):
        if int(fields[0]) != i or fields.count("grid") != 2:
            raise ValueError(("local identity", i))
        boundary = fields.index("grid", 3) - 1
        for j, strip in enumerate((fields[1:boundary], fields[boundary:])):
            prefix, lattice = CHECK["grid"](strip, shape)
            # Collapsed caps are point curves. Degree elevation can add two surface poles
            # without changing the fitted nonzero-radius circular section.
            profiles = [n for n in curves[i][j] if n != 3]
            if (len(prefix) != 1 or not lattice or len(profiles) != len(frames[i][j]) or
                    set(profiles) != {int(prefix[0])}):
                raise ValueError(("incompatible circular profiles", i, j, prefix, set(profiles)))
            residual = min(max(math.dist(p, lattice[k + (16 - 2 * (k % 17) if rev else 0)])
                               for k, p in enumerate(sample[i][j])) for rev in (True, False))
            rows.append(dict(id=i, edge=j, frames=len(profiles), native=profiles[0],
                             surface=counts[i][j],
                             local=int(prefix[0]), grid=residual))
    if len(cases) != 36 or len(rows) != 62 or sum(r["frames"] for r in rows) != 3080:
        raise ValueError("incomplete sweep replay")
    with args.output.open("w", newline="") as file:
        writer = csv.DictWriter(file, fieldnames=rows[0], lineterminator="\n")
        writer.writeheader()
        writer.writerows(rows)
    missed = {(row["id"], row["edge"]) for row in rows if row["grid"] > 1.e-7}
    if missed != {(7790, 0), (7809, 0)}:
        raise ValueError(("review changed isolated band results", missed))
    print("paired", len(sample), "native refused", len(cases)-len(sample),
          "frames", sum(r["frames"] for r in rows), "bands", len(rows),
          "within 1e-7", sum(r["grid"] <= 1.e-7 for r in rows))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("local", "smlib", "source", "archive", "output"):
        parser.add_argument(name, type=Path)
    parser.add_argument("--contacts-csv", type=Path)
    replay(parser.parse_args())
