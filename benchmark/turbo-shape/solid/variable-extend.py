"""Verify local G1 extension throughout the lifetime of each native fillet solver."""

import argparse
from pathlib import Path
import runpy
import tempfile

HERE = Path(__file__).resolve().parent
SEED = runpy.run_path(str(HERE / "variable-seed.py"))
STATE = r"""
#include "solid/blend/variable-extend.h"
#include <unordered_map>
namespace probe {
using XOS::TS::Solid::Curve;
inline std::unordered_map<const void*, Curve> extensions;

inline void compare(const Curve& actual, const Curve& expected) {
    const auto knots = actual.Space().Knots();
    const auto poles = actual.Controls();
    if (knots.size() != expected.Space().Knots().size() ||
        poles.size() != expected.Controls().size()) fail("extension size");
    for (size_t i = 0; i < knots.size(); ++i)
        counts[32] += different(knots[i], expected.Space().Knots()[i]);
    for (size_t i = 0; i < poles.size(); ++i)
        for (unsigned j = 0; j < 4; ++j)
            counts[33] += different(poles[i][j], expected.Controls()[i][j]);
}
}
"""
REBUILD = r"""
  if (rebuilt) {
      using namespace probe;
      const auto original = convert(static_cast<const SmBSplineCurve&>(*m_pOriginal));
      const auto domain = extensions.contains(this) ? extensions.at(this).Space().Range()
                                                   : original.Space().Range();
      const auto next = RequestVariableSpine(domain, incoming);
      if (!next || !next->extension_) fail("missing extension");
      counts[25] += different(*next->extension_, target);
      auto curve = ExtendVariableSpine(original, *next->extension_);
      if (!curve) fail("local G1 construction");
      ++counts[30];
      counts[31] += curve->Controls().size() - original.Controls().size();
      compare(*curve, convert(static_cast<const SmBSplineCurve&>(*pCurve)));
      extensions.insert_or_assign(this, std::move(*curve));
  }
"""


def build(args, folder, *, state="", counters=34, drop="", **options):
    common = SEED["COMMON"].replace("counts[30]", f"counts[{counters}]") + STATE + state
    capture = SEED["CAPTURE"].replace(
        "probe::spineCurve = probe::convert(spline);",
        """if (m_pExtended) {
            probe::spineCurve = probe::extensions.at(this);
            probe::compare(*probe::spineCurve, probe::convert(spline));
        } else {
            probe::spineCurve = probe::convert(spline);
        }""")
    if drop:
        capture = capture.replace("        ++probe::counts[11];", drop + "        ++probe::counts[11];")
    start = "  const double incoming = dParameter;\n  double target = 0.;\n" + SEED["START"]
    extend = "              rebuilt = true;\n              target = dExtendParam;\n"
    evaluate = REBUILD + SEED["EVALUATE"].replace(
        "convert(static_cast<const SmBSplineCurve&>(*pCurve))", "extensions.at(this)")

    def wrap(text, rational):
        text = SEED["wrap_spine"](text, rational, begin=start, extend=extend, evaluation=evaluate)
        pos = text.index("    if (m_pExtended)", text.index("SmCurveBasedFS::~SmCurveBasedFS"))
        return text[:pos] + "    probe::extensions.erase(this);\n" + text[pos:]

    SEED["build"](args, folder, common=common, capture=capture, wrap=wrap, **options)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("source", "archive", "reference", "glm", "kernel", "output"):
        parser.add_argument(name, type=Path)
    parser.add_argument("--all", action="store_true")
    parser.set_defaults(rational=False)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as tmp:
        build(args, Path(tmp))
        SEED["check"](args, Path(tmp), ("rebuilds", "added", "knot_errors", "pole_errors"))
