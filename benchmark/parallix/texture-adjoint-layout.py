"""Validate multichannel texture gradients with Warp Tape seeds."""

import argparse
from functools import cache
from hashlib import sha256
from pathlib import Path
import runpy

HERE = Path(__file__).resolve().parent
VERIFY = runpy.run_path(str(HERE / "program-trace.py"))["verify_programs"]
FIXED = "31b65d9a5fef225283e624947e29ed14c2fc35b8a2925d3ecb380b9c90973ac1"
STRESS = "91dc67c81de6dfedf35e123d78b18c0a72d19ebc230caba333cc1dfed11a331e"


def cases():
    """Enumerate UV and UVW coordinates with two or four output channels."""
    for rank in (2, 3):
        for channels in (2, 4):
            yield rank, channels


@cache
def reference(stress=False):
    """Check full fixed output words and the stress completion summaries."""
    data = (HERE / "texture-adjoint-reference.txt").read_bytes()
    if sha256(data).hexdigest() != FIXED:
        raise ValueError("Changed texture adjoint reference")
    rows = iter(data.decode("ascii").splitlines())
    if next(rows) != "67 1125876953":
        raise ValueError("Invalid texture adjoint seed")
    records = []
    lanes, seed = (4097, 2246176555) if stress else (67, 1125876953)
    for rank, channels in cases():
        pixels = (43 if rank == 2 else 75) * channels
        if next(rows, "") != f"{rank} {channels} {pixels}" or len(next(rows, "").split()) != pixels:
            raise ValueError("Invalid texture adjoint header")
        stride = channels + 4
        fields = [str(rank), str(channels), str(lanes), str(seed), str(lanes * stride), "0"]
        for _ in range(67):
            row = next(rows, "").split()
            if len(row) != 2 * stride:
                raise ValueError("Incomplete texture adjoint reference")
            if not stress:
                fields.extend(row[stride:])
        records.append(",".join(fields))
    if next(rows, None) is not None:
        raise ValueError("Extra texture adjoint data")
    return records


def verify(path, required, backends, stress=False):
    """Accept only complete ordered comparisons on the named adapters."""
    return VERIFY(path, required, backends, "texture adjoint", "PARALLIX_TEXTURE",
                  "Texture adjoint checks passed", reference(stress), key_fields=2)


def attach(signatures, evidence, bits):
    """Map two output formats to each packed UV or UVW registration."""
    for rank, channels in cases():
        key = ("kernel", "warp.texture_sample", 1 if rank == 2 else 3)
        arg = "uv" if rank == 2 else "uvw"
        signature = f"(tex, {arg}, dtype, lod=-1.0)"
        inputs = f"tex=warp._src.texture.Texture{rank}D, {arg}=vec{rank}f, dtype=Any, lod=float32"
        if signatures.get(key) != (signature, inputs) or key not in evidence:
            raise ValueError(f"Missing or changed texture signature {key}")
        entry = evidence[key]
        label = f"sampled texture-adjoint.{arg}.vec{channels}f"
        for pos, columns in ((0, range(channels)), (2, range(channels, channels + 4))):
            record = f"{label} {' '.join(map(str, columns))} (67 lanes, independent Tape seeds)"
            entry[pos] = record if entry[pos] == "unverified" else entry[pos] + " | " + record
        if bits != "unverified" and bits not in entry[3]:
            entry[3] = bits if entry[3] == "unverified" else entry[3] + " | " + bits


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("fixed", type=Path)
    parser.add_argument("--stress", type=Path)
    parser.add_argument("--require", action="append", default=[])
    args = parser.parse_args()
    backends = runpy.run_path(str(HERE / "audit.py"))["BACKENDS"]
    devices = verify(args.fixed, (), backends)
    missing = set(args.require) - {name for name, _ in devices}
    if missing:
        parser.error(f"Missing required devices {sorted(missing)}")
    if args.stress and verify(args.stress, devices, backends, True) != devices:
        parser.error("Changed texture adjoint device order")
    total = sum(int(row.split(",", 5)[4]) for stress in ([False, True] if args.stress else [False])
                for row in reference(stress))
    for name, index in devices:
        print(f"{name}[{index}] 0/{total} texture adjoint words unequal")
