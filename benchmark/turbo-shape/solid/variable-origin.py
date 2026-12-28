"""Compare global minimization stages for the first UV of each projected fillet trace."""

import argparse
from collections import Counter
from concurrent.futures import ThreadPoolExecutor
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
NEXT = runpy.run_path(str(HERE / "variable-next.py"))
DROP = NEXT["DROP"]
POINT = "1c2b1ca5baae160a5645475b80e4081b28ba146b76c241db0a2e3b438564902c"


def inject(text, marker, probe):
    if text.count(marker) != 1:
        raise ValueError(("Review observation site", marker))
    return text.replace(marker, probe + "\n" + marker)


def build(args, folder):
    drop = (args.source / "src/SmSurfaceDropLib.cpp").read_bytes()
    point = (args.source / "src/SmSurfacePointSolve.cpp").read_bytes()
    if (hashlib.sha256(drop).hexdigest(), hashlib.sha256(point).hexdigest()) != (DROP["SOURCE"], POINT):
        raise ValueError("Expected fixed SMLib point and drop revisions")
    text = inject(drop.decode(), "SmStatus SmDropPt::GetNextPoint", """
thread_local bool observingOrigin;
static thread_local bool loggedNext;
""")
    text = inject(text, "  SmStatus sStatus = GlobalPointSolve                             //", r"""
    loggedNext = false;
    observingOrigin = GetType() == SmBSplineSurface_TYPE;
    if (observingOrigin) {
        const auto a=sUVDomain.GetMin(), b=sUVDomain.GetMax();
        const auto q=sStart.m_CrvPD[0];
        std::fprintf(stderr,"origin %.17g %.17g %.17g %.17g %.17g %.17g %.17g %.17g %.17g\n",
                     a.x,a.y,b.x,b.y,q.x,q.y,q.z,sStart.m_dT,double(sApproxTol3d));
    }
""")
    text = inject(text, "  // don't expect failure - could set failure data but no point", r"""
    if (observingOrigin) {
        std::fprintf(stderr,"global %u",unsigned(sSolutions.GetSize()));
        for (ULONG j=0;j<sSolutions.GetSize();++j)
            std::fprintf(stderr," %.17g %.17g",sSolutions[j].m_vStart[0],sSolutions[j].m_vStart[1]);
        std::fprintf(stderr,"\n");
    }
    observingOrigin=false;
""")
    marker = "  // MINIMIZE should always find some solution."
    probe = NEXT["NET"].replace("loggedNext = true;", r"""
            std::fprintf(stderr,"first %.17g %.17g %.17g\n",rStart.m_dT,rStart.m_UVPD[0].x,rStart.m_UVPD[0].y);
            loggedNext = true;""") + "    }\n"
    (folder / "origin.cpp").write_text(text.replace(marker, probe + marker, 1))
    text = "extern thread_local bool observingOrigin;\n" + point.decode()
    text = inject(text, "  if ( ePolyStat == SM_SUCCESS && ! bSuspicious )", r"""
    if (observingOrigin && ePolyStat == SM_SUCCESS)
        std::fprintf(stderr,"polygon %u %.17g %.17g\n",unsigned(bSuspicious),rUVGuess.x,rUVGuess.y);
""")
    text = inject(text, "  GetCreaseSubdomains( sDomainList );", r"""
    if (observingOrigin) std::fprintf(stderr,"rough %.17g %.17g\n",sUVGuessRough.x,sUVGuessRough.y);
""")
    text = inject(text, "      SmPoint3d sPtForLocal = ( m_eSolverOp", r"""
    if (observingOrigin) {
        auto a=sThisDomain.GetMin(), b=sThisDomain.GetMax();
        std::fprintf(stderr,"refine %u %.17g %.17g %.17g %.17g %.17g %.17g\n",
                     unsigned(sDomainList.GetSize()),a.x,a.y,b.x,b.y,sUVGuess.x,sUVGuess.y);
    }
""")
    text = inject(text, "      if ( bTryAgain )", r"""
    if (observingOrigin) std::fprintf(stderr,"local %u %.17g %.17g\n",unsigned(bTryAgain),
                                    sSol.m_vStart[0],sSol.m_vStart[1]);
""")
    (folder / "point.cpp").write_text(text)
    main = (HERE / "variable-smlib.cc").read_text()
    marker = "        std::cout << row.id_;"
    if main.count(marker) != 1:
        raise ValueError("Review driver")
    (folder / "main.cc").write_text(main.replace(marker, r'std::cerr << "id " << row.id_ << "\n";' + marker))
    subprocess.run([os.environ.get("CXX", "clang++"), "-std=c++20", "-DNDEBUG", "-O3",
                    "-ffp-contract=off", "-isystem", args.source / "inc", "-I", args.source / "src",
                    "-I", HERE, folder / "main.cc", folder / "origin.cpp", folder / "point.cpp", args.archive, "-lz",
                    "-o", folder / "observed"], check=True)


STAGES = ("polygon", "rough", "refine", "local", "global", "first")
FIELDS = ("calls", "nets", "grids", "invalid", "refused", "branch_bits",
          *(name + "_bits" for name in STAGES), "all_bits", "max_uv")


def bits(values):
    return struct.pack(f"{len(values)}d", *values)


def check_bounds(local, start, net):
    """Reject bad domains, an exterior curve parameter and nonpositive tolerances on model 885."""
    cases = [start, start[:5] + [b"0"], start[:5] + [b"-1"], start[:4] + [b"-1e40", start[5]],
             start[:2] * 2 + start[4:], start[2:4] + start[:2] + start[4:], start]
    payload = b"".join(b" ".join([*case, net]) + b"\n" for case in cases)
    rows = subprocess.check_output([local], input=payload, timeout=30).splitlines()
    if (len(rows) != len(cases) or rows[1:-1] != [b"refused"] * 5 or
            rows[0] != rows[-1] or len(rows[0].split()) != 9):
        raise ValueError(("Projection bounds handling", rows))


def compare(local, seed, status, logs):
    rows, records, inputs = {}, [], []
    trace = {}
    for line in logs.splitlines():
        tag, data = line.split(b" ", 1)
        tag = tag.decode()
        if tag == "id":
            index = int(data)
            rows[index] = row = Counter()
            trace = {}
        elif tag == "origin":
            trace = {tag: data.split()}
            row["calls"] += 1
        elif tag == "net":
            net = data
            trace[tag] = NEXT["ACCURACY"]["backward"](data)
        else:
            if tag in trace:
                raise ValueError(("Repeated solver stage", seed, index, tag))
            trace[tag] = list(map(float, data.split()))
        if tag != "first":
            continue
        start = trace["origin"]
        if (list(trace) != ["origin", *STAGES[:-1], "net", "first"] or len(start) != 9 or
                trace["refine"][0] != 1 or trace["local"][0] or trace["global"][0] != 1 or
                bits(trace["refine"][1:5]) != bits(list(map(float, start[:4]))) or
                bits(trace["first"][:1]) != bits([float(start[-2])])):
            raise ValueError(("Review projection branch", seed, index, trace))
        row["nets"] += 1
        row["grids"] += int(trace["polygon"][0])
        if (seed, index, row["nets"]) == (0x5EED031, 885, 1):
            check_bounds(local, start[:4] + start[-2:], net)
        records.append((index, row["nets"], trace))
        inputs.append(b" ".join([*start[:4], *start[-2:], net]))
        trace = {}
    output = subprocess.check_output([local], input=b"\n".join(inputs) + b"\n", timeout=300)
    for (index, ordinal, trace), line in zip(records, output.splitlines(), strict=True):
        row = rows[index]
        if trace["net"]:
            if trace["net"][0] != "u" or line != b"invalid-u":
                raise ValueError(("Unsafe knot handling", seed, index, trace["net"]))
            row["invalid"] += 1
            continue
        if line == b"refused":
            row["refused"] += 1
            continue
        values = list(map(float, line.split()))
        if len(values) != 9 or not all(map(math.isfinite, values)):
            raise ValueError(("Invalid stages", seed, index, ordinal, line))
        match = values[0] == trace["polygon"][0]
        row["branch_bits"] += match
        for i, key in enumerate(STAGES):
            offset = 1 + 2 * min(i, 3)
            actual = values[offset:offset + 2]
            expected = trace[key][-2:]
            same = bits(actual) == bits(expected)
            row[key + "_bits"] += same
            match &= same
        row["all_bits"] += match
        row["max_uv"] = max(row["max_uv"], *(abs(x-y) for x, y in zip(actual, expected)))
    result = []
    for (index, row), line in zip(rows.items(), status.splitlines(), strict=True):
        key, state = line.decode().split()[:2]
        if int(key) != index or state not in ("ok", "refused", "invalid-manifold"):
            raise ValueError(("Unexpected model", index, state))
        result.append([f"0x{seed:X}", index, state, *[row[k] for k in FIELDS]])
    return result


def report(path, rows):
    with (HERE / "variable-next.csv").open() as stream:
        for r, previous in zip(rows, csv.DictReader(stream), strict=True):
            if r[:3] != [previous["seed"], int(previous["id"]), previous["native"]] or r[4] != int(previous["nets"]):
                raise ValueError(("Trial coverage changed", r))
    with path.open("w", newline="") as stream:
        writer = csv.writer(stream, lineterminator="\n")
        writer.writerow(["seed", "id", "native", *FIELDS])
        writer.writerows(rows)
    print(dict(zip(FIELDS, [sum(r[i] for r in rows) for i in range(3, len(rows[0])-1)] +
                   [max(r[-1] for r in rows)])), flush=True)
if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("local", "smlib", "source", "archive", "output"):
        parser.add_argument(name, type=Path)
    parser.add_argument("--jobs", type=int, default=4)
    parser.add_argument("--strict", action="store_true")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="ts-origin-") as tmp:
        folder = Path(tmp)
        build(args, folder)
        rows = []
        for seed in (0x5EED031, 0x5EED032):
            cases = list(enumerate(DROP["SWEEPS"]["generate"](seed)))
            with ThreadPoolExecutor(args.jobs) as pool:
                for start in range(0, len(cases), 32 * args.jobs):
                    batches = [pool.submit(DROP["collect"], folder, args.smlib, cases[j:j + 32])
                               for j in range(start, min(len(cases), start + 32 * args.jobs), 32)]
                    for batch in batches:
                        rows.extend(compare(args.local, seed, *batch.result()))
        report(args.output, rows)
        if any(r[4] - r[6] != r[-2] for r in rows):
            raise SystemExit("Projection stage mismatch on a valid support")
        if args.strict and any(r[4] != r[-2] for r in rows):
            raise SystemExit("Incomplete projection start agreement")
