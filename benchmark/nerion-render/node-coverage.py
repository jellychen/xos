"""Compare our node catalog with the shader nodes available in the installed Blender build."""

import json
import re
import runpy
import sys
from pathlib import Path

import bpy


def inspect_catalog():
    """Enumerate accepted types and socket IDs. This checks inventory, not shader equivalence."""
    directory = Path(__file__).resolve().parent
    host = runpy.run_path(str(directory / "reference/render.py"))
    schema = directory.parents[1] / "components/nerion-render/shader/node-catalog.json"
    catalog = json.loads(schema.read_text(encoding="utf-8"))
    translation = host["OPERATORS"]
    if set(catalog) != set(translation):
        raise ValueError(f"Reference translation missing or stale for {set(catalog) ^ set(translation)}")
    bpy.context.scene.render.engine = "CYCLES"
    material = bpy.data.materials.new("Inventory")
    material.use_nodes = True
    nodes = material.node_tree.nodes
    nodes.clear()
    available = {}
    for name in sorted(dir(bpy.types)):
        cls = getattr(bpy.types, name)
        if not isinstance(cls, type) or not issubclass(cls, bpy.types.ShaderNode):
            continue
        if cls is bpy.types.ShaderNode or not cls.poll(material.node_tree):
            continue
        try:
            node = nodes.new(name)
        except RuntimeError:
            continue
        available[name] = {
            "inputs": [socket.identifier for socket in node.inputs],
            "outputs": [socket.identifier for socket in node.outputs],
        }
        nodes.remove(node)
    unknown = set(translation.values()) - set(available)
    if unknown:
        raise ValueError(f"Reference operators unavailable in {bpy.app.version_string}: {sorted(unknown)}")
    missing = sorted(set(available) - set(translation.values()))
    print(f"Blender {bpy.app.version_string}, {len(catalog)} mapped node kinds, "
          f"{len(missing)} remaining shader node types")
    print("Remaining", " ".join(item.removeprefix("ShaderNode") for item in missing))
    return {
        "blender": bpy.app.version_string,
        "mapped": translation,
        "unmapped": missing,
        "socketInventory": available,
    }


if __name__ == "__main__":
    report = inspect_catalog()
    if "--" in sys.argv:
        destination, *paths = sys.argv[sys.argv.index("--") + 1:]
        if paths:
            # Named references exclude the dispatch for output nodes and groups.
            source = Path(paths[0]).read_text(encoding="utf-8")
            named = set(re.findall(r'"(ShaderNode[A-Za-z0-9]+)"', source))
            missing = sorted(named - set(report["mapped"].values()))
            report["cyclesNamedTypes"] = sorted(named)
            report["cyclesUnmapped"] = missing
            print(f"Cycles translator names {len(named)} specific shader types, "
                  f"{len(missing)} lack a mapping")
        Path(destination).write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
