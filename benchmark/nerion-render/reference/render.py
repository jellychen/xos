"""Execute one validated Nerion shader graph packet in a factory-startup Blender process."""

import json
import math
import sys
from pathlib import Path

import bpy
import numpy as np
from mathutils import Matrix, Vector


def configure(scene, packet, backend):
    """Configure a single device and a fixed path budget without enabling a CPU fallback."""
    scene.render.engine = "BLENDER_EEVEE" if backend == "EEVEE" else "CYCLES"
    scene.render.resolution_x, scene.render.resolution_y = packet["size"]
    scene.render.resolution_percentage = 100
    if backend == "EEVEE":
        scene.eevee.taa_render_samples = packet["samples"]
        scene.eevee.use_raytracing = True
        return backend
    if packet["threads"]:
        scene.render.threads_mode = "FIXED"
        scene.render.threads = packet["threads"]
    cycles = scene.cycles
    cycles.use_adaptive_sampling = False
    cycles.samples = packet["samples"]
    cycles.seed = packet["seed"] & 0x7fffffff
    cycles.max_bounces = packet["bounces"]
    cycles.diffuse_bounces = cycles.glossy_bounces = cycles.max_bounces
    cycles.transmission_bounces = cycles.volume_bounces = cycles.max_bounces
    cycles.transparent_max_bounces = 32
    cycles.blur_glossy = packet["glossy"]
    cycles.sample_clamp_indirect = 0
    cycles.pixel_filter_type = "BOX"
    cycles.use_denoising = packet["denoise"]
    if cycles.use_denoising:
        cycles.denoiser = "OPENIMAGEDENOISE"
        cycles.denoising_use_gpu = False
        cycles.denoising_input_passes = "RGB_ALBEDO_NORMAL" if packet["guides"] else "RGB"
    if cycles.samples != packet["samples"] or cycles.max_bounces != packet["bounces"]:
        raise ValueError("Host cannot represent the requested sample or bounce limit")
    if backend == "CPU":
        cycles.device = "CPU"
        return "Cycles CPU"
    kind = "METAL" if backend == "METALRT" else backend
    prefs = bpy.context.preferences.addons["cycles"].preferences
    prefs.compute_device_type = kind
    if kind == "METAL":
        prefs.metalrt = "ON" if backend == "METALRT" else "OFF"
    devices = prefs.get_devices_for_type(kind)
    selected = [device for device in devices if device.type == kind][packet["index"]]
    for device in devices:
        device.use = device.id == selected.id
    if not prefs.has_active_device():
        raise RuntimeError("Requested Cycles device unavailable")
    cycles.device = "GPU"
    return selected.name


def attach(scene, data):
    """Link an object to the active scene, keeping its world axes unmodified."""
    obj = bpy.data.objects.new(data.name, data)
    scene.collection.objects.link(obj)
    return obj


def camera(scene, packet):
    """Rebuild the captured off-center lens with right, up and backward basis columns."""
    lens = bpy.data.cameras.new("Camera")
    obj = attach(scene, lens)
    scene.camera = obj
    axes = Matrix([packet["right"], packet["up"], -Vector(packet["forward"])])
    obj.matrix_world = Matrix.Translation(Vector(packet["eye"])) @ axes.transposed().to_4x4()
    left, right, bottom, top = packet["bounds"]
    lens.sensor_fit = "HORIZONTAL"
    lens.clip_start, lens.clip_end = packet["near"], packet["far"]
    if packet["ortho"]:
        lens.type, lens.ortho_scale = "ORTHO", right - left
    else:
        lens.lens = lens.sensor_width * packet["near"] / (right - left)
        if packet["radius"] > 0:
            lens.dof.use_dof = True
            lens.dof.focus_distance = packet["focus"]
            lens.dof.aperture_fstop = lens.lens / (2000 * packet["radius"])
    lens.shift_x = (right + left) / (2 * (right - left))
    lens.shift_y = (top + bottom) / (2 * (right - left))
    width, height = packet["size"]
    aspect = (right - left) * height / ((top - bottom) * width)
    scene.render.pixel_aspect_x = max(1, aspect)
    scene.render.pixel_aspect_y = max(1, 1 / aspect)


def light(scene, source):
    """Recover emitter orientation and convert radiant intensity to host energy units."""
    position = Vector(source["position"])
    axis = Vector(source["axis"])
    color = np.asarray(source["energy"])
    gain = max(1e-10, color.max())
    outer = source["outer"]
    if source["area"]:
        kind = "AREA"
    elif source["distance"] < 0:
        kind = "SUN"
    else:
        kind = "SPOT" if outer > 0 else "POINT"
    data = bpy.data.lights.new(kind, kind)
    obj = attach(scene, data)
    data.color = color / gain
    if kind == "SUN":
        data.angle = 0
        data.energy = gain
        obj.rotation_euler = (-position).to_track_quat("-Z", "Y").to_euler()
        return
    obj.location = position
    if kind == "AREA":
        width = Vector((source["distance"], source["inner"], outer))
        data.shape = "RECTANGLE"
        data.size, data.size_y = 2 * width.length, 2 * axis.length
        data.energy = math.pi * gain * data.size * data.size_y
        basis = Matrix([width.normalized(), axis.normalized(), width.cross(axis).normalized()])
        obj.rotation_euler = basis.transposed().to_euler()
        return
    data.energy = 4 * math.pi * gain
    data.shadow_soft_size = 0
    if kind == "SPOT":
        obj.rotation_euler = axis.to_track_quat("-Z", "Y").to_euler()
        data.spot_size = 2 * math.acos(outer)
        inner = source["inner"]
        data.spot_blend = 1 - math.acos(inner) / math.acos(outer) if outer < inner <= 1 else 0


def image(pixels):
    """Keep row zero at the UV origin and retain linear, unassociated channels."""
    height, width, _ = pixels.shape
    result = bpy.data.images.new("Linear", width, height, alpha=True, float_buffer=True)
    result.colorspace_settings.name = "Non-Color"
    result.alpha_mode = "CHANNEL_PACKED"
    result.pixels.foreach_set(pixels.ravel())
    result.update()
    return result


def read_image(stream, info):
    """Convert nonlinear RGB before filtering, keeping the alpha channel linear."""
    w, h = info["width"], info["height"]
    values = np.fromfile(stream, "<f2" if info["half"] else "u1", w*h*4)
    pixels = values.reshape(h, w, 4).astype("f")
    if not info["half"]:
        pixels /= 255
        if info["srgb"]:
            rgb = pixels[:, :, :3]
            rgb[:] = np.where(rgb <= 0.04045, rgb/12.92, ((rgb + 0.055)/1.055)**2.4)
    result = image(pixels)
    # Preserve the source sampler even when a graph lives inside a node group.
    if "linear" in info and "wrap" in info:
        result["nxr_filter"] = "Linear" if info["linear"] else "Closest"
        result["nxr_wrap"] = ("EXTEND", "REPEAT", "MIRROR")[info["wrap"]]
    return result


def world(scene, packet, stream):
    """Choose independent camera and lighting radiance, including rotated panorama maps."""
    scene.world = bpy.data.worlds.new("World")
    if "aoDistance" in packet:
        scene.world.light_settings.distance = packet["aoDistance"]
    scene.world.use_nodes = True
    tree = scene.world.node_tree
    new, link = tree.nodes.new, tree.links.new
    if source := packet.get("worldSource"):
        # Feed the original HDR pixels to Blender. The adapter retains Y-up
        # geometry and row zero at V=0, so project (x, -z, -y) in the world.
        axes = new("ShaderNodeSeparateXYZ")
        link(new("ShaderNodeTexCoord").outputs["Generated"], axes.inputs[0])
        frame = new("ShaderNodeCombineXYZ")
        for axis, component in enumerate(("X", "Z", "Y")):
            link(axes.outputs[component], frame.inputs[axis])
        orient = new("ShaderNodeVectorMath")
        orient.operation = "MULTIPLY"
        orient.inputs[1].default_value = (1, -1, -1)
        link(frame.outputs[0], orient.inputs[0])
        texture = new("ShaderNodeTexEnvironment")
        texture.image = read_image(stream, source)
        link(orient.outputs[0], texture.inputs["Vector"])
        background = tree.nodes["Background"]
        link(texture.outputs["Color"], background.inputs["Color"])
        background.inputs["Strength"].default_value = source["strength"]
        return

    mix = new("ShaderNodeMixRGB")
    link(new("ShaderNodeLightPath").outputs["Is Camera Ray"], mix.inputs[0])
    for slot, key in enumerate(("environment", "sky"), 1):
        if slot == 1 and packet.get("uniformEnvironment") is not None:
            mix.inputs[slot].default_value = (*packet["uniformEnvironment"], 1.0)
        elif packet[key]:
            pixels = np.ones((512, 1024, 4), "f")
            pixels[:, :, :3] = np.fromfile(stream, "<f4", 512*1024*3).reshape(512, 1024, 3)
            texture = new("ShaderNodeTexEnvironment")
            texture.image = image(pixels)
            link(texture.outputs[0], mix.inputs[slot])
        elif slot == 2:
            mix.inputs[slot].default_value = packet["background"]
            scene.render.film_transparent = packet["background"][3] == 0
        else:
            mix.inputs[slot].default_value = (0, 0, 0, 1)
    # A uniform sky of radiance E/pi produces diffuse irradiance E.
    if any(packet["ambient"]) or np.any(packet["gradients"]):
        ambient = new("ShaderNodeVectorMath")
        ambient.operation = "ADD"
        ambient.inputs[0].default_value = np.asarray(packet["ambient"]) / math.pi
        if mix.inputs[1].is_linked:
            link(mix.inputs[1].links[0].from_socket, ambient.inputs[1])
        result = ambient.outputs[0]
        direction = new("ShaderNodeSeparateXYZ")
        link(new("ShaderNodeTexCoord").outputs["Generated"], direction.inputs[0])
        for index, coefficient in enumerate(packet["gradients"]):
            scale = new("ShaderNodeVectorMath")
            scale.operation = "SCALE"
            scale.inputs[0].default_value = np.asarray(coefficient) * (1.5 / math.pi)
            link(direction.outputs[index], scale.inputs["Scale"])
            add = new("ShaderNodeVectorMath")
            add.operation = "ADD"
            link(result, add.inputs[0])
            link(scale.outputs[0], add.inputs[1])
            result = add.outputs[0]
        link(result, mix.inputs[1])
    link(mix.outputs[0], tree.nodes["Background"].inputs[0])


def material():
    """Allocate an independent shader tree without startup nodes."""
    mat = bpy.data.materials.new("Surface")
    mat.use_nodes = True
    mat.node_tree.nodes.clear()
    return mat


OPERATORS = {
    "group": "ShaderNodeGroup",
    "blackbody": "ShaderNodeBlackbody",
    "wavelength": "ShaderNodeWavelength",
    "gabor": "ShaderNodeTexGabor",
    "output": "ShaderNodeOutputMaterial",
    "principled": "ShaderNodeBsdfPrincipled",
    "diffuse": "ShaderNodeBsdfDiffuse",
    "toon": "ShaderNodeBsdfToon",
    "sheen": "ShaderNodeBsdfSheen",
    "volumeAbsorption": "ShaderNodeVolumeAbsorption",
    "volumeScatter": "ShaderNodeVolumeScatter",
    "volumeCoefficients": "ShaderNodeVolumeCoefficients",
    "principledVolume": "ShaderNodeVolumePrincipled",
    "translucent": "ShaderNodeBsdfTranslucent",
    "glass": "ShaderNodeBsdfGlass",
    "refraction": "ShaderNodeBsdfRefraction",
    "glossy": "ShaderNodeBsdfAnisotropic",
    "metallic": "ShaderNodeBsdfMetallic",
    "holdout": "ShaderNodeHoldout",
    "rayPortal": "ShaderNodeBsdfRayPortal",
    "transparent": "ShaderNodeBsdfTransparent",
    "emission": "ShaderNodeEmission",
    "mixSurface": "ShaderNodeMixShader",
    "addSurface": "ShaderNodeAddShader",
    "color": "ShaderNodeRGB",
    "number": "ShaderNodeValue",
    "math": "ShaderNodeMath",
    "vectorMath": "ShaderNodeVectorMath",
    "clamp": "ShaderNodeClamp",
    "mixColor": "ShaderNodeMixRGB",
    "combine": "ShaderNodeCombineXYZ",
    "separate": "ShaderNodeSeparateXYZ",
    "coordinates": "ShaderNodeTexCoord",
    "mapping": "ShaderNodeMapping",
    "image": "ShaderNodeTexImage",
    "environmentTexture": "ShaderNodeTexEnvironment",
    "skyTexture": "ShaderNodeTexSky",
    "iesTexture": "ShaderNodeTexIES",
    "lightPath": "ShaderNodeLightPath",
    "attribute": "ShaderNodeAttribute",
    "vertexColor": "ShaderNodeVertexColor",
    "objectInfo": "ShaderNodeObjectInfo",
    "wireframe": "ShaderNodeWireframe",
    "ambientOcclusion": "ShaderNodeAmbientOcclusion",
    "raycast": "ShaderNodeRaycast",
    "bevel": "ShaderNodeBevel",
    "geometry": "ShaderNodeNewGeometry",
    "cameraData": "ShaderNodeCameraData",
    "lightFalloff": "ShaderNodeLightFalloff",
    "background": "ShaderNodeBackground",
    "outputWorld": "ShaderNodeOutputWorld",
    "normalMap": "ShaderNodeNormalMap",
    "checker": "ShaderNodeTexChecker",
    "noise": "ShaderNodeTexNoise",
    "whiteNoise": "ShaderNodeTexWhiteNoise",
    "voronoi": "ShaderNodeTexVoronoi",
    "radialTiling": "ShaderNodeRadialTiling",
    "wave": "ShaderNodeTexWave",
    "gradient": "ShaderNodeTexGradient",
    "colorRamp": "ShaderNodeValToRGB",
    "mapRange": "ShaderNodeMapRange",
    "invert": "ShaderNodeInvert",
    "gamma": "ShaderNodeGamma",
    "luminance": "ShaderNodeRGBToBW",
    "brightnessContrast": "ShaderNodeBrightContrast",
    "hueSaturation": "ShaderNodeHueSaturation",
    "combineColor": "ShaderNodeCombineColor",
    "separateColor": "ShaderNodeSeparateColor",
    "vectorRotate": "ShaderNodeVectorRotate",
    "vectorTransform": "ShaderNodeVectorTransform",
    "displacement": "ShaderNodeDisplacement",
    "vectorDisplacement": "ShaderNodeVectorDisplacement",
    "tangent": "ShaderNodeTangent",
    "bump": "ShaderNodeBump",
    "uvMap": "ShaderNodeUVMap",
    "brick": "ShaderNodeTexBrick",
    "magic": "ShaderNodeTexMagic",
    "normal": "ShaderNodeNormal",
    "squeeze": "ShaderNodeSqueeze",
    "mix": "ShaderNodeMix",
    "floatCurve": "ShaderNodeFloatCurve",
    "colorCurve": "ShaderNodeRGBCurve",
    "vectorCurve": "ShaderNodeVectorCurve",
    "fresnel": "ShaderNodeFresnel",
    "layerWeight": "ShaderNodeLayerWeight",
}
SOCKETS = {
    "temperature": "Temperature",
    "wavelength": "Wavelength",
    "frequency": "Frequency",
    "blend": "Blend",
    "facing": "Facing",
    "fresnel": "Fresnel",
    "surface": "Surface",
    "volume": "Volume",
    "density": "Density",
    "absorptionColor": "Absorption Color",
    "blackbodyIntensity": "Blackbody Intensity",
    "blackbodyTint": "Blackbody Tint",
    "diameter": "Diameter",
    "backscatter": "Backscatter",
    "first": "Shader",
    "second": "Shader_001",
    "color": "Color",
    "colorA": "Color1",
    "colorB": "Color2",
    "factor": "Fac",
    "ao": "AO",
    "value": "Value",
    "b": "Value_001",
    "c": "Value_002",
    "vector": "Vector",
    "vectorB": "Vector_001",
    "vectorC": "Vector_002",
    "x": "X",
    "y": "Y",
    "z": "Z",
    "uv": "UV",
    "generated": "Generated",
    "tangent": "Tangent",
    "scale": "Scale",
    "offset": "Location",
    "rotation": "Rotation",
    "strength": "Strength",
    "smooth": "Smooth",
    "isCameraRay": "Is Camera Ray",
    "isShadowRay": "Is Shadow Ray",
    "isDiffuseRay": "Is Diffuse Ray",
    "isGlossyRay": "Is Glossy Ray",
    "isSingularRay": "Is Singular Ray",
    "isReflectionRay": "Is Reflection Ray",
    "isTransmissionRay": "Is Transmission Ray",
    "isVolumeScatterRay": "Is Volume Scatter Ray",
    "rayLength": "Ray Length",
    "rayDepth": "Ray Depth",
    "diffuseDepth": "Diffuse Depth",
    "glossyDepth": "Glossy Depth",
    "transparentDepth": "Transparent Depth",
    "transmissionDepth": "Transmission Depth",
    "portalDepth": "Portal Depth",
    "quadratic": "Quadratic",
    "linear": "Linear",
    "constant": "Constant",
    "normal": "Normal",
    "min": "Min",
    "max": "Max",
    "baseColor": "Base Color",
    "roughness": "Roughness",
    "metalness": "Metallic",
    "ior": "IOR",
    "opacity": "Alpha",
    "diffuseRoughness": "Diffuse Roughness",
    "specular": "Specular IOR Level",
    "specularTint": "Specular Tint",
    "edgeTint": "Edge Tint",
    "extinction": "Extinction",
    "anisotropy": "Anisotropic",
    "anisotropyRotation": "Anisotropic Rotation",
    "transmission": "Transmission Weight",
    "coat": "Coat Weight",
    "coatRoughness": "Coat Roughness",
    "sheen": "Sheen Weight",
    "sheenRoughness": "Sheen Roughness",
    "sheenTint": "Sheen Tint",
    "emissionColor": "Emission Color",
    "emissionStrength": "Emission Strength",
    "filmThickness": "Thin Film Thickness",
    "filmIor": "Thin Film IOR",
    "stretch": "Anisotropy",
    "detail": "Detail",
    "lacunarity": "Lacunarity",
    "distortion": "Distortion",
    "randomness": "Randomness",
    "w": "W",
    "position": "Position",
    "radius": "Radius",
    "exponent": "Exponent",
    "sides": "Sides",
    "roundness": "Roundness",
    "phase": "Phase Offset",
    "fromMin": "From Min",
    "fromMax": "From Max",
    "toMin": "To Min",
    "toMax": "To Max",
    "gamma": "Gamma",
    "brightness": "Bright",
    "contrast": "Contrast",
    "hue": "Hue",
    "saturation": "Saturation",
    "red": "Red",
    "green": "Green",
    "blue": "Blue",
    "center": "Center",
    "axis": "Axis",
    "angle": "Angle",
    "height": "Height",
    "midlevel": "Midlevel",
    "displacement": "Displacement",
    "distance": "Distance",
    "alpha": "Alpha",
    "size": "Size",
    "width": "Width",
    "dot": "Dot",
    "mortar": "Mortar",
    "joint": "Mortar Size",
    "smoothness": "Mortar Smooth",
    "bias": "Bias",
    "detailScale": "Detail Scale",
}
PROPERTIES = {
    "component": "component",
    "distribution": "distribution",
    "convention": "convention",
    "invert": "invert",
    "operation": "operation",
    "saturate": "use_clamp",
    "mode": "blend_type",
    "limits": "clamp_type",
    "transform": "vector_type",
    "vectorType": "vector_type",
    "space": "space",
    "convertFrom": "convert_from",
    "convertTo": "convert_to",
    "rotationType": "rotation_type",
    "normalize": "normalize"
}
VOLUME_ATTRIBUTES = {
    "colorAttribute": "Color Attribute",
    "densityAttribute": "Density Attribute",
    "temperatureAttribute": "Temperature Attribute",
}


def properties(node, record):
    """Translate editor enums and color stops into the reference engine."""
    kind = record["type"]
    if kind == "principledVolume":
        # These grid names are string socket defaults. Leave omitted names at
        # the host defaults and preserve an explicit empty string verbatim.
        for name, value in record.get("properties", {}).items():
            if name not in VOLUME_ATTRIBUTES or not isinstance(value, str):
                raise ValueError(f"Invalid Principled Volume attribute {name}={value!r}")
            node.inputs[VOLUME_ATTRIBUTES[name]].default_value = value
        return
    if kind in ("volumeScatter", "volumeCoefficients"):
        settings = record.get("properties", {})
        phase = settings.get("phase", "HENYEY_GREENSTEIN")
        if set(settings) - {"phase"} or phase not in {
            "HENYEY_GREENSTEIN", "DRAINE", "MIE", "FOURNIER_FORAND", "RAYLEIGH"
        }:
            raise ValueError(f"Unsupported volume phase settings {settings}")
        node.phase = phase
        return
    if kind == "skyTexture":
        # A new Blender sky defaults to multiple scattering. Select the authored
        # model first, including for a record with no explicit properties.
        settings = record.get("properties", {})
        model = settings.get("skyType", "PREETHAM")
        extra = set(settings) - {"skyType", "sunDirection", "turbidity"}
        if model != "PREETHAM" or extra:
            raise ValueError(f"Unsupported sky model {model} or properties {sorted(extra)}")
        node.sky_type = model
        direction = settings.get("sunDirection", (0.0, 0.0, 1.0))
        norm = math.hypot(*direction)
        if not 0.0 < norm < math.inf:
            raise ValueError("Sky Texture requires a finite nonzero sun direction")
        node.sun_direction = tuple(axis / norm for axis in direction)
        node.turbidity = settings.get("turbidity", 2.2)
        return
    if "curves" in record or "curveExtension" in record:
        mapping = node.mapping
        mapping.initialize()
        mapping.use_clip = False
        mapping.extend = record.get("curveExtension", "EXTRAPOLATED")
        handles = record.get("curveHandles", {})
        curves = record.get("curves", {})
        if set(handles) - set(curves):
            raise ValueError("Handle list without an authored curve")
        for channel, points in curves.items():
            curve = mapping.curves[int(channel)]
            curve.points[0].location = points[0]
            curve.points[-1].location = points[-1]
            for x, y in points[1:-1]:
                curve.points.new(x, y)
            modes = handles.get(channel, ["VECTOR"] * len(points))
            for point, mode in zip(curve.points, modes, strict=True):
                point.handle_type = mode
        mapping.update()
    if "ramp" in record:
        elements = node.color_ramp.elements
        stops = record["ramp"]
        elements[0].position, elements[0].color = stops[0]
        elements[1].position, elements[1].color = stops[-1]
        # Inserting a stop can move both endpoints in the host's contiguous storage.
        for position, color in stops[1:-1]:
            elements.new(position).color = color
    for name, value in record.get("properties", {}).items():
        if kind == "wireframe" and name == "usePixelSize":
            node.use_pixel_size = value
        elif kind == "raycast":
            node.only_local = value
        elif kind == "bevel" and name == "samples":
            node.samples = value
        elif kind == "ambientOcclusion":
            setattr(node, {"samples": "samples", "inside": "inside", "onlyLocal": "only_local"}[name], value)
        elif kind == "attribute":
            setattr(node, {"attributeName": "attribute_name", "attributeType": "attribute_type"}[name], value)
        elif kind == "tangent":
            setattr(node, {"directionType": "direction_type", "axis": "axis", "uvMap": "uv_map"}[name], value)
        elif kind == "vertexColor" and name == "layerName":
            node.layer_name = value
        elif kind == "metallic" and name == "fresnelType":
            node.fresnel_type = value
        elif kind == "environmentTexture":
            setattr(node, name, value.title() if name == "interpolation" else value)
        elif kind == "colorRamp":
            node.color_ramp.interpolation = "EASE" if value == "SMOOTH" else value
        elif kind == "voronoi":
            setattr(node, {"dimensions": "voronoi_dimensions", "metric": "distance",
                           "feature": "feature", "normalize": "normalize"}[name], value)
        elif kind == "noise":
            setattr(node, {"dimensions": "noise_dimensions", "fractal": "noise_type",
                           "normalize": "normalize"}[name], value)
        elif kind == "whiteNoise" and name == "dimensions":
            node.noise_dimensions = value
        elif kind == "gabor":
            node.gabor_type = value
        elif kind == "wave":
            shape = record["properties"].get("shape", "BANDS")
            axis = "bands_direction" if shape == "BANDS" else "rings_direction"
            setattr(node, {"shape": "wave_type", "axis": axis, "profile": "wave_profile"}[name], value)
        elif kind == "normal":
            node.outputs["Normal"].default_value = Vector(value).normalized()
        elif kind == "brick":
            setattr(node, {"offsetFrequency": "offset_frequency", "squashFrequency": "squash_frequency"}.get(name, name), value)
        elif kind == "magic":
            node.turbulence_depth = value
        elif kind == "mix":
            setattr(node, {"dataType": "data_type", "clampFactor": "clamp_factor", "saturate": "clamp_result"}[name], value)
        elif kind == "gradient":
            node.gradient_type = value
        elif kind == "mapRange":
            if name == "saturate":
                node.clamp = value
            else:
                node.interpolation_type = {"SMOOTH": "SMOOTHSTEP", "SMOOTHER": "SMOOTHERSTEP"}.get(value, value)
        else:
            setattr(node, PROPERTIES[name], value)


def group_tree(definition, textures):
    """Build a real Blender interface and connect its internal producers independently."""
    tree = bpy.data.node_groups.new("Shared material", "ShaderNodeTree")
    types = {"float": "NodeSocketFloat", "value": "NodeSocketFloat",
             "color": "NodeSocketColor", "vector": "NodeSocketVector",
             "vec3": "NodeSocketVector", "surface": "NodeSocketShader"}
    for name, (index, socket) in definition["inputs"].items():
        port = tree.interface.new_socket(name=name, in_out="INPUT", socket_type=types[socket])
        if socket != "surface":
            port.default_value = definition["nodes"][index]["outputs"][socket]
    for name, domain in definition["domains"].items():
        tree.interface.new_socket(name=name, in_out="OUTPUT", socket_type=types[domain])
    entry = tree.nodes.new("NodeGroupInput")
    exit_node = tree.nodes.new("NodeGroupOutput")
    arguments = {index: {socket: entry.outputs[name]}
                 for name, (index, socket) in definition["inputs"].items()}
    outputs = populate_tree(tree, definition["nodes"], textures, arguments)
    for name, (index, socket) in definition["outputs"].items():
        if not tree.links.new(outputs[index][socket], exit_node.inputs[name]).is_valid:
            raise ValueError(f"Invalid group output {name}")
    return tree


def populate_tree(tree, records, textures, arguments):
    """Connect local records without flattening nested shader groups."""
    outputs = []
    for index, record in enumerate(records):
        if record["type"] == "groupInput":
            outputs.append(arguments[index])
            continue
        node = tree.nodes.new(OPERATORS[record["type"]])
        if record["type"] == "group":
            node.node_tree = group_tree(record["definition"], textures)
        if record["image"] is not None:
            node.image = textures[record["image"]]
            if record["type"] == "image":
                node.interpolation = node.image["nxr_filter"]
                node.extension = node.image["nxr_wrap"]
        properties(node, record)
        inputs = {key: item for item in node.inputs for key, ref in SOCKETS.items()
                  if ref == item.identifier}
        sources = {key: item for item in node.outputs for key, ref in SOCKETS.items()
                   if ref == item.identifier}
        if record["type"] in {"noise", "voronoi", "gradient", "wave", "luminance", "mapRange","clamp"}:
            sources["value"] = node.outputs["Fac"] if record["type"] in {"gradient", "wave"} else node.outputs[0]
        kind = record["type"]
        if kind in {"rayPortal", "raycast"}:
            inputs.update(position=node.inputs["Position"], direction=node.inputs["Direction"])
        if kind == "raycast":
            inputs["length"] = node.inputs["Length"]
            sources.update(isHit=node.outputs["Is Hit"], selfHit=node.outputs["Self Hit"],
                           hitDistance=node.outputs["Hit Distance"],
                           hitPosition=node.outputs["Hit Position"], hitNormal=node.outputs["Hit Normal"])
        if kind == "objectInfo":
            sources.update(location=node.outputs["Location"], color=node.outputs["Color"],
                           alpha=node.outputs["Alpha"], objectIndex=node.outputs["Object Index"],
                           materialIndex=node.outputs["Material Index"], random=node.outputs["Random"])
        if kind == "geometry":
            sources.update(position=node.outputs["Position"], normal=node.outputs["Normal"],
                           trueNormal=node.outputs["True Normal"], incoming=node.outputs["Incoming"],
                           backfacing=node.outputs["Backfacing"], parametric=node.outputs["Parametric"],
                           tangent=node.outputs["Tangent"], pointiness=node.outputs["Pointiness"],
                           randomPerIsland=node.outputs["Random Per Island"])
        if kind == "cameraData":
            sources.update(vector=node.outputs["View Vector"], viewZDepth=node.outputs["View Z Depth"],
                           viewDistance=node.outputs["View Distance"])
        if kind == "iesTexture":
            # Blender parses the original measurement independently of the native grid.
            node.mode = "INTERNAL"
            if "photometry" in record:
                source = bpy.data.texts.new("Measured profile")
                source.write(record["photometry"])
                node.ies = source
            sources["factor"] = node.outputs[0]
        if kind == "noise":
            inputs.update({item.identifier.lower(): item for item in node.inputs
                           if item.enabled and item.identifier in {"Offset", "Gain"}})
        if kind == "radialTiling":
            sources.update(vector=node.outputs["Segment Coordinates"], id=node.outputs["Segment ID"],
                           width=node.outputs["Segment Width"], rotation=node.outputs["Segment Rotation"])
        if kind == "voronoi" and node.feature == "SMOOTH_F1":
            inputs["smoothness"] = next(item for item in node.inputs if item.identifier == "Smoothness")
        if kind == "volumeCoefficients":
            inputs.update(absorption=node.inputs["Absorption Coefficients"],
                          scatter=node.inputs["Scatter Coefficients"],
                          emission=node.inputs["Emission Coefficients"])
        if kind in ("metallic", "principledVolume") or (
                kind in ("volumeScatter", "volumeCoefficients") and
                node.phase in ("HENYEY_GREENSTEIN", "DRAINE")):
            inputs["anisotropy"] = node.inputs["Anisotropy"]
        if kind == "gabor":
            inputs.update(anisotropy=node.inputs[3], angle=node.inputs[4], direction=node.inputs[5])
            sources.update(value=node.outputs[0], phase=node.outputs[1], intensity=node.outputs[2])
        if kind in {"floatCurve", "vectorCurve"}:
            inputs["factor"] = node.inputs[0]
        if kind in {"checker", "brick", "magic"}:
            sources["value"] = node.outputs["Fac"]
        if kind == "brick":
            inputs.update(width=node.inputs["Brick Width"], height=node.inputs["Row Height"])
        if kind == "wave":
            inputs["roughness"] = node.inputs["Detail Roughness"]
        if kind == "mix":
            aliases = {"factor": "Factor_Float", "a": "A_Float", "b": "B_Float",
                       "vectorA": "A_Vector", "vectorB": "B_Vector",
                       "colorA": "A_Color", "colorB": "B_Color"}
            inputs = {key: item for item in node.inputs for key, ref in aliases.items()
                      if ref == item.identifier}
            sources = {key: item for item in node.outputs for key, ref in
                       (("value", "Result_Float"), ("vector", "Result_Vector"), ("color", "Result_Color"))
                       if ref == item.identifier}
        if kind == "group":
            inputs = {socket.name: socket for socket in node.inputs}
            sources = {socket.name: socket for socket in node.outputs}
        elif node.outputs and node.outputs[0].type == 'SHADER':
            volume = kind in ("volumeAbsorption", "volumeScatter", "volumeCoefficients",
                              "principledVolume")
            sources["volume" if volume else "surface"] = node.outputs[0]
        for name, value in record.get("inputs", {}).items():
            if ((kind in {"rayPortal", "raycast"} and name in ("position", "direction"))
                    or (kind in {"ambientOcclusion", "bevel"} and name == "normal")):
                # These hidden inputs use built-ins when unlinked. A literal
                # vector needs a real producer, including an explicit origin.
                if name not in record["links"]:
                    xyz = tree.nodes.new("ShaderNodeCombineXYZ")
                    for axis, component in enumerate(value):
                        xyz.inputs[axis].default_value = component
                    if not tree.links.new(xyz.outputs[0], inputs[name]).is_valid:
                        raise ValueError(f"Disconnected {kind} {name}")
                continue
            if kind == "radialTiling" and name == "vector":
                value = value[:2]
            inputs[name].default_value = value
        for name, value in record.get("outputs", {}).items():
            sources[name].default_value = value
        for name, (index, output) in record["links"].items():
            if output not in outputs[index]:
                raise ValueError(f"Missing translated output {records[index]['type']}.{output}")
            source = outputs[index][output]
            if not source.enabled or not inputs[name].enabled:
                raise ValueError(f"Disabled socket {node.bl_idname}.{name}")
            edge = tree.links.new(source, inputs[name])
            if not edge.is_valid:
                raise ValueError(f"Invalid socket link {node.bl_idname}.{name}")
        outputs.append(sources)
    return outputs


def graph(records, textures):
    """Instantiate actual Cycles closures, using stable socket identifiers for duplicate names."""
    mat = material()
    populate_tree(mat.node_tree, records, textures, {})
    return mat


def imported(record, textures, descriptions):
    """Translate ordinary imported materials without changing their UV channel conventions."""
    mat = material()
    new, link = mat.node_tree.nodes.new, mat.node_tree.links.new

    def texture(index):
        info = descriptions[index]
        source = new("ShaderNodeTexImage")
        source.image = textures[index]
        source.extension = ("EXTEND", "REPEAT", "MIRROR")[info["wrap"]]
        source.interpolation = "Linear" if info["linear"] else "Closest"
        uv = new("ShaderNodeUVMap")
        uv.uv_map = f"UV{info['channel']}"
        result = uv.outputs[0]
        if info["uv"] != [1, 0, 0, 0, 1, 0]:
            combine = new("ShaderNodeCombineXYZ")
            for channel, (a, b, offset) in enumerate(np.reshape(info["uv"], (2, 3))):
                dot = new("ShaderNodeVectorMath")
                dot.operation = "DOT_PRODUCT"
                link(result, dot.inputs[0])
                dot.inputs[1].default_value = (a, b, 0)
                add = new("ShaderNodeMath")
                link(dot.outputs["Value"], add.inputs[0])
                add.inputs[1].default_value = offset
                link(add.outputs[0], combine.inputs[channel])
            result = combine.outputs[0]
        link(result, source.inputs[0])
        return source.outputs[0]

    def color(socket, tint, index):
        socket.default_value = tint
        if index is not None:
            product = new("ShaderNodeVectorMath")
            product.operation = "MULTIPLY"
            product.inputs[0].default_value = tint[:3]
            link(texture(index), product.inputs[1])
            link(product.outputs[0], socket)

    if record["lit"]:
        bsdf = new("ShaderNodeBsdfPrincipled")
        inputs = bsdf.inputs
        inputs["IOR"].default_value = record["ior"]
        inputs["Transmission Weight"].default_value = record["transmission"]
        inputs["Coat Weight"].default_value = record["coat"]
        inputs["Alpha"].default_value = record["opacity"] * record["tint"][3]
        inputs["Specular IOR Level"].default_value = 0 if record["diffuse"] else 0.5
        inputs["Emission Strength"].default_value = record["strength"]
        color(inputs["Emission Color"], record["emission"], record["emissive_map"])
        if record["normal"] is not None:
            normal = new("ShaderNodeNormalMap")
            link(texture(record["normal"]), normal.inputs["Color"])
            link(normal.outputs[0], inputs["Normal"])
        if record["packed"] is not None:
            channels = new("ShaderNodeSeparateColor")
            link(texture(record["packed"]), channels.inputs[0])
        for index, key in enumerate(("Roughness", "Metallic"), 1):
            inputs[key].default_value = record[key.lower()]
            if record["packed"] is not None:
                scale = new("ShaderNodeMath")
                scale.operation = "MULTIPLY"
                scale.inputs[0].default_value = record[key.lower()]
                link(channels.outputs[index], scale.inputs[1])
                link(scale.outputs[0], inputs[key])
    else:
        bsdf = new("ShaderNodeEmission")
    color(bsdf.inputs[0], record["tint"], record["map"])
    link(bsdf.outputs[0], new("ShaderNodeOutputMaterial").inputs["Surface"])
    return mat


def geometry(scene, packet, stream):
    """Restore transformed positions, corner UVs and world normals for each captured draw."""
    vertices, faces = packet["vertices"], packet["faces"]
    vertex = np.fromfile(stream, "<f4", vertices*19).reshape(-1, 19)
    face = np.fromfile(stream, "<u4", faces*7).reshape(-1, 7)
    xyz = np.fromfile(stream, "<f4", faces*12).reshape(-1, 3, 4)[:, :, :3]
    world(scene, packet, stream)
    textures = [read_image(stream, info) for info in packet["images"]]
    if stream.read(1):
        raise ValueError("Unexpected packet layout")
    graphs = [graph(records, textures) for records in packet["graphs"]]
    if not faces:
        return
    # Preserve the original draw identity for generated coordinates and volume boundaries.
    indices = face[:, :3].copy()
    positions = np.zeros((vertices, 3), "f")
    positions[indices.ravel()] = xyz.reshape(-1, 3)
    winding = np.cross(xyz[:, 1] - xyz[:, 0], xyz[:, 2] - xyz[:, 0])
    flip = (winding * face[:, 4:].view("<f4")).sum(axis=1) < 0
    indices[flip] = indices[flip, ::-1]
    starts = np.r_[0, np.flatnonzero(np.diff(face[:, 3])) + 1, faces]
    for start, end in zip(starts, starts[1:]):
        record = packet["materials"][face[start, 3]]
        mat = (graphs[record["graph"]] if "graph" in record else
               imported(record, textures, packet["images"]))
        corners = indices[start:end].ravel()
        used, local = np.unique(corners, return_inverse=True)
        mesh = bpy.data.meshes.new("Mesh")
        obj = attach(scene, mesh)
        coordinates = positions[used]
        normals = vertex[used, :3].copy()
        if info := record.get("object"):
            # The packet already contains world-space vertices. Restore the
            # original origin once, keeping the projected triangles unchanged.
            if info["name"]:
                obj.name = info["name"]
            for name, value in info.get("attributes", {}).items():
                obj[name] = value
            obj.color = info["color"]
            obj.pass_index = info["index"]
            obj.location = info["origin"]
            coordinates -= np.asarray(info["origin"], dtype="f")
            if "basis" in info:
                # The serialized basis contains columns. With row vectors
                # the position uses the inverse and the normal its transpose.
                basis = np.asarray(info["basis"], dtype="f")
                obj.matrix_world = Matrix.Translation(Vector(info["origin"])) @ Matrix(
                    info["basis"]).transposed().to_4x4()
                coordinates = coordinates @ np.linalg.inv(basis)
                normals = normals @ basis.T
            if mat.pass_index != info["materialIndex"]:
                mat = mat.copy()
                mat.pass_index = info["materialIndex"]
        mesh.materials.append(mat)
        mesh.vertices.add(len(used))
        mesh.vertices.foreach_set("co", coordinates.ravel())
        mesh.loops.add(len(corners))
        mesh.loops.foreach_set("vertex_index", local.astype("i").ravel())
        mesh.polygons.add(end-start)
        mesh.polygons.foreach_set("loop_start", np.arange(end-start, dtype="i") * 3)
        # A triangle with three zero normals requests its geometric normal.
        # Smooth shading would introduce a normal encoding round trip here.
        lengths = np.linalg.norm(normals, axis=1)
        smooth = (lengths[local].reshape(-1, 3) > 0).any(axis=1)
        mesh.polygons.foreach_set("use_smooth", smooth)
        mesh.update(calc_edges=True)
        if smooth.any():
            normals /= np.maximum(lengths[:, None], 1e-20)
            mesh.normals_split_custom_set_from_vertices(normals)
        if layer := record.get("colorLayer", "Color"):
            colors = mesh.color_attributes.new(name=layer, type="FLOAT_COLOR", domain="CORNER")
            colors.data.foreach_set("color", vertex[corners, 7:11].ravel())
            mesh.color_attributes.active_color = colors
            mesh.color_attributes.render_color_index = mesh.color_attributes.active_color_index
        for i in range(4):
            uv = mesh.uv_layers.new(name=f"UV{i}" if i else record.get("uvLayer", "UV0"))
            uv.data.foreach_set("uv", vertex[corners, 11+2*i:13+2*i].ravel())
        mesh.uv_layers.active_index = 0
        mesh.update()


def render(root, backend, *, high_quality_normals=False):
    """Deliver full precision scene-linear pixels in top-down order."""
    packet = json.loads((root / "scene.json").read_text(encoding="utf-8"))
    bpy.ops.wm.read_factory_settings(use_empty=True)
    scene = bpy.context.scene
    device = configure(scene, packet, backend)
    for name, value in packet.get("viewAttributes", {}).items():
        bpy.context.view_layer[name] = value
    if high_quality_normals:
        scene.render.use_high_quality_normals = True
        if not scene.render.use_high_quality_normals:
            raise RuntimeError("Blender high precision normals unavailable")
    camera(scene, packet)
    for source in packet["lights"]:
        light(scene, source)
    with (root / "scene.bin").open("rb") as stream:
        geometry(scene, packet, stream)
    if backend == "CPU" and (root / "audit.json").exists():
        # All fixtures are coplanar, with a black indirect world. Only the zero-angle
        # sun can illuminate them. Do not waste stochastic light picks on zero-PDF
        # emitters. Camera-visible radiance and the BSDFs stay unchanged.
        scene.world.cycles.sampling_method = "NONE"
        for mat in bpy.data.materials:
            mat.cycles.emission_sampling = "NONE"
    capture(scene, packet, root / "frame")
    (root / "device.txt").write_text(device, encoding="utf-8")


def capture(scene, packet, destination):
    """Write one linear EXR and its straight-alpha pixel stream without changing the scene."""
    scene.render.image_settings.file_format = "OPEN_EXR"
    scene.render.image_settings.color_depth = "32"
    scene.render.image_settings.color_mode = "RGBA"
    scene.render.filepath = str(destination.with_suffix(".exr"))
    if "FINISHED" not in bpy.ops.render.render(write_still=True):
        raise RuntimeError("Blender did not finish the requested frame")
    frame = bpy.data.images.load(scene.render.filepath, check_existing=False)
    width, height = packet["size"]
    pixels = np.empty(width * height * 4, "f")
    frame.pixels.foreach_get(pixels)
    pixels = pixels.reshape(height, width, 4)
    alpha = pixels[:, :, 3:4]
    np.divide(pixels[:, :, :3], alpha, out=pixels[:, :, :3], where=alpha > 0)
    pixels[::-1].tofile(destination.with_suffix(".bin"))
    bpy.data.images.remove(frame)


if __name__ == "__main__":
    render(Path(__file__).parent, sys.argv[sys.argv.index("--") + 1])
