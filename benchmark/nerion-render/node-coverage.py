"""Compare our node catalog with the shader nodes available in the installed Blender build."""

import json
import re
import runpy
import sys
from pathlib import Path

import bpy


def inspect_principled_volume(host, schema, tree):
    """Verify distinct linked inputs, grid names and the material volume endpoint."""
    inputs = {
        "color": "color",
        "density": "float",
        "anisotropy": "float",
        "absorptionColor": "color",
        "emissionStrength": "float",
        "emissionColor": "color",
        "blackbodyIntensity": "float",
        "blackbodyTint": "color",
        "temperature": "float",
    }
    # Clearing Density Attribute explicitly must override Blender's "density" default.
    attributes = {"colorAttribute": "smoke_color", "densityAttribute": "",
                  "temperatureAttribute": "heat"}
    if (schema["inputs"] != inputs or schema["properties"] != dict.fromkeys(attributes, "STRING")
            or schema["outputs"] != {"volume": "volume"}):
        raise ValueError("Principled Volume catalog differs from the expected socket domains")

    # Use separate producers so a swapped pair of sockets of the same type cannot pass.
    records = []
    links = {}
    for name, domain in inputs.items():
        kind, output = ("color", "color") if domain == "color" else ("number", "value")
        links[name] = (len(records), output)
        records.append({"type": kind, "image": None, "links": {}})
    index = len(records)
    records.append({"type": "principledVolume", "image": None,
                    "properties": attributes, "links": links})
    records.append({"type": "output", "image": None, "links": {"volume": (index, "volume")}})
    sockets = host["populate_tree"](tree, records, [], {})
    if set(sockets[index]) != {"volume"}:
        raise ValueError("Principled Volume must expose only the volume closure")
    volume = sockets[index]["volume"]
    if (volume.node.bl_idname != "ShaderNodeVolumePrincipled" or volume.type != "SHADER"
            or volume.identifier != "Volume" or len(volume.links) != 1
            or volume.links[0].to_socket.identifier != "Volume"):
        raise ValueError("Principled Volume is not connected to Material Output.Volume")

    # The internal Weight input is unavailable. Compare the complete enabled set
    # against independently derived Blender identifiers, including string sockets.
    labels = {key: re.sub(r"([A-Z])", r" \1", key).title() for key in (*inputs, *attributes)}
    enabled = {item.identifier: item for item in volume.node.inputs if item.enabled}
    if set(enabled) != set(labels.values()):
        raise ValueError(f"Unexpected Principled Volume inputs {sorted(enabled)}")
    for name, (source, output) in links.items():
        item = enabled[labels[name]]
        expected = "RGBA" if inputs[name] == "color" else "VALUE"
        if (item.type != expected or len(item.links) != 1
                or item.links[0].from_socket != sockets[source][output]):
            raise ValueError(f"Incorrect Principled Volume input {name}")
    for name, value in attributes.items():
        item = enabled[labels[name]]
        if item.type != "STRING" or item.is_linked or item.default_value != value:
            raise ValueError(f"Incorrect Principled Volume attribute socket {name}")
    tree.nodes.clear()
    return {"inputs": {key: labels[key] for key in inputs},
            "attributes": {key: labels[key] for key in attributes}, "output": "Volume"}


def inspect_portal(host, schema, tree):
    """Check linked vectors, literal destinations and the disconnected input semantics."""
    if (schema["inputs"] != dict(color="color", position="vec3", direction="vec3")
            or schema["outputs"] != {"surface": "surface"} or schema["properties"]):
        raise ValueError("Unexpected portal domains")
    records = [
        dict(type="color", image=None, links={}),
        dict(type="combine", image=None, links={}),
        dict(type="rayPortal", image=None, inputs={"position": [0, 0, 0]},
             links={"color": (0, "color"), "direction": (1, "vector")}),
        dict(type="output", image=None, links={"surface": (2, "surface")}),
        dict(type="rayPortal", image=None, links={}),
    ]
    sockets = host["populate_tree"](tree, records, [], {})
    closure = sockets[2]["surface"]
    ports = {item.identifier: item for item in closure.node.inputs if item.enabled}
    empty = sockets[4]["surface"].node
    if (closure.node.bl_idname != "ShaderNodeBsdfRayPortal" or closure.identifier != "BSDF"
            or closure.links[0].to_socket.identifier != "Surface"
            or {k: s.type for k, s in ports.items()} != dict(Color="RGBA", Position="VECTOR", Direction="VECTOR")
            or ports["Color"].links[0].from_socket != sockets[0]["color"]
            or ports["Direction"].links[0].from_socket != sockets[1]["vector"]
            or ports["Position"].links[0].from_node.bl_idname != "ShaderNodeCombineXYZ"
            or not all(empty.inputs[k].hide_value and not empty.inputs[k].is_linked
                       for k in ("Position", "Direction"))):
        raise ValueError("Ray Portal lost a world-space input")
    tree.nodes.clear()
    return dict(inputs=list(ports), output="BSDF")


def inspect_ao(host, schema, tree):
    """Check both outputs, linked controls and the hidden shading normal in Blender."""
    if (schema["inputs"] != dict(color="color", distance="float", normal="vec3")
            or schema["outputs"] != dict(color="color", ao="float")
            or schema["properties"] != dict(samples="INT", inside="bool", onlyLocal="bool")):
        raise ValueError("Unexpected Ambient Occlusion domains")
    records = [
        dict(type="color", image=None, links={}),
        dict(type="number", image=None, links={}),
        dict(type="combine", image=None, links={}),
        dict(type="ambientOcclusion", image=None, properties=dict(samples=37, inside=True, onlyLocal=True),
             links=dict(color=(0, "color"), distance=(1, "value"), normal=(2, "vector"))),
        dict(type="ambientOcclusion", image=None, inputs={"normal": [0, 0, -1]}, links={}),
        dict(type="ambientOcclusion", image=None, links={}),
        dict(type="emission", image=None, links=dict(color=(3, "color"), strength=(3, "ao"))),
    ]
    sockets = host["populate_tree"](tree, records, [], {})
    node, literal, empty = (s["ao"].node for s in sockets[3:6])
    samples = node.bl_rna.properties["samples"]
    ports = {item.identifier: item for item in node.inputs if item.enabled}
    outputs = {item.identifier: item.type for item in node.outputs if item.enabled}
    if (node.bl_idname != "ShaderNodeAmbientOcclusion" or node.samples != 37
            or not node.inside or not node.only_local or empty.inside or empty.only_local
            or (samples.hard_min, empty.samples, samples.hard_max) != (1, 16, 128)
            or not empty.inputs["Normal"].hide_value or empty.inputs["Normal"].is_linked
            or empty.inputs["Distance"].default_value != 1
            or tuple(empty.inputs["Color"].default_value) != (1, 1, 1, 1)
            or literal.inputs["Normal"].links[0].from_node.bl_idname != "ShaderNodeCombineXYZ"
            or {k: s.type for k, s in ports.items()} != dict(Color="RGBA", Distance="VALUE", Normal="VECTOR")
            or outputs != dict(Color="RGBA", AO="VALUE")
            or node.outputs["AO"].links[0].to_socket.identifier != "Strength"
            or node.outputs["Color"].links[0].to_socket.identifier != "Color"):
        raise ValueError("Ambient Occlusion socket or sampling semantics changed")
    for name, (source, output) in records[3]["links"].items():
        if ports[name.title()].links[0].from_socket != sockets[source][output]:
            raise ValueError(f"Disconnected Ambient Occlusion {name}")
    tree.nodes.clear()
    return dict(inputs=list(ports), outputs=list(outputs), samples=[1, 16, 128])


def inspect_raycast(host, schema, tree):
    """Check both implicit vectors and the five independently connectable query outputs."""
    names = dict(isHit="Is Hit", selfHit="Self Hit", hitDistance="Hit Distance",
                 hitPosition="Hit Position", hitNormal="Hit Normal")
    if (schema["inputs"] != dict(position="vec3", direction="vec3", length="float")
            or schema["outputs"] != dict(isHit="float", selfHit="float", hitDistance="float",
                                         hitPosition="vec3", hitNormal="vec3")
            or schema["properties"] != dict(onlyLocal="bool")):
        raise ValueError("Unexpected Raycast socket domains")
    records = [
        dict(type="geometry", image=None, links={}),
        dict(type="number", image=None, links={}),
        dict(type="raycast", image=None, links={}),
        dict(type="raycast", image=None, properties={"onlyLocal": True},
             links=dict(position=(0, "position"), direction=(0, "normal"), length=(1, "value"))),
        dict(type="raycast", image=None, links={},
             inputs=dict(position=[0, 0, 0], direction=[0, 0, -2])),
    ]
    outputs = host["populate_tree"](tree, records, [], {})
    default, linked, custom = (o["isHit"].node for o in outputs[2:])
    if (default.bl_idname != "ShaderNodeRaycast" or default.only_local or not linked.only_local
            or default.inputs["Length"].default_value != 1
            or not all(default.inputs[name].hide_value and not default.inputs[name].is_linked
                       and custom.inputs[name].links[0].from_node.bl_idname == "ShaderNodeCombineXYZ"
                       for name in ("Position", "Direction"))
            or not all(outputs[3][key] == linked.outputs[name] for key, name in names.items())):
        raise ValueError("Raycast lost a default, local flag or output")
    for field, (source, socket) in records[3]["links"].items():
        if linked.inputs[field.title()].links[0].from_socket != outputs[source][socket]:
            raise ValueError(f"Disconnected Raycast {field}")
    tree.nodes.clear()
    return dict(inputs=list(schema["inputs"]), outputs=names)


def inspect_bevel(host, schema, tree):
    """Check Blender's native defaults, sampling limits and hidden normal linkage."""
    if (schema["inputs"] != dict(radius="float", normal="vec3")
            or schema["outputs"] != dict(normal="vec3")
            or schema["properties"] != dict(samples="INT")):
        raise ValueError("Unexpected Bevel socket domains")
    records = [
        dict(type="number", image=None, links={}),
        dict(type="bevel", image=None, links={}),
        dict(type="bevel", image=None, links=dict(normal=(1, "normal"), radius=(0, "value")),
             properties=dict(samples=83)),
        dict(type="bevel", image=None, links={}, inputs=dict(normal=[0, 0, 0])),
    ]
    outputs = host["populate_tree"](tree, records, [], {})
    default, linked, explicit = (o["normal"].node for o in outputs[1:])
    samples = default.bl_rna.properties["samples"]
    if (default.bl_idname != "ShaderNodeBevel" or linked.samples != 83
            or (samples.hard_min, default.samples, samples.hard_max) != (2, 4, 128)
            or abs(default.inputs["Radius"].default_value - 0.05) > 1e-7
            or not default.inputs["Normal"].hide_value or default.inputs["Normal"].is_linked
            or explicit.inputs["Normal"].links[0].from_node.bl_idname != "ShaderNodeCombineXYZ"
            or linked.inputs["Normal"].links[0].from_socket != default.outputs["Normal"]
            or linked.inputs["Radius"].links[0].from_socket != outputs[0]["value"]):
        raise ValueError("Bevel lost a radius, sampling limit or normal connection")
    tree.nodes.clear()
    return dict(inputs=list(schema["inputs"]), outputs=["normal"], samples=[2, 4, 128])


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

    # A node match only establishes a translation for the operator. Report
    # the actual sky models separately, including legacy models on this host.
    sky = bpy.types.ShaderNodeTexSky.bl_rna.properties["sky_type"]
    models = {item.identifier for item in sky.enum_items if item.identifier}
    supported = set(catalog["skyTexture"]["properties"]["skyType"])
    if supported != {"PREETHAM"} or not supported <= models:
        raise ValueError(f"Unexpected sky model mapping {sorted(supported)} for {sorted(models)}")
    remaining = sorted(models - supported)
    scatter = bpy.types.ShaderNodeVolumeScatter.bl_rna.properties["phase"]
    phases = {item.identifier for item in scatter.enum_items if item.identifier}
    matched = set(catalog["volumeScatter"]["properties"]["phase"])
    if matched != {"HENYEY_GREENSTEIN", "DRAINE", "RAYLEIGH", "MIE", "FOURNIER_FORAND"} or not matched <= phases:
        raise ValueError(f"Unexpected volume phase mapping {sorted(matched)} for {sorted(phases)}")
    coefficient = bpy.types.ShaderNodeVolumeCoefficients.bl_rna.properties["phase"]
    laws = {item.identifier for item in coefficient.enum_items if item.identifier}
    sockets = {"absorption", "scatter", "emission"}
    schema = catalog["volumeCoefficients"]
    if (matched != set(schema["properties"]["phase"]) or not matched <= laws
            or any(schema["inputs"].get(key) != "vec3" for key in sockets)):
        raise ValueError("Incomplete Volume Coefficients phase or vector inputs")
    volume = inspect_principled_volume(host, catalog["principledVolume"], material.node_tree)
    portal = inspect_portal(host, catalog["rayPortal"], material.node_tree)
    ao = inspect_ao(host, catalog["ambientOcclusion"], material.node_tree)
    raycast = inspect_raycast(host, catalog["raycast"], material.node_tree)
    bevel = inspect_bevel(host, catalog["bevel"], material.node_tree)
    print("Principled Volume linked inputs", len(volume["inputs"]),
          "string attributes", len(volume["attributes"]))
    print("Volume Scatter phases mapped", " ".join(sorted(matched)),
          "remaining", " ".join(sorted(phases - matched)))
    print(f"Blender {bpy.app.version_string}, {len(catalog)} mapped node kinds, "
          f"{len(missing)} remaining shader node types")
    print("Remaining", " ".join(item.removeprefix("ShaderNode") for item in missing))
    print("Sky Texture models mapped", " ".join(sorted(supported)), "remaining", " ".join(remaining))
    return {
        "blender": bpy.app.version_string,
        "mapped": translation,
        "unmapped": missing,
        "skyModels": {"mapped": sorted(supported), "unmapped": remaining},
        "volumePhases": {"mapped": sorted(matched), "unmapped": sorted(phases - matched)},
        "coefficientPhases": {"mapped": sorted(matched), "unmapped": sorted(laws - matched)},
        "principledVolume": volume,
        "rayPortal": portal,
        "ambientOcclusion": ao,
        "raycast": raycast,
        "bevel": bevel,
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
