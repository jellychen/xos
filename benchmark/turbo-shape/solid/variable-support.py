"""Replay both planar supports from the original frames and extension poles at each Newton call."""

import argparse
from pathlib import Path
import runpy
import tempfile

HERE = Path(__file__).resolve().parent
LAW = runpy.run_path(str(HERE / "variable-law.py"))
EXTRA = LAW["EXTRA"] + ("support_calls", "outside", "support_point_errors",
                       "du_errors", "dv_errors", "normal_errors", "support_status_errors",
                       "retry_calls", "retry_outside")
STATE = r"""
#include "solid/blend/variable-support.h"
#include <SmPlane.h>
#include <SmAxis2Placement.h>
#include <SmBSplineSurface.h>
namespace probe {
inline double secondOrientation;
inline void support(const auto* off, const auto& uv, double orientation,
                    VariableSupport& native, bool retry) {
    auto* plane = dynamic_cast<SmPlane*>(off->GetBaseSurface());
    if (!plane) fail("expected plane");
    SmAxis2Placement frame;
    plane->GetCanonical(frame);
    const auto scale = plane->GetUVScale();
    const auto domain = plane->GetNaturalUVDomain();
    const auto lo = domain.GetMin(), hi = domain.GetMax();
    PlanarSupport chart{xyz(frame.GetOriginRef()), xyz(frame.GetXAxisRef()),
                        xyz(frame.GetYAxisRef()), {scale.x, scale.y},
                        {lo.x, lo.y}, {hi.x, hi.y}};
    ++counts[retry ? 51 : 44];
    if (!domain.ContainsPoint2d(uv)) {
        ++counts[retry ? 52 : 45];
        auto* ext = dynamic_cast<SmBSplineSurface*>(off->GetExtendedBaseSurface());
        if (!ext || ext->IsRational() || ext->GetDegree(SM_SP_U) != 1 ||
            ext->GetDegree(SM_SP_V) != 1 || ext->GetNumberControlPoints(SM_SP_U) != 2 ||
            ext->GetNumberControlPoints(SM_SP_V) != 2) fail("expected bilinear patch");
        const auto bounds = ext->GetNaturalUVDomain();
        chart.extendedLow_ = {bounds.GetMin().x, bounds.GetMin().y};
        chart.extendedHigh_ = {bounds.GetMax().x, bounds.GetMax().y};
        for (unsigned i = 0; i < 4; ++i) {
            SmPoint3d p;
            double w;
            if (ext->GetControlPoint(SM_CP_HOMOGENEOUS_RATIONAL, i/2, i%2, p, w)
                != SM_SUCCESS || w != 1.) fail("extension pole");
            chart.poles_[i] = xyz(p);
        }
    }
    auto local = chart.Evaluate({uv.x, uv.y}, lawJet.x, orientation);
    if (!local) {
        ++counts[50];
        return;
    }
    for (int k = 0; k < 3; ++k) {
        counts[46] += different(local->point_[k], native.point_[k]);
        counts[47] += different(local->du_[k], native.du_[k]);
        counts[48] += different(local->dv_[k], native.dv_[k]);
        counts[49] += different(local->normal_[k], native.normal_[k]);
    }
    native = *local;
}
}
"""
SAVE = r"""
  if (probe::recording && probe::ready) {
      probe::secondOrientation = m_dOrientations[1];
      probe::support(GetSurface(0), sUV, m_dOrientations[0], probe::a, false);
      probe::support(GetSurface(1), sUV2, m_dOrientations[1], probe::b, false);
  }
"""
RETRY = r"""
      if (probe::recording && probe::ready) {
          probe::alternate.normal_ = probe::xyz(sNorm2) * probe::secondOrientation;
          probe::support(m_crFilletSolver.GetSurface(1), sUV2, probe::secondOrientation,
                         probe::alternate, true);
      }
"""


def build(args, folder):
    LAW["EXTEND"]["build"](args, folder, state=LAW["STATE"] + STATE, counters=30 + len(EXTRA),
                            save=LAW["SAVE"] + SAVE, retry=RETRY,
                            extra_sources=[("SmFilletExecutive.cpp", LAW["DIGEST"], LAW["instrument"])])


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
