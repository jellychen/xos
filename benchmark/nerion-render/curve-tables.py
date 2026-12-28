"""Check independently sampled Blender material curves before lighting and rasterization."""

import json
import runpy
import sys
from pathlib import Path

import bpy
import numpy as np


def verify(root):
    """Compare both decoders at all sample centers and retain the worst reproducible seed."""
    properties = runpy.run_path(str(Path(__file__).parent / "reference" / "render.py"))["properties"]
    material = bpy.data.materials.new("Curve table verification")
    if material.node_tree is None:
        material.use_nodes = True
    nodes = material.node_tree.nodes
    grids = []
    trace = []
    forward = []
    with (root / "curve-tables.jsonl").open(encoding="utf-8") as stream:
        for seed, line in enumerate(stream):
            row = json.loads(line)
            if row["seed"] != seed or row["type"] != "floatCurve":
                raise ValueError(f"Missing or out-of-order curve {seed}")
            node = nodes.new("ShaderNodeFloatCurve")
            properties(node, row)
            mapping = node.mapping
            channel = mapping.curves[0]
            grids.append([mapping.evaluate(channel, i / 256) for i in range(257)])
            trace.append(row["trace"])
            forward.append(row["forward"])
            nodes.remove(node)
    bpy.data.materials.remove(material)
    ref = np.asarray(grids, np.float32)
    if ref.shape != (384, 257) or any(np.shape(values) != ref.shape for values in (trace, forward)):
        raise ValueError("Incomplete curve tables")
    if not np.isfinite([ref, trace, forward]).all():
        raise ValueError("Nonfinite curve sample")
    delta = np.abs(ref - np.asarray(trace, np.float32))
    half = ref.astype(np.float16)
    decoded = np.asarray(forward, np.float32)
    seed, index = np.unravel_index(delta.argmax(), delta.shape)
    report = dict(blender=bpy.app.version_string, curves=len(ref), samples=ref.size,
                  traceMaximum=float(delta.max()), traceWorstSeed=int(seed), traceWorstIndex=int(index),
                  forwardMaximum=float(np.abs(decoded - ref).max()),
                  differentHalfSamples=int(np.count_nonzero(decoded != half)),
                  traceTolerance=1e-6)
    report["passed"] = (report["traceMaximum"] <= report["traceTolerance"] and
                        report["differentHalfSamples"] == 0)
    print("Material curve grids", report, flush=True)
    (root / "curve-table-results.json").write_text(json.dumps(report), encoding="utf-8")
    if not report["passed"]:
        raise ValueError("Curve lookup mismatch")


if __name__ == "__main__":
    verify(Path(sys.argv[sys.argv.index("--") + 1]))
