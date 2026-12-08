"""Write the same KHR_materials_variants scene as glTF and GLB."""

import base64
import json
from pathlib import Path
import struct


def pack_positions(positions):
    """Pack one float accessor without padding between its three-component positions."""
    return b"".join(struct.pack("<fff", *position) for position in positions)


def material(color):
    """Build an unlit base layer in glTF's linear color space."""
    return {
        "extensions": {"KHR_materials_unlit": {}},
        "pbrMetallicRoughness": {"baseColorFactor": [*color, 1]},
    }


def variant_mappings(*pairs):
    """Emit the authored material and one or more variant indices per mapping."""
    return {"KHR_materials_variants": {"mappings": [
        {"material": slot, "variants": choices} for slot, choices in pairs
    ]}}


positions = [
    [(-0.5, -0.25, 0), (0.5, -0.25, 0), (0.5, 0.375, 0),
     (-0.5, -0.25, 0), (0.5, 0.375, 0), (-0.5, 0.375, 0)],
    [(-0.5, -0.625 + 1 / 96, 0), (0.5, -0.625 + 1 / 96, 0)],
    [(-0.25 + 1 / 96, 0.625 + 1 / 96, 0), (0.25 + 1 / 96, 0.625 + 1 / 96, 0)],
    [(-0.25, -0.875, 0), (0.25, -0.875, 0), (0, -0.75, 0)],
]
buffer_views = []
accessors = []
blob = bytearray()
for values in positions:
    packed = pack_positions(values)
    buffer_views.append({"buffer": 0, "byteOffset": len(blob), "byteLength": len(packed)})
    accessors.append({
        "bufferView": len(accessors),
        "componentType": 5126,
        "count": len(values),
        "type": "VEC3",
        "min": [min(axis) for axis in zip(*values)],
        "max": [max(axis) for axis in zip(*values)],
    })
    blob.extend(packed)

document = {
    "asset": {"version": "2.0"},
    "extensionsUsed": ["KHR_materials_variants", "KHR_materials_unlit"],
    "extensions": {"KHR_materials_variants": {"variants": [
        {"name": "Glaze 🐉"}, {"name": "Ink"}, {"name": "Archive"},
    ]}},
    "scene": 0,
    "scenes": [{"nodes": [0, 1]}],
    "nodes": [
        {"name": "Left", "mesh": 0, "translation": [-0.875, 0, 0]},
        {"name": "Right", "mesh": 0, "translation": [0.875, 0, 0]},
    ],
    "meshes": [{"primitives": [
        {"attributes": {"POSITION": 0}, "material": 0,
         "extensions": variant_mappings((3, [1]), (2, [0]))},
        {"attributes": {"POSITION": 1}, "mode": 1,
         "extensions": variant_mappings((4, [1, 2]))},
        {"attributes": {"POSITION": 2}, "mode": 0, "material": 1,
         "extensions": variant_mappings((3, [0]))},
        {"attributes": {"POSITION": 3}, "material": 1},
    ]}],
    "materials": [
        material([0.75, 0.125, 0.0625]),
        material([0.625, 0.5, 0.0625]),
        {"pbrMetallicRoughness": {
            "baseColorFactor": [0.125, 0.25, 0.5, 0.5],
            "roughnessFactor": 0.25,
            "metallicFactor": 0.75,
        }, "emissiveFactor": [0.0625, 0.25, 0.625], "alphaMode": "BLEND"},
        material([0.125, 0.25, 0.875]),
        material([0.0625, 0.625, 0.25]),
    ],
    "accessors": accessors,
    "bufferViews": buffer_views,
    "buffers": [{"byteLength": len(blob)}],
}
assets = Path(__file__).resolve().parent / "assets"
json_chunk = json.dumps(document, separators=(",", ":"), ensure_ascii=True).encode("ascii")
json_chunk += b" " * (-len(json_chunk) % 4)
total_length = 12 + 8 + len(json_chunk) + 8 + len(blob)
glb = struct.pack("<4sII", b"glTF", 2, total_length)
glb += struct.pack("<I4s", len(json_chunk), b"JSON") + json_chunk
glb += struct.pack("<I4s", len(blob), b"BIN\x00") + blob
(assets / "gltf-material-variants.glb").write_bytes(glb)

# Use the same numeric data, embedding it so the .gltf needs no neighboring binary file.
document["buffers"][0]["uri"] = "data:application/octet-stream;base64," + (
    base64.b64encode(blob).decode("ascii")
)
(assets / "gltf-material-variants.gltf").write_text(
    json.dumps(document, ensure_ascii=True, indent=2) + "\n", encoding="utf-8"
)
