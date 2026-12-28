"""Solve full five-channel intersections without feeding native trial samples into Newton."""

import argparse
from pathlib import Path
import runpy
import tempfile

HERE = Path(__file__).resolve().parent
NET = runpy.run_path(str(HERE / "variable-support-extend.py"))
BASE, LAW = NET["BASE"], NET["LAW"]
EXTRA = NET["EXTRA"] + ("standalone_steps", "standalone_evaluations", "standalone_trial_errors",
                        "standalone_plane_errors", "standalone_residual_errors",
                        "standalone_jacobian_errors", "standalone_convergence_errors",
                        "standalone_sequence_errors", "standalone_status_errors",
                        "standalone_parameter_errors", "drop_point_errors", "drop_seed_errors",
                        "zero_offsets", "initial_extensions", "last_offset_errors", "centers",
                        "center_errors", "derivatives", "one_sided", "boundary_skips",
                        "derivative_errors", "offset_point_errors", "clip_calls", "clip_hits",
                        "clip_u", "clip_second", "clip_untracked_errors")
STATE = r"""
#include "solid/blend/variable-march.h"
#include "solid/blend/variable-trace.h"
namespace probe {
inline std::optional<Curve> originalSpine;
inline std::optional<Curve> initialExtension;
inline std::optional<VariableLaw> initialLaw;
inline glm::dvec2 interval, mapping, orientation;
inline bool reverseMap;
inline double previousOffset, factor;
inline glm::dvec3 nativeDrop;
inline std::optional<std::array<glm::dvec3,2>> contacts;
inline bool clipped;
inline std::optional<glm::dvec3> center(const auto& p, const auto& q) {
    if (!contacts) {
        counts[84] += !clipped;
        return {};
    }
    ++counts[73];
    const auto a = xyz(p), b = xyz(q);
    const auto point = ((*contacts)[0] + (*contacts)[1]) / 2.;
    for (int j = 0; j < 3; ++j) {
        counts[74] += different(point[j], ((a+b)/2.)[j]);
        counts[79] += different((*contacts)[0][j], a[j]) + different((*contacts)[1][j], b[j]);
    }
    return point;
}
inline std::array<PlanarSupport, 2> rails;
inline std::vector<VariableSystem> systems;

inline PlanarSupport snapshot(const auto* offset) {
    if (offset->GetExtendedBaseSurface()) return charts.at(offset);
    const auto* plane = dynamic_cast<const SmPlane*>(offset->GetBaseSurface());
    if (!plane) fail("non-planar input");
    SmAxis2Placement frame;
    plane->GetCanonical(frame);
    const auto scale = plane->GetUVScale();
    const auto bounds = plane->GetNaturalUVDomain();
    const auto lo = bounds.GetMin(), hi = bounds.GetMax();
    return {xyz(frame.GetOriginRef()), xyz(frame.GetXAxisRef()), xyz(frame.GetYAxisRef()),
            {scale.x, scale.y}, {lo.x, lo.y}, {hi.x, hi.y}};
}

inline void independent(const VariableMarch& march, double conversion, bool accepted,
                        const auto& result, glm::dvec2 offsets) {
    ++counts[58];
    if (!initialLaw || !originalSpine || !prediction || !seed || prediction->blocked_)
        fail("missing initial state");
    VariableIntersection chain{*originalSpine, std::move(initialExtension), std::move(*initialLaw),
                               interval, mapping, reverseMap, rails, orientation, conversion};
    auto initialState = chain;
    const auto& uv = prediction->uv_;
    const auto before = chain.charts_[0].extendedLow_, after = chain.charts_[0].extendedHigh_;
    const auto point = chain.OffsetPoint(0, uv[0], previousOffset);
    if (!point) fail("initial offset point");
    counts[70] += previousOffset == 0.;
    counts[71] += before != chain.charts_[0].extendedLow_ || after != chain.charts_[0].extendedHigh_;
    for (int j = 0; j < 3; ++j)
        counts[68] += different((*point)[j], nativeDrop[j]);
    const auto start = chain.Initialize(*point, factor);
    if (!start) fail("independent spine seed");
    counts[69] += different(start->parameter_, seed->parameter_) ||
                  different(start->projected_, seed->projected_) || start->bounds_ != seed->bounds_;
    size_t index = 0;
    const auto compare = [&](const Row& x, glm::dvec4 current, bool retry, const VariableSystem& eq) {
        ++counts[59];
        if (index >= samples.size() || index >= systems.size()) {
            ++counts[65];
            return;
        }
        const auto& sample = samples[index];
        const auto& native = systems[index++];
        counts[65] += retry != sample.retry;
        for (int j = 0; j < 4; ++j)
            counts[61] += different(current[j], sample.plane[j]);
        for (int i = 0; i < 5; ++i) {
            counts[60] += different(x[i], sample.uv[i]);
            counts[62] += different(eq.residual_[i], native.residual_[i]);
            for (int j = 0; j < 5; ++j)
                counts[63] += different(eq.jacobian_[i][j], native.jacobian_[i][j]);
        }
        counts[64] += eq.converged_ != native.converged_;
    };
    const auto solution = march.Advance(initialState, compare);
    if (!initialState.radius_) fail("missing last radius");
    for (int i = 0; i < 2; ++i)
        counts[72] += different(*initialState.radius_ * orientation[i], offsets[i]);
    if (solution && solution->accepted_) {
        contacts = initialState.OffsetPoints(*solution);
        if (!contacts) fail("missing accepted offset positions");
    }
    counts[65] += index != samples.size() || index != systems.size();
    counts[66] += !solution || solution->accepted_ != accepted;
    if (solution)
        for (int j = 0; j < 5; ++j)
            counts[67] += different(solution->parameters_[j], result[j]);
}
}
"""
BEFORE = r"""
  if (probe::active) {
      probe::previousOffset = GetSurface(0)->GetOffsetDistance();
      probe::factor = m_dSurfaceExtensionFactor;
      probe::systems.clear();
      probe::initialLaw.reset();
      probe::originalSpine = probe::convert(static_cast<const SmBSplineCurve&>(*m_pOriginal));
      probe::initialExtension.reset();
      if (m_pExtended) probe::initialExtension = probe::extensions.at(this);
      probe::rails = {probe::snapshot(GetSurface(0)), probe::snapshot(GetSurface(1))};
      probe::orientation = {m_dOrientations[0], m_dOrientations[1]};
  }
"""
LAW_BEGIN = r"""
  if (probe::active && !probe::initialLaw) {
      probe::initialLaw = localLaw;
      probe::interval = {crCurveInterval.GetMin(), crCurveInterval.GetMax()};
      probe::mapping = {m_vEdgeMap.GetMin(), m_vEdgeMap.GetMax()};
      probe::reverseMap = !!bReverseOrientation;
  }
"""
EQUATIONS = r"""
  if (probe::recording && probe::ready && pOptJacobian && rF.GetSize() == 5) {
      auto& eq = probe::systems.emplace_back();
      eq.converged_ = !!rbFoundAnswer;
      for (int i = 0; i < 5; ++i) {
          eq.residual_[i] = rF[i];
          for (int j = 0; j < 5; ++j)
              eq.jacobian_[i][j] = (*pOptJacobian)[i][j];
      }
  }
"""
FINISH = r"""
  if (sGuessT.GetSize() == 5) {
      using namespace probe;
      const VariableMarch march{{rail(*pCurrentPoint, sUVDomains[0], 0),
                                 rail(*pCurrentPoint, sUVDomains[1], 1)},
                                xyz(pCurrentPoint->CrvPos()), xyz(pCurrentPoint->CrvDeriv()),
                                rdStep, previousOffset, factor, m_dThisApproxTol3d};
      independent(march, GetConversionTol(), !!bFoundSolution, sSolutionVector,
                  {GetSurface(0)->GetOffsetDistance(), GetSurface(1)->GetOffsetDistance()});
  }
"""
TANGENT = r"""
      if ((bFoundForw && !localForward) || (bFoundBack && !localBackward)) {
          ++probe::counts[77];
      } else {
          ++probe::counts[75];
          probe::counts[76] += !bFoundForw || !bFoundBack;
          const auto current = probe::xyz(rTsectPnt.CrvPos());
          const auto tangent = probe::VariableDifference(localForward.value_or(current),
                                                        localBackward.value_or(current), dStep);
          if (!tangent) probe::fail("missing finite difference");
          for (int j = 0; j < 3; ++j)
              probe::counts[78] += probe::different((*tangent)[j], probe::xyz(rTsectPnt.CrvDeriv())[j]);
      }
"""


def solver(text):
    start = text.index("SmStatus SmFilletSolver::StepSolve")
    pos = text.index("  // init output", start)
    text = text[:pos] + "  probe::contacts.reset(); probe::clipped = false;\n" + text[pos:]
    pos = text.index("          // when an intersection point was found", start)
    text = text[:pos] + """
          if (GetSolverType() == SM_FS_VARIABLE_RADIUS) {
              ++probe::counts[80];
              probe::counts[81] += !!rbFoundGoodPoint;
              probe::counts[82] += eSurfParam == SM_SP_U;
              probe::counts[83] += lSurfIndex == 1;
              probe::clipped = !!rbFoundGoodPoint;
          }
""" + text[pos:]
    start = text.index("SmStatus SmFilletSolver::ComputePointValues")
    pos = text.index("      SmPoint3d sSrf0PtForw", start)
    text = text[:pos] + "      std::optional<glm::dvec3> localForward, localBackward;\n" + text[pos:]
    for suffix, name in (("Forw", "Forward"), ("Back", "Backward")):
        pos = text.index("\n", text.index(f"sStep{suffix}.UVPos(1), sSrf1Pt{suffix}", start))
        extra = f"\n          local{name} = probe::center(sSrf0Pt{suffix}, sSrf1Pt{suffix});"
        text = text[:pos] + extra + text[pos:]
    pos = text.index("      // In the tangent case", start)
    return text[:pos] + TANGENT + text[pos:]


def instrument(text):
    text = LAW["instrument"](text)
    pos = text.index("  probe::LawTrial trial")
    return text[:pos] + LAW_BEGIN + text[pos:]


def build(args, folder):
    source = BASE["STATE"]
    a = source.index("        auto* ext =")
    b = source.index("    }\n    auto local =", a)
    state = LAW["STATE"] + NET["STATE"] + source[:a] + NET["READ"] + source[b:] + STATE
    LAW["EXTEND"]["build"](args, folder, state=state, counters=30 + len(EXTRA),
                           save=LAW["SAVE"] + BASE["SAVE"], retry=BASE["RETRY"],
                           initialize=BEFORE, equations=EQUATIONS, finish=FINISH, solver=solver,
                           drop="        probe::nativeDrop = probe::xyz(sPnt);\n",
                           extra_sources=[("SmFilletExecutive.cpp", LAW["DIGEST"], instrument),
                                          ("SmOffsetSurface.cpp", NET["DIGEST"], NET["instrument"])])


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("source", "archive", "reference", "glm", "kernel", "output"):
        parser.add_argument(name, type=Path)
    parser.add_argument("--all", action="store_true")
    parser.set_defaults(rational=False)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as tmp:
        build(args, Path(tmp))
        LAW["EXTEND"]["SEED"]["check"](args, Path(tmp), EXTRA)
