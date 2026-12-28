"""Compare planar ComputeNextPoint calls including acceptance and unoffset rail deviations."""

import argparse
import csv
from pathlib import Path
import runpy
import tempfile

HERE = Path(__file__).resolve().parent
CROSS = runpy.run_path(str(HERE / "variable-crossing.py"))
BASE = CROSS["BASE"]
DIGEST = "9b153f0a94260dbb2ff927988351a7892f367b39d3be066671a1517ab99549d0"
EXTRA = CROSS["EXTRA"] + (
    "next_calls", "next_accepted", "next_through", "next_adjusted", "next_solved",
    "next_evaluated", "next_missing_errors", "next_status_errors", "next_step_errors",
    "next_root_errors", "next_center_errors", "next_tangent_errors", "next_rate_errors",
    "next_angle_errors", "next_deviation_errors", "next_offset_errors", "next_prior_errors")
STATE = CROSS["STATE"] + r"""
#include "solid/blend/variable-next.h"
"""
START = r"""
  const bool check = m_rFilletSolver.GetSolverType()==SM_FS_VARIABLE_RADIUS &&
                     rTsectPnt.m_ePointType==SM_IP_CROSSING;
  std::optional<probe::VariableAdvance> localNext;
  probe::VariableCursor before{};
  std::optional<double> activeRadius;
  bool reached=false, evaluated=false, adjusted=false;
  if (check) {
      using namespace probe;
      ++counts[118];
      counts[120] += !!m_bClippedByThroughPoint;
      auto& fs=static_cast<SmVariableRadiusFS&>(m_rFilletSolver);
      const auto curve=convert(static_cast<const SmBSplineCurve&>(*fs.GetOriginalCurve()));
      auto* law=static_cast<SmBSplineFilletLaw*>(fs.GetFilletLaw());
      const auto range=fs.GetFilletLawInterval(), map=law->GetEdgeMap();
      VariableIntersection local{curve,{},laws.at(law),{range.GetMin(),range.GetMax()},
          {map.GetMin(),map.GetMax()},!!fs.GetFilletLawOrientation(),
          {snapshot(fs.GetSurface(0)),snapshot(fs.GetSurface(1))},
          {fs.GetOrientation(0),fs.GetOrientation(1)},fs.GetConversionTol()};
      if (extensions.contains(&fs)) local.extended_=extensions.at(&fs);
      before.march_={{rail(rTsectPnt,m_vUVDomain[0],0),rail(rTsectPnt,m_vUVDomain[1],1)},
          xyz(rTsectPnt.CrvPos()),xyz(rTsectPnt.CrvDeriv()),dStepSize,
          fs.GetSurface(0)->GetOffsetDistance(),fs.GetExtensionFactor(),fs.GetThisApproxTol3d()};
      before.spine_=rTsectPnt.m_adUserDoubles[0];
      before.parameter_=rTsectPnt.m_dCurveParameter;
      localNext=NextVariablePoint(local,before,m_dCurveTraceDirection,m_dThisAngTolRad,
                                  m_dThisApproxTol3d,!!m_bClippedByThroughPoint);
      activeRadius=local.radius_;
  }
  const auto reference = [&]() -> SmStatus {
"""
END = r"""
  };
  const auto status=reference();
  if (check) {
      using namespace probe;
      counts[119] += !!rbFoundGoodPoint;
      counts[121] += adjusted;
      counts[122] += reached;
      counts[123] += evaluated;
      counts[124] += !localNext || status!=SM_SUCCESS;
      if (localNext) {
          const auto& value=*localNext;
          const auto& cursor=value.next_;
          const auto& march=cursor.march_;
          counts[125] += value.accepted_!=!!rbFoundGoodPoint || value.solved_!=reached ||
              value.evaluated_!=evaluated || value.blocked_!=!!rbBoundaryHit ||
              value.clipped_!=!!rbClipped || value.adjusted_!=adjusted;
          counts[126] += different(value.distance_,dStepSize);
          if (reached) {
              counts[127] += different(cursor.spine_,rNextTSP.m_adUserDoubles[0]);
              for (int j=0;j<2;++j)
                  for (int k=0;k<2;++k)
                      counts[127] += different(march.rails_[j].point_[k],uv(rNextTSP.UVPos(j))[k]);
          }
          if (evaluated) {
              for (int k=0;k<3;++k) {
                  counts[128] += different(march.center_[k],xyz(rNextTSP.CrvPos())[k]);
                  counts[129] += different(march.tangent_[k],xyz(rNextTSP.CrvDeriv())[k]);
                  counts[134] += different(before.march_.tangent_[k],xyz(rTsectPnt.CrvDeriv())[k]);
              }
              for (int j=0;j<2;++j) {
                  counts[133] += !activeRadius || different(*activeRadius*m_rFilletSolver.GetOrientation(j),
                      m_rFilletSolver.GetSurface(j)->GetOffsetDistance());
                  for (int k=0;k<2;++k) {
                      counts[130] += different(march.rails_[j].rate_[k],uv(rNextTSP.UVDeriv(j))[k]);
                      counts[134] += different(before.march_.rails_[j].rate_[k],uv(rTsectPnt.UVDeriv(j))[k]);
                  }
              }
              counts[131] += different(value.angle_,rdAngleFoundRad);
          }
          if (rbFoundGoodPoint) {
              counts[126] += different(cursor.parameter_,rNextTSP.m_dCurveParameter);
              counts[132] += different(value.deviation_,rdDeviationFound);
          }
      }
  }
  return status;
"""


def instrument(text):
    a = text.index("  // init output", text.index("SmStatus SmFilletIntersector::ComputeNextPoint"))
    b = text.index("} // end SmFilletIntersector::ComputeNextPoint", a)
    body = text[a:b]
    for marker, code in (("  SmPoint2d sUVs[2];", "  reached=true;\n"),
                         ("  SER(rTsectPnt.CrvDeriv().AngleBetween", "  evaluated=true;\n"),
                         ("  SmHermiteCurve sUVCrv0", "  adjusted=!!bAdjustDerivatives;\n")):
        pos = body.index(marker)
        body = body[:pos] + code + body[pos:]
    return text[:a].replace("#include <SmFilletExecutive.h>", "#include <SmFilletExecutive.h>\n#include <SmFilletStandardSolver.h>") + START + body + END + text[b:]


def build(args, folder):
    BASE["build"](args, folder, state_code=STATE, fields=EXTRA, transform=CROSS["solver"],
                  extra_sources=[("SmFilletIntersector.cpp", DIGEST, instrument)])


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
