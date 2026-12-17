"""Validate native exports and test independent binary and compressed input fixtures."""

import argparse
import base64
import json
import math
from pathlib import Path
import struct
import subprocess
import tempfile
import xml.etree.ElementTree as xml
import zipfile


POINTS = [
    (0, 0, 0), (1, 0, 0), (1, 1, 0), (0, 1, 0),
    (0, 0, 1), (1, 0, 1), (1, 1, 1), (0, 1, 1),
]
FACES = [(0, 3, 2), (0, 2, 1), (4, 5, 6), (4, 6, 7)]
for i in range(4):
    j = (i + 1) % 4
    FACES.extend([(i, j, 4 + j), (i, 4 + j, 4 + i)])


def require(ok, message):
    """Keep checks active with optimized Python."""
    if not ok:
        raise ValueError(message)


def inspect_exports(folder):
    """Check package CRCs, markup and GLB chunk layout independently."""
    with zipfile.ZipFile(folder / "cube.3mf") as package:
        require(package.testzip() is None, "ZIP checksum")
        model = xml.fromstring(package.read("3D/3dmodel.model"))
        require(len(model.findall(".//{*}triangle")) == 12, "3MF triangle count")
    require(len(xml.parse(folder / "cube.amf").findall(".//triangle")) == 12, "AMF triangle count")
    require(xml.parse(folder / "cube.x3d").find(".//IndexedFaceSet") is not None, "X3D document")
    data = (folder / "cube.glb").read_bytes()
    magic, version, size, length, kind = struct.unpack_from("<4sIIII", data)
    require((magic, version, size, kind) == (b"glTF", 2, len(data), 0x4E4F534A), "GLB header")
    gltf = json.loads(data[20:20 + length])
    require(gltf["accessors"][1]["count"] == 36, "GLB index count")
    uri = json.loads((folder / "cube.gltf").read_bytes())["buffers"][0]["uri"]
    require(base64.b64decode(uri.split(",")[1]) == data[28 + length:], "glTF binary mismatch")
    require(struct.unpack_from("<I", (folder / "cube.STL").read_bytes(), 80) == (12,), "STL size")


def compressed(folder):
    """Generate independent ZIP streams with different DEFLATE block layouts."""
    vertices = "".join(f'<vertex x="{x}" y="{y}" z="{z}"/>' for x, y, z in POINTS)
    faces = "".join(f'<triangle v1="{a}" v2="{b}" v3="{c}"/>' for a, b, c in FACES)
    body = (
        '<model unit="millimeter"><resources><object id="1" type="model"><mesh>'
        f'<vertices>{vertices}</vertices><triangles>{faces}</triangles></mesh></object>'
        '<object id="2"><components><component objectid="1" '
        'transform="-1 0 0 0 1 0 0 0 1 3 5 7"/></components></object>'
        '</resources><build><item objectid="2"/></build></model>'
    )
    for level in [0, 1, 6, 9]:
        filename = folder / f"level{level}.3mf"
        with zipfile.ZipFile(filename, "w", zipfile.ZIP_DEFLATED, compresslevel=level) as archive:
            archive.writestr("3D/3dmodel.model", body)


def scene(folder):
    """Exercise strided positions, unsigned byte indices and a reflected child instance."""
    data = b"".join(struct.pack("<fffI", *v, 0) for v in POINTS) + b"".join(map(bytes, FACES))
    uri = "data:application/octet-stream;base64," + base64.b64encode(data).decode()
    gltf = {
        "asset": {"version": "2.0"},
        "scenes": [{"nodes": [0]}],
        "nodes": [{"children": [1], "translation": [2, 0, 0]}, {"mesh": 0, "scale": [-1, 1, 1]}],
        "meshes": [{"primitives": [{"attributes": {"POSITION": 0}, "indices": 1}]}],
        "bufferViews": [
            {"buffer": 0, "byteLength": 128, "byteStride": 16},
            {"buffer": 0, "byteOffset": 128, "byteLength": 36},
        ],
        "accessors": [
            {"bufferView": 0, "componentType": 5126, "type": "VEC3", "count": 8,
             "min": [0, 0, 0], "max": [1, 1, 1]},
            {"bufferView": 1, "componentType": 5121, "type": "SCALAR", "count": 36},
        ],
        "buffers": [{"byteLength": len(data), "uri": uri}],
    }
    (folder / "scene.gltf").write_text(json.dumps(gltf))


def big_endian(folder):
    """Write mixed-width point fields and big-endian list elements."""
    with (folder / "big.ply").open("wb") as stream:
        stream.write(
            b"ply\nformat binary_big_endian 1.0\nelement vertex 8\n"
            b"property float x\nproperty double z\nproperty float y\n"
            b"element face 12\nproperty list uchar int vertex_indices\nend_header\n"
        )
        for x, y, z in POINTS:
            stream.write(struct.pack(">fdf", x, z, y))
        for a, b, c in FACES:
            stream.write(struct.pack(">Biii", 3, a, b, c))


def cylinder(folder):
    """Sample a STEP cylindrical side and both planar trims from shared circular edges."""
    segments = 36
    height = 2 / (segments * math.sin(2 * math.pi / segments))
    records = [
        "CARTESIAN_POINT('',(0.,0.,0.))",
        f"CARTESIAN_POINT('',(0.,0.,{height}))",
        "DIRECTION('',(0.,0.,1.))",
        "DIRECTION('',(1.,0.,0.))",
        "AXIS2_PLACEMENT_3D('',#1,#3,#4)",
        "AXIS2_PLACEMENT_3D('',#2,#3,#4)",
        "CIRCLE('',#5,1.)",
        "CIRCLE('',#6,1.)",
        "CARTESIAN_POINT('',(1.,0.,0.))",
        f"CARTESIAN_POINT('',(1.,0.,{height}))",
        "VERTEX_POINT('',#9)",
        "VERTEX_POINT('',#10)",
        "EDGE_CURVE('',#11,#11,#7,.T.)",
        "EDGE_CURVE('',#12,#12,#8,.T.)",
        "ORIENTED_EDGE('',*,*,#13,.T.)",
        "ORIENTED_EDGE('',*,*,#14,.F.)",
        "EDGE_LOOP('',(#15))",
        "EDGE_LOOP('',(#16))",
        "FACE_BOUND('',#17,.T.)",
        "FACE_BOUND('',#18,.T.)",
        "CYLINDRICAL_SURFACE('',#5,1.)",
        "ADVANCED_FACE('',(#19,#20),#21,.T.)",
        "FACE_OUTER_BOUND('',#17,.F.)",
        "FACE_OUTER_BOUND('',#18,.F.)",
        "PLANE('',#5)",
        "PLANE('',#6)",
        "ADVANCED_FACE('',(#23),#25,.F.)",
        "ADVANCED_FACE('',(#24),#26,.T.)",
        "CLOSED_SHELL('',(#22,#27,#28))",
        "MANIFOLD_SOLID_BREP('',#29)",
    ]
    document = "ISO-10303-21;\nHEADER;\nENDSEC;\nDATA;\n"
    document += "".join(f"#{i}={row};\n" for i, row in enumerate(records, 1))
    (folder / "cylinder.step").write_text(document + "ENDSEC;\nEND-ISO-10303-21;\n")


def main():
    """Round-trip through the public API without using its writer to prepare the input set."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("program", type=Path)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as tmp:
        folder = Path(tmp)
        sources = folder / "inputs"
        sources.mkdir()
        compressed(sources)
        big_endian(sources)
        scene(sources)
        cylinder(sources)
        subprocess.run([args.program.resolve(), folder, *sorted(sources.iterdir())], check=True)
        inspect_exports(folder)
    print("Verified ZIP streams, big-endian PLY, reflected glTF, trimmed STEP and native exports")


if __name__ == "__main__":
    main()
