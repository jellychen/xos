"""Compare isoparametric projection and regular spline drops before oriented band integration."""

import argparse
from collections import Counter
from concurrent.futures import ThreadPoolExecutor
import csv
import hashlib
import os
from pathlib import Path
import runpy
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
BAND = runpy.run_path(str(HERE / "variable-band-mass.py"))
CAPS = BAND["CAPS"]
SCHEDULE = runpy.run_path(str(HERE / "variable-schedule.py"))
DROP = SCHEDULE["DROP"]
ACCURACY = SCHEDULE["ACCURACY"]


def build(args, folder, gaps=False):
    raw = (args.source / "src/SmSurfaceDropLib.cpp").read_bytes()
    face = (args.source / "src/SmFace.cpp").read_bytes()
    if hashlib.sha256(raw).hexdigest() != DROP["SOURCE"] or hashlib.sha256(face).hexdigest() != CAPS["SOURCE"]:
        raise ValueError("Expected the pinned surface drop and face revisions")
    marker = "    rdDeltaArea = dTotalArea;"
    if face.decode().count(marker) != 1:
        raise ValueError("Review face probe")
    ordering = r"""
            SmTArray<SmLoopuse*> loops;
            GetUpwardFaceuse()->GetLoopuses(loops);
            if (loops.GetSize()!=1) std::abort();
            SmTArray<SmEdgeuse*> uses;
            loops[0]->GetEdgeuses(uses);
            std::fprintf(stderr," %u",unsigned(uses.GetSize()));
            for (ULONG j=0;j<uses.GetSize();++j) {
                const auto* arc=dynamic_cast<const SmBSplineCurve*>(uses[j]->GetEdge()->GetCurve());
                if (!arc) std::abort();
                std::fprintf(stderr," %u", unsigned(uses[j]->GetOrientation()!=SM_OT_SAME));
"""
    ordering += CAPS["TRIMS"].split("                const auto* arc = sUVCurves2[i];")[1].split(
        r'            std::fprintf(stderr, "\n");')[0]
    observation = BAND["BAND"].replace('stderr, "%.17g', 'stderr, "face %.17g') + ordering + CAPS["TRIMS"]
    (folder / "face.cpp").write_text(face.decode().replace(marker, observation + marker))
    text = raw.decode()
    if gaps:
        marker = "      if ( dDropToSurf > rdMaxDropToSurf )"
        if text.count(marker) != 1:
            raise ValueError("Review post-projection samples")
        probe = r"""
      if (GetType() == SmBSplineSurface_TYPE)
          std::fprintf(stderr, "peak %.17g %.17g %.17g %.17g\n",
                       rdMaxDropToSurf, dDropToSurf, rdMaxApproxDev, dApproxDev);
"""
        text = text.replace(marker, probe + marker)
    start = ACCURACY["PROBE"].split("        auto lo=")[0].replace("if (!logged) {", "{")
    start = start.replace("logged = true;", "").replace("(pCurve)", "(p3dCurve)")
    start = start.replace('"net %u %u",', '"net %u %u %u", unsigned(band->IsRational()),')
    start += r"""
        const auto lo=sUVDomain.GetMin(), hi=sUVDomain.GetMax();
        std::fprintf(stderr,"run %.17g %.17g %.17g %.17g %.17g %.17g %.17g %.17g %.17g %.17g %.17g\n",
                     lo.x,lo.y,hi.x,hi.y,dUVTolX,dUVTolY,sInterval.GetMin(),sInterval.GetMax(),
                     double(sApproxTol3d),sStart.m_UVPD[0].x,sStart.m_UVPD[0].y);
        if (bSuccess) {
            std::fprintf(stderr,"iso %.17g %.17g\n",sStart.m_dDropToSurf,sStart.m_dApproxDev);
"""
    start += DROP["FLUSH"].split("    SmTArray<double> knots;")[1].replace("pNewBSP", "pIsoCurve")
    start = start.replace("SER(pIsoCurve->GetKnotsAll", "SmTArray<double> knots; SER(pIsoCurve->GetKnotsAll")
    start += "    }\n"
    for marker, probe in [("      // low work: curve dropped to surface isoParameter curve", start),
                          ("  crCurves.Add( pNewBSP ) ;", DROP["FLUSH"])]:
        if text.count(marker) != 1:
            raise ValueError(("Review drop probe", marker))
        text = text.replace(marker, probe + marker)
    (folder / "drop.cpp").write_text(text)
    main = (HERE / "variable-smlib.cc").read_text()
    marker = "        std::cout << row.id_;"
    if main.count(marker) != 1:
        raise ValueError("Review driver")
    (folder / "main.cc").write_text(main.replace(marker, r'std::cerr << "id " << row.id_ << "\n";' + marker))
    subprocess.run([os.environ.get("CXX", "clang++"), "-std=c++20", "-O3", "-DNDEBUG",
                    "-ffp-contract=off", "-isystem", args.source / "inc", "-I", args.source / "src",
                    "-I", HERE, folder / "main.cc", folder / "face.cpp", folder / "drop.cpp",
                    args.archive, "-lz", "-o", folder / "observed"], check=True)


def after_curve(data, pos):
    degree, count = map(int, data[pos:pos + 2])
    return pos + 2 + count + 4 * (count - degree - 1)


def after_net(data, pos):
    width = 1
    for _ in range(2):
        degree, count = map(int, data[pos:pos + 2])
        width *= count - degree - 1
        pos += 2 + count
    return pos + 4 * width


def records(raw):
    """Identify edge uses with spatial curves and support nets only, without the expected UV."""
    model = None
    lines = iter(raw.splitlines())
    for line in lines:
        tag, *v = line.split()
        if tag == b"id":
            if model is not None:
                yield model
            model = dict(index=int(v[0]), runs=[], faces=[])
            index = {}
        elif tag == b"net":
            if v[0] != b"0":
                raise ValueError("Rational chart")
            end = after_net(v, 1)
            if after_curve(v, end) != len(v):
                raise ValueError("Spatial input")
            run = next(lines).split()
            if run[0] != b"run" or len(run) != 12:
                raise ValueError("Missing projection domain")
            key = (tuple(v[1:end]), tuple(v[end:]))
            index.setdefault(key, []).append(len(model["runs"]))
            anomaly = ACCURACY["backward"](line[4:])
            if anomaly and anomaly[0] != "u":
                raise ValueError("Unexpected decreasing knot")
            record = dict(payload=b" ".join([*run[1:10], *v]), invalid=bool(anomaly),
                          status=b"refused", curve=None, errors=None)
            model["runs"].append(record)
        elif tag in (b"iso", b"flush"):
            if record["curve"]:
                raise ValueError("Multiple outputs")
            record["status"] = tag
            record["curve"] = next(lines).split()
            if tag == b"iso":
                record["errors"] = v
        elif tag == b"face":
            end = after_net(v, 6)
            poles = tuple(v[6:end])
            count = int(v[end])
            pos = end + 1
            uses = []
            for _ in range(count):
                reverse = int(v[pos])
                last = after_curve(v, pos + 1)
                ids = index.get((poles, tuple(v[pos + 1:last])), [])
                if not ids or reverse not in (0, 1):
                    raise ValueError("Unmatched spatial edge")
                uses.append((ids, reverse))
                pos = last
            curves = []
            size = int(v[pos])
            pos += 1
            for _ in range(size):
                last = after_curve(v, pos)
                curves.append(v[pos:last])
                pos = last
            if pos != len(v):
                raise ValueError("Truncated trim")
            model["faces"].append((v[:6], uses, curves))
        else:
            raise ValueError(("Unexpected observation", tag))
    if model is not None:
        yield model


FIELDS = "runs invalid iso iso_bits errors_bits flush flush_bits refused shortfall faces poles ambiguous distinct open failed loop_bits area_bits volume_bits".split()


def bits(values):
    return SCHEDULE["packed"](list(map(float, values)))


def paired(local, runs, j):
    """Verify both linear trims on one spatial input in natural side order."""
    if not j or runs[j-1]["payload"] != runs[j]["payload"] or runs[j-1]["status"] != b"iso":
        raise ValueError("Missing matching first projection")
    data = b"1 0\n" + runs[j]["payload"] + b"\n"
    second, first = subprocess.check_output([local, "--paired"], input=data).splitlines()
    for line, tag, r in [(first, b"iso", runs[j-1]), (second, b"second", runs[j])]:
        key, *values = line.split()
        if key != tag or bits(values) != bits(r["errors"] + r["curve"]):
            raise ValueError("Unmatched seam side")
    return [j, *(x.decode() for r in runs[j-1:j+1] for x in r["errors"] + r["curve"][-8:])]


def compare(local, seed, status, logs, seams):
    models = list(records(logs))
    payload = []
    for model in models:
        runs, faces = model["runs"], model["faces"]
        payload.append(f"{len(runs)} {len(faces)}".encode())
        payload.extend(r["payload"] for r in runs)
        for values, uses, curves in faces:
            # Select the last matching spatial pair before observing any UV output.
            order = [str(x).encode() for ids, rev in uses for x in (ids[-1], rev)]
            payload.append(b" ".join([*values[2:], str(len(uses)).encode(), *order]))
    data = subprocess.check_output([local], input=b"\n".join(payload) + b"\n")
    output = iter(data.splitlines())
    rows = []
    for model, state in zip(models, status.splitlines(), strict=True):
        i, native, *_ = state.split()
        if int(i) != model["index"]:
            raise ValueError("Changed case order")
        row = Counter(runs=len(model["runs"]), faces=len(model["faces"]))
        for j, r in enumerate(model["runs"]):
            tag, *v = next(output).split()
            if r["invalid"]:
                if tag != b"invalid-u":
                    raise ValueError((i, j, tag))
                row["invalid"] += 1
                continue
            name = r["status"].decode()
            row[name] += 1
            if tag == b"shortfall":
                if name != "flush" or (seed, int(i)) != (0x5EED031, 796):
                    raise ValueError(("New shortfall", seed, i, j))
                row["shortfall"] += 1
                continue
            if tag != r["status"]:
                raise ValueError(("Projection branch changed", seed, i, j, tag, name))
            if name == "refused":
                continue
            if name == "iso":
                if bits(v[2:]) != bits(r["curve"]):
                    seams.append([f"0x{seed:X}", int(i), *paired(local, model["runs"], j)])
                row["errors_bits"] += bits(v[:2]) == bits(r["errors"])
                v = v[2:]
            row[name + "_bits"] += bits(v) == bits(r["curve"])
        for values, uses, curves in model["faces"]:
            row["poles"] += len(uses) == 3
            for ids, rev in uses:
                if len(ids) > 1:
                    row["ambiguous"] += 1
                    row["distinct"] += len({bits(model["runs"][j]["curve"] or []) for j in ids}) > 1
            tag, *v = next(output).split()
            if tag in (b"open", b"failed"):
                row[tag.decode()] += 1
                continue
            if tag != b"face" or int(v[2]) != len(curves):
                raise ValueError((i, tag, v))
            same = True
            for expected in curves:
                key, *curve = next(output).split()
                same &= key == b"trim" and bits(curve) == bits(expected)
            row["loop_bits"] += same
            row["area_bits"] += bits(v[:1]) == bits(values[:1])
            row["volume_bits"] += bits(v[1:2]) == bits(values[1:2])
        rows.append([f"0x{seed:X}", int(i), native.decode(), *(row[k] for k in FIELDS)])
    if next(output, None) is not None:
        raise ValueError("Unexpected trailing data")
    return rows


def validate(rows, seams):
    """Cross-check each model with the previous regular-drop and supplied-trim controls."""
    with (HERE / "variable-band-mass.csv").open() as stream:
        faces = Counter((r["seed"], int(r["id"])) for r in csv.DictReader(stream) if r["result"] == "equal")
    keys = [(s[0], int(s[1]), int(s[2])) for s in seams]
    if keys != [("0x5EED031", 228, 1), ("0x5EED031", 501, 7), ("0x5EED031", 501, 10),
                ("0x5EED031", 746, 1), ("0x5EED032", 446, 1)]:
        raise ValueError(("Changed second-side coverage", keys))
    duplicates = Counter(key[:2] for key in keys)
    totals = Counter()
    with (HERE / "variable-schedule.csv").open() as stream:
        for row, ref in zip(rows, csv.DictReader(stream), strict=True):
            seed, index, state = row[:3]
            v = dict(zip(FIELDS, row[3:], strict=True))
            if (row[:3] != [ref["seed"], int(ref["id"]), ref["native"]] or min(v.values()) < 0 or
                    v["runs"] != v["iso"] + v["invalid"] + v["flush"] + v["refused"] or
                    v["flush_bits"] != int(ref["curve_bits"]) or v["refused"] != int(ref["both_refused"]) or
                    v["shortfall"] != int(ref["shortfall"]) or v["flush"] != v["flush_bits"] + v["shortfall"] or
                    v["invalid"] < int(ref["invalid"]) or
                    v["iso"] != v["iso_bits"] + duplicates[seed, index] or v["iso_bits"] != v["errors_bits"]):
                raise ValueError(("Changed projection results", row))
            complete = v["faces"] - v["open"] - v["failed"]
            if (v["faces"] != (2 if state == "ok" else 0) or
                    complete != faces[seed, index] or
                    complete != v["loop_bits"] or complete != v["area_bits"] or complete != v["volume_bits"]):
                raise ValueError(("Changed band integral", row))
            if (seed, index) == ("0x5EED031", 885) and (v["iso_bits"], v["flush_bits"], complete) != (12, 4, 2):
                raise ValueError(("885 regression", row))
            totals.update(v)
    expected = [32418, 702, 23169, 23164, 23164, 8248, 8246, 299, 2,
                4016, 256, 767, 37, 126, 0, 3890, 3890, 3890]
    if totals != dict(zip(FIELDS, expected, strict=True)):
        raise ValueError(("Changed coverage", totals))
    return totals


def report(path, rows, seams):
    totals = validate(rows, seams)
    with path.with_name(path.stem + "-seams.csv").open("w", newline="") as stream:
        writer = csv.writer(stream, lineterminator="\n")
        fields = "distance deviation u0 v0 z0 w0 u1 v1 z1 w1".split()
        writer.writerow(["seed", "id", "run", *(side + "_" + f for side in ("first", "second") for f in fields)])
        writer.writerows(seams)
    with path.open("w", newline="") as stream:
        writer = csv.writer(stream, lineterminator="\n")
        writer.writerow(["seed", "id", "native", *FIELDS])
        writer.writerows(rows)
    print(dict(totals), flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("local", "smlib", "source", "archive", "output"):
        parser.add_argument(name, type=Path)
    parser.add_argument("--jobs", type=int, default=4)
    parser.add_argument("--strict", action="store_true")
    args = parser.parse_args()
    if args.jobs < 1:
        parser.error("--jobs must be positive")
    with tempfile.TemporaryDirectory(prefix="ts-iso-") as tmp:
        folder = Path(tmp)
        build(args, folder)
        rows, seams = [], []
        for seed in (0x5EED031, 0x5EED032):
            cases = list(enumerate(DROP["SWEEPS"]["generate"](seed)))

            def batch(start):
                status, logs = DROP["collect"](folder, args.smlib, cases[start:start + 32])
                notes = []
                return compare(args.local, seed, status, logs, notes), notes

            with ThreadPoolExecutor(args.jobs) as pool:
                for group, notes in pool.map(batch, range(0, len(cases), 32)):
                    rows.extend(group)
                    seams.extend(notes)
        report(args.output, rows, seams)
        if args.strict and any(r[4] or r[11] or r[16] or r[17] for r in rows):
            raise SystemExit("Rejected inputs or incomplete face projections")
