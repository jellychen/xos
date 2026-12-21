"""Track the entire pinned SolidCraft command catalog separately from the kernel API."""

import argparse
from collections import Counter
import csv
import re
import subprocess
from pathlib import Path


BLOB = "a63481d951daa402370c2c2c0621ddf001e6b5d3"
RELATED = {
    "sketch.line": "Curve::Line",
    "sketch.line3d": "Curve::Line",
    "sketch.arc.center_point": "Curve::Arc",
    "sketch.arc3d": "Curve::Arc",
    "sketch.circle.center": "Curve::Arc",
    "sketch.break": "Curve::Split",
    "sketch.spline.control_knots": "Curve::Create",
    "sketch.spline.control_point": "Curve::Create",
    "sketch.spline.control_point_5": "Curve::Create",
    "sketch.spline.insert_point": "Curve::Insert",
    "sketch.spline.reverse": "Curve::Reversed",
    "sketch.spline3d.control_point": "Curve::Create",
    "surface.extrude": "Extrude",
    "surface.loft": "LoftSurface(compatible curves, degree)",
    "surface.sweep": "SweepSurface(profile, path) translation",
    "surface.revolve": "Surface::Revolve",
    "surface.ruled": "Ruled",
    "surface.patch": "Coons",
    "solid.chamfer": "Chamfer and BlendEdges (distances and distance-angle)",
    "solid.shell": "Shell (open planar or coaxial walls)",
    "solid.draft": "Draft (planar or native axial sides)",
    "solid.transform_face": "TransformFace (supporting plane)",
    "solid.offset_face": "OffsetFaces (planes, cylinder, tube or frustum)",
    "surface.thicken": "Thicken (planar sheets, disks and annuli)",
    "solid.fillet": "Fillet, FilletEach and BlendEdges (chord)",
    "solid.combine": "Boolean (planar solids, coaxial profiles and full axial tools)",
    "solid.split_body": "SplitBody and SplitBodyBySheet (planar tools)",
    "solid.split_face": "SplitFaces (planar selections)",
    "surface.trim": "TrimKeep (planar Region, side point)",
    "solid.box": "Box",
    "solid.extrude": "Extrude(Region or curve loops), ExtrudeMaterial, TaperedExtrude",
    "solid.revolve": "Revolve(profile, angle)",
    "solid.loft": "Loft, LoftToPoint (straight, tangent or explicit stations)",
    "solid.sweep": "Sweep and SweepStations (capped or closed paths)",
    "solid.sphere": "Sphere",
    "solid.cylinder": "Cylinder, CylinderSide",
    "solid.cone": "Frustum (positive radii), ConeSide",
    "construct.axis.through_cylinder": "Body::ExactCylinderFace (cylinder axis only)",
    "inspect.center_of_mass": "Body::Centroid (uniform density)",
    "inspect.measure": "Body::Area, Volume, Bounds and Inertia",
    "solid.torus": "Torus",
    "inspect.curvature_map": "SurfaceJet::Curvature",
    "inspect.isocurve": "Surface::IsoCurve",
    "pointcloud.insert": "LoadGeometry",
    "file.insert_mesh": "LoadGeometry",
    "file.export_3mf": "SaveGeometry, SaveTagged3mf",
    "file.export_stl": "SaveGeometry",
    "file.export_obj": "SaveGeometry",
    "file.export": "SaveGeometry",
    "assembly.mass_properties": "Geometry::MassProperties (placed closed bodies, no joint groups)",
    "file.insert_step": "LoadGeometry, Geometry::Instances",
    "file.export_step": "SaveGeometry",
    "sketch.insert_dxf": "LoadGeometry",
    "sketch.export_dxf": "SaveGeometry",
}


def parse(text):
    """Keep identifiers and source lines, including commands listed as planned upstream."""
    found = set()
    area = None
    for line_no, line in enumerate(text.splitlines(), 1):
        if line.startswith("## "):
            area = line[3:].strip("`")
        if not line.startswith("|") or line.startswith(("|---", "| Command |")):
            continue
        match = re.search(r"\| `([^`]+)` \|", line)
        if not area or not match or match[1] in found:
            raise ValueError(f"Check command at line {line_no}")
        key = match[1]
        found.add(key)
        planned = "*(planned" in line
        yield (area, key, line_no, "planned" if planned else "listed", RELATED.get(key, ""),
               "partial" if key in RELATED else "pending")
    if RELATED.keys() - found:
        raise ValueError(f"Unknown upstream ids: {RELATED.keys() - found}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("features", type=Path, help="SolidCraft docs/features.md")
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    blob = subprocess.check_output(["git", "hash-object", args.features], text=True).strip()
    if blob != BLOB:
        raise ValueError(f"Catalog changed, review {blob} before updating the pin")
    rows = list(parse(args.features.read_text(encoding="utf-8")))
    with args.output.open("w", newline="", encoding="utf-8") as output:
        writer = csv.writer(output, lineterminator="\n")
        writer.writerow(("area", "id", "line", "upstream", "related_kernel_code", "status"))
        writer.writerows(rows)
    print(len(rows), "commands in", len(set(row[0] for row in rows)), "areas")
    print(Counter(row[3] for row in rows), Counter(row[-1] for row in rows))


if __name__ == "__main__":
    main()
