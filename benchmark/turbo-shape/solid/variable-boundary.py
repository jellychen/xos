"""Compare clipped planar rolling-sphere steps and finite differences with pinned SMLib."""

import argparse
import csv
from pathlib import Path
import runpy
import tempfile

OLD = runpy.run_path(str(Path(__file__).with_name("variable-intersection.py")))
LAW, NET, BASE = OLD["LAW"], OLD["NET"], OLD["BASE"]
EXTRA = OLD["EXTRA"] + ("boundary_missing_errors", "boundary_status_errors",
                        "boundary_projection_errors", "boundary_uv_errors", "boundary_gap_errors",
                        "boundary_step_errors", "boundary_radius_errors", "boundary_checked")
STATE = OLD["STATE"] + r"""
#include "solid/blend/variable-boundary.h"
namespace probe {
inline bool captureClip;
inline std::optional<VariableLaw> clipLaw;
inline std::optional<VariableBoundary> boundary;
}
"""
CHECK = r"""
          if (GetSolverType() == SM_FS_VARIABLE_RADIUS) {
              using namespace probe;
              if (!boundary) {
                  ++counts[85];
              } else {
                  ++counts[92];
                  const auto& root = boundary->solution_;
                  counts[86] += root.accepted_ != !!rbFoundGoodPoint;
                  const auto& x = root.parameters_;
                  counts[87] += different(x[4], rNextPoint.m_adUserDoubles[0]);
                  if (root.accepted_ && rbFoundGoodPoint) {
                      const int i = 2*lSurfIndex, j = 2-i;
                      counts[88] += different(x[i+(eSurfParam == SM_SP_U)], dTFound)
                                  + different(x[j], sUVFound.x) + different(x[j+1], sUVFound.y);
                      counts[89] += different(boundary->deviation_, dDeviation);
                  }
              }
          }
"""
START = r"""
              {
                  using namespace probe;
                  if (!clipLaw) fail("missing boundary law");
                  const auto curve = convert(static_cast<const SmBSplineCurve&>(*pVarRadFS->GetOriginalCurve()));
                  VariableIntersection local{curve, {}, std::move(*clipLaw), probe::interval, mapping,
                      reverseMap, {snapshot(GetSurface(0)), snapshot(GetSurface(1))},
                      {m_dOrientations[0],m_dOrientations[1]}, GetConversionTol()};
                  boundary = IntersectVariableBoundary(local,
                      {rail(*pCurrentPoint,sUVDomains[0],0),rail(*pCurrentPoint,sUVDomains[1],1)},
                      rdStep,pCurrentPoint->m_adUserDoubles[0],m_dThisApproxTol3d);
                  if (boundary && boundary->solution_.accepted_)
                      contacts = local.OffsetPoints(boundary->solution_);
                  clipRadius = local.radius_;
              }
"""


def solver(text):
    text = OLD["solver"](text)
    start = text.index("SmStatus SmFilletSolver::StepSolve")
    for anchor, code in (
            ("      SetupOffsetValues( *pCurrentPoint, &dRadius );", """
      probe::captureClip = GetSolverType() == SM_FS_VARIABLE_RADIUS;
      probe::clipLaw.reset();
      std::optional<double> clipRadius;
"""),
            ("              SER( GetSurface(lSurfIndex)->EvaluatePoint", START),
            ("          // when an intersection point was found", CHECK + """
          if (GetSolverType() == SM_FS_VARIABLE_RADIUS)
              probe::counts[91] += !clipRadius || probe::different(*clipRadius, dRadius);
"""),
            ("          return SM_SUCCESS;", """
          if (GetSolverType() == SM_FS_VARIABLE_RADIUS && probe::boundary)
              probe::counts[90] += probe::different(probe::boundary->step_,rdStep);
""")):
        pos = text.index(anchor, start)
        text = text[:pos] + code + text[pos:]
        start = pos + len(code)
    return text


def instrument(text):
    text = OLD["instrument"](text)
    pos = text.index("  probe::LawTrial trial")
    capture = OLD["LAW_BEGIN"].replace("probe::active && !probe::initialLaw", "probe::captureClip")
    capture = capture.replace("probe::initialLaw =", "probe::captureClip = false; probe::clipLaw =")
    return text[:pos] + capture + text[pos:]


def build(args, folder, *, state_code=STATE, fields=EXTRA, transform=solver, extra_sources=()):
    source = BASE["STATE"]
    a = source.index("        auto* ext =")
    b = source.index("    }\n    auto local =", a)
    state = LAW["STATE"] + NET["STATE"] + source[:a] + NET["READ"] + source[b:] + state_code
    LAW["EXTEND"]["build"](args, folder, state=state, counters=30 + len(fields),
                           save=LAW["SAVE"] + BASE["SAVE"], retry=BASE["RETRY"],
                           initialize=OLD["BEFORE"], equations=OLD["EQUATIONS"], finish=OLD["FINISH"], solver=transform,
                           drop="        probe::nativeDrop = probe::xyz(sPnt);\n",
                           extra_sources=[("SmFilletExecutive.cpp", LAW["DIGEST"], instrument),
                                          ("SmOffsetSurface.cpp", NET["DIGEST"], NET["instrument"]),
                                          *extra_sources])


def verify(output):
    """Fail on lost clips or derivatives even when every observed value agrees."""
    with Path(__file__).with_name("variable-intersection.csv").open() as stream:
        baseline = {(r["seed"], r["id"]): r for r in csv.DictReader(stream)}
    with output.open() as stream:
        seen = set()
        for row in csv.DictReader(stream):
            key = row["seed"], row["id"]
            old = baseline[key]
            if key in seen or any(row[k] != old[k] for k in (
                    "steps", "accepted", "evaluations", "clip_calls", "clip_hits", "clip_u",
                    "clip_second")):
                raise ValueError(f"Changed native branches at {key}")
            seen.add(key)
            expected = int(old["derivatives"]) + int(old["boundary_skips"])
            if (row["boundary_checked"] != row["clip_calls"] or int(row["boundary_skips"]) or
                    int(row["derivatives"]) != expected):
                raise ValueError(f"Incomplete boundary verification at {key}")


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
        verify(args.output)
