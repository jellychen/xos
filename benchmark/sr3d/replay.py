"""Run dense sculpt benchmarks in disposable, per-process workspaces."""
import argparse
import os
from pathlib import Path
import subprocess
import tempfile


def replay(command, marker):
    # Blender writes an exit snapshot even on a successful run. Isolate it from
    # both the user's recovery file and other benchmark processes.
    with tempfile.TemporaryDirectory(prefix="sr3d-replay-") as root:
        env = os.environ.copy()
        for key in ("TMPDIR", "TMP", "TEMP", "HOME", "BLENDER_USER_RESOURCES",
                    "BLENDER_USER_CONFIG", "BLENDER_USER_DATAFILES", "XDG_CACHE_HOME"):
            env[key] = root
        env.pop("REPLAY_XYZ", None)
        result = subprocess.run(command, env=env, cwd=root, stdout=subprocess.PIPE,
                                stderr=subprocess.STDOUT, text=True, errors="replace")
        print(result.stdout, end="", flush=True)
        result.check_returncode()
        if marker not in result.stdout:
            raise RuntimeError(f"Incomplete replay in {command[0]}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("native", type=Path, help="Path to sr3d_dense_tests")
    parser.add_argument("--blender", type=Path, help="Compare Draw displacements with Blender")
    parser.add_argument("--grid", type=int, default=2240)
    args = parser.parse_args()
    if not 256 <= args.grid <= 2240:
        parser.error("Expected between 256 and 2240 vertices per side")
    size = str(args.grid)
    native = [args.native.resolve(), size, "tri", "stroke"]
    if not args.blender:
        replay(native, "Displaced vertices")
        return

    # Keep only the displacement field alive across the two isolated runs.
    # Each process exits before the next allocates its dense mesh.
    with tempfile.TemporaryDirectory(prefix="sr3d-field-") as root:
        field = Path(root).resolve() / "draw.xyz"
        script = Path(__file__).with_name("blender-dense.py").resolve()
        replay([args.blender.resolve(), "--factory-startup", "--disable-autoexec",
                "-p", "0", "0", "1600", "1000", "--python-exit-code", "1",
                "--python", script, "--", size, field], "Replay complete")
        if field.stat().st_size != args.grid ** 2 * 12:
            raise RuntimeError("Expected one float32 XYZ displacement per grid vertex")
        replay([*native, "draw", field], "Displacement ratio")


if __name__ == "__main__":
    main()
