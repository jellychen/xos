"""Write equivalent glTF and GLB fixtures for EXT_mesh_gpu_instancing."""

import base64
import json
import math
from pathlib import Path
import struct


assets = Path(__file__).with_name("assets")
storage = bytearray()
views = []
accessors = []


def view(data):
    """Store one four-byte aligned byte range and return its glTF index."""
    storage.extend(b"\x00" * (-len(storage) % 4))
    views.append({"buffer": 0, "byteOffset": len(storage), "byteLength": len(data)})
    storage.extend(data)
    return len(views) - 1


def accessor(kind, component, fmt, rows, **extras):
    """Add a dense typed accessor with a single source buffer view."""
    payload = b"".join(struct.pack("<" + fmt, *row) for row in rows)
    accessors.append(dict(bufferView=view(payload), componentType=component,
                          count=len(rows), type=kind, **extras))
    return len(accessors) - 1


def rotation(angle):
    """Return an XYZW quaternion for a rotation around the view axis."""
    return [0, 0, math.sin(angle / 2), math.cos(angle / 2)]


front = accessor("VEC3", 5126, "3f", [(-.67, -.42, 0), (.23, -.42, 0), (-.38, .67, 0)],
                 min=[-.67, -.42, 0], max=[.23, .67, 0])
right = accessor("VEC3", 5126, "3f", [(.29, -.42, 0), (.85, -.29, .23), (.33, .56, .12)],
                 min=[.29, -.42, 0], max=[.85, .56, .23])
norm = accessor("VEC3", 5126, "3f", [(-.35, -.1, .93)] * 3)
indices = accessor("SCALAR", 5123, "H", [(0,), (1,), (2,)])

translation = accessor("VEC3", 5126, "3f", [(0, 0, 0), (1.50, .85, .30), (1.06, -1.42, -.05),
                                          (20, 1, 0)])
turns = [tuple(round(v * 32767) for v in rotation(angle)) for angle in (0, .56, -.66, 0)]
orientation = accessor("VEC4", 5122, "4h", turns, normalized=True)
scale = accessor("VEC3", 5126, "3f", [(1, 1.34, 1), (.69, .95, 1.31), (1.01, .72, 1), (1, 1, 1)])
color = accessor("VEC4", 5121, "4B", [(242, 63, 37, 31), (72, 226, 118, 255),
                                     (94, 135, 255, 0), (255, 255, 255, 255)], normalized=True)
ids = accessor("SCALAR", 5123, "H", [(411,), (412,), (413,), (414,)])
other_ids = accessor("SCALAR", 5123, "H", [(521,), (522,)])

# A missing dense buffer contributes the implied zero translation for placement zero.
changed_indices = view(bytes([1]))
changed_values = view(struct.pack("<3f", 1.23, -1.61, .10))
different_translation = len(accessors)
accessors.append({"componentType": 5126, "type": "VEC3", "count": 2,
                  "sparse": {"count": 1, "indices": {"bufferView": changed_indices,
                                                    "componentType": 5121},
                             "values": {"bufferView": changed_values}}})


def instances(**attributes):
    """Create the node extension payload without duplicating mesh definitions."""
    return {"EXT_mesh_gpu_instancing": {"attributes": attributes}}


gltf = {
    "asset": {"version": "2.0", "generator": "NXR glTF instancing fixture"},
    "extensionsUsed": ["EXT_mesh_gpu_instancing", "KHR_materials_unlit"],
    "extensionsRequired": ["EXT_mesh_gpu_instancing"],
    "scene": 0,
    "scenes": [{"nodes": [0]}],
    "nodes": [
        {"name": "Parent", "children": [1, 2], "translation": [-.25, .25, 0],
         "scale": [1.06, .90, 1]},
        {"name": "Repeated", "mesh": 0, "children": [3], "translation": [-2.55, .27, 0],
         "rotation": rotation(.20), "extensions": instances(TRANSLATION=translation,
            ROTATION=orientation, SCALE=scale, _COLOR_0=color, _ID=ids)},
        {"name": "Sparse", "mesh": 0, "translation": [2.18, .77, -.10],
         "extensions": instances(TRANSLATION=different_translation, _ID=other_ids)},
        {"name": "OrdinaryChild", "mesh": 1, "translation": [1.04, -.84, .5],
         "scale": [.37, .37, .37]},
    ],
    "meshes": [
        {"primitives": [
            {"attributes": {"POSITION": front}, "indices": indices, "material": 0},
            {"attributes": {"POSITION": right, "NORMAL": norm}, "indices": indices, "material": 1},
        ]},
        {"primitives": [{"attributes": {"POSITION": front}, "indices": indices, "material": 2}]},
    ],
    "materials": [
        {"extensions": {"KHR_materials_unlit": {}}, "pbrMetallicRoughness": {"baseColorFactor": [.85, .78, .68, 1]}},
        {"pbrMetallicRoughness": {"baseColorFactor": [.67, .72, .89, 1], "metallicFactor": .06,
                                  "roughnessFactor": .42}},
        {"extensions": {"KHR_materials_unlit": {}}, "pbrMetallicRoughness": {"baseColorFactor": [.76, .29, .91, 1]}},
    ],
    "accessors": accessors,
    "bufferViews": views,
    "buffers": [{"byteLength": len(storage)}],
}


def chunk(tag, payload, padding):
    """Frame a GLB chunk and extend to its required four-byte boundary."""
    data = payload + padding * (-len(payload) % 4)
    return struct.pack("<I4s", len(data), tag) + data


binary = chunk(b"JSON", json.dumps(gltf, separators=(",", ":")).encode(), b" ")
binary += chunk(b"BIN\0", bytes(storage), b"\0")
(assets / "gltf-instancing.glb").write_bytes(struct.pack("<4sII", b"glTF", 2, len(binary) + 12) + binary)
gltf["buffers"][0]["uri"] = "data:application/octet-stream;base64," + base64.b64encode(storage).decode()
(assets / "gltf-instancing.gltf").write_text(json.dumps(gltf, indent=2) + "\n")
