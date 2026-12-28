"""Check per-device tape test summaries and reject missing, reordered or partial runs."""

import argparse
from pathlib import Path
import runpy

HOSTS = {"CPU", "CPU JIT", "cpp-jit-llvm"}
BACKENDS = runpy.run_path(str(Path(__file__).with_name("audit.py")))["BACKENDS"]


def verify(path, required):
    """Check the reported word counts, transfer counters and submission counts for every device."""
    devices = []
    pending = []
    for line in path.read_text(encoding="utf-8").splitlines():
        if line.startswith(("Resident Warp tape", "Resident partial tape")):
            pending.append(line)
        if not line.startswith("Resident checks passed"):
            continue
        name, _, index = line.removeprefix("Resident checks passed ").rpartition(" ")
        if name not in BACKENDS or not index.isdecimal() or (name in HOSTS and int(index)):
            raise ValueError(f"Unexpected tape target {line}")
        if (name, int(index)) in devices:
            raise ValueError(f"Repeated tape target {line}")
        submissions = int(name not in HOSTS)
        expected = [
            f"Resident Warp tape {name} words=3104 unequal=0 intermediate_bytes=0 gradient_bytes=1028 "
            f"reverse_submissions={submissions} multi_root_submissions={submissions}",
            f"Resident partial tape {name} skipped_stages=64 intermediate_bytes=0 "
            f"direct_bindings={3 * submissions}",
        ]
        if pending != expected:
            raise ValueError(f"Changed or incomplete tape counters for {name}[{index}]")
        devices.append((name, int(index)))
        pending.clear()
    if pending or ("CPU", 0) not in devices or set(required) - {name for name, _ in devices}:
        raise ValueError("Missing or unfinished tape run")
    return devices


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log", type=Path)
    parser.add_argument("--require", action="append", default=[], choices=sorted(BACKENDS))
    args = parser.parse_args()
    try:
        for name, index in verify(args.log, args.require):
            print(f"{name}[{index}] resident tape counters passed")
    except (ValueError, OSError) as error:
        parser.error(str(error))
