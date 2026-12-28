"""Generate a complete open trace at entry, then compare every appended native station."""

import argparse
import csv
from pathlib import Path
import runpy
import tempfile

HERE = Path(__file__).resolve().parent
MARK = runpy.run_path(str(HERE / "variable-marker.py"))
NEXT = MARK["NEXT"]
BASE = NEXT["BASE"]
# Native append calls after a failed restore, including the rejected candidate.
NATIVE_ONLY = {("0x5EED031", "228"): 1, ("0x5EED031", "501"): 1, ("0x5EED031", "746"): 1,
               ("0x5EED032", "310"): 23, ("0x5EED032", "446"): 1}
EXTRA = MARK["EXTRA"] + (
    "walks", "walk_end", "walk_boundary", "walk_extension", "walk_exhausted",
    "walk_rejected", "walk_failed_errors", "walk_cancel_errors", "walk_stations", "walk_compared",
    "walk_after_reject", "walk_size_errors", "walk_position_errors", "walk_tangent_errors",
    "walk_uv_errors", "walk_velocity_errors", "walk_law_errors", "walk_parameter_errors",
    "walk_angle_errors", "walk_inputs_errors", "walk_native", "walk_limit", "native_limit", "limit_errors")
STATE = MARK["STATE"] + r"""
#include "solid/blend/variable-walk.h"
namespace probe {
struct IndependentWalk {
    std::vector<VariableCursor> stations;
    VariableFinish finish;
    size_t index=0;
    bool limit=false;

    void append(auto& point) {
        ++counts[202];
        if (index>=stations.size()) {
            if (finish==VariableFinish::REJECTED) ++counts[192];
            else ++counts[193];
            return;
        }
        ++counts[191];
        const auto& cursor=stations[index++];
        const auto& m=cursor.march_;
        for (int i=0;i<3;++i) {
            counts[194]+=different(m.center_[i],xyz(point.CrvPos())[i]);
            counts[195]+=different(m.tangent_[i],xyz(point.CrvDeriv())[i]);
        }
        for (int j=0;j<2;++j) {
            const auto& q=m.rails_[j];
            for (int i=0;i<2;++i) {
                counts[196]+=different(q.point_[i],uv(point.UVPos(j))[i]);
                counts[197]+=different(q.rate_[i],uv(point.UVDeriv(j))[i]);
            }
        }
        counts[198]+=different(cursor.spine_,point.m_adUserDoubles[0]);
        counts[199]+=different(cursor.parameter_,point.m_dCurveParameter);
        counts[200]+=different(cursor.angle_,point.m_dTangentPlaneAngleRad);
    }
};
inline IndependentWalk* walk=nullptr;
struct WalkScope {
    IndependentWalk data;
    IndependentWalk* previous=walk;
    WalkScope(){walk=nullptr;}
    ~WalkScope(){
        if (walk==&data) counts[193]+=data.index!=data.stations.size();
        if (walk==&data) counts[205]+=data.limit!=(data.finish==VariableFinish::LIMIT);
        walk=previous;
    }
};
inline IndependentWalk* upcoming=nullptr;
}
"""
GENERATE = r"""
          if (!upcoming) fail("trace missing outer scope");
          walk=upcoming;
          ++counts[182];
          SmTsectPnt* buffer[50];
          SmTArray<SmTsectPnt*> points(50,buffer);
          m_vThroughPoints.GetAllNodes(points);
          std::vector<VariableMarker> ordered;
          for (ULONG i=0;i<points.GetSize();++i)
              ordered.push_back(marker(*points[i]));
          VariableMarker end;
          VariablePath path{ordered};
          if (m_pEndPoint) {
              end=marker(*m_pEndPoint);
              path.end_=&end;
          }
          path.atFirst_=m_vCurvePoints.GetFirstNode()==m_vCurvePoints.GetLastNode();
          if (m_bDoingExtensionClipping) path.extension_=m_dExtensionDistance;
          path.lastThrough_=m_dLastThroughParmeter;
          counts[201]+=m_pStartPoint!=nullptr || m_vStartPoints.GetFirstNode()!=nullptr;
          auto independent=*retained;
          auto search=stride;
          walk->finish=WalkVariablePath(independent,search,path,[&](const auto& p){
              walk->stations.push_back(p);
          });
          if (walk->finish==VariableFinish::LIMIT) ++counts[203];
          else if (walk->finish==VariableFinish::CANCELLED) ++counts[189];
          else ++counts[183+int(walk->finish)];
          counts[190]+=walk->stations.size();
"""


def instrument(text):
    text = MARK["instrument"](text)
    pos = text.index("          newTrace=false;")
    return text[:pos] + GENERATE + text[pos:]


def schedule(text):
    text = MARK["schedule"](text)
    pos = text.index("  m_vCurvePoints.Append(&rNextTSP);", text.index("SmStatus SmSurfaceIntersector::AddPointToCurve"))
    text = text[:pos] + "  if (probe::walk) probe::walk->append(rNextTSP);\n" + text[pos:]
    pos = text.index("{", text.index("SmSurfaceIntersector::TraceCurve\n  (SmTsectPnt")) + 1
    text = text[:pos] + "\n  probe::WalkScope localWalk;\n" + text[pos:]
    pos = text.index("case 5000:",pos)+len("case 5000:")
    text = text[:pos] + """
          if (probe::walk) {
              probe::walk->limit=true;
              ++probe::counts[204];
          }
""" + text[pos:]
    pos = text.index("      probe::newTrace = dStepSize == 0.;")
    return text[:pos] + "      probe::upcoming=&localWalk.data;\n" + text[pos:]


def build(args, folder):
    BASE["build"](args, folder, state_code=STATE, fields=EXTRA, transform=NEXT["CROSS"]["solver"],
                  extra_sources=[("SmFilletIntersector.cpp", NEXT["DIGEST"], instrument),
                                 ("SmSurfaceIntersector.cpp", MARK["STRIDE"]["SOURCE"], schedule)])


def verify(output):
    """Check per-model event accounting against the preceding probe."""
    MARK["verify"](output)
    with (HERE / "variable-marker.csv").open() as stream:
        baseline = {(r["seed"], r["id"]): r for r in csv.DictReader(stream)}
    with output.open() as stream:
        for row in csv.DictReader(stream):
            key = row["seed"], row["id"]
            reasons = ("end", "boundary", "extension", "exhausted", "rejected", "limit")
            if (any(row[k] != v for k, v in baseline[key].items()) or
                    row["walks"] != row["trace_starts"] or
                    int(row["walks"]) != sum(int(row["walk_" + k]) for k in reasons) or
                    row["walk_limit"] != row["native_limit"] or
                    row["walk_rejected"] != row["rejected_restores"] or
                    row["walk_stations"] != row["walk_compared"] or
                    int(row["walk_native"]) != int(row["walk_compared"]) + int(row["walk_after_reject"]) or
                    int(row["walk_after_reject"]) != NATIVE_ONLY.get(key, 0)):
                raise ValueError(f"Unexpected independent trace coverage at {key}")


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
