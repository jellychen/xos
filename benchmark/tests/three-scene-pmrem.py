"""Exercise the native HDR cube importer with the r187 FastHDR scene and original assets."""

import argparse
import struct
import subprocess
import tempfile
from pathlib import Path


def Check(packet, folder, runner, backend, angle):
    """Reject invalid inputs and render valid probes in the same device session afterwards."""
    data = packet.read_bytes()
    if data[:4] != b"NXR4" or struct.unpack_from("<I", data, 164)[0] != 5:
        raise ValueError("Expected an NXR4 packet with a prefiltered environment")
    length = struct.unpack_from("<I", data, 196)[0]
    original = data[200:200 + length]
    if len(original) != length or not original.startswith(b"\xabKTX 20"):
        raise ValueError("Missing FastHDR source container")
    cases = {"short": original[:80], "truncated": original[:-64]}
    for name, offset, value in [("face_count", 36, 1), ("width", 20, 8192),
                                ("mips", 40, 1), ("level_size", 96, 0xffffffff)]:
        bad = bytearray(original)
        struct.pack_into("<I", bad, offset, value)
        cases[name] = bad
    malformed = set(cases)
    assets = sorted(folder.glob("*.pmrem.ktx2"))
    if not assets:
        raise ValueError("No prefiltered KTX2 sources in " + str(folder))
    for index, path in enumerate(assets):
        cases[f"probe_{index}"] = path.read_bytes()
    cases["repeat"] = cases["probe_0"]
    with tempfile.TemporaryDirectory(prefix="nerion-pmrem-") as directory:
        work = Path(directory)
        for name, cube in cases.items():
            payload = data[:196] + struct.pack("<I", len(cube)) + cube + data[200 + length:]
            (work / (name + ".nxr")).write_bytes(payload)
        listing = work / "batch.txt"
        listing.write_text("".join(key + "\n" for key in cases))
        args = [str(runner.resolve()), "--backend=" + backend, "--input=" + str(work),
                "--output=" + str(work), "--list=" + str(listing)]
        if angle:
            args.append("--angle-dir=" + str(angle.resolve()))
        job = subprocess.run(args, stdout=subprocess.PIPE, text=True, timeout=300)
        failed = {line.split()[1] for line in job.stdout.splitlines() if line.startswith("FAIL ")}
        rendered = {line.split()[1] for line in job.stdout.splitlines() if line.startswith("OK ")}
        if job.returncode != 1 or failed != malformed or rendered != set(cases) - malformed:
            raise RuntimeError(job.stdout)
        frames = [(work / f"probe_{i}.ppm").read_bytes() for i in range(len(assets))]
        if len(set(frames)) != len(frames) or frames[0] != (work / "repeat.ppm").read_bytes():
            raise RuntimeError("Stale cubemap binding or unstable image after replacement")
        print(backend, len(assets), "distinct probes,", len(malformed), "rejections, repeat stable")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("packet", type=Path)
    parser.add_argument("folder", type=Path)
    parser.add_argument("runner", type=Path)
    parser.add_argument("--backend", default="metal", choices=("metal", "gles", "vulkan", "d3d12"))
    parser.add_argument("--angle", type=Path)
    options = parser.parse_args()
    Check(options.packet, options.folder, options.runner, options.backend, options.angle)
