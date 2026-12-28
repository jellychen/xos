"""Validate dense scalar, vector and indexed volume sampling with Warp Tape seeds."""

import argparse
from functools import cache
from hashlib import sha256
from pathlib import Path
import runpy

HERE = Path(__file__).resolve().parent
VERIFY = runpy.run_path(str(HERE / "program-trace.py"))["verify_programs"]
FIXED = "50ed393015714d8325a95ba264c90e2b25665c1948bdea63f53d6e5b978cf82b"
STRESS = "3d76045be02d7825c0caa0e62685f8b2479fff71654cb8d12cf16d83afba1c8b"


def cases():
    """Match public Warp sampling signatures and their forward widths."""
    for suffix in ("", "_f", "_v", "_grad", "_grad_f", "_index", "_grad_index"):
        yield "volume_sample" + suffix, 4 if "grad" in suffix else 3 if suffix == "_v" else 1


@cache
def reference(stress=False):
    """Retain actual fixed outputs, including every externally accumulated voxel."""
    data = (HERE / "volume-sampling-reference.txt").read_bytes()
    if sha256(data).hexdigest() != FIXED:
        raise ValueError("Changed volume sampling reference")
    rows = iter(data.decode("ascii").splitlines())
    if next(rows) != "67 237914051" or any(len(next(rows).split()) != 3 for _ in range(512)):
        raise ValueError("Invalid volume sampling field")
    records = []
    lanes, seed = (4097, 3816832701) if stress else (67, 237914051)
    for name, width in cases():
        if next(rows, "") != f"{name} {width}":
            raise ValueError("Invalid volume sampling header")
        indexed = name.endswith("index")
        stride = width + 3 + indexed
        extra = 512 if indexed else 0
        fields = [name, str(width), str(lanes), str(seed), str(lanes * stride + extra), "0"]
        for _ in range(67):
            row = next(rows, "").split()
            if len(row) != 5 + width + stride:
                raise ValueError("Incomplete volume sampling reference")
            if not stress:
                fields.extend(row[5 + width:])
        for _ in range(extra):
            gradient = next(rows, "")
            if not gradient.isdecimal():
                raise ValueError("Missing external voxel gradient")
            if not stress:
                fields.append(gradient)
        records.append(",".join(fields))
    if next(rows, None) is not None:
        raise ValueError("Extra volume sampling data")
    return records


def verify(path, required, backends, stress=False):
    """Accept only complete ordered comparisons on the named adapters."""
    return VERIFY(path, required, backends, "volume sampling", "PARALLIX_SAMPLING",
                  "Volume sampling checks passed", reference(stress))


def attach(signatures, evidence, bits):
    """Attach independent position, background and voxel derivatives to matching primals."""
    for name, width in cases():
        key = ("kernel", "warp." + name, 0)
        args = {"id": "uint64", "uvw": "vec3f", "sampling_mode": "int32"}
        indexed = name.endswith("index")
        if indexed:
            args.update(voxel_data="array(ndim=1, dtype=Any)", background="Any")
        if width == 4:
            args["grad"] = "vec3f" if name.endswith("_f") else "Any"
        if name in ("volume_sample", "volume_sample_grad"):
            args["dtype"] = "Any"
        signature = "(" + ", ".join(args) + ")"
        inputs = ", ".join(f"{arg}={dtype}" for arg, dtype in args.items())
        if signatures.get(key) != (signature, inputs) or key not in evidence:
            raise ValueError(f"Missing or changed sampling signature {key}")
        entry = evidence[key]
        label = f"sampled volume-sampling.{name}"
        extra = ", 512 accumulated voxel adjoints" if indexed else ""
        for pos, columns in ((0, range(width)), (2, range(width, width + 3 + indexed))):
            record = f"{label} {' '.join(map(str, columns))} (67 lanes, independent Tape seeds{extra if pos else ''})"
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
        parser.error("Changed volume sampling device order")
    total = sum(int(row.split(",", 5)[4]) for stress in ([False, True] if args.stress else [False])
                for row in reference(stress))
    for name, index in devices:
        print(f"{name}[{index}] 0/{total} volume sampling words unequal")
