"""Rebuild each regular station before either finite difference probe runs in SMLib."""

import argparse
import csv
from pathlib import Path
import runpy
import tempfile

HERE = Path(__file__).resolve().parent
BASE = runpy.run_path(str(HERE / "variable-boundary.py"))
EXTRA = BASE["EXTRA"] + (
    "stations", "station_missing_errors", "station_position_errors", "station_jet_errors",
    "station_normal_errors", "station_angle_errors", "station_side_errors", "station_probe_errors",
    "station_distance_errors", "station_tangent_errors", "station_velocity_errors", "station_steps",
    "station_retries", "station_blocked", "station_boundaries", "station_fallbacks",
    "station_step_errors", "station_parameter_errors", "station_offset_errors",
    "continued_clips", "continued_fallbacks", "continued_accepts", "continued_status_errors",
    "continued_root_errors", "continued_offset_errors")
STATE = BASE["STATE"] + r"""
#include "solid/blend/variable-crossing.h"
namespace probe {
struct Attempt {
    VariableSolution root;
    bool clipped, blocked, boundary;
    double step;
};
}
"""
BEGIN = r"""
  const bool regular = GetSolverType() == SM_FS_VARIABLE_RADIUS;
  std::array<probe::PlanarSupport,2> chartsBefore;
  std::optional<probe::VariableCrossing> reconstructed;
  std::array<probe::Attempt,3> attempts;
  unsigned recorded = 0, consumed = 0;
  std::optional<double> lastRadius;
  if (regular) {
      probe::captureClip = true;
      probe::clipLaw.reset();
      chartsBefore = {probe::snapshot(GetSurface(0)), probe::snapshot(GetSurface(1))};
  }
  const auto checkAttempt = [&](bool found, bool clipped, bool blocked, double step, auto& point) {
      using namespace probe;
      if (!regular) return;
      ++counts[104];
      counts[106] += blocked;
      counts[107] += clipped && found && !blocked &&
                     consumed < recorded && attempts[consumed].boundary;
      counts[108] += clipped && !blocked && consumed < recorded && !attempts[consumed].boundary;
      if (consumed >= recorded) {
          ++counts[109];
          return;
      }
      const auto& trial = attempts[consumed++];
      counts[109] += found != trial.root.accepted_ || blocked != trial.blocked ||
                     clipped != trial.clipped || different(step,trial.step);
      if (!found || !trial.root.accepted_) return;
      const auto& x = trial.root.parameters_;
      for (int side=0;side<2;++side) {
          const auto q = uv(point.UVPos(side));
          counts[110] += different(x[2*side], q.x) + different(x[2*side+1], q.y);
      }
      counts[110] += different(x[4], point.m_adUserDoubles[0]);
  };
"""
START = r"""
      if (regular) {
          using namespace probe;
          ++counts[93];
          if (!clipLaw) fail("missing station law");
          auto* fs = static_cast<SmVariableRadiusFS*>(this);
          const auto curve = convert(static_cast<const SmBSplineCurve&>(*fs->GetOriginalCurve()));
          VariableIntersection local{curve, {}, std::move(*clipLaw), probe::interval, mapping,
              reverseMap, chartsBefore, {m_dOrientations[0],m_dOrientations[1]}, GetConversionTol()};
          if (extensions.contains(fs)) local.extended_ = extensions.at(fs);
          VariableMarch march{};
          march.rails_[0] = {uv(aUVValues[0]), {}, uv(crUVDomain1.GetMin()), uv(crUVDomain1.GetMax())};
          march.rails_[1] = {uv(aUVValues[1]), {}, uv(crUVDomain2.GetMin()), uv(crUVDomain2.GetMax())};
          march.step_ = 1.e-5;
          march.extension_ = GetExtensionFactor();
          march.tolerance_ = m_dThisApproxTol3d;
          reconstructed = EvaluateVariableCrossing(local, march, rTsectPnt.m_adUserDoubles[0],
              dCurveTraceDirection, [&](const auto& root,const auto& guess,bool hit,double step) {
                  if (recorded >= attempts.size()) fail("unexpected probe");
                  attempts[recorded++] = {root, guess.support_.has_value(), guess.blocked_, hit, step};
              });
          lastRadius = local.radius_;
      }
"""
CHECK = r"""
      if (regular) {
          using namespace probe;
          counts[109] += recorded != consumed;
          counts[94] += !reconstructed;
          if (reconstructed) {
              const auto& actual = *reconstructed;
              counts[99] += actual.forward_.has_value() != !!bFoundForw ||
                            actual.backward_.has_value() != !!bFoundBack;
              counts[101] += different(actual.distance_, dStep);
              counts[98] += different(actual.angle_, rTsectPnt.m_dTangentPlaneAngleRad);
              for (int i=0;i<3;++i) {
                  counts[95] += different(actual.supports_[0].point_[i], xyz(rTsectPnt.CrvPos())[i]);
                  counts[102] += different(actual.tangent_[i], xyz(rTsectPnt.CrvDeriv())[i]);
                  if (actual.forward_ && bFoundForw)
                      counts[100] += different((*actual.forward_)[i], xyz(sStepPtForw)[i]);
                  if (actual.backward_ && bFoundBack)
                      counts[100] += different((*actual.backward_)[i], xyz(sStepPtBack)[i]);
                  for (int j=0;j<2;++j) {
                      const auto& jet=actual.supports_[j];
                      counts[95] += different(jet.point_[i], xyz(rTsectPnt.SrfPos(j))[i]);
                      counts[96] += different(jet.du_[i], xyz(rTsectPnt.SrfDu(j))[i])
                                  + different(jet.dv_[i], xyz(rTsectPnt.SrfDv(j))[i]);
                      counts[97] += different(jet.normal_[i], xyz(rTsectPnt.SrfNorm(j))[i]);
                  }
              }
              for (int j=0;j<2;++j)
                  counts[111] += !lastRadius ||
                      different(*lastRadius*m_dOrientations[j], GetSurface(j)->GetOffsetDistance());
          }
      }
"""
END = r"""
  if (reconstructed) {
      for (int j=0;j<2;++j) {
          const auto q=probe::uv(rTsectPnt.UVDeriv(j));
          for (int i=0;i<2;++i)
              probe::counts[103] += probe::different(reconstructed->rates_[j][i],q[i]);
      }
  }
"""


CONTINUE = r"""
                  auto sequence = local;
                  if (extensions.contains(pVarRadFS))
                      sequence.extended_ = extensions.at(pVarRadFS);
                  const VariableMarch input{{rail(*pCurrentPoint,sUVDomains[0],0),
                                             rail(*pCurrentPoint,sUVDomains[1],1)},
                      xyz(pCurrentPoint->CrvPos()), xyz(pCurrentPoint->CrvDeriv()), rdStep,
                      GetSurface(0)->GetOffsetDistance(),GetExtensionFactor(),m_dThisApproxTol3d};
                  double distance;
                  continued = input.Step(sequence,pCurrentPoint->m_adUserDoubles[0],distance,
                      [&](const auto&,const auto&,bool hit,double) { direct=hit; });
                  finalRadius = sequence.radius_;
                  ++counts[112];
"""
FALLBACK = r"""
  if (continued && rbClipped && GetSolverType() == SM_FS_VARIABLE_RADIUS) {
      using namespace probe;
      ++counts[113];
      counts[114] += !!bFoundSolution;
      counts[115] += direct || continued->accepted_ != !!bFoundSolution;
      for (int i=0;i<5;++i)
          counts[116] += different(continued->parameters_[i],sSolutionVector[i]);
      for (int i=0;i<2;++i)
          counts[117] += !finalRadius ||
              different(*finalRadius*m_dOrientations[i],GetSurface(i)->GetOffsetDistance());
  }
"""


def solver(text):
    text = BASE["solver"](text)
    start = text.index("SmStatus SmFilletSolver::StepSolve")
    for anchor, code in (
            ("  // init output", """
  std::optional<probe::VariableSolution> continued;
  std::optional<double> finalRadius;
  bool direct = false;
"""),
            ("                  boundary = IntersectVariableBoundary", CONTINUE),
            ("              ++probe::counts[80]", """
              probe::counts[115] += !continued || direct != !!rbFoundGoodPoint;
"""),
            ("  // when a solution was found - set output", FALLBACK)):
        pos = text.index(anchor, start)
        text = text[:pos] + code + text[pos:]
    start = text.index("SmStatus SmFilletSolver::ComputePointValues")
    for anchor, code in (("  SER(ComputeSurfaceValues", BEGIN),
                         ("      SmTsectPnt sStepForw;", START),
                         ("      // In the tangent case", CHECK),
                         ("  return SM_SUCCESS;\n\n} // end SmFilletSolver::ComputePointValues", END)):
        pos = text.index(anchor, start)
        text = text[:pos] + code + text[pos:]
    for i, name in enumerate(("Forw", "Forw", "Back")):
        pos = text.index("\n", text.index(f"bBoundaryHit, sStep{name}", start))
        code = f"\n      checkAttempt(!!bFound{name}, !!bClipped, !!bBoundaryHit, dStep, sStep{name});\n"
        if i == 1:
            code += "      if (regular) ++probe::counts[105];\n"
        text = text[:pos] + code + text[pos:]
        start = pos + len(code)
    return text


def build(args, folder):
    BASE["build"](args, folder, state_code=STATE, fields=EXTRA, transform=solver)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("source", "archive", "reference", "glm", "kernel", "output"):
        parser.add_argument(name, type=Path)
    parser.add_argument("--all", action="store_true")
    parser.set_defaults(rational=False)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as tmp:
        build(args, Path(tmp))
        BASE["LAW"]["EXTEND"]["SEED"]["check"](args, Path(tmp), EXTRA)
        BASE["verify"](args.output)
        with args.output.open() as stream:
            for row in csv.DictReader(stream):
                if (row["stations"] != row["derivatives"] or
                        int(row["station_steps"]) != 2*int(row["stations"]) + int(row["station_retries"]) or
                        row["continued_clips"] != row["clip_calls"] or
                        int(row["continued_fallbacks"]) != int(row["clip_calls"]) - int(row["clip_hits"])):
                    raise ValueError(f"Incomplete station coverage at {row['seed']} {row['id']}")
