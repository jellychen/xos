"""Attribute split-box area and volume differences to individual supports."""

import argparse
import csv
import hashlib
import math
import os
from pathlib import Path
import runpy
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2] / "components/turbo-shape"
SWEEPS = runpy.run_path(str(HERE / "variable-sweeps.py"))
SOURCE = "2535745f17a0b656bc50806842e58cc085b96d5353973e919fe7d41c7772a81c"
KEYS = [(0x5EED031, 885), (0x5EED032, 856), (0x5EED032, 888)]


def residuals():
    """Select all paired solids that passed both point grids but failed the mass gate."""
    for seed, batch in ((0x5EED031, "sweeps"), (0x5EED032, "holdout")):
        with (HERE / f"variable-difference-{batch}.csv").open(newline="") as stream:
            for row in csv.DictReader(stream):
                if row["result"] == "mass" and max(float(row[k]) for k in ("first", "second")) <= 1.e-7:
                    yield seed, int(row["id"])


def observe(args, data, native, keys=KEYS):
    """Log contributions from the production accumulation loop in a temporary build."""
    flags = [os.environ.get("CXX", "clang++"), "-std=c++20", "-O3", "-DNDEBUG"]
    if native:
        src = args.source / "src"
        source = (src / "SmBrep.cpp").read_bytes()
        if hashlib.sha256(source).hexdigest() != SOURCE:
            raise ValueError("Expected pinned SmBrep.cpp")
        text = source.decode()
        marker = "// Now figure out how to use this faceuses data"
        # Collapse can reorder the planes. Classify the caps from their
        # placement in the fixed 20-unit box, independently of their area.
        probe = r"""
        {
            const auto* surface = pFU->GetFace()->GetSurface();
            auto tag = (unsigned)surface->GetType();
            if (const auto* plane = dynamic_cast<const SmPlane*>(surface)) {
                const auto& frame = plane->GetPosition();
                if (std::abs(frame.GetZAxis().z) > .999)
                    tag = frame.GetOrigin().z < 10. ? 2 : 3;
            }
            std::fprintf(stderr, "%u %.17g %.17g\n", tag, dDeltaArea, dDeltaVolume);
        }
        """
        flags += ["-ffp-contract=off", "-isystem", args.source / "inc", "-I", src,
                  "-I", HERE, HERE / "variable-smlib.cc"]
        libraries = [args.archive, "-lz"]
    else:
        src = ROOT / "solid/topo"
        text = (src / "patch-mass.cc").read_text()
        marker = "Accumulate(total, part);"
        probe = r'std::fprintf(stderr, "%u %.17g %.17g\n", i, part[0], part[1]);'
        if args.caps:
            hook = "        for (unsigned j = 0; j < loop.size_; ++j) {"
            pos = text.index(hook, text.index("if (!Spans(basis[outer]"))
            before = r'std::fprintf(stderr, "open %u %.17g %.17g\n", i, part[0], part[1]);'
            text = text[:pos] + before + "\n" + text[pos:]
        flags += ["-ffp-contract=off", "-DGLM_ENABLE_EXPERIMENTAL", "-DTS_SERIAL=1", "-I", ROOT, "-I", src,
                  "-isystem", args.glm, HERE.parent / "solid-variable-compare.cc"]
        libraries = [args.kernel]
    if text.count(marker) != (1 if native else 3):
        raise ValueError("Review mass accumulation sites")
    with tempfile.TemporaryDirectory(prefix="ts-face-mass-") as tmp:
        trace = Path(tmp) / "trace.cc"
        trace.write_text(text.replace(marker, probe + "\n" + marker))
        exe = trace.with_suffix("")
        subprocess.run([*flags, trace, *libraries, "-o", exe], check=True)
        option = "--caps" if args.caps and not native else "--dense"
        if not native and getattr(args, "projected", False):
            option = "--projected"
        if not native and getattr(args, "sections", False):
            option = "--sections"
        result = subprocess.run([exe, option], input=data, capture_output=True,
                                check=True, timeout=90)
    original = args.smlib if native else args.local
    if result.stdout != subprocess.check_output([original, option], input=data, timeout=90):
        raise ValueError("Observer changed the result")
    lines = iter(result.stderr.decode().splitlines())
    for (_, index), output, law in zip(keys, result.stdout.splitlines(), data.splitlines(), strict=True):
        fields = output.decode().split()
        if not native and getattr(args, "projected", False) and fields[:2] == [str(index), "refused"]:
            # A first-band failure writes no complete integral. A partial face trace
            # must still trip the ordering or trailing-data checks below.
            yield None
            continue
        inputs = law.split()
        collapsed = sum(float(inputs[j]) == 0. for j in (4, 3 + int(inputs[3])))
        if fields[:5] != [str(index), "ok", str(12 - collapsed), str(18 - collapsed), "8"]:
            raise ValueError(("Unexpected topology", fields[:5]))
        # The local driver measures three identical copies during its safety checks.
        count = 10 if args.caps and not native else 8
        faces = [next(lines) for _ in range(count)]
        if not native and any([next(lines) for _ in range(count)] != faces for _ in range(2)):
            raise ValueError("Repeated measurement changed")
        if count == 10:
            if any(not faces[j].startswith(f"open {j // 2} ") for j in (0, 2)):
                raise ValueError("Unexpected tensor order")
            raw = [tuple(map(float, faces[j].split()[2:])) for j in (0, 2)]
            faces = [line for line in faces if not line.startswith("open ")]
        tags, area, volume = zip(*(line.split() for line in faces), strict=True)
        ids = list(map(int, tags))
        if sorted(ids) != ([2, 3] + [15002] * 2 + [15011] * 4 if native else list(range(8))):
            raise ValueError(("Review face ordering", tags))
        # Standard box only. Both origins have z=0 and both integrations use Z flux.
        order = ([i for tag in (15002, 2, 3, 15011) for i, t in enumerate(ids) if t == tag]
                 if native else [ids.index(j) for j in range(8)])
        parts = [(float(area[i]), float(volume[i])) for i in order]
        if not (abs(parts[3][1] - 20. * parts[3][0]) < 1.e-8 and
                all(abs(v) < 1.e-8 for j, (_, v) in enumerate(parts) if j >= 2 and j != 3)):
            raise ValueError("Review cap orientation")
        for k in range(2):
            if not abs(math.fsum(p[k] for p in parts) - float(fields[5 + k])) < 1.e-8:
                raise ValueError("Face contributions do not reconstruct the solid")
        if args.caps:
            parts.extend(parts[:2] if native else raw)
        yield parts
    if next(lines, None) is not None:
        raise ValueError("Unexpected extra measurements")


def compare(args):
    keys = list(residuals()) if getattr(args, "sections", False) else KEYS
    laws = {seed: list(SWEEPS["generate"](seed)) for seed in {key[0] for key in keys}}
    data = SWEEPS["encode"]([(i, laws[seed][i]) for seed, i in keys]).encode()
    rows = []
    for (seed, i), native, local in zip(keys, observe(args, data, True, keys),
                                        observe(args, data, False, keys), strict=True):
        if local is None:
            rows.append([f"0x{seed:X}", i, "refused", math.fsum(p[0] for p in native),
                         "", "", math.fsum(p[1] for p in native), "", ""])
            continue
        groups = [("bottom", [2]), ("top", [3]), ("bands", [0, 1]),
                  ("walls", [4, 5, 6, 7]), ("total", range(8))]
        if args.caps:
            groups.extend([("first_before_close", [8]), ("second_before_close", [9])])
        if getattr(args, "projected", False) or getattr(args, "sections", False):
            groups.extend([("first_projected", [0]), ("second_projected", [1])])
        for name, group in groups:
            row = [f"0x{seed:X}", i, name]
            for k in range(2):
                a, b = (math.fsum(parts[j][k] for j in group) for parts in (native, local))
                row.extend([a, b, b - a])
            rows.append(row)
    with args.output.open("w", newline="") as stream:
        writer = csv.writer(stream, lineterminator="\n")
        writer.writerow(["seed", "id", "group", "native_area", "local_area", "delta_area",
                         "native_volume", "local_volume", "delta_volume"])
        writer.writerows(rows)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("local", "smlib", "source", "archive", "glm", "kernel", "output"):
        parser.add_argument(name, type=Path)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--projected", action="store_true", help="Project the spatial trims and integrate in UV.")
    mode.add_argument("--sections", action="store_true", help="Measure both bands of all dense-grid mass residuals.")
    mode.add_argument("--caps", action="store_true", help="Trace caps and isolate CloseTrim flux.")
    compare(parser.parse_args())
