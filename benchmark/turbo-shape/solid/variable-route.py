"""Compare bidirectional traces at FlushCurve through balancing and cubic profile construction."""

import argparse
import csv
from pathlib import Path
import runpy
import tempfile

HERE = Path(__file__).resolve().parent
WALK = runpy.run_path(str(HERE / "variable-walk.py"))
NEXT = WALK["NEXT"]
BASE = WALK["BASE"]
EXTRA = WALK["EXTRA"] + (
    "routes", "both", "route_limit", "route_rejected", "route_failed_errors",
    "route_flush", "route_single", "route_skipped", "route_native", "route_compared",
    "route_size_errors", "route_position_errors", "route_tangent_errors", "route_uv_errors",
    "route_velocity_errors", "route_spine_errors", "route_parameter_errors", "route_angle_errors",
    "route_missing_errors", "route_no_flush",
    "balance_solved", "balance_unsolved", "balance_flush", "balance_skipped", "balance_native",
    "balance_compared", "balance_size_errors", "balance_position_errors", "balance_tangent_errors",
    "balance_uv_errors", "balance_velocity_errors", "balance_spine_errors", "balance_parameter_errors",
    "balance_angle_errors", "balance_status_errors", "balance_inserts", "balance_trim",
    "profiles", "profile_calls", "poles", "profile_knots", "profile_size_errors",
    "center_errors", "chart_errors", "rail_errors", "knot_errors", "mid_failures",
    "mid_fail_index", "mid_fail_status_errors")
STATE = WALK["STATE"] + r"""
#include "solid/blend/variable-profiles.h"
namespace probe {
struct Route;
inline Route* route=nullptr;
struct Route {
    Route* previous=route;
    bool extend, started=false, flushed=false;
    double orientation=0.;
    std::vector<VariableCursor> points, balanced;
    std::optional<VariableProfiles> profiles;
    size_t failedSpan=size_t(-1);
    bool solved=false, compared=false;

    explicit Route(bool before):extend(before){ route=this; }
    ~Route(){
        if (started && !flushed) ++counts[225];
        if(flushed && !points.empty()) counts[240]+=solved!=compared;
        route=previous;
    }

    void generate(VariableIntersection chain, VariableStride seed, VariablePath path) {
        if (started) return;
        started=true;
        ++counts[206];
        bool both=extend && orientation==seed.direction_;
        counts[207]+=both;
        auto result=TraceVariableRoute(chain,seed,path,both,points);
        if(result==VariableFinish::LIMIT) ++counts[208];
        else if(result==VariableFinish::REJECTED) ++counts[209];
        else if(points.empty()) ++counts[210];
        else {
            balanced=points;
            solved=BalanceVariableRoute(chain,balanced,seed.direction_,&failedSpan);
            ++counts[solved?226:227];
            if(solved) {
                profiles=MakeVariableProfiles(chain.charts_,balanced);
                if(profiles) ++counts[243];
                else ++counts[247];
            }
        }
    }

    void profile(const Curve& curve,auto& polygon,auto& knots,unsigned field) {
        ++counts[244];
        const auto poles=curve.Controls();
        const auto values=curve.Space().Knots();
        if(poles.size()!=polygon.GetSize() || values.size()!=3*knots.GetSize()+2){
            ++counts[247];
            return;
        }
        counts[245]+=poles.size();
        counts[246]+=values.size();
        for(size_t i=0;i<poles.size();++i){
            const auto q=xyz(polygon[i]);
            for(int j=0;j<3;++j) counts[field]+=different(poles[i][j],q[j]);
            counts[field]+=different(poles[i].w,1.);
        }
        for(size_t i=0;i<values.size();++i){
            const size_t j=i==0?0:std::min((i-1)/3,size_t(knots.GetSize()-1));
            counts[251]+=different(values[i],knots[j]);
        }
    }
    void compare(auto& native, bool final=false) {
        if(!started) return;
        if(final){
            compared=true;
            ++counts[228];
            if(!solved) {
                ++counts[229];
                return;
            }
            check(native,balanced,16);
            return;
        }
        flushed=true;
        ++counts[211];
        if(native.GetSize()<2) ++counts[212];
        if(points.empty()){
            ++counts[213];
            return;
        }
        check(native,points,0);
    }
    void check(auto& native, const std::vector<VariableCursor>& points, unsigned offset) {
        counts[214+offset]+=native.GetSize();
        if (points.size()!=native.GetSize()){
            ++counts[216+offset];
            return;
        }
        for(size_t k=0;k<points.size();++k) {
            auto& p=*native[k];
            const auto& c=points[k];
            const auto& m=c.march_;
            ++counts[215+offset];
            for (int i=0;i<3;++i) {
                counts[217+offset]+=different(m.center_[i],xyz(p.CrvPos())[i]);
                counts[218+offset]+=different(m.tangent_[i],xyz(p.CrvDeriv())[i]);
            }
            for (int j=0;j<2;++j) {
                const auto& q=m.rails_[j];
                for (int i=0;i<2;++i) {
                    counts[219+offset]+=different(q.point_[i],uv(p.UVPos(j))[i]);
                    counts[220+offset]+=different(q.rate_[i],uv(p.UVDeriv(j))[i]);
                }
            }
            counts[221+offset]+=different(c.spine_,p.m_adUserDoubles[0]);
            counts[222+offset]+=different(c.parameter_,p.m_dCurveParameter);
            counts[223+offset]+=different(c.angle_,p.m_dTangentPlaneAngleRad);
        }
    }
};
}
"""


def instrument(text):
    text = WALK["instrument"](text)
    start = "          auto independent=*retained;"
    text = text.replace(start, """
          if (route) route->generate(*retained,stride,path);
          else ++counts[224];
""" + start)
    text = text.replace("  // set the stored fillet-surface OffsetDistances to 0.0",
                        "  if(probe::route) probe::route->compare(sPnts,true);\n  // set the stored fillet-surface OffsetDistances to 0.0")
    text = text.replace("          sPnts.InsertAt(j+1,pMidPnt);", "          if(probe::route && probe::route->solved) ++probe::counts[241];\n          sPnts.InsertAt(j+1,pMidPnt);")
    text = text.replace("          sPnts[sPnts.GetSize()-2] = pLTSP;", "          if(probe::route && probe::route->solved) ++probe::counts[242];\n          sPnts[sPnts.GetSize()-2] = pLTSP;")
    pos = text.index("  SER(sm_FlushCrv(*m_cpContext, 3, s3DCtrlPts,")
    text = text[:pos] + """
  if (auto* r=probe::route; r && r->profiles) {
      auto& p=*r->profiles;
      r->profile(p.center_,s3DCtrlPts,sKnots,248);
      r->profile(p.uv_[0],sUVCtrlPts0,sKnots,249);
      r->profile(p.uv_[1],sUVCtrlPts1,sKnots,249);
      r->profile(p.rails_[0],s3DCtrlPtsSur1,sKnots,250);
      r->profile(p.rails_[1],s3DCtrlPtsSur2,sKnots,250);
  }
""" + text[pos:]
    pos = text.index("          if(!bFoundSolution)", text.index("sm_FindGuessMidTsectPnt( sPnts"))
    text = text[:pos] + """
          if (!bFoundSolution && probe::route && !probe::route->points.empty()){
              ++probe::counts[252];
              probe::counts[253]+=j;
              probe::counts[254]+=probe::route->solved || probe::route->failedSpan!=j;
          }
""" + text[pos:]
    pos = text.index("  m_vCurvePoints.GetAllNodes(sPnts);", text.index("SmStatus SmFilletIntersector::FlushCurve"))
    pos = text.index("\n", pos)
    return text[:pos] + "\n  if (probe::route) probe::route->compare(sPnts);" + text[pos:]


def schedule(text):
    text = WALK["schedule"](text)
    pos = text.index("{", text.index("SmStatus SmSurfaceIntersector::DoPointIntersection")) + 1
    text = text[:pos] + "\n  probe::Route scope(bExtendBeforeStart);\n" + text[pos:]
    pos = text.index("  if (TraceCurve(*pTSP,s3DCurves)",pos)
    return text[:pos] + "  scope.orientation=m_dCurveTraceDirection;\n" + text[pos:]


def build(args, folder):
    BASE["build"](args, folder, state_code=STATE, fields=EXTRA, transform=NEXT["CROSS"]["solver"],
                  extra_sources=[("SmFilletIntersector.cpp", NEXT["DIGEST"], instrument),
                                 ("SmSurfaceIntersector.cpp", WALK["MARK"]["STRIDE"]["SOURCE"], schedule)])


def verify(output):
    """Enforce per-part accounting from first launch through all five profile polygons."""
    WALK["verify"](output)
    with (HERE / "variable-walk.csv").open() as stream:
        baseline = {(r["seed"], r["id"]): r for r in csv.DictReader(stream)}
    with output.open() as stream:
        for row in csv.DictReader(stream):
            key = row["seed"], row["id"]
            n = {k: int(v) for k, v in row.items() if k != "seed"}
            if (any(n[k] for k in n if k.endswith("_errors")) or
                    any(row[k] != v for k, v in baseline[key].items()) or
                    n["routes"] + n["both"] != n["walks"] or
                    n["route_no_flush"] != n["route_limit"] or
                    n["route_limit"] != n["walk_limit"] or
                    n["route_rejected"] != n["walk_rejected"] or
                    n["route_flush"] + n["route_no_flush"] != n["routes"] or
                    n["route_skipped"] != n["route_rejected"] or n["route_single"] or
                    n["route_compared"] != n["route_native"]):
                raise ValueError(f"Unexpected route coverage at {key}")
            failed = int(key == ("0x5EED031", "356"))
            if (n["balance_unsolved"] != failed or n["mid_failures"] != failed or
                    n["mid_fail_index"] != 0 or
                    n["balance_flush"] + failed != n["route_flush"] or
                    n["balance_skipped"] != n["route_rejected"] or
                    n["balance_solved"] + n["balance_skipped"] != n["balance_flush"] or
                    n["balance_native"] != n["balance_compared"] or
                    (not failed and n["route_native"] + n["balance_inserts"] !=
                     n["balance_native"] + n["balance_trim"])):
                raise ValueError(f"Unexpected balance coverage at {key}")
            if (n["profiles"] != n["balance_solved"] or n["profile_calls"] != 5 * n["profiles"] or
                    n["poles"] != 5 * (3 * n["balance_native"] - 2 * n["profiles"]) or
                    n["profile_knots"] != n["poles"] + 4 * n["profile_calls"]):
                raise ValueError(f"Unexpected profile coverage at {key}")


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
