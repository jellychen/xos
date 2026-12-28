"""Compile only the original bridge solver against a pinned SolidCore checkout."""

import pathlib
import subprocess
import sys

ROOT = pathlib.Path(sys.argv[1]).resolve()
TARGET = pathlib.Path(sys.argv[2]).resolve()
OUTPUT = pathlib.Path(sys.argv[3]).resolve()
REVISION = "2e34587e1c246dbce92b509ae07a7022344798c8"


def excerpt(name, first, last):
    """Avoid the application workspace and verify every extracted line against its git blob."""
    path = "crates/" + name.replace(":", "/src/") + ".rs"
    expected = subprocess.check_output(["git", "-C", ROOT, "rev-parse", REVISION + ":" + path])
    actual = subprocess.check_output(["git", "hash-object", ROOT / path])
    if expected != actual:
        raise ValueError(path)
    return "".join((ROOT / path).read_text().splitlines(True)[first - 1:last])


def bridge(first, last):
    return excerpt("kernel-solidcore:bridge", first, last)


def render():
    """Capture the solved tensor before topology and use the native plan to evaluate its gap."""
    code = [
        excerpt("kernel-api:op_values", 349, 360),
        excerpt("geom:bspline", 1106, 1129) + "}\n",
        "mod surfaces {use super::*;",
        excerpt("kernel-solidcore:surfaces", 516, 535) + "}\n",
        "mod checks {use super::*;",
        excerpt("kernel-solidcore:checks", 195, 203) + "}\n",
        "mod plane_fit {use super::*;",
        excerpt("kernel-solidcore:plane_fit", 7, 14) + "}\n",
        bridge(38, 75), bridge(118, 406), bridge(442, 781),
        "Ok(Body::Sheet(EvalSurface::Nurbs {degree:[degree,n], knots:[knots_u, knots_v],"
        "count:[along,n+1], closed:[false,false],"
        "ctrl:ctrl.iter().map(|p| [p.x,p.y,p.z,1.]).collect()}))}\n",
        bridge(813, 825), bridge(831, 933), bridge(947, 989),
        "Ok((made,gap))}\n",
    ]
    template = pathlib.Path(__file__).with_name("bridge-reference.rs").read_text()
    return template.replace("// INSERT_PINNED_SOLVER", "\n".join(code))


source = OUTPUT.with_suffix(".rs")
source.write_text(render())
args = ["rustc", "--edition=2024", "-Awarnings", "-L", f"dependency={TARGET}/deps"]
for library in ["solidcore_ops", "solidcore_record", "cad_geom", "solidcore_nurbs"]:
    candidates = list((TARGET / "deps").glob(f"lib{library}-*.rlib"))
    if len(candidates) != 1:
        raise ValueError(candidates)
    args.extend(["--extern", f"{library}={candidates[0]}"])
subprocess.run([*args, source, "-o", OUTPUT], check=True)
