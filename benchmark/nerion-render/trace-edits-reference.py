"""Replay exported trace edits in a single persistent Cycles scene on a selected device."""

import argparse
import hashlib
import json
from pathlib import Path
import runpy
import sys
import time

import bpy
import numpy as np
from mathutils import Matrix, Vector


def sequence(root):
    """Reject any edit not represented by the three live Blender property updates below."""
    meta = json.loads((root / "edits.json").read_bytes())
    edits = [trial["edit"] for trial in meta["frames"]]
    if edits != ["camera", "light", "material", "pool"] * 4:
        raise ValueError("Unexpected playback sequence")
    packets = []
    for index in range(len(edits) + 1):
        folder = root / str(index)
        packet = json.loads((folder / "scene.json").read_bytes())
        signature = hashlib.sha256((folder / "scene.bin").read_bytes()).digest()
        if not index:
            geometry = signature
            if packet["samples"] != meta["samples"] or packet["bounces"] != meta["bounces"]:
                raise ValueError("Trace sample budget changed during export")
        elif signature != geometry:
            raise ValueError("The input geometry was edited during playback")
        if packets:
            previous = packets[-1]
            changed = {key for key in packet if packet[key] != previous[key]}
            kind = edits[index - 1]
            expected = {"camera": {"eye", "up", "right", "forward"}, "light": {"lights"},
                        "material": {"graphs"}, "pool": {"graphs"}}
            if changed != expected[kind] or packet.keys() != previous.keys():
                raise ValueError(f"Frame {index} changed unexpected properties {changed}")
            if kind == "light":
                light = packet["lights"][0]
                if ([dict(previous["lights"][0], energy=light["energy"])] != packet["lights"]
                        or len(set(light["energy"])) != 1):
                    raise ValueError("Expected one neutral sun energy edit")
            if kind in ("material", "pool"):
                graphs = previous["graphs"].copy()
                graph = packet["graphs"][1]
                operands = graph[0]["inputs"]
                values = dict(graphs[1][0]["inputs"], baseColor=operands["baseColor"],
                              roughness=operands["roughness"])
                graphs[1] = [dict(graphs[1][0], inputs=values), *graphs[1][1:]]
                if packet["graphs"] != graphs or graph[0]["type"] != "principled":
                    raise ValueError("Unexpected material topology change")
        packets.append(packet)
    return packets, edits


def errors(path, truth, shape):
    """Measure every unclipped linear RGB channel and treat coverage independently."""
    actual = np.memmap(path, dtype="<f4", mode="r").reshape(shape)
    target = np.memmap(truth, dtype="<f4", mode="r").reshape(shape)
    result = []
    for pixels, reference in zip(actual, target, strict=True):
        delta = np.abs(pixels.astype("f8") - reference)
        if not np.isfinite(delta).all():
            raise ValueError(f"Non-finite linear pixels in {path} or {truth}")
        rgb = delta[:, :3]
        result.append(dict(mae=float(rgb.mean()), rmse=float(np.sqrt(np.mean(rgb * rgb))),
                           peak=float(rgb.max()), alpha=float(delta[:, 3].max())))
    return result


def play(root, device, rounds, reference_samples, candidate=None):
    """Measure full Blender calls with persistent data and capture separate untimed linear frames."""
    host = runpy.run_path(str(Path(__file__).with_name("reference") / "render.py"))
    packets, edits = sequence(root)
    first = packets[0]
    host["render"](root / "0", device)
    scene = bpy.context.scene
    scene.render.use_persistent_data = True
    sun, = (lamp for lamp in bpy.data.lights if lamp.type == "SUN")
    base = first["graphs"][1][0]["inputs"]["baseColor"]
    bsdf, = (node for material in bpy.data.materials if material.node_tree
             for node in material.node_tree.nodes if node.type == "BSDF_PRINCIPLED"
             and np.allclose(node.inputs["Base Color"].default_value, base))

    def apply(frame, kind=None):
        if kind in (None, "camera"):
            axes = Matrix([frame["right"], frame["up"], -Vector(frame["forward"])])
            scene.camera.matrix_world = Matrix.Translation(Vector(frame["eye"])) @ axes.transposed().to_4x4()
        if kind in (None, "light"):
            sun.energy = frame["lights"][0]["energy"][0]
        if kind in (None, "material", "pool"):
            inputs = frame["graphs"][1][0]["inputs"]
            bsdf.inputs["Roughness"].default_value = inputs["roughness"]
            bsdf.inputs["Base Color"].default_value = inputs["baseColor"]

    def render():
        if "FINISHED" not in bpy.ops.render.render(write_still=False):
            raise RuntimeError("Cycles did not complete the frame")

    trials = []
    for _ in range(rounds):
        apply(first)
        render()
        row = []
        for packet, kind in zip(packets[1:], edits, strict=True):
            start = time.perf_counter()
            apply(packet, kind)
            render()
            row.append(1000 * (time.perf_counter() - start))
        trials.append(row)
    folder = root / f"cycles-{device}"
    folder.mkdir(exist_ok=True)
    stats = dict(blender=bpy.app.version_string, backend=device, trialsMs=trials,
                 device=(root / "0/device.txt").read_text(encoding="utf-8"),
                 samples=first["samples"], bounces=first["bounces"], seed=first["seed"],
                 referenceSamples=reference_samples, triangles=first["faces"])
    if reference_samples:
        stats["referenceSeed"] = (first["seed"] ^ 0x4ec79123) & 0x7fffffff

    def capture(name):
        apply(first)
        with (folder / name).open("wb") as stream:
            for packet, kind in zip(packets[1:], edits, strict=True):
                apply(packet, kind)
                host["capture"](scene, packet, folder / "capture")
                pixels = np.fromfile(folder / "capture.bin", "<f4")
                if not np.isfinite(pixels).all() or pixels.size != 4 * np.prod(first["size"]):
                    raise ValueError("Invalid linear frame")
                pixels.tofile(stream)

    capture("frames.bin")
    if reference_samples:
        scene.cycles.seed = stats["referenceSeed"]
        scene.cycles.samples = reference_samples
        capture("reference.bin")
        shape = len(edits), int(np.prod(first["size"])), 4
        truth = folder / "reference.bin"
        sources = {"cycles": folder, "native": root}
        if candidate:
            sources["candidate"] = candidate
        stats["errors"] = {name: errors(path / "frames.bin", truth, shape)
                           for name, path in sources.items()}
    (folder / "edits.json").write_text(json.dumps(stats), encoding="utf-8")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path)
    parser.add_argument("device")
    parser.add_argument("--candidate", type=Path)
    parser.add_argument("--rounds", type=int, default=3)
    parser.add_argument("--reference-samples", type=int, default=0)
    args = parser.parse_args(sys.argv[sys.argv.index("--") + 1:])
    if args.rounds < 1 or args.reference_samples < 0:
        parser.error("Expected positive rounds and a nonnegative reference sample count")
    play(args.directory, args.device, args.rounds, args.reference_samples, args.candidate)
