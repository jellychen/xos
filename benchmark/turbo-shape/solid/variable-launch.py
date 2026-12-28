"""Trace from raw DoPointIntersection contacts, without native marker or direction results."""

import argparse
import csv
from pathlib import Path
import runpy
import tempfile

HERE = Path(__file__).resolve().parent
ROUTE = runpy.run_path(str(HERE / "variable-route.py"))
NEXT = ROUTE["NEXT"]
BASE = ROUTE["BASE"]
EXTRA = ROUTE["EXTRA"] + (
    "launches", "constraints", "initial_reversed", "boundary_reversed", "end_markers",
    "through_markers", "launch_input_errors", "launch_failure_errors", "launch_direction_errors",
    "launch_center_errors", "launch_tangent_errors", "launch_uv_errors", "launch_rate_errors",
    "launch_spine_errors", "launch_angle_errors", "launch_offset_errors", "launch_marker_errors",
    "launch_flag_errors", "launch_remaining_errors")
STATE = ROUTE["STATE"].replace('#include "solid/blend/variable-profiles.h"', r"""
#include "solid/blend/variable-profiles.h"
#include "solid/blend/variable-launch.h"
""").replace("    bool extend, started", r"""
    std::vector<VariableConstraint> input;
    std::optional<glm::dvec3> request;
    bool after=false, prepared=false;
    std::optional<VariableLaunch> launch;
    std::optional<Curve> original;
    std::optional<VariableIntersection> local;
    bool extend, started""").replace("        route=previous;", """
        counts[273]+=prepared!=started;
        route=previous;""").replace(
    "bool both=extend && orientation==seed.direction_;", "bool both=launch->extendBefore_;")


PREPARE = r"""
  if (probe::route && !probe::route->prepared &&
      m_rFilletSolver.GetSolverType()==SM_FS_VARIABLE_RADIUS) {
      using namespace probe;
      auto& target=*route;
      target.prepared=true;
      ++counts[255];
      counts[256]+=target.input.size();
      auto& fs=static_cast<SmVariableRadiusFS&>(m_rFilletSolver);
      auto* law=static_cast<SmBSplineFilletLaw*>(fs.GetFilletLaw());
      if(!target.request || !laws.contains(law) || target.input.size()<2) {
          ++counts[261];
      } else {
          target.original=convert(static_cast<const SmBSplineCurve&>(*fs.GetOriginalCurve()));
          const auto range=fs.GetFilletLawInterval(), map=law->GetEdgeMap();
          target.local.emplace(VariableIntersection{*target.original,{},laws.at(law),
              {range.GetMin(),range.GetMax()},{map.GetMin(),map.GetMax()},!!fs.GetFilletLawOrientation(),
              {snapshot(fs.GetSurface(0)),snapshot(fs.GetSurface(1))},
              {fs.GetOrientation(0),fs.GetOrientation(1)},fs.GetConversionTol()});
          auto& chain=*target.local;
          if(extensions.contains(&fs)) chain.extended_=extensions.at(&fs);
          VariableMarch march{};
          march.extension_=fs.GetExtensionFactor();
          march.tolerance_=fs.GetThisApproxTol3d();
          for(unsigned j=0;j<2;++j){
              march.rails_[j].low_=uv(m_vUVDomain[j].GetMin());
              march.rails_[j].high_=uv(m_vUVDomain[j].GetMax());
          }
          target.launch=PrepareVariableLaunch(chain,march,target.input,*target.request,
              m_dThisApproxTol3d,m_dThisAngTolRad,target.extend,target.after);
          if(!target.launch) ++counts[262];
      }
  }
"""
COMPARE = r"""
          if(!route) ++counts[224];
          else if(route->launch && !route->started){
              auto& launch=*route->launch;
              const auto& seed=launch.seed_;
              const auto& c=seed.current_;
              const auto& m=c.march_;
              counts[257]+=route->orientation<0.;
              counts[258]+=launch.reversedAtBoundary_;
              counts[259]+=launch.end_.has_value();
              counts[260]+=launch.through_.size();
              counts[263]+=seed.direction_!=stride.direction_ ||
                           launch.reversedAtBoundary_!=(route->orientation!=stride.direction_);
              for(int i=0;i<3;++i){
                  counts[264]+=different(m.center_[i],before.march_.center_[i]);
                  counts[265]+=different(m.tangent_[i],before.march_.tangent_[i]);
              }
              for(int j=0;j<2;++j)for(int i=0;i<2;++i){
                  counts[266]+=different(m.rails_[j].point_[i],before.march_.rails_[j].point_[i]);
                  counts[267]+=different(m.rails_[j].rate_[i],before.march_.rails_[j].rate_[i]);
              }
              counts[268]+=different(c.spine_,before.spine_);
              counts[269]+=different(c.angle_,before.angle_);
              counts[270]+=different(m.offset_,before.march_.offset_);
              const auto mismatch=[](const VariableMarker& a,const VariableMarker& b){
                  return a.center_!=b.center_ || a.tangent_!=b.tangent_ ||
                         a.uv_!=b.uv_ || a.spine_!=b.spine_;
              };
              counts[271]+=launch.end_.has_value()!=(path.end_!=nullptr) ||
                  launch.through_.size()!=path.through_.size();
              if(launch.end_ && path.end_) counts[271]+=mismatch(*launch.end_,*path.end_);
              for(size_t j=0;j<std::min(launch.through_.size(),path.through_.size());++j)
                  counts[271]+=mismatch(launch.through_[j],path.through_[j]);
              counts[272]+=!path.atFirst_ || path.extension_.has_value() || stride.through_ ||
                  launch.extendBefore_!=(route->extend && route->orientation==stride.direction_);
              route->generate(*route->local,seed,launch.Path());
          }
"""


def instrument(text):
    text = ROUTE["instrument"](text)
    pos = text.index("{", text.index("SmStatus SmFilletIntersector::ComputePointValues")) + 1
    text = text[:pos] + PREPARE + text[pos:]
    return text.replace("          if (route) route->generate(*retained,stride,path);\n"
                        "          else ++counts[224];", COMPARE)


def schedule(text):
    text = ROUTE["schedule"](text)
    anchor = "  probe::Route scope(bExtendBeforeStart);"
    return text.replace(anchor, anchor + """
  scope.after=bExtendAfterEnd;
  if (pOptStartDirection) {
      scope.request=probe::xyz(*pOptStartDirection);
      for(ULONG j=0;j<crTsectPoints.GetSize();++j){
          auto& p=*crTsectPoints[j];
          scope.input.push_back({{probe::uv(p.UVPos(0)),probe::uv(p.UVPos(1))},p.m_adUserDoubles[0]});
      }
  }
""")


def build(args, folder):
    BASE["build"](args, folder, state_code=STATE, fields=EXTRA, transform=NEXT["CROSS"]["solver"],
                  extra_sources=[("SmFilletIntersector.cpp", NEXT["DIGEST"], instrument),
                                 ("SmSurfaceIntersector.cpp", ROUTE["WALK"]["MARK"]["STRIDE"]["SOURCE"], schedule)])


def verify(output):
    """Require complete launches and every downstream profile of the directed baseline."""
    ROUTE["verify"](output)
    with (HERE / "variable-route.csv").open() as stream:
        baseline = {(r["seed"], r["id"]): r for r in csv.DictReader(stream)}
    with output.open() as stream:
        for row in csv.DictReader(stream):
            key = row["seed"], row["id"]
            n = {k: int(v) for k, v in row.items() if k != "seed"}
            if (any(row[k] != v for k, v in baseline[key].items()) or
                    n["launches"] != n["routes"] or n["initial_reversed"] != n["launches"] or
                    n["boundary_reversed"] or n["constraints"] != 2 * n["launches"] or
                    n["end_markers"] != n["end"] or n["through_markers"] != n["through"] or
                    n["end_markers"] + n["through_markers"] != n["launches"]):
                raise ValueError(f"Unexpected launch coverage at {key}")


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
