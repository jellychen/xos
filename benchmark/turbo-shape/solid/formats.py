"""Audit the pinned SolidCraft file registry without treating extensions as features."""

import argparse
from collections import Counter
import csv
from pathlib import Path
import re
import subprocess


BLOB = "42bb8c6ed2dc0fc65818681f3ac7491e3ee1e667"
DESIGN = {"design": "sc scprt scasm solidcraft json", "drawing": "scdwg"}
DIRECTIONS = {
    "step": ("spline geometry, sphere, torus, circular sheets, planar advanced and faceted solids, "
             "tensor patch solids with spline edges, cylinder and frustum walls with monotone side trims or paired full rims, nested product placements and mapped items",
             "spline geometry, sphere, torus, circular sheets, planar advanced solids, "
             "tensor patch solids with spline edges, cylinder and frustum walls with monotone side trims or paired full rims, nested product placements"),
    "iges": ("100 110 126 128", "126 128"),
    **{kind: ("XYZ, RGB, intensity", "XYZ, RGB, intensity") for kind in ("asc", "xyz", "pts")},
    "pcd": ("ASCII, binary, LZF", "little-endian binary"),
    "ply": ("point data ASCII, LE and BE", "point data LE binary"),
    "stl": ("ASCII and binary", "ASCII and binary"),
    "obj": ("indexed polygons and lines", "indexed polygons and lines"),
    "3mf": ("one model part with instances", "one object"),
    "3mf-tagged": ("", "f64 positions and supplied face IDs"),
    "gltf": ("embedded glTF and GLB", "embedded glTF"),
    "glb": ("", "static mesh"),
    "dxf-sketch": ("model space curves", ""),
}
MESH = {
    "stl": "ASCII and binary",
    "3mf": "single model part",
    "obj": "indexed polygon mesh",
    "gltf": "embedded static geometry",
    "glb": "single mesh",
    "ply": "mesh",
}


def records(text):
    """Separate document saves, artifact exports, imports and unrelated mesh capabilities."""
    seen = set()
    for block in re.finditer(r"^    FormatSpec \{\n(.*?)^    \},", text, re.S | re.M):
        body = block[1]
        key = re.search(r'id: "([^"]+)"', body)[1]
        if key in seen:
            raise ValueError(f"Repeated format id {key}")
        seen.add(key)
        label = re.search(r'label: "([^"]+)"', body)[1]
        suffixes = re.search(r"extensions: &\[(.*?)\],\n", body)[1]
        extensions = DESIGN.get(key, " ".join(re.findall(r'"([^"]+)"', suffixes)))
        if not extensions:
            raise ValueError(f"Missing extensions for {key}")
        source = re.search(r"target: ImportTarget::(\w+)", body)
        target = re.search(r"scope: ExportScope::(\w+)", body)
        read = source[1] if source else ""
        write = "Save" if key in DESIGN else target[1] if target else ""
        if bool(read) != ("import: Some" in body) or bool(target) != ("export: Some" in body):
            raise ValueError(f"Check directions of {key}")
        decode, encode = DIRECTIONS.get(key, ("", ""))
        yield (key, label, extensions, read, write, decode, encode, MESH.get(key, ""),
               "partial" if decode or encode else "pending", text.count("\n", 0, block.start()) + 1)
    if len(seen) != 27 or (DIRECTIONS.keys() | MESH.keys()) - seen:
        raise ValueError("Registry changed, review the pinned file and direction list")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("registry", type=Path, help="SolidCraft crates/io/src/formats.rs")
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    actual = subprocess.check_output(["git", "hash-object", args.registry], text=True).strip()
    if actual != BLOB:
        raise ValueError(f"Unreviewed source revision {actual}")
    rows = list(records(args.registry.read_text(encoding="utf-8")))
    with args.output.open("w", newline="", encoding="utf-8") as out:
        writer = csv.writer(out, lineterminator="\n")
        writer.writerow(("id", "label", "extensions", "upstream_read", "upstream_write",
                         "solid_read", "solid_write", "soup_separately", "solid_status", "line"))
        writer.writerows(rows)
    print(len(rows), "entries,", sum(bool(r[3]) for r in rows), "read,",
          sum(bool(r[4]) for r in rows), "saved or exported,", Counter(r[8] for r in rows))


if __name__ == "__main__":
    main()
