"""Compile pinned file-reader functions as an isolated test executable outside the kernel."""

import argparse
import json
from pathlib import Path
import subprocess
import tempfile


HERE = Path(__file__).resolve().parent
SOURCES = {
    "cloud": ("io/src/point_cloud.rs", "88cd7e6e739730ef6927882b3d82ef5221c135bc"),
    "pcd": ("io/src/pcd.rs", "11c946f53672c92b95c9b5d62d2d7dc7fd21e232"),
    "ply": ("io/src/ply.rs", "0aad14fa4e7feabbbec9ab09d55b75ed61092cec"),
    "obj": ("io/src/obj.rs", "2d4425e83301a5842d42467c903ac4ff7d7f9a89"),
    "io": ("io/src/lib.rs", "e8c1cacbea8e4235413d086629369f41f4c468a1"),
    "mesh": ("geom/src/mesh.rs", "4577eb9e24d595ba7958368614ebec59f12687b0"),
    "threemf": ("io/src/threemf.rs", "22c2f749bea5078485bdc9c5a71a38ea1a1364e4"),
}


def section(text, start, end):
    left = text.index(start)
    return text[left:text.index(end, left)]


def isolate(root, fragments):
    """Keep parser bodies unmodified. Supply only the I/O record types outside SolidCore."""
    sources = {}
    for name, (relative, blob) in SOURCES.items():
        path = fragments / f"sc-{name}.rs" if fragments else root / "crates" / relative
        if subprocess.check_output(["git", "hash-object", path], text=True).strip() != blob:
            raise ValueError(f"Review changed upstream source {path}")
        sources[name] = path.read_text()
    cloud = sources["cloud"]
    mesh = sources["mesh"]
    return {
        "xyz": section(cloud, "#[derive(Debug, Default)]", "/// Read a PLY, PCD") +
               section(cloud, "fn numbers(", "#[cfg(test)]"),
        "stl": section(sources["io"], "pub fn read_stl(", "/// \x60secs\x60 since 1970"),
        "ply": section(sources["ply"], "use cad_values::Vec3;", "#[cfg(test)]"),
        "pcd": section(sources["pcd"], "use solidcraft_doc::point_cloud", "#[cfg(test)]"),
        "obj": section(sources["obj"], "use cad_values::Vec3;", "#[cfg(test)]"),
        "object": section(sources["threemf"], "#[derive(Clone, Debug, Default, PartialEq)]",
                          "impl MeshObject"),
        "crease": section(mesh[mesh.index("impl MeshGeom for Mesh"):],
                          "    fn crease_corner_normals(", "    fn mass_properties("),
    }


def build(root, output, fragments, offline):
    readers = isolate(root, fragments)
    cmd = ["cargo", "build", "--release", "--locked", "--target-dir", output / "target",
           "-p", "solidcore-step", "-p", "solidcore-nurbs", "-p", "solidcore-tess",
           "--message-format=json"]
    if offline:
        cmd.append("--offline")
    logs = subprocess.check_output(cmd, text=True, cwd=root / "solidcore")
    deps = {}
    search = set()
    for line in logs.splitlines():
        event = json.loads(line)
        if event["reason"] != "compiler-artifact":
            continue
        for target in map(Path, event["filenames"]):
            if target.suffix in (".rlib", ".dylib", ".dll", ".so"):
                search.add(target.parent)
            if target.suffix == ".rlib":
                deps[event["target"]["name"]] = target
    rustc = ["rustc", "--edition", "2024", "-C", "opt-level=3"]
    for path in sorted(search):
        rustc.extend(["-L", f"dependency={path}"])
    for name in ("solidcore_step", "solidcore_kernel", "cad_values", "cad_geom", "cad_mesh"):
        rustc.extend(["--extern", f"{name}={deps[name]}"])
    with tempfile.TemporaryDirectory(dir=output) as tmp:
        template = (HERE / "io-reference.rs").read_text()
        for name, code in readers.items():
            marker = f"// @upstream-{name}\n"
            if template.count(marker) != 1:
                raise ValueError(f"Invalid insertion point for {name}")
            template = template.replace(marker, code + "\n")
        path = Path(tmp) / "comparisons.rs"
        path.write_text(template)
        subprocess.run([*rustc, path, "-o", output / "io-reference"], check=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root", type=Path, help="SolidCraft root")
    parser.add_argument("output", type=Path, help="Existing temporary build folder")
    parser.add_argument("--fragments", type=Path, help="Alternate verified source blob directory")
    parser.add_argument("--offline", action="store_true")
    args = parser.parse_args()
    build(args.root.resolve(), args.output.resolve(), args.fragments, args.offline)


if __name__ == "__main__":
    main()
