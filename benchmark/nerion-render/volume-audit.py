"""Compare closed media against Blender and a separate analytic transmittance oracle."""

import json
from pathlib import Path
import runpy
import shutil
import sys

import bpy
import numpy as np


LIMIT = 1e-4


def extinction(column):
    """Compute one column of the analytic volume grid before applying distance."""
    amount = 0.5 * ((column % 8) - 1)
    primary = np.array([0.75, 0.5, 0.0]) * max(amount, 0)
    secondary = np.array([0.0, 0.125, 0.4375])
    sigma = primary if column < 8 else 0.75 * primary + 0.25 * secondary
    return sigma + primary if column >= 12 else sigma


def single_absorber(root, host):
    """Check the Cycles closure budget with a second, analytically equivalent scene."""
    packet = json.loads((root / "scene.json").read_bytes())
    if (packet["size"] not in ([128, 32], [1280, 720]) or packet["bounces"] != 2
            or len(packet["graphs"]) != (64 if packet["size"][0] == 128 else 144)):
        raise ValueError("Expected a refractive volume grid")
    for index, graph in enumerate(packet["graphs"]):
        surface = graph[graph[-1]["links"]["surface"][0]]
        if surface["type"] != "refraction" or surface["links"]:
            raise ValueError("Expected an independent refraction closure")
        # A power of two covers the full coefficient range and preserves
        # the binary fractions used by the original mixed absorption graph.
        color = (1.0 - extinction(index % 16) / 4.0).tolist()
        volume = dict(type="volumeAbsorption", image=None, properties={}, links={},
                      inputs=dict(color=[*color, 1.0], density=4.0))
        output = dict(type="output", image=None,
                      links=dict(volume=[0, "volume"], surface=[1, "surface"]))
        graph[:] = [volume, surface, output]
    control = root / "single-absorber"
    control.mkdir(exist_ok=True)
    (control / "scene.json").write_text(json.dumps(packet), encoding="utf-8")
    shutil.copyfile(root / "scene.bin", control / "scene.bin")
    host["render"](control, "CPU")
    size = int(np.prod(packet["size"]))
    a, b = (np.fromfile(folder / "frame.bin", "<f4").reshape(size, 4)
            for folder in (root, control))
    delta = np.abs(a - b)
    if not np.isfinite(delta).all():
        raise ValueError("Nonfinite Cycles volume control")
    return dict(maximum=float(delta.max()), mae=float(delta.mean()),
                changed=int(np.any(a != b, axis=1).sum()))


def expected_image(packet, cases, size):
    """Build optical depths independently of the renderer and check the capture layout."""
    if len(cases) != 64 or size != 8 or packet["size"] != [16 * size, 4 * size]:
        raise ValueError("Expected 64 closed volume probes at four thicknesses")
    glass = cases[0]["node"] == "volumeGlass"
    if packet["bounces"] != (2 if glass else 0):
        raise ValueError("Unexpected volume bounce budget")
    for graph in packet["graphs"]:
        ports = graph[-1]["links"]
        if "volume" not in ports or ("surface" in ports) != glass:
            raise ValueError("Missing medium or unexpected surface")
    expected = np.ones((4 * size, 16 * size, 4))
    for index, test in enumerate(cases):
        row, column = divmod(index, 16)
        x, y = column * size, row * size
        length = 0.25 * 2 ** row
        value = 0.5 * ((column % 8) - 1)
        branch = "volume" if column < 8 else "mix" if column < 12 else "add"
        if (test["point"] != [length, value, column] or test["socket"] != branch
                or test["node"] != cases[0]["node"] or (test["x"], test["y"]) != (x, y)):
            raise ValueError("Unexpected volume control or tile order")
        expected[y:y + size, x:x + size, :3] = np.exp(-extinction(column) * length)
    return expected


def metrics(first, second):
    """Return scene-linear RGB error over the entire image and central half of each tile."""
    error = np.abs(first[:, :, :3] - second[:, :, :3])
    center = error.reshape(4, 8, 16, 8, 3)[:, 2:6, :, 2:6]
    return dict(mae=float(error.mean()), maximum=float(error.max()),
                centerMae=float(center.mean()), centerMaximum=float(center.max()),
                alphaMaximum=float(np.max(np.abs(first[:, :, 3] - second[:, :, 3]))))


def compare(root, backend):
    """Require Cycles linear precision or EEVEE code equality, retaining both failures and frames."""
    if backend not in ("CPU", "EEVEE"):
        raise ValueError("Select CPU or EEVEE")
    report = json.loads((root / "programs.json").read_text(encoding="utf-8"))
    packet = json.loads((root / "scene.json").read_text(encoding="utf-8"))
    size, cases = report["tileSize"], report["tiles"]
    expected = expected_image(packet, cases, size)
    realtime = backend == "EEVEE"
    if realtime != ("forward" in report):
        raise ValueError("Inconsistent native and reference paths")
    if realtime:
        stats = report["forward"]
        if stats["editFrames"] != 60 or stats["poolSwaps"] != 15 or stats["rebuilds"]:
            raise ValueError("Missing runtime graph or pipeline reuse checks")

    def frame(name):
        """Read linear RGBA with a strict size and finite-value check."""
        image = np.fromfile(root / name, "<f4").reshape(expected.shape).astype(np.float64)
        if not np.isfinite(image).all():
            raise ValueError(f"Nonfinite frame {name}")
        return image

    native = frame("linear.bin" if report.get("linearReadback") else "native.bin")
    engine = "EEVEE" if realtime else "Cycles"
    host = runpy.run_path(str(Path(__file__).with_name("reference") / "render.py"))
    host["render"](root, backend)
    reference = frame("frame.bin")
    report["linearComparison"] = metrics(native, reference)
    report["analytic"] = metrics(native, expected)
    if not realtime and packet["bounces"] == 2:
        report["singleAbsorber"] = single_absorber(root, host)
        print("Cycles single-absorber control", report["singleAbsorber"], flush=True)
    if realtime:
        # Preserve the default capture. The independent high-quality control
        # changes only Blender's volume resolution and temporal integration.
        scene = bpy.context.scene
        scene.eevee.volumetric_tile_size = "1"
        scene.eevee.volumetric_samples = 128
        scene.eevee.taa_render_samples = 64
        host["capture"](scene, packet, root / "high-quality")
        report["highQuality"] = metrics(native, frame("high-quality.bin"))
        native, reference = (np.rint(np.clip(item, 0, 1) * 255) / 255
                             for item in (native, reference))
    for case in cases:
        x, y = case["x"], case["y"]
        a, b = (image[y:y + size, x:x + size] for image in (native, reference))
        delta = np.abs(a - b)
        j, i, channel = np.unravel_index(delta.argmax(), delta.shape)
        case.update(maximum=float(delta.max()), mae=float(delta.mean()),
                    rmse=float(np.sqrt(np.mean(delta ** 2))), channel="RGBA"[channel],
                    worstPixel=[int(x + i), int(y + j)], native=a[j, i].tolist(),
                    reference=b[j, i].tolist(), testedPixels=size * size,
                    failedPixels=int(np.count_nonzero(delta.max(axis=2) > LIMIT)),
                    passed=bool(delta.max() <= LIMIT))
    passed = sum(case["passed"] for case in cases)
    limit = 1 / 255 if realtime else LIMIT
    analytic = max(report["analytic"]["maximum"], report["analytic"]["alphaMaximum"]) <= limit
    summary = (f"{engine} {bpy.app.version_string} {cases[0]['node']} "
               f"{passed}/{len(cases)} strict RGBA matches, analytic check {analytic}")
    report.update(version=bpy.app.version_string, engine=engine, summary=summary,
                  samples=packet["samples"], bounces=packet["bounces"], threshold=LIMIT,
                  analyticPassed=analytic, passed=passed == len(cases) and analytic)
    (root / "results.json").write_text(json.dumps(report, indent=2), encoding="utf-8")
    print(summary, flush=True)
    if not report["passed"]:
        raise RuntimeError("Volume comparison exceeded the reference threshold")


if __name__ == "__main__":
    directory, engine_name = sys.argv[sys.argv.index("--") + 1:]
    compare(Path(directory), engine_name)
