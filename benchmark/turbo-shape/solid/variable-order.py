"""Independently order unprocessed rail ends and run the planar profile pipeline."""

import argparse
import csv
from pathlib import Path
import runpy
import tempfile

HERE = Path(__file__).resolve().parent
LAUNCH = runpy.run_path(str(HERE / "variable-launch.py"))
ROUTE = LAUNCH["ROUTE"]
NEXT = ROUTE["NEXT"]
BASE = ROUTE["BASE"]
EXTRA = LAUNCH["EXTRA"] + (
    "ordered_edges", "same", "opposite", "mates", "extended_uses", "projections",
    "duplicates", "front_inserts", "order_input_errors", "order_count_errors",
    "cleanup_errors", "drop_errors", "adjustment_errors", "order_index_errors",
    "order_contact_errors", "domain_errors", "direction_errors", "extension_flag_errors",
    "order_missing_errors", "order_side", "changed_coordinates")
STATE = LAUNCH["STATE"] + r"""
#include "solid/blend/variable-order.h"
namespace probe {
struct Ordering;
inline Ordering* ordering=nullptr;
struct Ordering {
    Ordering* previous=ordering;
    bool active, before=false, after=false;
    std::array<VariableRailEnd,4> ends{};
    std::array<VariableConstraint,4> points{};
    glm::dvec3 direction{};
    size_t size=0, projected=0;
    struct Drop {
        VariableConstraint point;
        VariableSeed seed;
        size_t index;
        bool insert;
    };
    std::array<Drop,4> drops{};
    explicit Ordering(bool on):active(on){ordering=this;}
    ~Ordering(){ordering=previous;}

    void capture(size_t i,VariableEnd role,auto* p) {
        auto& end=ends.at(i);
        end.role_=role;
        ++counts[275+int(role)];
        if(role==VariableEnd::MATE || role==VariableEnd::EXTENDED) return;
        auto& v=p->GetTsectPnt();
        end.point_={{uv(v.UVPos(0)),uv(v.UVPos(1))},v.m_adUserDoubles[0]};
        for(auto q:end.point_.uv_)
            counts[294]+=(CleanVariableCoordinate(q.x)!=q.x)+(CleanVariableCoordinate(q.y)!=q.y);
    }

    void predict(const Curve& edge,const VariableTrim& trim,glm::dvec2 range,unsigned side){
        ++counts[274];
        counts[293]+=side;
        counts[282]+=trim.spline_!=range;
        auto jet=VariableSpineJet(edge,range.x);
        if(!jet) fail("invalid edge");
        direction=(*jet)[1];
        projected=0;
        const auto sorted=OrderVariableEnds(trim,side,ends,points,
            [&](const auto& point,const auto& seed,size_t index,bool insert){
                drops.at(projected++)={point,seed,index,insert};
            });
        if(!sorted) fail("projection");
        size=*sorted;
    }
    void compare(size_t j,auto& native,double t,double adjusted,size_t index,bool insert) {
        ++counts[279];
        counts[280]+=!insert;
        counts[281]+=insert && index==0 && j!=0;
        auto& drop=drops.at(j);
        for(int k=0;k<2;++k) counts[284]+=drop.point.uv_[k]!=uv(native.UVPos(k));
        counts[285]+=different(drop.seed.projected_,t);
        counts[286]+=different(drop.seed.parameter_,adjusted);
        counts[287]+=drop.index!=index || drop.insert!=insert;
    }
    void supply(Route& target) {
        counts[283]+=size!=target.input.size();
        for(size_t j=0;j<std::min(size,target.input.size());++j){
            const auto& p=target.input[j];
            counts[288]+=p.uv_!=points[j].uv_ || p.spine_!=points[j].spine_;
        }
        counts[290]+=!target.request || *target.request!=direction;
        counts[291]+=before!=target.extend || after!=target.after;
        target.input.assign(points.begin(),points.begin()+size);
        target.request=direction;
        target.extend=before;
        target.after=after;
    }
};
}
"""


def solver(text):
    text = NEXT["CROSS"]["solver"](text)
    start = text.index("SmStatus SmFilletSolver::CalcFilletGeom()")
    def insert(text, marker, code):
        pos = text.index(marker, start)
        return text[:pos] + code + text[pos:]
    text = insert(text, "  SetExtensionFlags();", """
  probe::Ordering order(GetSolverType()==SM_FS_VARIABLE_RADIUS);
""")
    text = insert(text, "              if (  pFV->GetFilletVertexType() == SM_FV_MATE", """
              if(order.active){
                  using E=probe::VariableEnd;
                  const auto type=pFV->GetFilletVertexType();
                  order.capture(2*lWhichRail+thisEdgeuse,
                      type==SM_FV_MATE?E::MATE:type==SM_FV_RAIL_X_EXTENDED_EDGEUSE?E::EXTENDED:
                      pEU->GetOrientation()==SM_OT_SAME?E::SAME:E::OPPOSITE,pVU);
              }
""")
    text = insert(text, "      if ( bDoSorting )", """
      if(order.active){
          probe::counts[282]+=!bDoSorting || bSplitOriginalFillet || m_vG1Knots.GetSize()!=0;
          auto* line=SM_CAST_PTR(SmLine,pUVCurveFilletedEdge);
          if(!line || !line->IsBounded() || line->GetDim()!=2) probe::fail("expected bounded trim line");
          const auto a=line->GetSTEPInterval(),n=line->GetNaturalInterval();
          const probe::VariableTrim trim{probe::uv(line->GetLinePoint()),probe::uv(line->GetLineVector()),
              line->GetLineScale(),{a.GetMin(),a.GetMax()},{n.GetMin(),n.GetMax()},!!line->GetInsideOut()};
          order.predict(probe::convert(*pEdgeCurve),trim,
                        {sIvl.GetMin(),sIvl.GetMax()},lWhichSurf);
          probe::counts[283]+=order.projected!=sAllTsectPnts.GetSize();
      }
""")
    text = insert(text, "              if (bDoInsertion)", """
              if(order.active)
                  order.compare(j,rTsectPnt,sSolutions[0].m_vStart[0],dT,lIndexOfInsert,bDoInsertion);
""")
    pos = text.index("  // extend ends connected", text.index("void SmFilletSolver::SetExtensionFlags"))
    return text[:pos] + """
  if(probe::ordering && probe::ordering->active){
      probe::ordering->before=!pCorner0->IsBlendingCorner() && !pCorner0->IsDegenerateCorner();
      probe::ordering->after=!pCorner1->IsBlendingCorner() && !pCorner1->IsDegenerateCorner();
  }
""" + text[pos:]


def instrument(text):
    text = LAUNCH["instrument"](text)
    start = "      target.prepared=true;"
    text = text.replace(start, start + """
      if(ordering && ordering->active) ordering->supply(target);
      else ++counts[292];
""")
    a = text.index("          VariableMarch march{};")
    b = text.index("          target.launch=",a)
    return text[:a] + """
          auto march=VariablePlaneDomains(chain.charts_,fs.GetExtensionFactor(),fs.GetThisApproxTol3d());
          for(unsigned j=0;j<2;++j){
              counts[289]+=march.rails_[j].low_!=uv(m_vUVDomain[j].GetMin()) ||
                           march.rails_[j].high_!=uv(m_vUVDomain[j].GetMax());
          }
""" + text[b:]


def build(args, folder):
    BASE["build"](args, folder, state_code=STATE, fields=EXTRA, transform=solver,
                  extra_sources=[("SmFilletIntersector.cpp", NEXT["DIGEST"], instrument),
                                 ("SmSurfaceIntersector.cpp", ROUTE["WALK"]["MARK"]["STRIDE"]["SOURCE"], LAUNCH["schedule"])])


def verify(output):
    """Verify coverage of every candidate use, projection and subsequent launch."""
    LAUNCH["verify"](output)
    with (HERE / "variable-launch.csv").open() as stream:
        baseline = {(r["seed"], r["id"]): r for r in csv.DictReader(stream)}
    with output.open() as stream:
        for row in csv.DictReader(stream):
            key = row["seed"], row["id"]
            n = {k: int(v) for k, v in row.items() if k != "seed"}
            if (any(row[k] != v for k, v in baseline[key].items()) or
                    n["ordered_edges"] != n["launches"] or n["order_side"] or
                    n["same"] + n["opposite"] + n["mates"] + n["extended_uses"] != 4 * n["ordered_edges"] or
                    n["same"] + n["opposite"] != n["projections"] or
                    n["projections"] - n["duplicates"] != n["constraints"]):
                raise ValueError(f"Unexpected order coverage at {key}")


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
