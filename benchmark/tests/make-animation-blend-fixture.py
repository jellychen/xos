"""Generate one mesh whose animation mixes skeletal and Morph deformation."""

import base64
import json
from math import sqrt
from pathlib import Path
import struct

blob = bytearray()
views = []
accessors = []


def accessor(code, kind, values, bounds=False):
    """Store one aligned accessor and return its glTF index."""
    blob.extend(bytes(-len(blob) % 4))
    data = b"".join(struct.pack("<" + code * len(value), *value) for value in values)
    views.append({"buffer": 0, "byteOffset": len(blob), "byteLength": len(data)})
    record = {
        "bufferView": len(views) - 1, "type": kind, "count": len(values),
        "componentType": {"B": 5121, "f": 5126}[code],
    }
    if bounds:
        record["min"] = [min(column) for column in zip(*values)]
        record["max"] = [max(column) for column in zip(*values)]
    accessors.append(record)
    blob.extend(data)
    return len(accessors) - 1


positions = [(0, -0.3125, 0), (1, -0.125, 0), (0.875, 0.1875, 0),
             (0, -0.3125, 0), (0.875, 0.1875, 0), (0, 0.25, 0)]
deltas = [(0, 0, 0), (0.375, 0, 0), (0.375, 0.1875, 0),
          (0, 0, 0), (0.375, 0.1875, 0), (0, 0, 0)]
attributes = {
    "POSITION": accessor("f", "VEC3", positions, bounds=True),
    "JOINTS_0": accessor("B", "VEC4", [(0, 0, 0, 0)] * len(positions)),
    "WEIGHTS_0": accessor("f", "VEC4", [(1, 0, 0, 0)] * len(positions)),
}
target = {"POSITION": accessor("f", "VEC3", deltas, bounds=True)}
times = accessor("f", "SCALAR", [(0,), (2,)], bounds=True)
quarter_turn = sqrt(0.5)


def clip(name, translation, rotation, morph, scale=None):
    """Animate the joint and the mesh's own target using one common timeline."""
    tracks = [
        (0, "translation", accessor("f", "VEC3", translation)),
        (0, "rotation", accessor("f", "VEC4", rotation)),
        (1, "weights", accessor("f", "SCALAR", [(value,) for value in morph])),
    ]
    if scale:
        tracks.append((0, "scale", accessor("f", "VEC3", scale)))
    return {
        "name": name,
        "samplers": [{"input": times, "output": output} for _, _, output in tracks],
        "channels": [{"sampler": index, "target": {"node": node, "path": path}}
                     for index, (node, path, _) in enumerate(tracks)],
    }


animations = [
    clip("Idle", [(-0.5, -0.25, 0), (-0.25, 0.25, 0)],
         [(0, 0, 0, 1), (0, 0, quarter_turn, quarter_turn)], [0, 0.5]),
    clip("Reach", [(0.125, 0.25, 0), (0.5, 0.375, 0)],
         [(0, 0, -quarter_turn, quarter_turn), (0, 0, 0, 1)], [1, 0.75],
         [(1.25, 0.75, 1), (1, 1, 1)]),
]
document = {
    "asset": {"version": "2.0"},
    "extensionsUsed": ["KHR_materials_unlit"],
    "scene": 0,
    "scenes": [{"nodes": [0, 1]}],
    "nodes": [{"name": "Joint"}, {"name": "Deformed", "mesh": 0, "skin": 0}],
    "skins": [{"joints": [0], "skeleton": 0}],
    "meshes": [{"weights": [0.25], "primitives": [
        {"attributes": attributes, "material": 0, "targets": [target]},
    ]}],
    "materials": [{"extensions": {"KHR_materials_unlit": {}},
                   "pbrMetallicRoughness": {"baseColorFactor": [0.125, 0.75, 0.5, 1]}}],
    "animations": animations,
    "accessors": accessors,
    "bufferViews": views,
    "buffers": [{"byteLength": len(blob), "uri": "data:application/octet-stream;base64,"
                 + base64.b64encode(blob).decode("ascii")}],
}
path = Path(__file__).resolve().parent / "assets" / "gltf-animation-blend.gltf"
path.write_text(json.dumps(document, indent=2) + "\n", encoding="utf-8")
