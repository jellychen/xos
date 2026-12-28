"""Replay actual offset tangent solves used by SMLib when projecting variable fillet trims."""

import argparse
from collections import Counter
from concurrent.futures import ThreadPoolExecutor
import csv
import hashlib
import math
import os
from pathlib import Path
import runpy
import struct
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
DROP = runpy.run_path(str(HERE / "variable-drop.py"))
PROBE = r"""
      if (crSurface.GetType() == SmBSplineSurface_TYPE) {
          SmVector3d p, u, v, base[9];
          if (rOffset.Evaluate1stDerivatives(m_UVPD[0],m_bFromLeftU,m_bFromLeftV,p,u,v) != SM_SUCCESS)
              std::abort();
          if (dOffsetDist == 0.) {
              base[0] = m_3dPD[0];
              base[3] = sSrfDU;
              base[1] = sSrfDV;
              base[6] = base[4] = base[2] = SmVector3d(0.,0.,0.);
          } else if (crSurface.EvaluateSimple(m_UVPD[0],2,2,TRUE,TRUE,TRUE,base) != SM_SUCCESS) {
              std::abort();
          }
          std::fprintf(stderr,"jet %u %.17g %.17g %.17g",unsigned(m_bOnPole),
                       m_UVPD[1].x,m_UVPD[1].y,dOffsetDist);
          for (auto* a : {&m_CrvPD[1], &u, &v, &base[0], &base[3], &base[1], &base[6], &base[4], &base[2]})
              std::fprintf(stderr," %.17g %.17g %.17g", a->x,a->y,a->z);
          std::fprintf(stderr,"\n");
      }
"""


def build(args, folder):
    source = (args.source / "src/SmSurfaceDropLib.cpp").read_bytes()
    if hashlib.sha256(source).hexdigest() != DROP["SOURCE"]:
        raise ValueError("Expected fixed surface drop revision")
    marker = "    } // end NonDegenCurve check"
    text = source.decode()
    if text.count(marker) != 1:
        raise ValueError("Review tangent observation site")
    (folder / "velocity.cpp").write_text(text.replace(marker, PROBE + marker))
    main = (HERE / "variable-smlib.cc").read_text()
    marker = "        std::cout << row.id_;"
    if main.count(marker) != 1:
        raise ValueError("Review driver")
    (folder / "main.cc").write_text(main.replace(marker, r'std::cerr << "id " << row.id_ << "\n";' + marker))
    subprocess.run([os.environ.get("CXX", "clang++"), "-std=c++20", "-DNDEBUG", "-O3",
                    "-ffp-contract=off", "-isystem", args.source / "inc", "-I", args.source / "src",
                    "-I", HERE, folder / "main.cc", folder / "velocity.cpp", args.archive, "-lz",
                    "-o", folder / "observed"], check=True)



def bits(fields):
    values = tuple(map(float, fields))
    if not all(map(math.isfinite, values)):
        raise ValueError("Nonfinite comparison")
    return struct.pack(f"{len(values)}d", *values)


def compare(local, seed, status, logs, timing=None):
    samples = []
    payload = []
    for line in logs.splitlines():
        fields = line.split()
        if fields[0] == b"id":
            if int(fields[1]) != len(samples):
                raise ValueError("Unexpected input order")
            samples.append([])
        elif fields[0] == b"jet" and len(fields) == 32:
            if timing is not None:
                timing.write(b" ".join(fields[8:14] + fields[5:8]) + b"\n")
            samples[-1].append(fields)
            payload.append(b" ".join(fields[4:]))
        else:
            raise ValueError(line)
    if len(samples) != 1024:
        raise ValueError("Incomplete chain corpus")
    replay = subprocess.check_output([local], input=b"\n".join(payload) + b"\n", timeout=240)
    actual = iter(replay.splitlines())
    for i, (case, output) in enumerate(zip(samples, status.splitlines(), strict=True)):
        key, state = output.decode().split()[:2]
        if int(key) != i or state not in ("ok", "refused", "invalid-manifold"):
            raise ValueError(("Unexpected status", seed, i))
        poles = offsets = direct = pair = full = 0
        for fields in case:
            values = next(actual).split()
            poles += int(fields[1])
            offsets += float(fields[4]) != 0.
            expected = bits(fields[2:4])
            if len(values) not in (3, 10):
                raise ValueError(("Incomplete tangent replay", seed, i))
            direct += b"refused" not in values[:2] and bits(values[:2]) == expected
            if len(values) == 10:
                pair += bits(values[2:8]) == bits(fields[8:14])
                full += b"refused" not in values[8:] and bits(values[8:]) == expected
        yield [f"0x{seed:X}", i, state, len(case), poles, offsets, direct, pair, full]
    if next(actual, None) is not None:
        raise ValueError("Extra projection results")


def vectors():
    """Hit both sides of the squared magnitude and determinant guards."""
    from random import Random
    rng = Random(0x5EED033)
    for i in range(4096):
        x, y, z = [rng.uniform(-1., 1.) for _ in range(3)]
        w = 10. ** rng.uniform(-14., -6.)
        for label, u, v, direction in [
                ("regular", (x, 1., z), (1., y, -x), (x, y, z)),
                ("parallel", (1., 0., 0.), (y, 0., 0.), (x, y, z)),
                ("nearly_parallel", (1., x, y), (1., x + w, y), (x, y, z)),
                ("short", (w, 0., 0.), (1., w, 0.), (x, y, z)),
                ("large_rate", (w, 0., 0.), (0., 1., 0.), (x * 1.e10, y, z)),
                ("zero", (0., 0., 0.), (x, y, z), (z, x, y))]:
            yield label, (*u, *v, *direction)
    for threshold in (1.e-12, 1.e-6, 1.e12):
        for x in (math.nextafter(threshold, 0.), threshold, math.nextafter(threshold, math.inf)):
            yield "threshold", (x, 0., 0., 0., 1., 0., 1., 1., 0.)
            yield "threshold", (1., 0., 0., 0., 1., 0., x, 1., 0.)


def stress(local, original):
    tags, data = zip(*vectors(), strict=True)
    payload = "".join(" ".join(map(str, row)) + "\n" for row in data).encode()
    a = subprocess.check_output([original], input=payload, timeout=120)
    b = subprocess.check_output([local, "--vectors"], input=payload, timeout=120)
    counts = Counter()
    for tag, ref, observed in zip(tags, a.splitlines(), b.splitlines(), strict=True):
        branch, *left = ref.split()
        right = observed.split()
        if b"refused" in left + right:
            ok = left == right == [b"refused"] * 2
        else:
            ok = bits(left) == bits(right)
        counts[tag, branch.decode(), "equal" if ok else "different"] += 1
    return [list(key) + [value] for key, value in sorted(counts.items())]


def report(path, rows, tests):
    with path.open("w", newline="") as stream:
        writer = csv.writer(stream, lineterminator="\n")
        writer.writerow(["seed", "id", "native", "calls", "poles", "offsets", "direct_bits",
                         "tangent_bits", "velocity_bits"])
        writer.writerows(rows)
    with path.with_name(path.stem + "-vectors.csv").open("w", newline="") as stream:
        writer = csv.writer(stream, lineterminator="\n")
        writer.writerow(["family", "native_branch", "result", "cases"])
        writer.writerows(tests)
    print([sum(r[i] for r in rows) for i in range(3, 9)], sum(t[3] for t in tests))
    if any(r[3] != r[6] or r[3] != r[7] or r[3] != r[8] for r in rows) or any(
            t[2] != "equal" for t in tests):
        raise SystemExit("Projection velocity mismatch")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("local", "smlib", "vectors", "source", "archive", "output"):
        parser.add_argument(name, type=Path)
    parser.add_argument("--jobs", type=int, default=4)
    parser.add_argument("--timing-input", type=Path, help="Save the original vector triples for in-memory timing.")
    args = parser.parse_args()
    from contextlib import nullcontext
    stream = args.timing_input.open("wb") if args.timing_input else nullcontext()
    with tempfile.TemporaryDirectory(prefix="ts-velocity-") as tmp, stream as timing:
        folder = Path(tmp)
        build(args, folder)
        rows = []
        for seed in (0x5EED031, 0x5EED032):
            cases = list(enumerate(DROP["SWEEPS"]["generate"](seed)))
            with ThreadPoolExecutor(args.jobs) as pool:
                batches = [pool.submit(DROP["collect"], folder, args.smlib, cases[j:j + 32])
                           for j in range(0, len(cases), 32)]
                status, logs = zip(*(batch.result() for batch in batches), strict=True)
            rows.extend(compare(args.local, seed, b"".join(status), b"".join(logs), timing))
        report(args.output, rows, stress(args.local, args.vectors))
