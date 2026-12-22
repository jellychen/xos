"""Render paired Three.js r187 and native animation/material fixtures on the selected backends."""

import argparse
import concurrent.futures
import json
import os
from pathlib import Path
import subprocess
import sys

HERE = Path(__file__).resolve().parent


def fixtures(three, workspace):
    """Each reference command returns one or more frames in the listed native order."""
    models = three / "examples/models"
    assets = workspace / "assets"
    assets.mkdir(exist_ok=True)

    def asset(name):
        # Git's Windows checkout can change text bytes. Keep the upstream hash check enabled.
        src = HERE / "assets" / name
        if src.suffix != ".gltf":
            return str(src)
        dest = assets / name
        dest.write_bytes(src.read_bytes().replace(b"\r\n", b"\n"))
        return str(dest)

    def poses(flag, path, times):
        return [[f"--{flag}={path}", f"--pose={time}"] for time in times]

    robot = models / "gltf/RobotExpressive/RobotExpressive.glb"
    walking = poses("robot", robot, [0.15, 0.55])
    yield "robot", ["--model", str(robot)], [*walking, [*walking[1], "--morph=Angry"]]
    michelle = models / "gltf/Michelle.glb"
    yield "michelle", ["--model", str(michelle)], poses("michelle", michelle, [0.45, 1.25, 2.1])
    samba = models / "fbx/Samba Dancing.fbx"
    yield "fbx-animation", ["--fbx-animation", str(samba)], poses("fbx-animation", samba, [0.45, 1.25, 2.1])
    for name, keys in (("animation-blend", ("single", "weighted", "fade", "end")),
                       ("animation-additive", ("weighted", "extrapolated", "solo", "rest"))):
        yield name, ["--" + name, asset("gltf-animation-blend.gltf")], [
            [f"--{name}={key}"] for key in keys]
    for name, filename in (("meshopt", "meshopt-khr.glb"), ("draco", "gltf-draco.glb")):
        yield name, ["--" + name, asset(filename)], [["--" + name], [f"--{name}-animated"]]
    yield "gltf-point-morph", ["--gltf-point-morph", asset("gltf-point-morph.gltf")], [
        ["--gltf-point-morph" + suffix] for suffix in ("", "-unit", "-sprites")]
    for name in ("morph-colors", "instance-morphs", "toon", "matcap", "matcap-ortho"):
        yield name, ["--" + name], [["--" + name]]
    for name in ("unlit", "srgb", "lit", "lambert", "classic-environment", "basic-environment",
                 "hemisphere", "light-probe", "fog-linear", "fog-exp2", "punctual-decay"):
        ref = [] if name == "unlit" else ["--" + name]
        yield name, ref, [["--three-reference" + ("-" + name if ref else "")]]
    for name in ("clearcoat", "anisotropy", "iridescence", "sheen", "rough-diffuse",
                 "dispersion", "vertex-colors", "unlit-alpha"):
        suffix = {"dispersion": "-off", "vertex-colors": "-animated"}.get(name, "-ibl")
        native = [["--" + name]]
        if name != "unlit-alpha":
            native.append(["--" + name + suffix])
        yield name, ["--" + name, asset("gltf-" + name + ".gltf")], native
    for name in ("basic-maps", "depth-material", "shadow-material", "material-sides",
                 "material-blending", "custom-blending", "material-groups", "material-clipping",
                 "alpha-hash", "alpha-to-coverage", "transparent-faces", "wireframe", "points",
                 "sprites", "scene-override", "wide-lines", "rect-area-light", "clipping-planes",
                 "color-write", "depth-controls", "depth-functions", "polygon-offset", "render-order"):
        yield name, ["--" + name], [["--" + name]]


def run(command, destination, paths, env):
    log = destination.with_suffix(".log")
    for path in paths:
        if path.exists():
            path.unlink()
    try:
        with log.open("wb") as stream:
            result = subprocess.run(command, cwd=HERE, env=env, stdout=stream,
                                    stderr=subprocess.STDOUT, timeout=180)
        if result.returncode:
            return "exit " + str(result.returncode)
        return "rendered" if all(p.is_file() and p.stat().st_size > 16 for p in paths) else "missing frame"
    except (OSError, subprocess.TimeoutExpired) as error:
        return str(error)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("three", "work"):
        parser.add_argument("--" + key, required=True, type=Path)
    parser.add_argument("--runner", type=Path, help="render_tests executable")
    parser.add_argument("--angle", type=Path, help="Optional EGL and GLES library directory")
    default = {"win32": "d3d12", "darwin": "metal"}.get(sys.platform, "vulkan")
    parser.add_argument("--backends", nargs="+", choices=("reference", "gles", "vulkan", "d3d12", "metal"),
                        default=["reference", default])
    parser.add_argument("--jobs", type=int, default=2)
    parser.add_argument("--select", nargs="+", help="Fixture names to update")
    args = parser.parse_args()
    three, workspace = args.three.resolve(), args.work.resolve()
    workspace.mkdir(parents=True, exist_ok=True)
    cases = list(fixtures(three, workspace))
    if args.select and not set(args.select) <= {case[0] for case in cases}:
        parser.error("Unknown fixture")
    if not args.runner and set(args.backends) != {"reference"}:
        parser.error("--runner is required for native captures")
    if args.jobs < 1:
        parser.error("--jobs must be positive")
    if len(set(args.backends)) != len(args.backends):
        parser.error("Duplicate backends")
    rows = []
    for name, ref, poses in cases:
        for i, pose in enumerate(poses):
            key = f"{name}-{i}" if len(poses) > 1 or len(ref) > 1 else name
            label = " ".join(arg for arg in pose if not arg.startswith(
                ("--robot=", "--michelle=", "--fbx-animation=")))
            rows.append(dict(id=key, fixture=name, pose=label))
    (workspace / "fixtures.json").write_text(json.dumps(rows, indent=2), encoding="utf8")

    def capture(api):
        out = workspace / api
        out.mkdir(exist_ok=True)
        state = out / "results.json"
        results = json.loads(state.read_text()) if args.select and state.exists() else {}
        for name, ref, poses in cases:
            if args.select and name not in args.select:
                continue
            keys = [row["id"] for row in rows if row["fixture"] == name]
            paths = [out / (key + ".ppm") for key in keys]
            if api == "reference":
                dest = out / (name + ".ppm")
                env = dict(os.environ, NXR_REFERENCE_PPM=str(dest))
                status = run(["node", "three-reference.mjs", str(three), *ref], dest, paths, env)
                results.update(dict.fromkeys(keys, status))
            else:
                cmd = [str(args.runner.resolve()), "--backend=" + api]
                if api == "gles" and args.angle:
                    cmd.append("--angle-dir=" + str(args.angle.resolve()))
                for key, flags, dest in zip(keys, poses, paths):
                    results[key] = run([*cmd, *flags, "--output=" + str(dest)], dest, [dest], os.environ)
            state.write_text(json.dumps(results, indent=2), encoding="utf8")
            print(api, name, *(results[key] for key in keys), flush=True)
        return all(v == "rendered" for v in results.values())

    with concurrent.futures.ThreadPoolExecutor(max_workers=args.jobs) as pool:
        passed = list(pool.map(capture, args.backends))
        return int(not all(passed))


if __name__ == "__main__":
    raise SystemExit(main())
