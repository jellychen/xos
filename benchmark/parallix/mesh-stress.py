"""Compare closest points on host-built and device-built BVHs with NVIDIA Warp CPU."""

import argparse
import hashlib
import os
from pathlib import Path
import struct
import subprocess
import sys
from tempfile import TemporaryDirectory

import numpy as np
import warp as wp


HERE = Path(__file__).resolve().parent


@wp.kernel
def closest(mesh: wp.uint64, queries: wp.array[wp.vec4], result: wp.array2d[float]):
    i = wp.tid()
    q = queries[i]
    point = wp.vec3(q[0], q[1], q[2])
    hit = wp.mesh_query_point_no_sign(mesh, point, q[3])
    if hit.result:
        p = wp.mesh_eval_position(mesh, hit.face, hit.u, hit.v)
        result[i, 0] = float(hit.face + 1)
        result[i, 1] = hit.u
        result[i, 2] = hit.v
        result[i, 3] = p[0]
        result[i, 4] = p[1]
        result[i, 5] = p[2]
        result[i, 6] = wp.length(p - point)
    else:
        result[i, 6] = q[3]


def generate(path, lanes, seed):
    """Exercise vertices, edges, interiors, exact bounds and unstructured queries."""
    rng = np.random.default_rng(seed)
    faces = 64
    points = rng.uniform(-2, 2, (faces, 3, 3)).astype("<f4")
    for i, triangle in enumerate(points):
        triangle += np.array([i % 4, i // 4 % 4, i // 16], dtype="<f4") * 13
    points[0] = [[2, 0, 0], [0, 2, 0], [0, 0, 2]]
    sample = rng.integers(faces, size=lanes)
    queries = rng.uniform(-3, 3, (lanes, 4)).astype("<f4")
    queries[:, :3] += points[sample, 0]
    queries[:, 3] = 12
    queries[::5, 3] = rng.uniform(0, 2, len(queries[::5]))
    queries[1::13, :3] = points[sample[1::13], 1]
    queries[2::13, :3] = points[sample[2::13], :2].mean(axis=1)
    queries[3::13, :3] = points[sample[3::13]].mean(axis=1)
    queries[4::13, 3] = 0
    queries[5::13, :3] = rng.uniform(-6, 45, (len(queries[5::13]), 3))
    queries[:3] = [[1, 1, 1, 4], [0.6, 0.6, 0.6, 4], [2, 0, 0, 0]]
    mesh = wp.Mesh(wp.array(points.reshape(-1, 3), dtype=wp.vec3),
                   wp.array(np.arange(faces * 3, dtype="<i4")))
    output = wp.zeros((lanes, 7), dtype=wp.float32)
    wp.launch(closest, dim=lanes, inputs=[mesh.id, wp.array(queries, dtype=wp.vec4)], outputs=[output])
    results = output.numpy()
    hits = int(np.count_nonzero(results[:, 0]))
    if not 0 < hits < lanes or not np.isfinite(results).all():
        raise ValueError("Unexpected reference distribution")
    with path.open("wb") as stream:
        stream.write(struct.pack("<8s3I", b"WP1201Q1", seed, lanes, faces))
        for array in (points, queries, results):
            stream.write(array.tobytes())
    with path.open("rb") as stream:
        digest = hashlib.file_digest(stream, "sha256").hexdigest()
    print(f"PARALLIX_FIXTURE,{path.stat().st_size},{digest}")
    print(f"Warp {wp.__version__} seed {seed}, {hits} hits and {lanes-hits} misses", flush=True)


def main():
    """Build both BVHs and verify their queries in a disposable test workspace."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--lanes", type=int, default=1_000_000)
    parser.add_argument("--seed", type=int, default=736152791)
    parser.add_argument("--all", action="store_true", help="Compare every available general adapter")
    parser.add_argument("config", nargs=argparse.REMAINDER, help="xmake options after --")
    args = parser.parse_args()
    if wp.__version__ != "1.20.1" or sys.byteorder != "little":
        parser.error("Use warp-lang 1.20.1 on a little-endian test host")
    if not 8 <= args.lanes <= 1_000_000 or not 0 <= args.seed < 2**32:
        parser.error("Use 8 to 1_000_000 lanes and a uint32 seed")
    parent = os.environ.get("NXR_TEST_RUN_DIR")
    if not parent:
        options = args.config[1:] if args.config[:1] == ["--"] else args.config
        command = [sys.executable, "-I", HERE.parent / "run-clean.py", "--parallix_only=y", *options,
                   "--", sys.executable, "-I", Path(__file__).resolve(),
                   "--lanes", str(args.lanes), "--seed", str(args.seed)]
        return subprocess.call(command + (["--all"] if args.all else []))
    with TemporaryDirectory(dir=parent) as directory:
        path = Path(directory) / "mesh.bin"
        os.environ.setdefault("WARP_CACHE_PATH", str(Path(directory) / "warp"))
        with wp.ScopedDevice("cpu"):
            generate(path, args.lanes, args.seed)
        subprocess.run(["xmake", "build", "parallix_mesh_stress"], check=True)
        subprocess.run(["xmake", "run", "parallix_mesh_stress", path,
                        "all" if args.all else "cpu"], check=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

