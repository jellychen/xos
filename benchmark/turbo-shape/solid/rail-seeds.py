"""Compare stock-only two-radius box rail construction with an independent SMLib."""

import argparse
from concurrent.futures import ThreadPoolExecutor
from hashlib import sha256
from itertools import permutations, product
import json
import math
import os
from pathlib import Path
import random
import struct
import subprocess
import tempfile

import radii


HERE = Path(__file__).resolve().parent
STOCK = "5993b1efde7a04b8461d4e3e000c45f0290dec1821b738bba7ad19561f76c703"
CONTINUOUS = "9068141e155bab88513588f8519f009c82729e0294d013807fad6e295be7ca5b"
SOLVER = "ef8d1ddbd677a49947ea5b4dd2b1f45f1282e6b46084ae93c1c2490b4248a783"
STANDARD = "14837a8f3a279906470ab9c67478dc2fba316952c8ee41043ec67d8662af175f"
POINT = "1c2b1ca5baae160a5645475b80e4081b28ba146b76c241db0a2e3b438564902c"
KERNEL = HERE.parents[2] / "components/turbo-shape"


def before(text, marker, code, after=""):
    """Insert observation only in the temporary build, never in either source tree."""
    pos = text.index(marker, text.index(after))
    return text[:pos] + code + "\n" + text[pos:]


def upstream_events(root, scratch, solver):
    """Trace both small systems before factorization and the contacts before cleaning."""
    def read(name, digest):
        data = (root / "src" / name).read_bytes()
        if sha256(data).hexdigest() != digest:
            raise ValueError(f"unexpected {name} revision")
        return data.decode()

    standard = read("SmFilletStandardSolver.cpp", STANDARD)
    point = read("SmSurfacePointSolve.cpp", POINT)
    offset = scratch / "offset.cpp"
    offset.write_text(before(standard, "SER( rpSrf2Offset->LocalPointSolve(sDomain,", r"""
        std::fprintf(stderr,"P %.17g %d %.17g %.17g %.17g %.17g %.17g %.17g %.17g\n",
                     m_dFilletRadii[0], int(lRailIndex), sUV.x, sUV.y,
                     sSrf1GuessPt3D.x, sSrf1GuessPt3D.y, sSrf1GuessPt3D.z, sUVGuess.x, sUVGuess.y);
    """))
    step = scratch / "point.cpp"
    step.write_text(before(point, "sStep.Set( dNumerU/dDet, dNumerV/dDet );", r"""
        if (m_iIter == 0) {
            std::fprintf(stderr,"S %.17g %.17g %.17g %.17g %.17g %.17g\n",dF,dG,dFu,dGv,dFv,dGu);
        }
    """, "SmTerminationReasonType SmSurfPtSolveStepper::Step("))

    for count, method, function, condition in (
            (5, "RailEdgeuseIntersect", "RailUVCurveIntersect", "bFoundAnswer"),
            (6, "RailRailIntersect", "RailRailIntersect", "bFoundAnswer && bFoundAnswer2")):
        section = "SmStatus SmFilletSolver::" + method
        for marker, tag, vector in (("double sdData[16]", "A", "sGuessT"),
                                    ("rbFoundIntersection = TRUE;", "B", "sSolutionVector")):
            header = (r'std::fprintf(stderr, "A5 %.17g %d", GetSurface(lRailIndex)->GetOffsetDistance(), '
                      r'int(lRailIndex));' if count == 5 and tag == "A"
                      else f'std::fprintf(stderr, "{tag}{count}");')
            solver = before(solver, marker, header + rf"""
                for (int i=0; i<{count}; ++i) std::fprintf(stderr, " %.17g", {vector}[i]);
                std::fprintf(stderr, "\n");
            """, section)
        solver = before(solver, f"if ({condition})", rf"""
            if (!({condition}) && pOptJacobian) {{
                std::fprintf(stderr, "J{count}");
                for (int i=0; i<{count}; ++i) {{
                    std::fprintf(stderr, " %.17g", rF[i]);
                    for (int k=0; k<{count}; ++k) std::fprintf(stderr, " %.17g", (*pOptJacobian)[i][k]);
                }}
                std::fprintf(stderr, "\n");
            }}
        """, "SmStatus Sm" + function + "ENFO::Evaluate")
    solver = before(solver, "// for both components convert numbers", r"""
        std::fprintf(stderr,"C %d %d %.17g %.17g %.17g %.17g\n",
                     int(lWhichRail), int(pEU->GetOrientation()==SM_OT_SAME),
                     rTsectPnt.UVPos(0).x, rTsectPnt.UVPos(0).y,
                     rTsectPnt.UVPos(1).x, rTsectPnt.UVPos(1).y);
    """)
    return solver, offset, step


def local_events(scratch, compiler):
    """Observe the same steps on temporary copies of the production translation units."""
    blend = KERNEL / "solid/blend"
    box = (blend / "rail-box.cc").read_text()
    plane = (blend / "rail-plane.cc").read_text()
    driver = (HERE / "rail-solve.cc").read_text()
    driver = before(driver, "const auto result = RailBox::Solve", r'std::fprintf(stderr,"id %u\n",id);')
    plane = before(plane, "if (det == 0.", r"""
        std::fprintf(stderr, "S %.17g %.17g %.17g %.17g %.17g %.17g\n", f,s,fu,sv,fv,su);
    """)
    box = before(box, "return other.Project", r"""
        std::fprintf(stderr,"P %.17g %d %.17g %.17g %.17g %.17g %.17g %.17g %.17g\n",
                     radius_,h,q.x,q.y,x.x,x.y,x.z,initial.x,initial.y);
    """)
    box = before(box, "for (int step", r"""
        std::fprintf(stderr,"A5 %.17g %d %.17g %.17g %.17g %.17g %.17g\n",-radius_,h,t,v.x,v.y,w.x,w.y);
    """)
    box = before(box, "hits_[h][end] =", r"""
        std::fprintf(stderr,"B5 %.17g %.17g %.17g %.17g %.17g\n",t,v.x,v.y,w.x,w.y);
    """)
    for marker, tag in (("for (int step", "A6"), ("if (solved) {", "B6")):
        capture = rf"""
            std::fprintf(stderr,"{tag}");
            for (auto q : uv) std::fprintf(stderr," %.17g %.17g",q.x,q.y);
            std::fprintf(stderr,"\n");
        """
        if tag == "B6":
            capture = "if (solved) {" + capture + "}"
        box = before(box, marker, capture, "bool IntersectRails(")

    for count, row in ((5, "Row"), (6, "Equation")):
        box = before(box, f"const auto update = SolveRows<{row}, {count}>", rf"""
            std::fprintf(stderr,"J{count}");
            for (int i=0; i<{count}; ++i) {{
                std::fprintf(stderr," %.17g", -rhs[i]);
                for (double value:jacobian[i]) std::fprintf(stderr," %.17g",value);
            }}
            std::fprintf(stderr,"\n");
        """)
    box = before(box, "std::array<Contact, 4> ordered", r"""
        for (int h=0; h<2; ++h) for (int end=0; end<2; ++end) {
            const auto& hit=hits_[h][end];
            std::fprintf(stderr,"C %d %d %.17g %.17g %.17g %.17g\n",
                         h,1-end,hit[0].x,hit[0].y,hit[1].x,hit[1].y);
        }
    """)
    box = before(box, "return true;", r"""
        std::fprintf(stderr, "roll %.17g", radius_);
        for (int i=0; i<2; ++i) {
            const auto& plane = crossing_[i];
            for (auto q : {ends[0][i],ends[1][i],plane.low_,plane.high_,plane.length_})
                std::fprintf(stderr," %.17g %.17g",q.x,q.y);
        }
        for (const auto* line : {&out.centers_,&out.first_,&out.second_})
            for (auto p : *line) std::fprintf(stderr," %.17g %.17g %.17g",p.x,p.y,p.z);
        std::fprintf(stderr,"\n");
    """, "bool Finish(RailBox&")

    files = []
    for name, source in (("box.cc", box), ("plane.cc", plane), ("run.cc", driver)):
        path = scratch / name
        path.write_text(source)
        files.append(path)
    binary = scratch / "observe"
    subprocess.run([*compiler, "-include", "cstdio", "-I", blend, "-I", HERE,
                    *files, "-o", binary], check=True)
    return binary


def check_events(actual, expected, ids):
    """Check the complete sequence per box, ignoring later unrelated point solves."""
    widths = {b"P": 9, b"S": 6, b"A5": 7, b"B5": 5, b"J5": 30,
              b"A6": 6, b"B6": 6, b"J6": 42, b"C": 6, b"roll": 39}

    def events(data):
        visited = []
        rolls = 2
        for line in data.splitlines():
            tag, *raw = line.split()
            if tag == b"id":
                if rolls != 2:
                    raise ValueError(("missing rails", visited[-1]))
                visited.append(int(raw[0]))
                rolls = 0
                continue
            if rolls == 2 or tag == b"seed":
                continue
            if tag == b"roll":
                rolls += 1
            values = tuple(map(float, raw))
            if len(values) != widths[tag] or not all(map(math.isfinite, values)):
                raise ValueError(("invalid trace", line))
            yield visited[-1], tag, struct.pack(f">{widths[tag]}d", *values)
        if visited != ids or rolls != 2:
            raise ValueError("incomplete input series")

    digest = sha256()
    counts = dict.fromkeys(widths, 0)
    for local, upstream in zip(events(actual), events(expected), strict=True):
        if local != upstream:
            raise ValueError(("different intermediate", local, upstream))
        index, tag, packed = local
        digest.update(struct.pack(">I", index) + tag + packed)
        counts[tag] += 1
    per_box = {b"P": 8, b"S": 8, b"A5": 6, b"B5": 6, b"J5": 1,
               b"A6": 1, b"B6": 1, b"J6": 1, b"C": 8, b"roll": 2}
    if counts != {key: len(ids) * number for key, number in per_box.items()}:
        raise ValueError(("changed coverage", counts))
    total = sum(counts[tag] * width for tag, width in widths.items())
    print(f"events={sum(counts.values())} binary64={total} sha256={digest.hexdigest()}")
    return dict(count=sum(counts.values()), fields=total, sha256=digest.hexdigest())


def build_reference(root, scratch, library, cxx):
    """Capture the UV before the second offset surface or any Newton iteration can change it."""
    solver = (root / "src/SmFilletSolver.cpp").read_bytes()
    if sha256(solver).hexdigest() != SOLVER:
        raise ValueError("unexpected SmFilletSolver.cpp revision")
    text = solver.decode()
    after = "SmPoint2d sUVGuess(s2DPnt.x,s2DPnt.y);"
    if text.count(after) != 1:
        raise ValueError("ambiguous rail guess")
    marker = "// get extension vectors along each rail curve and the center curve"
    if text.count(marker) != 1:
        raise ValueError("ambiguous cylinder construction")
    text = text.replace(marker, r"""
    {
        std::fprintf(stderr, "roll %.17g", dRadius0);
        for (unsigned i = 0; i < 2; ++i) {
            const auto* surface = i ? pSurf1 : pSurf0;
            const auto* extended = surface->GetExtendedBaseSurface();
            const auto natural = surface->GetBaseSurface()->GetNaturalUVDomain();
            const auto domain = extended ? extended->GetNaturalUVDomain() : natural;
            const auto a = i ? sStartUV1 : sStartUV0;
            const auto b = i ? sEndUV1 : sEndUV0;
            std::fprintf(stderr, " %.17g %.17g %.17g %.17g %.17g %.17g %.17g %.17g %.17g %.17g",
                         a.x, a.y, b.x, b.y, domain.GetMin().x, domain.GetMin().y,
                         domain.GetMax().x, domain.GetMax().y, natural.GetMax().x, natural.GetMax().y);
        }
        for (const auto* p : {&sCenter0, &sCenter1, &sStartPnt0, &sEndPnt0, &sStartPnt1, &sEndPnt1}) {
            std::fprintf(stderr, " %.17g %.17g %.17g", p->x, p->y, p->z);
        }
        std::fprintf(stderr, "\n");
    }
    """ + marker)
    text, offset, step = upstream_events(root, scratch, text)
    probe = scratch / "solver.cpp"
    probe.write_text(text.replace(after, after + r"""
    {
        const auto ivl = pUVCurve->GetNaturalInterval();
        if (pUVCurve->GetNumberControlPoints() != 2 || ivl.GetMin() != 0.) {
            std::abort();
        }
        std::fprintf(stderr, "seed %.17g %u %.17g %.17g",
                     std::abs(GetSurface(lRailIndex)->GetOffsetDistance()),
                     unsigned(lRailIndex), ivl.GetMax(), dGuessEdgeParameter);
        for (unsigned i = 0; i < 2; ++i) {
            SmPoint3d p;
            double w;
            if (pUVCurve->GetControlPoint(SM_CP_HOMOGENEOUS_RATIONAL, i, p, w) != SM_SUCCESS) {
                std::abort();
            }
            std::fprintf(stderr, " %.17g %.17g", p.x, p.y);
        }
        std::fprintf(stderr, " %.17g %.17g\n", sUVGuess.x, sUVGuess.y);
    }
"""))
    driver = (HERE / "smlib-operations.cc").read_text()
    marker = "while (std::cin >> id >> kind) {"
    if driver.count(marker) != 1:
        raise ValueError("unexpected stock reader")
    entry = scratch / "driver.cc"
    entry.write_text(driver.replace(marker, marker + r' std::fprintf(stderr, "id %d\n", id);'))
    result = scratch / "reference"
    subprocess.run([*cxx, "-I", HERE, probe, offset, step, entry, library, "-o", result], check=True)
    return result


def build_archive(sources, scratch, cxx, jobs):
    """Allow a fresh pinned checkout with no preexisting library or trace files."""
    def compile_one(source):
        obj = scratch / (source.stem + ".o")
        subprocess.run([*cxx, "-c", source, "-o", obj], check=True)
        return obj

    with ThreadPoolExecutor(max_workers=jobs) as pool:
        objects = list(pool.map(compile_one, sorted(sources.glob("*.cpp"))))
    library = scratch / "libSMLib.a"
    subprocess.run(["ar", "rcs", library, *objects], check=True)
    return library


def fixture():
    """Rebuild the complete two-radius stock series from its existing random seed."""
    lines = [row + "\n" for name, row, _ in radii.cases(48000) if name == "two_distinct"]
    data = "".join(lines).encode()
    if len(lines) != 8000 or sha256(data).hexdigest() != STOCK:
        raise ValueError("changed mitre fixture")
    return data


def continuous_stock():
    """Exercise all 48 corner and generator orders away from the one-eighth grid."""
    rng = random.Random(1973271)
    lines = []
    for _ in range(10):
        for axes, mask in product(permutations(range(3), 2), range(8)):
            size = [rng.uniform(15., 40.) for _ in range(3)]
            row = [len(lines), 5, *size, 1, 0, 2]
            for axis in axes:
                row.extend(size[i] * (.5 if i == axis else (mask >> i) & 1) for i in range(3))
                row.append(rng.uniform(.5, 3.875))
            lines.append(" ".join(map(str, row)) + "\n")
    data = "".join(lines).encode()
    if len(lines) != 480 or sha256(data).hexdigest() != CONTINUOUS:
        raise ValueError("changed continuous mitre fixture")
    return data


def decode(data, ids):
    """Match by stock, radius, oriented support and end without relying on execution order."""
    rows = {}
    visited = []
    key = None
    for line in data.splitlines():
        parts = line.split()
        if len(parts) == 2 and parts[0] == b"id":
            key = int(parts[1])
            visited.append(key)
            continue
        if key is None or len(parts) != 11 or parts[0] != b"seed":
            raise ValueError(("unexpected seed", line))
        radius, rail = float(parts[1]), int(parts[2])
        fields = tuple(map(float, parts[3:]))
        length, parameter, u, v, *_ = fields
        if not (math.isfinite(radius) and radius > 0 and rail in (0, 1) and
                all(map(math.isfinite, fields)) and 0 < parameter < length):
            raise ValueError(("invalid seed", line))
        # At the high end the first control contains the box length on one axis.
        high = bool(u or v)
        index = (key, radius, rail, high)
        if index in rows:
            raise ValueError(("duplicate side", index))
        rows[index] = struct.pack(">8d", *fields)
    if visited != ids or len(rows) != 6 * len(ids):
        raise ValueError("missing or reordered boxes")
    return rows


def contacts(stock, observed, extensions, expected_outside):
    """Separate solved UVs and domains from all expected Cartesian coordinates."""
    requests = {}
    for row in stock:
        data = row.split()
        for base in (8, 12):
            key = (int(data[0]), float(data[base + 3]))
            requests[key] = data[0:1] + data[2:5] + data[base:base + 4]

    inputs, expected = [], {}
    current = None
    outside = 0
    for row in observed.splitlines():
        fields = row.split()
        if fields[0] == b"id":
            current = int(fields[1])
            continue
        if fields[0] != b"roll":
            continue
        if len(fields) != 40 or not all(map(math.isfinite, map(float, fields[1:]))):
            raise ValueError(("bad contact", current, row))
        key = current, float(fields[1])
        if key not in requests or key in expected:
            raise ValueError(("unmatched contact", key))

        for start in (2, 12):
            u, v, x, y, _, _, _, _, width, height = map(float, fields[start:start + 10])
            outside += sum(not (0 <= a <= width and 0 <= b <= height)
                           for a, b in ((u, v), (x, y)))
        inputs.append(b" ".join(requests[key] + fields[2:10] + fields[12:20]) + b"\n")
        expected[key] = struct.pack(">18d", *map(float, fields[22:]))

    if expected.keys() != requests.keys() or outside != expected_outside:
        raise ValueError(("missing rail or changed extension coverage", len(expected), outside))
    unmatched = set(expected)
    actual = subprocess.check_output([extensions], input=b"".join(inputs))
    digest = sha256()
    for row in actual.splitlines():
        index, radius, *values = row.split()
        key = int(index), float(radius)
        unmatched.remove(key)
        if expected[key] != struct.pack(">18d", *map(float, values)):
            raise ValueError(("endpoint mismatch", key))
        digest.update(struct.pack(">Id18d", *key, *map(float, values)))
    if unmatched:
        raise ValueError("missing endpoints")
    print(f"rolls={len(inputs)} outside={outside} points={6*len(inputs)} "
          f"binary64={18*len(inputs)} sha256={digest.hexdigest()}")
    return expected


def check(data, native, reference, extensions, jobs, product, traced, expected_outside):
    lines = data.splitlines(keepends=True)
    ids = [int(line.split()[0]) for line in lines]
    width = (len(lines) + jobs - 1) // jobs

    def run(start):
        batch = b"".join(lines[start:start + width])
        result = subprocess.run([reference, "--mitres"], input=batch, capture_output=True,
                                check=True, timeout=300)
        bodies = result.stdout.splitlines()
        if ([int(row.split()[0]) for row in bodies] != ids[start:start + width] or
                any(row.split()[1:4] != [b"12", b"18", b"8"] for row in bodies)):
            raise ValueError("unexpected SMLib body")
        return result.stderr

    with ThreadPoolExecutor(max_workers=jobs) as pool:
        observed = b"".join(pool.map(run, range(0, len(lines), width)))
    actual = decode(subprocess.check_output([native], input=data), ids)
    expected = decode(b"\n".join(r for r in observed.splitlines() if r.startswith((b"id ", b"seed "))), ids)
    if expected.keys() != actual.keys():
        raise ValueError("different side identifiers")
    digest = sha256()
    for key in sorted(expected):
        if expected[key] != actual[key]:
            raise ValueError(("different seed", key, expected[key].hex(), actual[key].hex()))
        digest.update(struct.pack(">IdBB", *key))
        digest.update(expected[key])
    print(f"boxes={len(ids)} seeds={len(expected)} binary64={8*len(expected)} "
          f"sha256={digest.hexdigest()}")
    expected = contacts(lines, observed, extensions, expected_outside)
    actual = subprocess.check_output([product], input=data)
    trace = subprocess.run([traced], input=data, capture_output=True, check=True)
    if actual != trace.stdout:
        raise ValueError("tracing changed stock results")
    digest = sha256()
    keys = [(int(row.split()[0]), float(row.split()[col])) for row in lines for col in (11, 15)]
    for row, key in zip(actual.splitlines(), keys, strict=True):
        index, radius, *values = row.split()
        if (int(index), float(radius)) != key or expected.pop(key) != struct.pack(">18d", *map(float, values)):
            raise ValueError(("stock-only mismatch", key))
        digest.update(struct.pack(">Id18d", *key, *map(float, values)))
    print(f"stock_only={len(keys)} binary64={18*len(keys)} sha256={digest.hexdigest()}")
    events = check_events(trace.stderr, observed, ids)
    return dict(boxes=len(ids), inputs=sha256(data).hexdigest(), events=events,
                stock=dict(rolls=len(keys), fields=18*len(keys), sha256=digest.hexdigest()))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root", type=Path, help="Pinned source/SMLib with src and inc")
    parser.add_argument("--archive", type=Path, help="Reuse a matching libSMLib.a")
    parser.add_argument("--glm", type=Path, help="Include root containing glm/glm.hpp")
    parser.add_argument("--continuous", action="store_true",
                        help="Use the separate 480-case non-grid fixture")
    parser.add_argument("--output", type=Path, help="Save a report after all comparisons pass")
    parser.add_argument("--jobs", type=int, default=4)
    args = parser.parse_args()
    if not 1 <= args.jobs <= 32:
        parser.error("--jobs must be between 1 and 32")
    data = continuous_stock() if args.continuous else fixture()
    with tempfile.TemporaryDirectory() as temp:
        scratch = Path(temp)
        compiler = [os.environ.get("CXX", "clang++"), "-std=c++20", "-O3", "-DNDEBUG",
                    "-ffp-contract=off"]
        native, extensions = scratch / "native", scratch / "extensions"
        for binary, source in ((native, "rail-seeds.cc"), (extensions, "rail-extensions.cc")):
            subprocess.run([*compiler, "-Wall", "-Wextra", "-Werror",
                            HERE / source, "-o", binary], check=True)
        cxx = [*compiler, "-I", args.root / "inc", "-w"]
        archive = args.archive or build_archive(args.root / "src", scratch, cxx, args.jobs)
        reference = build_reference(args.root, scratch, archive, cxx)
        glm = args.glm
        if not glm:
            candidates = sorted((Path.home() / ".xmake/packages/g/glm").glob("*/*/include"))
            glm = candidates[-1] if candidates else None
        local = [*compiler, "-Wall", "-Wextra", "-Werror", "-I", KERNEL]
        if glm:
            local.extend(("-isystem", glm))
        product = scratch / "stock"
        blend = KERNEL / "solid/blend"
        subprocess.run([*local, HERE / "rail-solve.cc", blend / "rail-box.cc",
                        blend / "rail-plane.cc", "-o", product], check=True)
        traced = local_events(scratch, local)
        report = check(data, native, reference, extensions, args.jobs, product, traced,
                       57 if args.continuous else 4826)
        if args.output:
            report["solver_sha256"] = SOLVER
            args.output.write_text(json.dumps(report, indent=2, sort_keys=True) + "\n")


if __name__ == "__main__":
    main()
