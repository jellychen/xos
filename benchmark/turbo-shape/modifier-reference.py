"""Compare ordered binary modifier records, optionally against another independent program."""

import argparse
from array import array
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


def legacy_mirror(source, result):
    """Require the exact inverse winding and corner permutation before comparing old records."""
    old = memoryview(source).cast("I")
    new = memoryview(result).cast("I")
    vertices, _, halfedges, _, edges, _, faces, _ = old[:8]
    cursor = 8
    for _ in range(4):
        count = old[cursor]
        cursor += 1
        for _ in range(count):
            cursor += 1 + old[cursor]
    sides = cursor + 6 * vertices
    polygons = sides + 6 * halfedges + 2 * edges
    if len(new) != len(old) or len(new) != polygons + 3 * faces:
        raise ValueError("Mirror changed the property layout")
    expected = array("I", old)
    legacy = array("I", old)
    for i in range(cursor, sides, 6):
        if not old[i]:
            expected[i + 1] = old[sides + 6 * old[i + 1] + 4]
            positions = array("I", new[i + 3:i + 6])
            expected[i + 3:i + 6] = positions
            legacy[i + 3:i + 6] = positions
    for h in range(halfedges):
        i = sides + 6 * h
        if not old[i]:
            expected[i + 1] = old[sides + 6 * (h ^ 1) + 1]
            expected[i + 3], expected[i + 4] = old[i + 4], old[i + 3]
            expected[i + 5] = old[sides + 6 * old[i + 4] + 5]
    for i in range(polygons, len(old), 3):
        if not old[i]:
            expected[i + 1] = old[sides + 6 * old[i + 1] + 3]
    if expected.tobytes() != result:
        raise ValueError("Mirror lost an oriented link, representative or custom attribute")
    return legacy.tobytes()


def verify(programs, large, expected, guards, original=None):
    """Compare all ordered states and separately verify every recorded Doctor finding."""
    count = expected["models"]
    # The former local quad guard stopped 13 cases before the contact test.
    # An independent Doctor pass on the final output finds contacts in all 29.
    contacts = {(case, op) for op, reasons in guards["rejections"].items()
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
                label = f"contact-{name}" if (case, name) in contacts else name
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
                canonical = header.replace(label.encode(), name.encode(), 1)
                comparison = legacy_mirror(source, raw) if name.startswith("mirror-") else raw
                if old:
                    previous = old.stdout.readline()
                    if previous != canonical:
                        raise ValueError(f"Original layout mismatch in {case} {name}")
                    data = old.stdout.read(length)
                    if len(data) != length or data != comparison:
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
                digests[name].update(canonical)
                digests[name].update(comparison)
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
    if result != expected:
        changed = [op for op in names if result["sha256"][op] != expected["sha256"][op]]
        raise ValueError(f"Mismatch against the original {changed}")
    accepted = count * (len(names) - 1)
    print(f"Verified {faces} input faces, {accepted} original outputs, {len(contacts)} findings, "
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
