"""Predict planar TestPoint decisions and snap from selected markers before the native test."""

import argparse
import csv
from pathlib import Path
import runpy
import tempfile

HERE = Path(__file__).resolve().parent
STRIDE = runpy.run_path(str(HERE / "variable-stride.py"))
NEXT = STRIDE["NEXT"]
BASE = NEXT["BASE"]
EXTRA = STRIDE["EXTRA"] + (
    "tests", "continue", "through", "start", "close", "end", "extension", "boundary",
    "marker_calls", "space", "first_uv", "second_uv", "projection_miss", "distance",
    "direction", "interior", "decision_errors", "marker_sequence_errors", "marker_branch_errors",
    "marker_parameter_errors", "marker_distance_errors", "replacement_errors", "untracked_tests",
    "with_starts", "with_first", "with_end", "with_through", "with_extension", "outside_variable", "untracked_variable")
STATE = STRIDE["STATE"] + r"""
#include "solid/blend/variable-stop.h"
namespace probe {
inline bool testing;
inline std::vector<MarkerMatch> tests;
inline unsigned compared;
inline std::optional<VariableMarker> selected;
inline bool replaced;
inline VariableMarker marker(auto& point) {
    return {xyz(point.CrvPos()),xyz(point.CrvDeriv()),{uv(point.UVPos(0)),uv(point.UVPos(1))},
            point.m_adUserDoubles[0]};
}
inline void compareMarker(int branch,double t=0.,double distance=0.) {
    if (!testing) return;
    ++counts[160];
    ++counts[161+branch];
    if (compared>=tests.size()) {
        ++counts[169];
        return;
    }
    const auto& test=tests[compared++];
    counts[170] += int(test.test_)!=branch;
    if (branch>=4) {
        counts[171] += different(t,test.parameter_);
        counts[172] += different(distance,test.distance_);
    }
}
}
"""
BEGIN = r"""
  const bool tracked = probe::activeIntersector==this;
  bool expectedDone=false;
  if (tracked) {
      using namespace probe;
      ++counts[152];
      testing=true;
      compared=0;
      tests.clear();
      selected.reset();
      replaced=false;
      SmTsectPnt *storage[50], *initial[20];
      SmTArray<SmTsectPnt*> through(50,storage), starts(20,initial);
      m_vThroughPoints.GetAllNodes(through);
      m_vStartPoints.GetAllNodes(starts);
      auto* last=m_vCurvePoints.GetLastNode();
      std::vector<VariableStart> candidates;
      for (ULONG i=0;i<starts.GetSize();++i) {
          auto& p=*starts[i];
          bool tangent=false;
          if (p.PointType()==SM_IP_CROSSING) {
              for (int j=0;j<2;++j) {
                  const auto u=p.UParamType(j),v=p.VParamType(j);
                  tangent |= (u==SM_EP_START || u==SM_EP_END) && v==SM_EP_INSIDE && SM_IS_ZERO(p.UVDeriv(j).x);
                  tangent |= (v==SM_EP_START || v==SM_EP_END) && u==SM_EP_INSIDE && SM_IS_ZERO(p.UVDeriv(j).y);
              }
          }
          candidates.push_back({marker(p),tangent});
      }
      VariableLimits limits{};
      limits.starts_=candidates;
      limits.atFirst_=last==m_vCurvePoints.GetFirstNode();
      limits.atStart_=last==m_pStartPoint;
      limits.canClose_=m_pStartPoint && !limits.atStart_ &&
                       m_vCurvePoints.GetPrevNode(last)!=m_pStartPoint;
      VariableMarker first, end, ordered;
      if (m_pStartPoint) {
          first=marker(*m_pStartPoint);
          limits.first_=&first;
      }
      if (m_pEndPoint) {
          end=marker(*m_pEndPoint);
          limits.end_=&end;
      }
      if (through.GetSize()) {
          ordered=marker(*through[0]);
          limits.through_=&ordered;
      }
      if (m_bDoingExtensionClipping && m_dLastThroughParmeter!=0.)
          limits.extensionEnd_=m_dLastThroughParmeter+m_dExtensionDistance;
      counts[175] += !candidates.empty();
      counts[176] += !!limits.first_;
      counts[177] += !!limits.end_;
      counts[178] += !!limits.through_;
      counts[179] += limits.extensionEnd_.has_value();
      const auto decision=TestVariablePoint(origin,target,limits,m_dThisApproxTol3d,
          [](const auto&,const MarkerMatch& test){ tests.push_back(test); });
      if (!decision) fail("invalid marker inputs");
      ++counts[153+int(decision->event_)];
      expectedDone=decision->done_;
      if (decision->marker_) {
          selected=*decision->marker_;
          counts[146] += !stride.Snap(*retained,origin,target,selected->uv_,selected->spine_,
                                      throughNext && decision->event_==VariableEvent::THROUGH);
          target=stride.current_;
      }
  } else {
      ++probe::counts[174];
      auto* intersector=dynamic_cast<SmFilletIntersector*>(this);
      bool variable=intersector && intersector->GetFilletSolver()->GetSolverType()==SM_FS_VARIABLE_RADIUS;
      ++probe::counts[variable ? 181 : 180];
  }
  const auto nativeTest=[&]() -> SmStatus {
"""
END = r"""
  };
  const auto status=nativeTest();
  if (tracked) {
      using namespace probe;
      testing=false;
      counts[168] += status!=SM_SUCCESS || !!rbDone!=expectedDone;
      counts[169] += compared!=tests.size();
      counts[173] += replaced!=selected.has_value();
  }
  return status;
"""


def instrument(text):
    text = STRIDE["instrument"](text)
    anchor = "      before.parameter_=rTsectPnt.m_dCurveParameter;"
    return text.replace(anchor, anchor + "\n      before.angle_=rTsectPnt.m_dTangentPlaneAngleRad;")


def schedule(text):
    text = STRIDE["schedule"](text).replace(
        "#include <SmFilletExecutive.h>", "#include <SmFilletExecutive.h>\n#include <SmFilletIntersector.h>")
    a = text.index("      counts[146] += !stride.Snap")
    b = text.index("      target=stride.current_;", a) + len("      target=stride.current_;")
    text = text[:a] + """
      replaced=true;
      const auto candidate=marker(*pNewTSP);
      counts[173] += !selected || candidate.uv_!=selected->uv_ || candidate.spine_!=selected->spine_;
""" + text[b:]
    a = text.index("#ifdef SM_DEBUG_CODE", text.index("SmStatus SmSurfaceIntersector::TestPoint"))
    b = text.index("} // end SmSurfaceIntersector::TestPoint", a)
    text = text[:a] + BEGIN + text[a:b] + END + text[b:]
    a = text.index("static SmBoolean sm_IsPointOnCurve")
    b = text.index("} // end sm_IsPointOnCurve", a)
    body = text[a:b]
    for marker, branch in (("if ( s3DBox.AreDisjoint", "0"), ("if ( ! sUVBox.ContainsPoint3d", "1+lSurf")):
        pos = body.index("return FALSE;", body.index(marker))
        body = body[:pos] + "probe::compareMarker(" + branch + "); " + body[pos:]
    for marker, branch in (("if ( crPointToTest.CrvDeriv().Dot", "5"),
                           ("if ( dDist <= cbiDistLimit )", "6")):
        pos = body.index("return TRUE;", body.index(marker))
        body = body[:pos] + "probe::compareMarker(" + branch + ",sSol.m_vStart[0],dDist); " + body[pos:]
    pos = body.index("return FALSE;", body.index("if ( dDist <= cbiDistLimit )"))
    body = body[:pos] + "probe::compareMarker(4,dT,dDist); " + body[pos:]
    pos = body.rindex("  return FALSE;")
    body = body[:pos] + """
  if (bSuccess) probe::compareMarker(4,sSol.m_vStart[0],sSol.m_vStart.m_dSolutionValue);
  else probe::compareMarker(3);
""" + body[pos:]
    return text[:a] + body + text[b:]


def build(args, folder):
    BASE["build"](args, folder, state_code=STATE, fields=EXTRA, transform=NEXT["CROSS"]["solver"],
                  extra_sources=[("SmFilletIntersector.cpp", NEXT["DIGEST"], instrument),
                                 ("SmSurfaceIntersector.cpp", STRIDE["SOURCE"], schedule)])


def verify(output):
    """Check per-model event accounting against the preceding probe."""
    STRIDE["verify"](output)
    with output.open() as stream:
        for row in csv.DictReader(stream):
            def total(fields):
                return sum(int(row[k]) for k in fields.split())

            if (int(row["tests"]) != total("continue through start close end extension boundary") or
                    int(row["marker_calls"]) != total("space first_uv second_uv projection_miss distance direction interior") or
                    int(row["untracked_tests"]) != total("outside_variable untracked_variable") or
                    row["untracked_variable"] != row["rejected_restores"] or
                    int(row["snap_calls"]) != total("through start close end")):
                raise ValueError(f"Unexpected marker coverage at {row['seed']}/{row['id']}")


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
        verify(args.output)
