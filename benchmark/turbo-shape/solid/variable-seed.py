"""Compare straight-spine initialization at actual StepSolve calls, including extended ends."""

import argparse
from concurrent.futures import ThreadPoolExecutor
import csv
import hashlib
from pathlib import Path
import runpy
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
BASE = runpy.run_path(str(HERE / "variable-system.py"))
COMMON = BASE["COMMON"].replace("counts[8]", "counts[30]") + r"""
#include "solid/blend/variable-seed.h"
#include <StdAfx.h>
#include <nurbs.h>
#include <SmBSplineCurve.h>
namespace probe {
[[noreturn]] inline void fail(const char* reason) {
    std::fprintf(stderr, "Spine probe failed: %s\n", reason);
    std::abort();
}
inline bool active;
inline std::optional<VariableSeed> seed;
inline double dropped;
inline auto convert(const auto& spline) {
    using namespace XOS::TS::Solid;
    const auto n = spline.GetNumberControlPoints();
    counts[21] = std::max(counts[21], unsigned(n));
    std::vector<double> knots(n + 2);
    std::vector<glm::dvec4> points(n);
    if (spline.IsRational() || spline.GetDegree() != 1)
        probe::fail("expected a linear nonrational spline");
    for (unsigned i = 0; i < n; ++i) {
        SmPoint3d point; double weight;
        if (spline.GetControlPoint(SM_CP_NON_RATIONAL, i, point, weight) != SM_SUCCESS ||
            weight != 1.)
            probe::fail("invalid pole");
        points[i] = {xyz(point), 1.};
    }
    if (spline.GetKnotsExpert(0, n + 1, knots.data()) != SM_SUCCESS)
        probe::fail("unavailable knot vector");
    auto basis = Basis::Create(1, knots);
    return Curve::Create(basis.value(), points).value();
}
}
"""
CAPTURE = r"""
    if (probe::active) {
        ++probe::counts[11];
        probe::counts[12] += m_pExtended != nullptr;
        probe::counts[13] += sSolutions.GetSize() != 1;
        if (!p3DFilletEdgeCurve->IsKindOf(SmBSplineCurve_TYPE))
            probe::fail("expected a B-spline");
        const auto& spline = static_cast<const SmBSplineCurve&>(*p3DFilletEdgeCurve);
        probe::spineCurve = probe::convert(spline);
        probe::seed = probe::VariableSpineSeed(*probe::spineCurve, probe::xyz(sPnt), m_dSurfaceExtensionFactor);
    }
"""
COMPARE = r"""
    if (probe::active) {
        using namespace probe;
        counts[14] += dropped != dFilletEdgeT;
        counts[15] += !seed;
        if (seed) {
            counts[16] += different(seed->projected_, dropped);
            counts[17] += different(seed->parameter_, dFilletEdgeT);
            counts[18] += different(seed->bounds_.x, rIntervals[4].GetMin());
            counts[19] += different(seed->bounds_.y, rIntervals[4].GetMax());
        }
    }
"""


INITIAL = r"""
    if (!seed || !prediction || prediction->blocked_)
        probe::fail("missing seed or UV prediction");
    const auto& uv = prediction->uv_;
    Row initialGuess{uv[0].x, uv[0].y, uv[1].x, uv[1].y, seed->parameter_};
    for (int j = 0; j < 4; ++j) counts[20] += different(guess[j], initialGuess[j]);
    low[4] = seed->bounds_.x;
    high[4] = seed->bounds_.y;
"""
COMMON += BASE["PREDICT"] + """
namespace probe { inline std::optional<VariablePrediction> prediction; }
"""
COMMON += BASE["PLANES"].replace("    size_t index = 0;", INITIAL + "    size_t index = 0;").replace(
    "IntersectVariableStep(read(guess)", "IntersectVariableStep(initialGuess")
BEGIN = """
    probe::active = sGuessT.GetSize() == 4;
    probe::seed.reset();
    probe::prediction = probe::PredictVariableStep({
        probe::rail(*pCurrentPoint, sUVDomains[0], 0),
        probe::rail(*pCurrentPoint, sUVDomains[1], 1)}, rdStep);
"""


SPINE = r"""
namespace probe {
inline std::optional<XOS::TS::Solid::Curve> spineCurve;
inline std::array<glm::dvec3, 3> localJet;
}
"""
START = r"""
  std::optional<probe::VariableSpineRequest> request;
  if (probe::recording && lNumDerivatives == 2) {
      request = probe::RequestVariableSpine(probe::spineCurve->Space().Range(), dParameter);
      if (!request) probe::fail("invalid evaluation request");
      ++probe::counts[22];
      probe::counts[23] += request->parameter_ != dParameter;
      probe::counts[24] += request->extension_.has_value();
  }
  bool rebuilt = false;
"""
EXTEND = r"""
              if (request) {
                  rebuilt = true;
                  probe::counts[25] += !request->extension_ ||
                      probe::different(*request->extension_, dExtendParam);
              }
"""
EVALUATE = r"""
  if (request) {
      using namespace probe;
      counts[25] += rebuilt != request->extension_.has_value();
      counts[26] += different(request->parameter_, dParameter);
      if (rebuilt) spineCurve = convert(static_cast<const SmBSplineCurve&>(*pCurve));
      const auto values = VariableSpineJet(*spineCurve, request->parameter_);
      if (!values) fail("invalid evaluation result");
      for (unsigned i = 0; i < 3; ++i) {
          localJet[i] = (*values)[i];
          const auto expected = xyz(aPointAndDerivatives[i]);
          for (unsigned j = 0; j < 3; ++j)
              counts[27 + i] += different(localJet[i][j], expected[j]);
      }
  }
"""


def wrap_spine(text, rational, *, begin=START, extend=EXTEND, evaluation=EVALUATE):
    start = text.index("SmStatus SmCurveBasedFS::EvaluateBaseCurve")
    a = text.index("  if (!sIvl.ContainsValue(dParameter))", start)
    b = text.index("              SER(pBSC->CreateExtendedCurve(", a)
    c = text.index("  // all done", b)
    if rational:
        evaluation = evaluation.replace("VariableSpineJet(*spineCurve, request->parameter_)",
                                        "spineCurve->Jet(request->parameter_, 2, true)")
    return text[:a] + begin + text[a:b] + extend + text[b:c] + evaluation + text[c:]


def build(args, folder, *, common=COMMON, capture=CAPTURE, wrap=wrap_spine, extra_sources=(), save="",
          retry="", initialize="", equations="", finish="", solver=None):
    sources = []
    for name, digest in BASE["DIGESTS"].items():
        path = args.source / "src" / (name + ".cpp")
        if hashlib.sha256(path.read_bytes()).hexdigest() != digest:
            raise ValueError(path)
        text = path.read_text()
        if name == "SmFilletSolver":
            text = BASE["wrap_planes"](text)
            if solver:
                text = solver(text)
            if retry:
                marker = "      // define new plane"
                pos = text.index(marker, text.index("probe::alternate ="))
                text = text[:pos] + retry + text[pos:]
            pos = text.index("  return SM_SUCCESS;", text.index("SmStatus SmFilletSphereSolveENFO::Evaluate"))
            text = text[:pos] + BASE["PLANE_CAPTURE"] + equations + text[pos:]
            pos = text.index("  // check state", text.index("SmStatus SmFilletSphereSolveENFO::Evaluate"))
            text = text[:pos] + "  probe::ready = false;\n" + text[pos:]
            if finish:
                pos = text.index("  // when a solution was found - set output", text.index("probe::solve(sGuessT"))
                text = text[:pos] + finish + text[pos:]
            start = text.index("  SER(LoadInitialValues", text.index("SmStatus SmFilletSolver::StepSolve"))
            end = text.index("  double sdData[16]", start)
            text = (text[:start] + BEGIN +
                    text[start:end] + "  probe::active = false;\n" + text[end:])
        else:
            text = wrap(text, args.rational)
            if initialize:
                pos = text.index("    SER(crSurface1.EvaluatePoint(sUV,sPnt));",
                                 text.index("SmStatus SmVariableRadiusFS::LoadInitialValues"))
                text = text[:pos] + initialize + text[pos:]
            pos = text.index("  if (pOptJacobian)", text.index("SmStatus SmVariableRadiusFS::LoadJacobian"))
            text = text[:pos] + BASE["SAVE"] + save + "\n  if (probe::recording && probe::ready) probe::spine = probe::localJet;\n" + text[pos:]
            start = text.index("SmStatus SmVariableRadiusFS::LoadInitialValues")
            a = text.index("    if ( sSolutions.GetSize() == 2 )", start)
            b = text.index("    // If start point is beyond end of curve", a)
            d = text.index("    return SM_SUCCESS;", text.index("    rGuessT.Add(dFilletEdgeT);", b))
            text = (text[:a] + capture + text[a:b] + "    probe::dropped = dFilletEdgeT;\n" +
                    text[b:d] + COMPARE + text[d:])
        sources.append(folder / path.name)
        sources[-1].write_text(common + SPINE + text)
    for name, digest, transform in extra_sources:
        path = args.source / "src" / name
        if hashlib.sha256(path.read_bytes()).hexdigest() != digest:
            raise ValueError(path)
        sources.append(folder / name)
        sources[-1].write_text(common + SPINE + transform(path.read_text()))
    main = (HERE / "variable-smlib.cc").read_text()
    pos = main.rindex("        std::cout << '\\n';")
    sources.append(folder / "main.cc")
    sources[-1].write_text(common + SPINE + main[:pos] + BASE["REPORT"] + main[pos:])
    subprocess.run(["clang++", "-std=c++20", "-O3", "-DNDEBUG", "-ffp-contract=off",
                    "-DGLM_ENABLE_EXPERIMENTAL", "-I", BASE["ROOT"], "-I", HERE, "-I", args.source / "src",
                    "-isystem", args.source / "inc", "-isystem", args.glm, *sources,
                    args.archive, args.kernel, "-lz", "-o", folder / "observe"], check=True)


def check(args, folder, extra=()):
    def observe(batch):
        seed, cases = batch
        data = "".join(r["input"] + "\n" for r in cases).encode()
        result = subprocess.run([folder / "observe"], input=data, capture_output=True)
        if result.returncode:
            raise RuntimeError(f"{seed} batch from {cases[0]['id']}: {result.stderr[-400:]!r}")
        if result.stdout != subprocess.check_output([args.reference], input=data):
            raise ValueError("Observer changed the original result")
        rows = []
        for case, line in zip(cases, result.stderr.splitlines(), strict=True):
            i, *counts = map(int, line.split())
            if i != int(case["id"]) or len(counts) != 31 + len(extra) or not counts[0]:
                raise ValueError(line)
            rows.append([seed, i, *counts[:5], *counts[11:15], counts[21], *counts[22:25], *counts[5:11], *counts[15:21], *counts[25:]])
        return rows

    batches = []
    with (HERE / "variable-step-gaps.csv").open() as stream:
        focus = {(r["seed"], r["id"]) for r in csv.DictReader(stream) if r["phase"] == "before"}
    for seed, group in zip(("0x5EED031", "0x5EED032"), ("sweeps", "holdout")):
        with (HERE / f"variable-step-{group}.csv").open() as stream:
            cases = [r for r in csv.DictReader(stream) if args.all or (seed, r["id"]) in focus]
        batches.extend((seed, cases[i:i+32]) for i in range(0, len(cases), 32))
    with ThreadPoolExecutor(max_workers=4) as pool:
        rows = [row for batch in pool.map(observe, batches) for row in batch]
    if len(rows) != (2048 if args.all else 30):
        raise ValueError("Incomplete probe")
    fields = ("seed id steps accepted evaluations adjusted different_points calls extended "
              "multiple extrapolated max_controls jets snapped extensions plane_errors branch_errors "
              "trial_errors sequence_errors status_errors parameter_errors missing projection_errors "
              "seed_errors lower_errors upper_errors uv_errors extension_errors snap_errors point_errors "
              "tangent_errors second_errors").split() + list(extra) + ["zero_signs"]
    with args.output.open("w", newline="") as stream:
        writer = csv.writer(stream, lineterminator="\n")
        writer.writerow(fields)
        writer.writerows(rows)
    print([max(col) if i == 11 else sum(col) for i, col in enumerate(zip(*rows)) if i >= 2])
    if "mapped_steps" in fields and any(row[fields.index("mapped_steps")] != row[4] for row in rows):
        raise ValueError("Incomplete mapped radius coverage")
    if "support_calls" in fields and any(
            row[fields.index("support_calls")] != 2 * row[4] or
            row[fields.index("retry_calls")] != row[5] for row in rows):
        raise ValueError("Incomplete support coverage")
    if "net_reads" in fields and any(
            row[fields.index("net_reads")] != row[fields.index("outside")] +
            row[fields.index("retry_outside")] or not row[fields.index("net_builds")]
            for row in rows):
        raise ValueError("Incomplete support extension coverage")
    if "standalone_steps" in fields and any(
            row[fields.index("standalone_steps")] != row[2] or
            row[fields.index("standalone_evaluations")] != row[4] for row in rows):
        raise ValueError("Incomplete independent solves")
    errors = [i for i, key in enumerate(fields) if key.endswith("_errors") or key in ("missing", "multiple")]
    if any(row[2] != row[7] or row[4] != row[12] or any(row[i] for i in errors) for row in rows):
        raise ValueError("Spine seed mismatch")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("source", "archive", "reference", "glm", "kernel", "output"):
        parser.add_argument(name, type=Path)
    parser.add_argument("--all", action="store_true")
    parser.add_argument("--rational", action="store_true",
                        help="Reproduce the former weight normalization error (expected failure)")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as tmp:
        build(args, Path(tmp))
        check(args, Path(tmp))
