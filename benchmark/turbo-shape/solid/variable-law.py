"""Compare mapped radius evaluations, including C-infinity extensions, in native call order."""

import argparse
from pathlib import Path
import runpy
import tempfile

HERE = Path(__file__).resolve().parent
EXTEND = runpy.run_path(str(HERE / "variable-extend.py"))
DIGEST = "3131403e0136373b0e7da01b19b5c31e9580a474f6c2f722524af461dcbbcc72"
EXTRA = ("rebuilds", "added", "knot_errors", "pole_errors", "laws", "law_extensions",
         "reversed", "radius_errors", "slope_errors", "curvature_errors", "law_space_errors",
         "law_pole_errors", "mapped_steps", "law_status_errors")
STATE = r"""
#include "solid/blend/variable-law.h"
namespace probe {
inline std::unordered_map<const void*, VariableLaw> laws;
inline glm::dvec3 lawJet;
inline Curve lawCurve(const SmBSplineCurve& spline) {
    using namespace XOS::TS::Solid;
    const auto n = spline.GetNumberControlPoints();
    const auto degree = spline.GetDegree();
    std::vector<double> knots(n + degree + 1);
    std::vector<glm::dvec4> points(n);
    if (!spline.IsRational()) fail("expected a homogeneous law");
    for (unsigned i = 0; i < n; ++i) {
        SmPoint3d point;
        double weight;
        if (spline.GetControlPoint(SM_CP_HOMOGENEOUS_RATIONAL, i, point, weight) != SM_SUCCESS)
            fail("invalid radius pole");
        points[i] = {xyz(point), weight};
    }
    if (spline.GetKnotsExpert(0, n + degree, knots.data()) != SM_SUCCESS)
        fail("unavailable law knots");
    return Curve::Adopt(Basis::Adopt(degree, std::move(knots)).value(), std::move(points)).value();
}

struct LawTrial {
    std::optional<glm::dvec3> actual;
    bool success = false;
    ~LawTrial() { counts[43] += actual.has_value() != success; }
};

inline void checkLaw(const Curve& actual, const Curve& expected) {
    const auto knots = actual.Space().Knots();
    const auto poles = actual.Controls();
    if (knots.size() != expected.Space().Knots().size() ||
        poles.size() != expected.Controls().size()) {
        ++counts[40];
        return;
    }
    for (size_t i = 0; i < knots.size(); ++i)
        counts[40] += different(knots[i], expected.Space().Knots()[i]);
    for (size_t i = 0; i < poles.size(); ++i)
        for (unsigned j = 0; j < 4; ++j)
            counts[41] += different(poles[i][j], expected.Controls()[i][j]);
}
}
"""
START = r"""
  if (!probe::laws.contains(this))
      probe::laws.emplace(this, probe::lawCurve(*m_pLawCurve));
  auto& localLaw = probe::laws.at(this);
  ++probe::counts[34];
  probe::counts[36] += !!bReverseOrientation;
  probe::LawTrial trial{localLaw.Evaluate(dParameter,
      {crCurveInterval.GetMin(), crCurveInterval.GetMax()},
      {m_vEdgeMap.GetMin(), m_vEdgeMap.GetMax()}, !!bReverseOrientation)};
  bool extendedLaw = false;
"""
END = r"""
  trial.success = true;
  if (extendedLaw) {
      ++probe::counts[35];
      probe::checkLaw(localLaw.Profile(), probe::lawCurve(*m_pExtendedLaw));
  }
  if (trial.actual) {
      probe::lawJet = *trial.actual;
      for (int i = 0; i < 3; ++i)
          probe::counts[37+i] += probe::different(probe::lawJet[i], dValues[i]);
  }
"""
SAVE = r"""
  if (probe::recording && probe::ready) {
      ++probe::counts[42];
      probe::slope = probe::lawJet.y;
  }
"""


def instrument(text):
    pos = text.index("  SM_ASSERT(m_pLawCurve", text.index("SmBSplineFilletLaw::~SmBSplineFilletLaw"))
    a = text.index("  if( crCurveInterval.GetLength()", text.index("SmStatus SmBSplineFilletLaw::Evaluate"))
    b = text.index("              pLawCurve = pExtendedLaw;", a)
    c = text.index("  return SM_SUCCESS;", b)
    return (text[:pos] + "  probe::laws.erase(this);\n" + text[pos:a] + START +
            text[a:b] + "              extendedLaw = true;\n" + text[b:c] + END + text[c:])


def build(args, folder):
    EXTEND["build"](args, folder, state=STATE, counters=30 + len(EXTRA), save=SAVE,
                    extra_sources=[("SmFilletExecutive.cpp", DIGEST, instrument)])


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("source", "archive", "reference", "glm", "kernel", "output"):
        parser.add_argument(name, type=Path)
    parser.add_argument("--all", action="store_true")
    parser.set_defaults(rational=False)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as tmp:
        build(args, Path(tmp))
        EXTEND["SEED"]["check"](args, Path(tmp), EXTRA)
