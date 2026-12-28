"""Check eight typed Warp coordinate transforms and their input adjoints."""

import argparse
from functools import cache
from hashlib import sha256
from pathlib import Path
import runpy

HERE = Path(__file__).resolve().parent
VERIFY = runpy.run_path(str(HERE / "program-trace.py"))["verify_programs"]
FIXED = "b6d3c0d16aeff61eb98757ef6995e46b9fe94f3a6e33e3b4d0ab9735e66a3baf"
STRESS = "15b1e872929c08fb5ff7c023a917c1bf836d8cb777597928c5e099d4db6ed791"


def cases():
    """Preserve the ordinary overload order of the original CPU programs."""
    for ordinal in (0, 1):
        for suffix in ("index_to_world", "world_to_index", "index_to_world_dir", "world_to_index_dir"):
            yield "volume_" + suffix, ordinal


@cache
def reference(stress=False):
    """Build exact raw observations or per-program counts for the large batch."""
    text = (HERE / "volume-affine-reference.txt").read_text(encoding="ascii")
    if sha256(text.encode("ascii")).hexdigest() != FIXED:
        raise ValueError("Changed volume affine reference")
    rows = iter(text.splitlines())
    records = []
    lanes, seed = (4097, 3169705629) if stress else (67, 907347531)
    for name, ordinal in cases():
        if next(rows, "") != f"{name} {ordinal} 67 907347531":
            raise ValueError("Invalid volume affine header")
        width = 12 if ordinal else 6
        fields = [name, str(ordinal), str(lanes), str(seed), str(lanes * width), "0"]
        for _ in range(67):
            row = next(rows, "").split()
            if len(row) != 2 * width:
                raise ValueError("Incomplete volume affine reference")
            if not stress:
                fields.extend(row[width:])
        records.append(",".join(fields))
    if next(rows, None) is not None:
        raise ValueError("Extra volume affine data")
    return records


def verify(path, required, backends, stress=False):
    """Accept only complete ordered comparisons on the named adapters."""
    return VERIFY(path, required, backends, "volume affine", "PARALLIX_AFFINE",
                  "Volume affine checks passed", reference(stress), key_fields=2)


def attach(signatures, evidence, bits):
    """Add exactly four FP64 forwards and eight pullbacks to the existing leaf probes."""
    for name, ordinal in cases():
        key = ("kernel", "warp." + name, ordinal)
        arg = "uvw" if name.startswith("volume_index") else "xyz"
        dtype = "vec3d" if ordinal else "vec3f"
        if signatures.get(key) != (f"(id, {arg})", f"id=uint64, {arg}={dtype}"):
            raise ValueError(f"Changed affine signature {key}")
        entry = evidence.setdefault(key, ["unverified"] * 5)
        label = f"sampled volume-affine.{name}.{dtype}"
        width = 6 if ordinal else 3
        for pos, first in ((0, 0), (2, width)):
            columns = " ".join(map(str, range(first, first + width)))
            record = f"{label} {columns} (67 lanes, independent Tape seed)"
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
        parser.error("Changed volume affine device order")
    for name, index in devices:
        print(f"{name}[{index}] 0/{72 * (67 + (4097 if args.stress else 0))} volume affine words unequal")
