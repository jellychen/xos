"""Compare ordered binary modifier records, optionally against another independent program."""

import argparse
from contextlib import ExitStack
import hashlib
import json
from pathlib import Path
import subprocess

ROOT = Path(__file__).parent
OPERATIONS = (
    "input", "transform", "mirror-x", "mirror-y", "mirror-z", "cubization",
    "sphericize", "taper", "contort", "normal-offset", "laplace", "uniform", "cotangent",
)


def verify(programs, large, expected, guards, original=None):
    """Validate accepted outputs and require unchanged input bytes on every listed refusal."""
    count = expected["models"]
    rejected = {(case, op) for op, reasons in guards["rejections"].items()
                for cases in reasons.values() for case in cases}
    names = ("input", "uniform", "cotangent") if large else OPERATIONS
    digests = {name: hashlib.sha256() for name in names}
    baseline = {name: hashlib.sha256() for name in names}
    total = 0
    faces = 0
    with ExitStack() as stack:
        old = stack.enter_context(subprocess.Popen(
            [str(original.resolve()), str(count), str(int(large))], stdout=subprocess.PIPE,
        )) if original else None
        procs = [stack.enter_context(subprocess.Popen(
            [str(exe), str(count), str(int(large))], stdout=subprocess.PIPE,
        )) for exe in programs]
        for case in range(count):
            source = None
            for name in names:
                refused = (case, name) in rejected
                label = f"rejected-{name}" if refused else name
                header = procs[0].stdout.readline()
                fields = header.decode().split()
                if len(fields) != 4 or fields[:2] != [str(case), label]:
                    raise ValueError(f"Missing record {case} {label}, got {fields!r}")
                triangles, length = map(int, fields[2:])
                if length < 32 or triangles < 1 or (large and triangles <= 100000):
                    raise ValueError(f"Invalid dimensions for {case} {name}")
                if name == "input":
                    faces += triangles
                raw = procs[0].stdout.read(length)
                if len(raw) != length:
                    raise ValueError(f"Truncated {case} {name}")
                if name == "input":
                    source = raw
                if refused and raw != source:
                    raise ValueError(f"Rejected edit modified {case} {name}")
                if old:
                    previous = old.stdout.readline()
                    if previous != header.replace(b" rejected-", b" "):
                        raise ValueError(f"Original layout mismatch in {case} {name}")
                    data = old.stdout.read(length)
                    if len(data) != length or (not refused and data != raw):
                        raise ValueError(f"Original state mismatch in {case} {name}")
                    baseline[name].update(previous)
                    baseline[name].update(data)
                for exe, proc in zip(programs[1:], procs[1:], strict=True):
                    if header != proc.stdout.readline():
                        raise ValueError(f"{exe} layout mismatch in {case} {name}")
                    data = proc.stdout.read(length)
                    if data != raw:
                        offset = next((i for i, (a, b) in enumerate(zip(raw, data)) if a != b), len(data))
                        raise ValueError(f"{exe} disagrees in {case} {name} at byte {offset}")
                total += length
                digests[name].update(header)
                digests[name].update(raw)
            if (case + 1) % (10 if large else 250) == 0:
                print(f"Checked {case + 1} models and {total} state bytes", flush=True)
        for exe, proc in zip(programs, procs, strict=True):
            if proc.stdout.read(1) or proc.wait():
                raise ValueError(f"{exe} failed or produced extra records")
        if old and (old.stdout.read(1) or old.wait() or
                    {op: digest.hexdigest() for op, digest in baseline.items()} != expected["sha256"]):
            raise ValueError("Original executable no longer matches the unmodified baseline")
    result = {"models": count, "faces": faces, "bytes": total,
              "sha256": {op: digest.hexdigest() for op, digest in digests.items()}}
    checked = {**expected, "sha256": {**expected["sha256"], **guards["sha256"]}}
    if result != checked:
        changed = [op for op in names if result["sha256"][op] != checked["sha256"][op]]
        raise ValueError(f"Mismatch against the original {changed}")
    accepted = count * (len(names) - 1) - len(rejected)
    print(f"Verified {faces} input faces, {accepted} original outputs, {len(rejected)} refusals, "
          f"{total} state bytes, {len(programs)} executable(s)", flush=True)
    return result


def main():
    """Check retained original reference hashes and directly compare any extra executables."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("programs", type=Path, nargs="+")
    parser.add_argument("--large", action="store_true")
    parser.add_argument("--original", type=Path, help="Also compare a separate legacy executable")
    args = parser.parse_args()
    reference = json.loads((ROOT / "modifier-reference.json").read_text())
    guards = json.loads((ROOT / "modifier-guards.json").read_text())
    suite = "large" if args.large else "standard"
    verify([exe.resolve() for exe in args.programs], args.large, reference[suite], guards[suite],
           args.original)


if __name__ == "__main__":
    main()
