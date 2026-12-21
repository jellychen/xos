"""Read the tagged 3MF with an independent standard ZIP reader and XML parser."""

from pathlib import Path
import sys
import xml.etree.ElementTree as ET
import zipfile


CORE = "{http://schemas.microsoft.com/3dmanufacturing/core/2015/02}"
TAGS = "{https://github.com/bherbruck/solidcraft/formats/3mf-face-tags/2026/10}"


def verify(path):
    with zipfile.ZipFile(path, "r") as archive:
        if archive.testzip() is not None:
            raise ValueError("Invalid ZIP member checksum")
        root = ET.fromstring(archive.read("3D/3dmodel.model"))
    objects = root.findall(f"{CORE}resources/{CORE}object")
    items = root.findall(f"{CORE}build/{CORE}item")
    if root.get("unit") != "millimeter" or len(objects) != 2 or len(items) != 2:
        raise ValueError("Unexpected scene")
    for index, (obj, item) in enumerate(zip(objects, items)):
        if obj.get("id") != item.get("objectid") or obj.get(TAGS + "faces") != "5":
            raise ValueError("Lost a source face or object reference")
        if obj.get("name") != ('面 & "A"', "B")[index]:
            raise ValueError("Object name changed")
        vertices = obj.findall(f"{CORE}mesh/{CORE}vertices/{CORE}vertex")
        triangles = obj.findall(f"{CORE}mesh/{CORE}triangles/{CORE}triangle")
        if len(vertices) != 4 or float(vertices[1].get("x")) != 1.0000000000000002 + index * 3:
            raise ValueError("Precision loss")
        if [t.get(TAGS + "face") for t in triangles] != ["3", "0", "4", "2"]:
            raise ValueError("Face tags lost")
        corners = [tuple(int(t.get(k)) for k in ("v1", "v2", "v3")) for t in triangles]
        if corners != [(0, 2, 1), (0, 1, 3), (0, 3, 2), (1, 2, 3)]:
            raise ValueError("Triangle order changed")
    print("3MF validated: 2 objects, 8 tagged triangles, binary64 precision")


if __name__ == "__main__":
    verify(Path(sys.argv[1]))
