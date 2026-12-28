"""Check the five rolling-sphere equations using the native solver's evaluated jets."""

import argparse
from concurrent.futures import ThreadPoolExecutor
import csv
import hashlib
from pathlib import Path
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2] / "components/turbo-shape"
DIGESTS = {
    "SmFilletSolver": "ef8d1ddbd677a49947ea5b4dd2b1f45f1282e6b46084ae93c1c2490b4248a783",
    "SmFilletStandardSolver": "14837a8f3a279906470ab9c67478dc2fba316952c8ee41043ec67d8662af175f",
}
COMMON = r"""
#include "solid/blend/variable-system.h"
#include <bit>
#include <cstdio>
namespace probe {
using namespace XOS::TS::Solid::Detail;
inline VariableSupport a, b;
inline std::array<glm::dvec3, 3> spine;
inline double slope;
inline bool ready;
inline unsigned counts[8];
inline auto xyz(const auto& v) { return glm::dvec3(v.x, v.y, v.z); }
inline unsigned zeroSigns;
inline bool different(double a, double b) {
    if (!std::isfinite(a) || !std::isfinite(b)) return true;
    if (a == 0. && b == 0.) {
        zeroSigns += std::signbit(a) != std::signbit(b);
        return false;
    }
    return a != b;
}
}
"""
SAVE = r"""
  if (pOptJacobian && rlNumEquations == 1 && lSurf1Off == 0 && lSurf2Off == 2 && lLastColumn == 4) {
      using namespace probe;
      a = {xyz(sF), xyz(sDUF), xyz(sDVF), xyz(sN)};
      b = {xyz(sG), xyz(sDUG), xyz(sDVG), xyz(sN2)};
      spine = {xyz(sPV[0]), xyz(sPV[1]), xyz(sPV[2])};
      slope = dLp;
      ready = true;
  }
"""
CHECK = r"""
  if (probe::ready && pOptJacobian && rF.GetSize() == 5) {
      using namespace probe;
      auto actual = VariableEquations(a, b, spine, slope, glm::dvec4(xyz(m_vPlaneABC), m_dPlaneD),
                                      m_crFilletSolver.GetConversionTol());
      ++counts[0];
      counts[1] += !!rbFoundAnswer;
      counts[2] += !!m_bPlaneAdjusts;
      counts[3] += actual.converged_ != !!rbFoundAnswer;
      double rhs[5], answer[5];
      for (int i = 0; i < 5; ++i) {
          rhs[i] = -rF[i];
          counts[4] += different(actual.residual_[i], rF[i]);
          for (int j = 0; j < 5; ++j)
              counts[5] += different(actual.jacobian_[i][j], (*pOptJacobian)[i][j]);
      }
      if (!rbFoundAnswer) {
          SmTArray<double> input(5, rhs, 5), output(5, answer);
          auto status = pOptJacobian->SolveLinearSystem(input, output);
          const auto step = actual.Increment();
          counts[6] += (status != SM_ERR) != step.has_value();
          if (step && status != SM_ERR)
              for (int i = 0; i < 5; ++i) counts[7] += different((*step)[i], output[i]);
      }
  }
"""
REPORT = r"""
        std::fprintf(stderr, "%d", int(row.id_));
        for (auto& count : probe::counts) {
            std::fprintf(stderr, " %u", count);
            count = 0;
        }
        std::fprintf(stderr, " %u\n", probe::zeroSigns);
        probe::zeroSigns = 0;
"""


NEWTON = r"""
#include "solid/blend/variable-newton.h"
#include <vector>
namespace probe {
using Row = VariableSystem::Row;
struct Call { Row parameters; VariableSystem value; };
inline std::vector<Call> trace;
inline bool recording;
inline Row read(const auto& values) {
    return {values[0], values[1], values[2], values[3], values[4]};
}
inline bool mismatch(const Row& a, const Row& b) {
    for (int i = 0; i < 5; ++i)
        if (different(a[i], b[i])) return true;
    return false;
}
inline void replay(const auto& guess, const auto& limits, double tolerance, bool accepted,
                   const auto& result, bool retry) {
    recording = false;
    ++counts[0];
    counts[1] += accepted;
    counts[2] += retry;
    counts[3] += trace.size();
    Row lower, upper;
    for (int i = 0; i < 5; ++i) {
        lower[i] = limits[i].GetMin();
        upper[i] = limits[i].GetMax();
    }
    size_t index = 0;
    const auto evaluate = [&](const Row& parameters) -> std::optional<VariableSystem> {
        if (index == trace.size()) return {};
        const auto& call = trace[index++];
        counts[4] += mismatch(parameters, call.parameters);
        return call.value;
    };
    const auto local = SolveVariableStep(read(guess), lower, upper, tolerance, evaluate);
    counts[5] += index != trace.size() || !local;
    counts[6] += !local || local->accepted_ != accepted;
    counts[7] += !local || mismatch(local->parameters_, read(result));
}
}
"""
CAPTURE = r"""
      if (recording) trace.push_back({read(crX), actual});
"""


PLANES = r"""
#include "solid/blend/variable-plane.h"
#include <vector>
namespace probe {
using Row = VariableSystem::Row;
struct Sample {
    Row uv;
    VariableSupport first, second, alternate;
    std::array<glm::dvec3, 3> jet;
    double slope, conversion;
    glm::dvec4 plane;
    bool retry;
};
inline VariableSupport alternate;
inline std::vector<Sample> samples;
inline bool recording;
inline Row read(const auto& values) {
    return {values[0], values[1], values[2], values[3], values[4]};
}
inline void solve(const auto& guess, const auto& limits, double tolerance, bool accepted,
                  const auto& result, glm::dvec4 initial) {
    recording = false;
    ++counts[0];
    counts[1] += accepted;
    counts[2] += samples.size();
    Row low, high;
    for (int i = 0; i < 5; ++i) {
        low[i] = limits[i].GetMin();
        high[i] = limits[i].GetMax();
    }
    size_t index = 0;
    const auto evaluate = [&](const Row& x, glm::dvec4& plane, bool retry)
        -> std::optional<VariableSystem> {
        if (index == samples.size()) return {};
        const auto& sample = samples[index++];
        counts[6] += retry != sample.retry;
        for (int i = 0; i < 5; ++i) counts[7] += different(x[i], sample.uv[i]);
        if (retry) {
            ++counts[3];
            const auto updated = VariableRetryPlane(glm::dvec3(plane), sample.first, sample.alternate);
            if (!updated) return {};
            plane = *updated;
            counts[4] += sample.alternate.point_ != sample.second.point_;
        }
        for (int i = 0; i < 4; ++i) counts[5] += different(plane[i], sample.plane[i]);
        return VariableEquations(sample.first, sample.second, sample.jet, sample.slope, plane,
                                 sample.conversion);
    };
    const auto local = IntersectVariableStep(read(guess), low, high, initial, tolerance, evaluate);
    counts[8] += !local || index != samples.size();
    counts[9] += !local || local->accepted_ != accepted;
    if (local) {
        for (int i = 0; i < 5; ++i) counts[10] += different(local->parameters_[i], result[i]);
    }
}
}
"""
PLANE_CAPTURE = r"""
  if (probe::recording && probe::ready && pOptJacobian && rF.GetSize() == 5) {
      using namespace probe;
      samples.push_back({read(crX), a, b, m_bPlaneAdjusts ? alternate : b, spine, slope,
                         m_crFilletSolver.GetConversionTol(), glm::dvec4(xyz(m_vPlaneABC), m_dPlaneD),
                         !!m_bPlaneAdjusts});
  }
"""


def wrap_planes(text):
    pos = text.index("  // update the plane to fit the current solution",
                     text.index("SmStatus SmFilletSphereSolveENFO::Evaluate"))
    pos = text.index("      // get OffsetSurface1 surface normal", pos)
    text = text[:pos] + """
      if (probe::recording && probe::ready) {
          if (lSurf2Offset != 0) std::abort();
          probe::alternate = {probe::xyz(sG), probe::xyz(sDUG), probe::xyz(sDVG), {}};
      }
""" + text[pos:]
    start = text.index("  SER(sLS.SolveIt(sGuessT,m_dThisApproxTol3d,bFoundSolution,sSolutionVector));")
    end = text.index("  // when a solution was found - set output", start)
    return text[:start] + """
  probe::samples.clear();
  probe::recording = sGuessT.GetSize() == 5;
""" + text[start:end] + """
  if (probe::recording)
      probe::solve(sGuessT, sIntervals, m_dThisApproxTol3d, bFoundSolution, sSolutionVector,
                   probe::VariableTrialPlane(probe::xyz(pCurrentPoint->CrvPos()),
                                             probe::xyz(pCurrentPoint->CrvDeriv()), rdStep));
""" + text[end:]


def wrap_steps(text):
    marker = "SER(sLS.SolveIt(sGuessT,m_dThisApproxTol3d,bFoundSolution,sSolutionVector));"
    if text.count(marker) != 2:
        raise ValueError("Review StepSolve")
    pieces = text.split(marker)
    result = pieces[0]
    for retry, tail in enumerate(pieces[1:]):
        result += "probe::trace.clear(); probe::recording = sGuessT.GetSize() == 5;\n"
        result += marker + """
        if (probe::recording)
            probe::replay(sGuessT, sIntervals, m_dThisApproxTol3d, bFoundSolution,
                          sSolutionVector, %d);
        """ % retry + tail
    return result


PREDICT = r"""
#include "solid/blend/variable-predict.h"
namespace probe {
inline auto uv(const auto& v) { return glm::dvec2(v.x, v.y); }
inline VariableRail rail(auto& point, const auto& domain, unsigned index) {
    return {uv(point.UVPos(index)), uv(point.UVDeriv(index)), uv(domain.GetMin()), uv(domain.GetMax())};
}
}
"""


def wrap_prediction(text):
    start = text.index("SmStatus SmFilletSolver::StepSolve")
    a = text.index("  // quit - when clipped stepsize", start)
    b = text.index("  // when next step LineSegment was clipped", a)
    c = text.index("          rdStep = rdStep * (dLengDiff / dLengTan);", b)
    d = text.index("          return SM_SUCCESS;", c)
    return text[:a] + """
  const auto firstRail = probe::rail(*pCurrentPoint, sUVDomains[0], 0);
  const auto secondRail = probe::rail(*pCurrentPoint, sUVDomains[1], 1);
  const auto predicted = probe::PredictVariableStep({firstRail, secondRail}, rdStep);
  if (!predicted) std::abort();
  ++probe::counts[0];
  probe::counts[1] += !!rbClipped;
  probe::counts[2] += rbClipped && lSurfIndex == 1;
  const bool stopped = SM_IS_ZERO(dStepSize) || dStepSize * rdStep < 0;
  probe::counts[3] += stopped;
  probe::counts[5] += probe::different(predicted->step_, dStepSize);
  probe::counts[6] += predicted->blocked_ != stopped ||
                      predicted->support_.has_value() != !!rbClipped ||
                      (rbClipped && predicted->support_ != lSurfIndex);
""" + text[a:b] + """
  for (int j = 0; j < 2; ++j) {
      probe::counts[7] += probe::different(predicted->uv_[j].x, sUV[j].x);
      probe::counts[7] += probe::different(predicted->uv_[j].y, sUV[j].y);
  }
""" + text[b:c] + """
          const auto corrected = firstRail.Correct(rdStep, probe::uv(rNextPoint.UVPos(0)));
""" + text[c:d] + """
          ++probe::counts[4];
          probe::counts[8] += probe::different(corrected, rdStep);
""" + text[d:]


def build(args, folder):
    if args.newton or args.planes:
        solver = args.source / "src/SmLocalSolveNd.cpp"
        if hashlib.sha256(solver.read_bytes()).hexdigest() != "7847004dab165685fc72c6582fadb0ed29a2c550210531b40e25199fccc5f937":
            raise ValueError(solver)
    common = COMMON + NEWTON if args.newton else COMMON
    if args.planes:
        common = COMMON.replace("counts[8]", "counts[11]") + PLANES
    if args.predict:
        extent = args.source / "src/SmExtent2d.cpp"
        if hashlib.sha256(extent.read_bytes()).hexdigest() != "a8cfce8285b2a86b5e8d34c410533a623c3b8b6ebd075aed2e087b33128e001c":
            raise ValueError(extent)
        common = COMMON.replace("counts[8]", "counts[9]") + PREDICT
    sources = []
    for name, digest in DIGESTS.items():
        path = args.source / "src" / (name + ".cpp")
        if hashlib.sha256(path.read_bytes()).hexdigest() != digest:
            raise ValueError(path)
        text = path.read_text()
        if args.predict:
            if name != "SmFilletSolver":
                continue
            text = wrap_prediction(text)
        elif name == "SmFilletStandardSolver":
            pos = text.index("  if (pOptJacobian)", text.index("SmStatus SmVariableRadiusFS::LoadJacobian"))
            text = text[:pos] + SAVE + text[pos:]
        else:
            pos = text.index("  return SM_SUCCESS;", text.index("SmStatus SmFilletSphereSolveENFO::Evaluate"))
            check = CHECK.split("      ++counts[0];")[0] + CAPTURE + "  }\n" if args.newton else CHECK
            if args.planes:
                check = PLANE_CAPTURE
            text = text[:pos] + check + text[pos:]
            if args.planes:
                text = wrap_planes(text)
            if args.newton:
                text = wrap_steps(text)
            pos = text.index("  // check state", text.index("SmStatus SmFilletSphereSolveENFO::Evaluate"))
            text = text[:pos] + "  probe::ready = false;\n" + text[pos:]
        sources.append(folder / path.name)
        sources[-1].write_text(common + text)
    main = (HERE / "variable-smlib.cc").read_text()
    pos = main.rindex("        std::cout << '\\n';")
    sources.append(folder / "main.cc")
    sources[-1].write_text(common + main[:pos] + REPORT + main[pos:])
    subprocess.run(["clang++", "-std=c++20", "-O3", "-DNDEBUG", "-ffp-contract=off",
                    "-DGLM_ENABLE_EXPERIMENTAL", "-I", ROOT, "-I", HERE, "-I", args.source / "src",
                    "-isystem", args.source / "inc", "-isystem", args.glm, *sources,
                    args.archive, "-lz", "-o", folder / "observe"], check=True)


def check(args, folder):
    def observe(batch):
        seed, cases = batch
        data = "".join(r["input"] + "\n" for r in cases).encode()
        result = subprocess.run([folder / "observe"], input=data, capture_output=True, check=True)
        if result.stdout != subprocess.check_output([args.reference], input=data):
            raise ValueError("Observer changed the original result")
        rows = []
        for case, line in zip(cases, result.stderr.splitlines(), strict=True):
            i, *counts = map(int, line.split())
            expected = 11 if args.planes else 9 if args.predict else 8
            if (i != int(case["id"]) or len(counts) != expected + 1 or
                    (not args.all and not counts[0])):
                raise ValueError(line)
            rows.append([seed, i, *counts])
        return rows

    batches = []
    with (HERE / "variable-step-gaps.csv").open() as stream:
        focus = {(r["seed"], r["id"]) for r in csv.DictReader(stream) if r["phase"] == "before"}
    for seed, group in zip(("0x5EED031", "0x5EED032"), ("sweeps", "holdout")):
        with (HERE / f"variable-step-{group}.csv").open() as stream:
            cases = [r for r in csv.DictReader(stream) if args.all or (seed, r["id"]) in focus]
        if args.all and [int(r["id"]) for r in cases] != list(range(1024)):
            raise ValueError(group)
        batches.extend((seed, cases[i:i+32]) for i in range(0, len(cases), 32))
    with ThreadPoolExecutor(max_workers=4) as pool:
        rows = [row for batch in pool.map(observe, batches) for row in batch]
    if len(rows) != (2048 if args.all else 30) or not any(r[2] for r in rows):
        raise ValueError("Incomplete probe")
    signs = sum(row[-1] for row in rows)
    print("Signed-zero differences:", signs)
    if not (args.planes or args.predict):
        # Preserve the existing system and iteration table schemas.
        rows = [row[:-1] for row in rows]
    with args.output.open("w", newline="") as stream:
        writer = csv.writer(stream, lineterminator="\n")
        if args.predict:
            writer.writerow("seed id calls clipped second blocked corrected step_errors "
                            "branch_errors uv_errors correction_errors zero_signs".split())
        elif args.planes:
            writer.writerow("seed id steps accepted evaluations adjusted different_points plane_errors "
                            "branch_errors trial_errors sequence_errors status_errors parameter_errors zero_signs".split())
        elif args.newton:
            writer.writerow("seed id solves accepted retries evaluations trial_errors "
                            "sequence_errors status_errors parameter_errors".split())
        else:
            writer.writerow("seed id calls converged adjusted decision_errors residual_errors "
                            "jacobian_errors status_errors increment_errors".split())
        writer.writerows(rows)
    print([sum(col) for col in list(zip(*rows))[2:]])
    first_error = 7 if args.planes or args.predict else 6 if args.newton else 5
    stop = -1 if args.planes or args.predict else None
    if args.strict_bits and signs:
        raise ValueError("Signed zero differs under --strict-bits")
    if any(any(row[first_error:stop]) for row in rows):
        raise ValueError("Rolling-sphere system mismatch")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("source", "archive", "reference", "glm", "output"):
        parser.add_argument(name, type=Path)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--newton", action="store_true")
    mode.add_argument("--planes", action="store_true")
    mode.add_argument("--predict", action="store_true")
    parser.add_argument("--all", action="store_true")
    parser.add_argument("--strict-bits", action="store_true", help="Fail also on opposite signs of zero")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as tmp:
        build(args, Path(tmp))
        check(args, Path(tmp))
