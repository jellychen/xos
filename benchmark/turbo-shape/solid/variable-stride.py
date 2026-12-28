"""Run independent planar searches from trace starts and prescribed through-point inputs."""

import argparse
import csv
from pathlib import Path
import runpy
import tempfile

HERE = Path(__file__).resolve().parent
NEXT = runpy.run_path(str(HERE / "variable-next.py"))
BASE = NEXT["BASE"]
SOURCE = "d0c03778abd0345e0c1fd85950b5034812c17d10e92e63d8628d6e4c2e8679c0"
# Native TraceCurve reaches its final point checks after a rejected restore.
# Values record rejection count, subsequent reference-only trials and attempt index.
REJECTED_RESTORES = {
    ("0x5EED031", "228"): (1, 0, 109),
    ("0x5EED031", "501"): (1, 0, 117),
    ("0x5EED031", "746"): (1, 0, 108),
    ("0x5EED032", "310"): (1, 171, 168),
    ("0x5EED032", "446"): (1, 0, 115),
}
EXTRA = NEXT["EXTRA"] + ("trace_starts", "snap_calls", "retained", "first_trials",
                         "shrinks", "grows", "restores", "stride_errors", "cursor_errors",
                         "retained_offset_errors", "event_errors","snap_errors","snap_parameter_errors","snap_position_errors",
                         "rejected_restores", "shadow_trials", "restore_origin")
STATE = NEXT["STATE"] + r"""
#include "solid/blend/variable-stride.h"
namespace probe {
inline bool newTrace, throughNext, shadow;
inline const void* activeIntersector;
inline VariableCursor origin, target;
inline std::optional<Curve> retainedSpine;
inline std::optional<VariableIntersection> retained;
inline VariableStride stride{};
}
"""
RUN = r"""
      if (newTrace) {
          ++counts[135];

          retained.reset();
          retainedSpine=curve;
          retained.emplace(VariableIntersection{*retainedSpine,std::move(local.extended_),
              std::move(local.law_),local.interval_,local.map_,local.reversed_,local.charts_,
              local.signs_,local.conversion_});
          stride={before,m_dCurveTraceDirection,m_dThisAngTolRad,m_dThisApproxTol3d,
                  !!m_bClippedByThroughPoint};
          stride.current_.march_.step_=0.;
          counts[142] += different(100.*stride.tolerance_,dStepSize);
          newTrace=false;
          shadow=false;
      } else {
          ++counts[137];
          const auto& current=stride.current_;
          counts[142] += different(current.march_.step_,dStepSize);
          counts[143] += current.parameter_!=before.parameter_ || current.spine_!=before.spine_ ||
                         current.march_.center_!=before.march_.center_ ||
                         current.march_.tangent_!=before.march_.tangent_;
          for (int j=0;j<2;++j)
              counts[143] += current.march_.rails_[j].point_!=before.march_.rails_[j].point_ ||
                             current.march_.rails_[j].rate_!=before.march_.rails_[j].rate_;
          counts[144] += different(current.march_.offset_,before.march_.offset_);
          counts[145] += stride.through_!=!!m_bClippedByThroughPoint ||
                         stride.direction_!=m_dCurveTraceDirection;
      }
      if (!retained) fail("missing trace start");
      if (stride.phase_!=VariableSearch::STOP) ++counts[138+int(stride.phase_)];
      before=stride.current_;
      if (before.march_.step_==0.) before.march_.step_=100.*stride.tolerance_;
      origin=before;
      throughNext=stride.phase_==VariableSearch::INITIAL || stride.phase_==VariableSearch::SHRINK;
      const auto phase=stride.phase_;
      counts[150] += shadow;
      localNext=stride.Trial(*retained);
      // TraceCurve continues after a failed restoration. Keep this behavior in the
      // observer only. A production trace must stop with the rejected trial.
      if (phase==VariableSearch::RESTORE && localNext && !localNext->accepted_ &&
          localNext->evaluated_ && stride.phase_==VariableSearch::STOP) {
          ++counts[149];
          counts[151]=counts[118];
          shadow=true;
          stride.current_=localNext->next_;
          stride.current_.parameter_=stride.previous_;
          stride.current_.march_.step_=before.march_.step_;
          stride.through_=false;
          stride.phase_=VariableSearch::INITIAL;
      }
      activeIntersector=nullptr;
      if (localNext && localNext->accepted_) {
          target=localNext->next_;
          activeIntersector=static_cast<SmSurfaceIntersector*>(this);
      }
      activeRadius=retained->radius_;
"""


def instrument(text):
    text = NEXT["instrument"](text)
    a = text.index("      localNext=NextVariablePoint")
    b = text.index("      activeRadius=local.radius_;", a) + len("      activeRadius=local.radius_;")
    first = text.index("      const auto curve=convert(", text.index("  const bool check = m_rFilletSolver"))
    last = text.index("      before.march_=", first)
    run = RUN.replace("          retained.reset();", text[first:last] + "          retained.reset();")
    return text[:first] + text[last:a] + run + text[b:]


def schedule(text):
    marker = "      SER(ComputeStepSize(*pTSP,dStepSize,dStepSize));"
    if text.count(marker) != 1:
        raise ValueError("Unexpected scheduling code")
    pos = text.index("  // get pPrev1/rNextTSP 3DCurve arcLength distance")
    text = text[:pos] + """
  const bool tracking=probe::activeIntersector==&rSI;
  if (tracking) {
      using namespace probe;
      ++counts[136];
      counts[146] += !stride.Snap(*retained,origin,target,
          {uv(pNewTSP->UVPos(0)),uv(pNewTSP->UVPos(1))},pNewTSP->m_adUserDoubles[0],throughNext);
      target=stride.current_;
  }
""" + text[pos:]
    pos = text.index("  // set pNewTSP parameter value",pos)
    text = text[:pos] + """
  if (tracking) {
      using namespace probe;
      counts[147] += different(target.parameter_,rNextTSP.m_dCurveParameter);
      for (int k=0;k<3;++k)
          counts[148] += different(target.march_.center_[k],xyz(rNextTSP.CrvPos())[k])
                        + different(target.march_.tangent_[k],xyz(rNextTSP.CrvDeriv())[k]);
  }
""" + text[pos:]
    return text.replace(marker, """
      probe::newTrace = dStepSize == 0.;
      probe::activeIntersector=nullptr;
""" + marker)


def build(args, folder):
    BASE["build"](args, folder, state_code=STATE, fields=EXTRA, transform=NEXT["CROSS"]["solver"],
                  extra_sources=[("SmFilletIntersector.cpp", NEXT["DIGEST"], instrument),
                                 ("SmSurfaceIntersector.cpp", SOURCE, schedule)])


def verify(output):
    """Require the same attempts and explicitly track reference-only continuations."""
    BASE["verify"](output)
    with (HERE / "variable-next.csv").open() as stream:
        baseline = {(r["seed"], r["id"]): r for r in csv.DictReader(stream)}
    with output.open() as stream:
        for row in csv.DictReader(stream):
            key = row["seed"], row["id"]
            total = int(row["next_calls"])
            if (int(row["trace_starts"]) + int(row["retained"]) != total or
                    sum(int(row[k]) for k in ("first_trials", "shrinks", "grows", "restores")) != total or
                    any(row[k] != baseline[key][k] for k in NEXT["EXTRA"] if k.startswith("next_"))):
                raise ValueError(f"Unexpected trace coverage at {key}")
            actual = tuple(int(row[k]) for k in ("rejected_restores", "shadow_trials", "restore_origin"))
            expected = REJECTED_RESTORES.get(key, (0, 0, 0))
            if actual != expected:
                raise ValueError(f"Review rejected restoration at {key}: {actual}")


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
