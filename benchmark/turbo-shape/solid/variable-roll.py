"""Run the kernel entry point from four raw uses and compare all returned cubic profiles."""

import argparse
import csv
from pathlib import Path
import runpy
import tempfile

HERE = Path(__file__).resolve().parent
ORDER = runpy.run_path(str(HERE / "variable-order.py"))
ROUTE = ORDER["ROUTE"]
BASE = ORDER["BASE"]
NEXT = ORDER["NEXT"]
EXTRA = ORDER["EXTRA"] + ("roll_calls", "roll_success", "roll_status_errors",
                          "roll_curve_errors", "roll_profiles")
STATE = ORDER["STATE"].replace('#include "solid/blend/variable-profiles.h"',
                               '#include "solid/blend/variable-roll.h"')
STATE = STATE.replace('    std::optional<VariableProfiles> profiles;', '''
    std::optional<VariableProfiles> profiles, integrated;
    void checkRoll(){
        counts[297]+=bool(profiles)!=bool(integrated);
        if(!profiles || !integrated) return;
        const auto checkCurve=[](const Curve& a,const Curve& b){
            ++counts[299];
            counts[298]+=a.Space().Degree()!=b.Space().Degree() ||
                !std::ranges::equal(a.Space().Knots(),b.Space().Knots()) ||
                !std::ranges::equal(a.Controls(),b.Controls());
        };
        checkCurve(profiles->center_,integrated->center_);
        for(unsigned j=0;j<2;++j){
            checkCurve(profiles->uv_[j],integrated->uv_[j]);
            checkCurve(profiles->rails_[j],integrated->rails_[j]);
        }
    }
''').replace('        route=previous;', '        checkRoll();\n        route=previous;')
STATE = STATE.replace('    void predict(const Curve& edge,', '''
    std::optional<Curve> inputEdge;
    VariableTrim inputTrim{};
    void predict(const Curve& edge,''').replace('        ++counts[274];', '''
        inputEdge=edge;
        inputTrim=trim;
        ++counts[274];''')


def instrument(text):
    text = ORDER["instrument"](text)
    pos = text.index('          target.launch=PrepareVariableLaunch')
    return text[:pos] + """
          if(ordering && ordering->inputEdge){
              ++counts[295];
              auto independent=chain;
              const VariableRoll roll{*ordering->inputEdge,ordering->inputTrim,ordering->ends,
                  fs.GetExtensionFactor(),fs.GetThisApproxTol3d(),fs.GetThisAngTolRad(),
                  ordering->before,ordering->after};
              target.integrated=SolveVariableRoll(independent,roll);
              counts[296]+=target.integrated.has_value();
          }
""" + text[pos:]


def verify(output):
    """Require one call per regular edge, including every reference and safety failure."""
    ORDER["verify"](output)
    with (HERE / "variable-order.csv").open() as stream:
        baseline = {(r["seed"], r["id"]): r for r in csv.DictReader(stream)}
    with output.open() as stream:
        for row in csv.DictReader(stream):
            key = row["seed"], row["id"]
            if (any(row[k] != v for k, v in baseline[key].items()) or
                    row["roll_calls"] != row["ordered_edges"] or
                    row["roll_success"] != row["profiles"] or
                    row["roll_profiles"] != row["profile_calls"]):
                raise ValueError(f"Unexpected profile coverage at {key}")


def build(args, folder):
    BASE["build"](args, folder, state_code=STATE, fields=EXTRA, transform=ORDER["solver"],
                  extra_sources=[("SmFilletIntersector.cpp", NEXT["DIGEST"], instrument),
                                 ("SmSurfaceIntersector.cpp", ROUTE["WALK"]["MARK"]["STRIDE"]["SOURCE"], ORDER["LAUNCH"]["schedule"])])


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
