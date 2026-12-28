"""Compare independently rendered Raycast sockets and combinations against Blender."""

import json
from pathlib import Path
import runpy
import sys

import bpy
import numpy as np


def validate(packet):
    """Require the complete set of ray sockets and actual links, including one nested query."""
    if (packet["size"] != [128, 128] or not packet["ortho"] or packet["samples"] != 1
            or packet["bounces"] or packet["denoise"] or packet["faces"] != 132
            or packet["lights"]):
        raise ValueError("Unexpected Raycast camera, geometry or sampling budget")
    outputs, queries = set(), []
    nested = False
    for graph in packet["graphs"]:
        for node in graph:
            if node["type"] == "raycast":
                queries.append(node)
            for index, name in node["links"].values():
                if graph[index]["type"] == "raycast":
                    outputs.add(name)
                    nested |= node["type"] == "raycast"
    if (outputs != {"isHit", "selfHit", "hitDistance", "hitPosition", "hitNormal"}
            or len(queries) < 18 or not nested
            or not any(q["properties"]["onlyLocal"] for q in queries)
            or not any({"direction", "position", "length"} <= q["links"].keys() for q in queries)
            or not any(q.get("inputs", {}).get("direction") == [0, 0, -2] for q in queries)
            or {q["properties"]["onlyLocal"] for q in queries
                if q.get("inputs", {}).get("position") == [3, 1, 0.375]} != {False, True}):
        raise ValueError("Missing Raycast output, locality, custom inputs or nested graph")


def compare(root, backend):
    """Check every channel of every pixel and retain the worst sample of each case."""
    live = backend == "EEVEE"
    packet = json.loads((root / "scene.json").read_bytes())
    validate(packet)
    host = runpy.run_path(str(Path(__file__).parent / "reference/render.py"))
    host["render"](root, backend)
    shape = 128, 128, 4
    native = np.fromfile(root / "native.bin", "u1" if live else "<f4").reshape(shape).astype("d")
    reference = np.fromfile(root / "frame.bin", "<f4").reshape(shape).astype("d")
    if not np.isfinite(native).all() or not np.isfinite(reference).all():
        raise ValueError("Nonfinite Raycast result")
    if live:
        native /= 255
        reference = np.rint(np.clip(reference, 0, 1) * 255) / 255
    error = np.abs(native - reference)
    limit = 1.000001 / 255 if live else 1.e-4
    panels = []
    for i in range(16):
        y, x = 32 * (i // 4), 32 * (i % 4)
        tile = error[y:y+32, x:x+32]
        row, column, _ = np.unravel_index(tile.argmax(), tile.shape)
        p = (y + int(row), x + int(column))
        panels.append(dict(panel=i, maximum=float(tile.max()),
                           failed=int((tile.max(axis=2) > limit).sum()), pixel=p[::-1],
                           native=native[p].tolist(), reference=reference[p].tolist()))
    failures = sum(item["failed"] for item in panels)
    result = dict(blender=bpy.app.version_string, backend=backend, threshold=limit,
                  pixels=128 * 128, failed=failures, maximum=float(error.max()),
                  rgbMAE=float(error[:, :, :3].mean()), passed=failures == 0, panels=panels)
    (root / "raycast.json").write_text(json.dumps(result, indent=2), encoding="utf-8")
    print(root.name, {key: value for key, value in result.items() if key != "panels"})
    for item in panels:
        if item["failed"]:
            print(item)
    return result["passed"]


if __name__ == "__main__":
    engine, *captures = sys.argv[sys.argv.index("--") + 1:]
    if engine not in {"CPU", "EEVEE"} or not captures:
        raise ValueError("Expected CPU or EEVEE and one or more capture directories")
    results = [compare(Path(path), engine) for path in captures]
    if not all(results):
        raise RuntimeError("Raycast comparison failed")
