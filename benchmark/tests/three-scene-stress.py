"""Exercise repeated scene replacement in one live renderer, including readback."""
import argparse
import hashlib
import io
import json
from pathlib import Path
import subprocess
import tempfile
import threading

from PIL import Image

SCENES = (
    "webgl_animation_skinning_morph", "webgl_instancing_morph", "webgl_lights_spotlight",
    "webgl_performance", "webgl_shadowmap_performance", "webgpu_meshlets_meshes",
    "webgl_loader_gltf", "webgpu_instancing_morph", "webgpu_meshlets_instanced",
    "webgl_framebuffer_texture", "webgl_postprocessing_unreal_bloom", "webgpu_postprocessing_ssr_denoise",
)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("replay", type=Path)
    parser.add_argument("scenes", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--backend", required=True)
    parser.add_argument("--angle", type=Path)
    parser.add_argument("--cycles", type=int, default=3)
    parser.add_argument("--timeout", type=int, default=600, help="Wall-clock limit in seconds for the entire replay")
    options = parser.parse_args()
    if options.cycles < 2:
        parser.error("At least two cycles are required")
    if options.timeout <= 0:
        parser.error("Timeout must be positive")
    options.output.mkdir(exist_ok=True, parents=True)
    with tempfile.TemporaryDirectory(dir=options.output) as scratch:
        replay(options, Path(scratch))


def replay(options, scratch):
    """Consume each completed PPM exactly once, keeping review images and logs."""
    output = options.output
    sequence = SCENES * options.cycles
    playlist = output / "scenes.txt"
    playlist.write_text("\n".join(sequence) + "\n", encoding="ascii")
    cmd = [str(options.replay.resolve()), f"--input={options.scenes}", f"--output={scratch}",
           f"--backend={options.backend}", f"--list={playlist}"]
    if options.angle:
        cmd.append(f"--angle-dir={options.angle}")
    seen = {}
    records = []
    active = None
    with (output / "replay.log").open("w", encoding="utf-8") as log, \
            subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                             text=True, encoding="utf-8", errors="replace") as process:
        watchdog = threading.Timer(options.timeout, process.kill)
        watchdog.start()
        try:
            for line in process.stdout:
                log.write(line)
                log.flush()
                if line.startswith("START "):
                    if active is not None:
                        raise RuntimeError(f"Missing completion for {active}")
                    active = line.split()[1]
                elif line.startswith("OK "):
                    name = line.split()[1]
                    if len(records) >= len(sequence) or name != sequence[len(records)] or active != name:
                        raise RuntimeError(f"Unexpected frame {name} at {len(records)}")
                    active = None
                    frame = scratch / f"{name}.ppm"
                    data = frame.read_bytes()
                    frame.unlink()
                    digest = hashlib.sha256(data).hexdigest()
                    stable = digest == seen.setdefault(name, digest)
                    cycle = len(records) // len(SCENES) + 1
                    if cycle == 1 or not stable:
                        with Image.open(io.BytesIO(data)) as image:
                            image.save(output / f"{name}-{cycle}.png")
                    records.append(dict(scene=name, cycle=cycle, sha256=digest, stable=stable))
                    print(cycle, name, "OK" if stable else "CHANGED", flush=True)
                elif line.startswith("FAIL "):
                    raise RuntimeError(line.strip())
            process.wait()
        except BaseException:
            process.kill()
            raise
        finally:
            watchdog.cancel()
            (output / "results.json").write_text(json.dumps(records, indent=2), encoding="utf-8")
    if process.returncode or active is not None or len(records) != len(sequence) or any(not r["stable"] for r in records):
        raise SystemExit("Replay failed, incomplete or changed between cycles")


if __name__ == "__main__":
    main()
