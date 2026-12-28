"""Construct local planar extensions from the UV requests preceding each native offset update."""

import argparse
from pathlib import Path
import runpy
import tempfile

HERE = Path(__file__).resolve().parent
BASE = runpy.run_path(str(HERE / "variable-support.py"))
LAW = BASE["LAW"]
DIGEST = "4d41a2903ff0cdffd10f0571385cb1407698a8f06394435323ed5878e8d041c7"
EXTRA = BASE["EXTRA"] + ("net_builds", "net_updates", "net_domain_errors", "net_pole_errors",
                         "net_reads")
STATE = r"""
#include "solid/blend/variable-support-extend.h"
#include <SmPlane.h>
#include <SmAxis2Placement.h>
#include <SmBSplineSurface.h>
namespace probe {
inline std::unordered_map<const void*, PlanarSupport> charts;
inline void extend(const auto* owner, const auto* base, bool previous,
                   const auto& uv, const auto* ext) {
    const auto* plane = dynamic_cast<const SmPlane*>(base);
    if (!plane) return;
    if (!previous) {
        SmAxis2Placement frame;
        plane->GetCanonical(frame);
        const auto scale = plane->GetUVScale();
        const auto domain = plane->GetNaturalUVDomain();
        const auto lo = domain.GetMin(), hi = domain.GetMax();
        charts[owner] = PlanarSupport{xyz(frame.GetOriginRef()), xyz(frame.GetXAxisRef()),
                                      xyz(frame.GetYAxisRef()), {scale.x, scale.y},
                                      {lo.x, lo.y}, {hi.x, hi.y}};
    }
    auto& chart = charts.at(owner);
    ++counts[53];
    counts[54] += previous;
    if (!ExtendSupport(chart, {uv.x, uv.y})) fail("local extension");
    const auto bounds = ext->GetNaturalUVDomain();
    const auto lo = bounds.GetMin(), hi = bounds.GetMax();
    counts[55] += different(chart.extendedLow_.x, lo.x) + different(chart.extendedLow_.y, lo.y)
                + different(chart.extendedHigh_.x, hi.x) + different(chart.extendedHigh_.y, hi.y);
    if (ext->IsRational() || ext->GetDegree(SM_SP_U) != 1 ||
        ext->GetDegree(SM_SP_V) != 1 || ext->GetNumberControlPoints(SM_SP_U) != 2 ||
        ext->GetNumberControlPoints(SM_SP_V) != 2) fail("not bilinear");
    for (unsigned i = 0; i < 4; ++i) {
        SmPoint3d p;
        double w;
        if (ext->GetControlPoint(SM_CP_HOMOGENEOUS_RATIONAL, i/2, i%2, p, w)
            != SM_SUCCESS || w != 1.) fail("extension pole");
        for (int j = 0; j < 3; ++j)
            counts[56] += different(chart.poles_[i][j], xyz(p)[j]);
    }
}
}
"""
READ = r"""
        ++counts[57];
        chart = charts.at(off);
"""


def instrument(text):
    marker = "              pOriginal->Notify(SM_NO_PRE_EDIT"
    if text.count(marker) != 2:
        raise ValueError("Unknown offset update")
    text = text.replace(marker, """
              probe::extend(this, m_pSurface, m_pExtendedSurface != nullptr, sUV, pExtended);
""" + marker)
    pos = text.index("{", text.index("SmOffsetSurface::~SmOffsetSurface")) + 1
    return text[:pos] + "\n  probe::charts.erase(this);\n" + text[pos:]


def build(args, folder):
    source = BASE["STATE"]
    a = source.index("        auto* ext =")
    b = source.index("    }\n    auto local =", a)
    state = LAW["STATE"] + STATE + source[:a] + READ + source[b:]
    LAW["EXTEND"]["build"](args, folder, state=state, counters=30 + len(EXTRA),
                           save=LAW["SAVE"] + BASE["SAVE"], retry=BASE["RETRY"],
                           extra_sources=[("SmFilletExecutive.cpp", LAW["DIGEST"], LAW["instrument"]),
                                          ("SmOffsetSurface.cpp", DIGEST, instrument)])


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
