"""Create independent binary16 matrix results and seeded gradients on NVIDIA Warp CPU."""

import argparse
from pathlib import Path
import runpy

oracle = runpy.run_path(str(Path(__file__).with_name("shaped-reference.py")))
wp = oracle["wp"]
layout = runpy.run_path(str(Path(__file__).with_name("matrix-half-layout.py")))


def generate(stream):
    """Retain the original matrix fixture sequence when sharing the typed kernel generator."""
    def cases():
        for item in layout["programs"]():
            yield (*item, "float16")

    oracle["generate"](stream, cases, layout["shapes"], 240613101)


def main():
    """Write a pinned sample or a temporary copy for comparison."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, default=Path(__file__).with_suffix(".txt"))
    parser.add_argument("--check-overloads", action="store_true",
                        help="Trace compiler overload selection for the fixed samples")
    args = parser.parse_args()
    if wp.__version__ != "1.20.1":
        raise RuntimeError("Use warp-lang 1.20.1 for the reference")
    with wp.ScopedDevice("cpu"), args.output.open("w", encoding="ascii") as stream:
        if args.check_overloads:
            verify = runpy.run_path(str(Path(__file__).with_name("registration-check.py")))["verify"]
            verify(generate, stream, "halfmat.", 90)
        else:
            generate(stream)


if __name__ == "__main__":
    main()
