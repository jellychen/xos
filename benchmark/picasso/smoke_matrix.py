"""Derive the smoke inventory independently of both C++ renderers."""

from __future__ import annotations

import itertools
from pathlib import Path
import re

MODULE = Path(__file__).resolve().parents[2] / "components/picasso"


def enum_values(header: str, name: str) -> list[str]:
    """Read the declared enum in order so new modes cannot silently lose their tests."""
    source = (MODULE / header).read_text()
    match = re.search(r"enum class " + name + r"\s*\{(.*?)\};", source, re.S)
    if not match:
        raise ValueError(f"Cannot locate {name}")
    body = re.sub(r"/\*.*?\*/|//[^\n]*", "", match[1], flags=re.S)
    return [item.split("=")[0].strip().lower() for item in body.split(",") if item.strip()]


def required_matrix() -> set[tuple[str, str, str, str]]:
    """Build required tuples independently of the C++ loops and their result counters."""
    operators = enum_values("core/blend-operator.h", "BlendOperator")
    draws = "fill stroke fill-stroke gradient pattern image mask region layer image-chain".split()
    booleans = enum_values("geometry/path-operation.h", "PathOperation")
    caps = enum_values("geometry/stroke-style.h", "LineCap")
    joins = enum_values("geometry/stroke-style.h", "LineJoin")
    extension = enum_values("images/image-filter.h", "ImageExtend")
    if extension != enum_values("core/gradient.h", "GradientExtend"):
        raise ValueError("Image and gradient extension inventories have diverged")
    aa = range(len(enum_values("geometry/antialias.h", "Antialias")))
    samples = range(len(enum_values("images/image-filter.h", "ImageFilter")))
    interpolation = range(len(enum_values("core/gradient.h", "GradientInterpolation")))
    colors = "gray invert saturate brightness contrast sepia hue opacity matrix remap identity".split()
    uses = "image snapshot mask snapshot-mask picture group".split()
    blur = ["-".join(t) for t in itertools.product(
        ("horizontal", "vertical", "both"),
        enum_values("effect/gaussian-blur.h", "BlurQuality"),
        enum_values("effect/gaussian-blur.h", "BlurEdge"),
    )]
    expected = set()
    for family, variants, operations, modes in (
        ("blend", operators, draws, aa),
        ("boolean", booleans, ("path", "region"), range(4)),
        ("pen", caps, joins, range(4)),
        ("source", extension, ("linear", "radial"), interpolation),
        ("source", extension, ("pattern",), samples),
        ("source", ("wrap",), ("conic",), (0,)),
        ("layer", colors, ("color",), range(4)),
        ("image", colors + blur + ["shadow", "cascade"], uses, samples),
    ):
        expected.update((family, a, b, str(c)) for a, b, c in itertools.product(variants, operations, modes))
    return expected
