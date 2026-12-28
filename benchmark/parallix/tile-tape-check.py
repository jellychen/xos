"""Check the device roster, sample sizes and transfer counters of a resident tile tape run."""

import argparse
from hashlib import sha256
from pathlib import Path
import runpy

HERE = Path(__file__).resolve().parent
HOSTS = {"CPU", "CPU JIT", "cpp-jit-llvm"}
BACKENDS = runpy.run_path(str(HERE / "audit.py"))["BACKENDS"]


def verify(path, groups, seed):
    """Require exactly one full CPU-first run and one reverse submission per GPU."""
    devices = []
    passed = False
    count = groups * 64
    for line in path.read_text(encoding="utf-8").splitlines():
        if line == "Tile tape checks passed":
            if passed or not devices:
                raise ValueError("Incomplete or repeated tile tape run")
            passed = True
        elif line.startswith("PARALLIX_TILE_TAPE"):
            tag, name, index, *fields = line.split(",")
            if passed or tag != "PARALLIX_TILE_TAPE" or name not in BACKENDS or not index.isdecimal():
                raise ValueError("Malformed tile tape record")
            key = name, int(index)
            if key in devices or (not devices and key != ("CPU", 0)) or (name in HOSTS and key[1]):
                raise ValueError(f"Unexpected device {key}")
            expected = [groups, seed, 5 * count, count, int(name not in HOSTS), 0, 0]
            if fields != list(map(str, expected)):
                raise ValueError(f"Incorrect tile tape counters for {key}")
            devices.append(key)
    if not passed:
        raise ValueError("Missing tile tape completion record")
    return tuple(devices)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("fixed", type=Path)
    parser.add_argument("--stress", type=Path)
    parser.add_argument("--require", action="append", default=[], choices=sorted(BACKENDS))
    args = parser.parse_args()
    digest = sha256((HERE / "tile-tape-reference.txt").read_bytes()).hexdigest()
    if digest != "3aae770045c15a13c3ad9b010dcd79a9a9d69a02d4ddc34f62629f5c2e43d9e5":
        raise ValueError("Changed fixed tile tape reference")
    devices = verify(args.fixed, 5, 29186572)
    if set(args.require) - {name for name, _ in devices}:
        raise ValueError("Missing required tile tape devices")
    if args.stress and verify(args.stress, 4096, 227964181) != devices:
        raise ValueError("Changed device roster in tile tape stress run")
    for name, index in devices:
        words = 1600 + (1310720 if args.stress else 0)
        print(f"{name}[{index}] 0/{words} tile tape words unequal, no intermediate transfers")


if __name__ == "__main__":
    main()
