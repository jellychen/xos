"""Audit one host's default shaped, mesh, ray, gradient, binary64 and Fabric runs against its smoke device list."""

import argparse
from collections import Counter
from pathlib import Path
import runpy


HERE = Path(__file__).resolve().parent
identity = runpy.run_path(str(HERE / "smoke.py"))["fixture_identity"]
audit = runpy.run_path(str(HERE / "audit.py"))

# The hashes cover headers, operands, seeds and every Warp CPU result.
FIXTURES = {
    "ray": (204000976, "579967d806486b293c87d88d659d726fe340182f8c99885177ce92d0c0d7da8f"),
    "float64": (320000024, "b0dae8f16ebc8f8b8c49001312f02d017c0bb65f1e2df9b7862e6330ea377e35"),
    "fabric": (231143636, "c8790641b77fc9873da6cc75a30ce1edb96b0d31ca0f411dfce87468b5a4d14a"),
    "shaped": (504643036, "3e0d566672b07f6b994b5201e2e7b228a0bc26d180cd40e34f9a399e9ac11211"),
    "mesh": (44002324, "b3be79ab4138b56b30bd8b7a113d809a7eb48c5df8a2f8826ed8aa7ea68a9da7"),
    "gradient": (52000016, "fd2d389b196bdd46326ae198e22b7bdcc44909d8ca5cd48aa8b2b46cc94a1a63"),
}
RECORDS = {
    "ray": ("PARALLIX_RAY_STRESS,{device},host-result,347921,1000000,39000000,0",
            "PARALLIX_RAY_STRESS,{device},device-output,347921,1000000,39000000,0"),
    "float64": ("PARALLIX_DOUBLE_STRESS,{device},3781286492,1000000,74000000,0",),
    "fabric": tuple("PARALLIX_FABRIC_STRESS,{device}," + mode + ",263921775,250000,13000000,0"
                    for mode in ("flat", "indexed", "rows", "indexed-rows")),
    "shaped": ("PARALLIX_SHAPED_STRESS,{device},1257407927,4097,596,23373385,37917735,0",),
    "mesh": ("PARALLIX_MESH_STRESS,{device},host,736152791,1000000,7000000,0",
             "PARALLIX_MESH_STRESS,{device},device,736152791,1000000,7000000,0"),
    "gradient": ("PARALLIX_ANGLE_GRADIENT,{device},148,0",) + tuple(
        "PARALLIX_GRADIENT_" + frontend + mode + ",{device}," + precision
        + ",738199357,1000000,4000000,0"
        for frontend in ("", "IR_")
        for mode in ("STRESS", "UNOPTIMIZED")
        for precision in ("float16", "bfloat16")
    ),
}


def verify(path, family, devices):
    """Reject missing adapters, duplicate records, failed numerical checks and changed inputs."""
    identity(path, FIXTURES[family])
    lines = path.read_text(encoding="utf-8").splitlines()
    if any("Traceback (most recent call last)" in line or "failed(" in line for line in lines):
        raise ValueError(f"Failed test in {path}")
    expected = Counter(row.format(device=device) for device in devices for row in RECORDS[family])
    rows = [line for line in lines if line.startswith("PARALLIX_") and not line.startswith("PARALLIX_FIXTURE,")]
    observed = Counter(rows)
    if expected != observed:
        raise ValueError(f"{path} missing {list((expected - observed).elements())}, "
                         f"unexpected {list((observed - expected).elements())}")
    cpu_rows = [row.format(device="CPU,0") for row in RECORDS[family]]
    if rows[:len(cpu_rows)] != cpu_rows:
        raise ValueError(f"{path} must compare CPU first")


def main():
    """Check all default suites from the same build configuration on the same host."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("smoke", type=Path, help="Complete smoke.log with CPU and selected adapters")
    parser.add_argument("--ray", type=Path, help="Include the default million-ray ray-stress.py log")
    parser.add_argument("--float64", type=Path, help="Include the complete float64-stress.py log")
    parser.add_argument("--fabric", type=Path, help="Include the complete fabric-stress.py log")
    for family in ("shaped", "mesh", "gradient"):
        parser.add_argument(family, type=Path, help=f"Output of {family}-stress.py with default seed and size")
    parser.add_argument("--require", action="append", default=[], metavar="BACKEND,INDEX",
                        help="Require another general adapter in every supplied log when smoke used --selected")
    args = parser.parse_args()
    if audit["compare"]([args.smoke], False, warp_only=True):
        raise ValueError("The smoke baseline must pass before comparing special workloads")
    devices = [f"{name},{index}" for name, index, _ in audit["streams"](args.smoke)[0]]
    for device in args.require:
        name, _, index = device.rpartition(",")
        if name not in audit["BACKENDS"] or not index.isascii() or not index.isdecimal() or str(int(index)) != index:
            parser.error(f"Invalid adapter {device}")
        if device not in devices:
            devices.append(device)
    for family in RECORDS:
        if not getattr(args, family):
            print(f"{family} verification skipped, pass --{family} to include it")
            continue
        verify(getattr(args, family), family, devices)
        print(f"{family} matched the pinned Warp sample and {len(devices)} general adapters")


if __name__ == "__main__":
    main()

