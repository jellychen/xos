"""Compare native volume graphs with actual Blender render results in scene-linear space."""

import json
from pathlib import Path
import runpy
import sys

import bpy
import numpy as np


def validate_phase(graph, branch, column, row, coefficients):
    """Validate the active sockets of each published phase and the second spectral branch."""
    if column == 5:
        if coefficients and row == 2:
            if branch["type"] != "addSurface":
                raise ValueError("Missing additive Mie branch")
        elif branch["type"] != "mixSurface" or abs(branch["inputs"]["factor"] - 0.36) > 1e-6:
            raise ValueError("Missing spectral volume mixture")
        droplets = graph[branch["links"]["second"][0]]
        if (droplets["type"] != "volumeScatter" or droplets["properties"]["phase"] != "MIE"
                or droplets["inputs"]["diameter"] != 20):
            raise ValueError("Wrong droplet branch")
        branch = graph[branch["links"]["first"][0]]
    phase, parameters = (
        ("HENYEY_GREENSTEIN", dict(anisotropy=-0.25)),
        ("RAYLEIGH", {}),
        ("DRAINE", dict(anisotropy=0.34, alpha=0.75)),
        ("FOURNIER_FORAND", dict(ior=1.33, backscatter=0.1)),
        ("MIE", dict(diameter=(0.075, 0.7, 2.5)[row])),
        ("DRAINE", dict(anisotropy=0.34, alpha=0.75)),
    )[column]
    name = "volumeCoefficients" if coefficients else "volumeScatter"
    ports = {"absorption", "scatter", "emission"} if coefficients else {"color", "density"}
    if (branch["type"] != name or branch["properties"]["phase"] != phase
            or set(branch["inputs"]) != ports.union(parameters)
            or any(abs(branch["inputs"][key] - value) > 1e-6 for key, value in parameters.items())):
        raise ValueError(f"Incorrect active sockets for {phase}")
    if coefficients:
        source, port = branch["links"]["emission"]
        linked = graph[source]
        if (linked["type"] != "combine" or port != "vector"
                or set(linked["inputs"]) != {"x", "y", "z"}
                or min(linked["inputs"].values()) <= 0):
            raise ValueError("Missing emission producer")
        for key in ports:
            rgb = branch["inputs"][key]
            if len(rgb) != 3 or min(rgb) < 0 or not np.isfinite(rgb).all():
                raise ValueError("Invalid coefficient vector")
        if row == 0 and column == 0 and any(max(branch["inputs"][k]) > 0 for k in ports):
            raise ValueError("First cell must emit without extinction")


def validate_principled(graph, branch, column, row):
    """Check thermal links, field defaults and independent layering in the actual packet."""
    if row:
        if branch["type"] != ("mixSurface" if row == 1 else "addSurface"):
            raise ValueError("Missing Principled Volume combiner")
        if row == 1 and abs(branch["inputs"]["factor"] - 0.35) > 1e-6:
            raise ValueError("Incorrect volume mixture weight")
        layer = graph[branch["links"]["second"][0]]
        if layer["type"] != ("volumeCoefficients" if column == 5 else "volumeAbsorption"):
            raise ValueError("Unexpected second volume term")
        branch = graph[branch["links"]["first"][0]]
    fields = dict(temperatureAttribute="temperature" if column == 1 else "",
                  densityAttribute="mist" if column == 4 else "density",
                  colorAttribute="mist_tint" if column == 3 else "")
    if (branch["type"] != "principledVolume" or branch["properties"] != fields
            or set(branch["links"]) != {"temperature"}):
        raise ValueError("Missing thermal source or volume attribute")
    producer, output = branch["links"]["temperature"]
    node = graph[producer]
    temperature = (1000, 1800, 1800, 0, 2600, 3800)[column]
    if (node["type"] != "math" or node["properties"]["operation"] != "ADD"
            or output != "value" or node["inputs"] != dict(value=temperature, b=0)):
        raise ValueError("Linked volume temperature changed")
    values = branch["inputs"]
    if (set(values) != {"color", "absorptionColor", "density", "anisotropy", "emissionStrength",
                         "emissionColor", "blackbodyIntensity", "blackbodyTint", "temperature"}
            or values["density"] != (0 if column < 3 else 0.5)
            or not np.isclose(values["blackbodyIntensity"], (1, 0.45, 0.45, 0, 0.21, 0.06)[column])
            or not np.isclose(values["emissionStrength"], (0, 0, 0, 0.16, 0.07, 0.07)[column])
            or not np.allclose(values["absorptionColor"], [0.04, 0.25, 0.16, 1])):
        raise ValueError("Unexpected Principled Volume inputs")


def validate(packet, live, family="scatter", depth=None):
    """Check the material terminals and graph wiring before independent Blender execution."""
    width, height = (1280, 720) if live else (160, 90)
    coefficients = family == "coefficients"
    phases = coefficients or family == "phases"
    sun = [0, 0, -1] if live or family == "scatter" else [0.51 ** 0.5, 0, -0.7]
    samples = 16 if live else 128 if family == "scatter" else 256
    if depth is None:
        if len(packet["lights"]) != 1 or not np.allclose(packet["lights"][0]["position"], sun):
            raise ValueError("Expected one directional light")
    else:
        samples = 512
        if (live or not coefficients or depth not in (0, 1, 2) or packet["lights"] or
                packet["background"] != [0, 0, 0, 1] or packet["environment"] or packet["sky"]):
            raise ValueError("The depth probe requires isolated volume emission")
    if (packet["size"] != [width, height] or packet["bounces"] != (1 if depth is None else depth)
            or packet["samples"] != samples or len(packet["graphs"]) != 18):
        raise ValueError("Unexpected volume scattering scene or sample budget")
    for index, graph in enumerate(packet["graphs"]):
        row, column = divmod(index, 6)
        terminal = graph[-1]
        if terminal["type"] != "output" or set(terminal["links"]) != {"volume"}:
            raise ValueError("Expected an independent volume terminal")
        root = graph[terminal["links"]["volume"][0]]
        if family == "principled":
            validate_principled(graph, root, column, row)
            continue
        if coefficients and column == 5:
            validate_phase(graph, root, column, row, True)
            continue
        direct = "volumeCoefficients" if coefficients else "volumeScatter"
        if phases and column == 5:
            direct = "mixSurface"
        if root["type"] != (direct, "mixSurface", "addSurface")[row]:
            raise ValueError("Unexpected volume closure or composition")
        scatter = root if not row else graph[root["links"]["first"][0]]
        if row and graph[root["links"]["second"][0]]["type"] != "volumeAbsorption":
            raise ValueError("Missing absorption closure")
        if phases:
            validate_phase(graph, scatter, column, row, coefficients)
        elif (scatter["type"] != "volumeScatter" or
                abs(scatter["inputs"]["anisotropy"] - (column * 0.18 - 0.4)) > 1e-6):
            raise ValueError("Incorrect volume phase or column order")
    return height, width, 4


def region_means(frame):
    """Read the central square of each closed box, away from the projected edges."""
    scale = frame.shape[1] // 160
    return np.asarray([
        frame[(y-7)*scale:(y+7)*scale, (x-7)*scale:(x+7)*scale, :3].mean(axis=(0, 1))
        for y in (18, 45, 72) for x in (13, 40, 66, 93, 120, 146)
    ])


def compare(root, backend, family="scatter", depth=None):
    """Keep full-frame error, interior statistics and strict pixel agreement separate."""
    if backend not in ("EEVEE", "CPU"):
        raise ValueError("Select EEVEE or CPU")
    live = backend == "EEVEE"
    packet = json.loads((root / "scene.json").read_bytes())
    shape = validate(packet, live, family, depth)
    native = np.fromfile(root / "native.bin", "u1" if live else "<f4").reshape(shape)
    host = runpy.run_path(str(Path(__file__).parent / "reference/render.py"))
    host["render"](root, backend)
    reference = np.fromfile(root / "frame.bin", "<f4").reshape(shape)
    if not np.isfinite(reference).all() or not np.isfinite(native).all():
        raise ValueError("Nonfinite volume pixels")
    if live:
        if bpy.context.scene.eevee.use_volumetric_shadows:
            raise ValueError("The default forward comparison expects volume shadows disabled")
        # Match the native 8-bit linear target while retaining the original unclamped EXR.
        reference = np.rint(np.clip(reference, 0, 1) * 255)
    scale = 255 if live else 1
    delta = np.abs(native.astype(np.float64) - reference)
    native_means = region_means(native.astype(np.float64)) / scale
    host_means = region_means(reference.astype(np.float64)) / scale
    center = np.abs(native_means - host_means)
    strict = delta.max(axis=-1) > (1 if live else 0.0001)
    rgb = delta[:, :, :3] / scale
    result = dict(family=family, phases=family in ("phases", "coefficients"),
                  coefficients=family == "coefficients", blender=bpy.app.version_string,
                  reference=(root / "device.txt").read_text(),
                  size=packet["size"], samples=packet["samples"], bounces=packet["bounces"],
                  rgbMAE=float(rgb.mean()), rgbMaximum=float(rgb.max()),
                  alphaMaximum=float(delta[:, :, 3].max() / scale),
                  p99=float(np.percentile(rgb, 99)), testedPixels=int(strict.size),
                  strictFailedPixels=int(strict.sum()), strictPassed=not strict.any(),
                  regionMAE=float(center.mean()), regionMaximum=float(center.max()),
                  nativeMeans=native_means.tolist(), referenceMeans=host_means.tolist())
    # Independent stochastic sequences and EEVEE's voxel filtering do not imply pixel equality.
    # Test the energy of every region, as well as the full frame including edges and gaps.
    region_limit = 0.004 if depth is not None else 0.04 if family == "scatter" else 0.02
    result["regionLimit"] = region_limit
    result["frameLimit"] = 0.003 if depth is not None else 0.03
    result["energyPassed"] = (result["alphaMaximum"] < 1e-5 and result["regionMaximum"] < region_limit
                              and result["rgbMAE"] < result["frameLimit"])
    (root / "scattering.json").write_text(json.dumps(result, indent=2), encoding="utf-8")
    print(root.name, {k: v for k, v in result.items() if not k.endswith("Means")})
    return result["energyPassed"]


if __name__ == "__main__":
    engine, *folders = sys.argv[sys.argv.index("--") + 1:]
    emission = folders[:1] == ["--depth"]
    family = "scatter"
    if folders and folders[0] in {"--depth", "--coefficients", "--phases", "--principled"}:
        choice = folders.pop(0)
        family = "coefficients" if emission else choice.removeprefix("--")
    depths = range(3) if emission else [None]
    comparisons = [compare(Path(folder) / str(d) if emission else Path(folder),
                           engine, family, d)
                   for folder in folders for d in depths]
    if not comparisons or not all(comparisons):
        raise RuntimeError("Volume scattering energy comparison failed")
