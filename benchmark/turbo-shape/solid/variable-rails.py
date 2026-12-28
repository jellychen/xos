"""Compare the incoming Hermite handles at the end of each independently marched rail."""

import argparse
from concurrent.futures import ThreadPoolExecutor
import csv
import hashlib
import math
import os
from pathlib import Path
import runpy
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
SWEEPS = runpy.run_path(str(HERE / "variable-sweeps.py"))
STATIONS = runpy.run_path(str(HERE / "variable-stations.py"))
PROBE = r"""
          if (i + 1 == sPnts.GetSize()) {
              const auto& tangent = pTSPCurr->CrvDeriv();
              std::fprintf(stderr, "rail %u %u %.17g %.17g %.17g %.17g %.17g %.17g %.17g\n",
                           unsigned(i), unsigned(lSrf), dScale, tangent.x, tangent.y,
                           sP43D.x, sP43D.y, sP33D.x, sP33D.y);
          }
"""


def build(args, folder, probe=PROBE):
    src = args.source / "src"
    raw = (src / "SmFilletIntersector.cpp").read_bytes()
    if hashlib.sha256(raw).hexdigest() != STATIONS["SOURCE"]:
        raise ValueError("Review the fixed FlushCurve source")
    call = "          ap3DCtrlPts[lSrf]->Add(SmPoint3d(sP33D));"
    driver = (HERE / "variable-smlib.cc").read_text()
    marker = "        std::cout << row.id_;"
    if raw.decode().count(call) != 1 or driver.count(marker) != 1:
        raise ValueError("Review the rail observation points")
    (folder / "trace.cpp").write_text(raw.decode().replace(call, probe + call))
    (folder / "main.cc").write_text(driver.replace(marker, r'std::cerr << "id " << row.id_ << "\n";' + marker))
    subprocess.run([os.environ.get("CXX", "clang++"), "-std=c++20", "-O3", "-DNDEBUG",
                    "-ffp-contract=off", "-isystem", args.source / "inc", "-I", src, "-I", HERE,
                    "-include", "cstdio", folder / "main.cc", folder / "trace.cpp", args.archive,
                    "-lz", "-o", folder / "observe"], check=True)


def observe(folder, smlib, batch):
    data = SWEEPS["encode"](batch).encode()
    result = subprocess.run([folder / "observe"], input=data, capture_output=True, check=True, timeout=180)
    if result.stdout != subprocess.check_output([smlib], input=data, timeout=180):
        raise ValueError("Observation changed the native fillet")
    return result.stderr.decode()

def compare(seed, measured, local):
    """Pair the two rails in native call order, retaining unfinished models."""
    native = {}
    ids = []
    side = 0
    for line in measured.splitlines():
        tag, *fields = line.split()
        if tag == "id":
            if side:
                raise ValueError("Unpaired native rail")
            model, = map(int, fields)
            ids.append(model)
            edge = side = 0
            continue
        if not ids or len(fields) != 9:
            raise ValueError(line)
        index, rail = map(int, fields[:2])
        span, dx, dy, x, y, hx, hy = map(float, fields[2:])
        if tag != "rail" or rail != side or edge >= 2 or not span > 0.:
            raise ValueError(line)
        if side == 0:
            first = index, span, dx, dy, x, hx
            if abs(y) > 1.e-9 or abs(hy) > 1.e-9:
                raise ValueError(("unexpected first support", line))
            side = 1
        else:
            if first[:4] != (index, span, dx, dy) or abs(x) > 1.e-9 or abs(hx) > 1.e-9:
                raise ValueError(("unexpected second support", line))
            native[model, edge] = (index + 1, span, dx, dy, first[4], y, first[5], hy)
            edge += 1
            side = 0
    if ids != list(range(1024)) or side:
        raise ValueError("Missing native cases or unpaired rail")

    keys = [(i, j) for i in ids for j in range(2)]
    for key, line in zip(keys, local.splitlines(), strict=True):
        fields = line.split()
        model, edge, count = map(int, fields[:3])
        if (model, edge) != key or count < 2:
            raise ValueError(("invalid local trace", line))
        dt, a, b, radius, p, q = map(float, fields[3:])
        row = [f"0x{seed:X}", model, edge, count, dt, a, b, radius, p, q]
        if key in native:
            ref = native[key]
            old = radius - dt / 3. * a
            row.extend((*ref, max(abs(ref[6] - old), abs(ref[7] - old)),
                        max(abs(ref[6] - p), abs(ref[7] - q))))
        else:
            row.extend([""] * 10)
        if not all(math.isfinite(v) for v in row[1:] if v != ""):
            raise ValueError(row)
        yield row


def save(output, rows):
    fields = ("seed id band count span dx dy radius handle_x handle_y native_count native_span "
              "native_dx native_dy native_x native_y native_handle_x native_handle_y "
              "shared_error independent_error").split()
    with output.open("w", newline="") as stream:
        writer = csv.writer(stream, lineterminator="\n")
        writer.writerow(fields)
        writer.writerows(rows)
    paired = [r for r in rows if r[-1] != ""]
    clipped = [r for r in paired if r[5] != r[6]]
    if len(rows) != 4096 or len(paired) != 4058 or len(clipped) != 53:
        raise ValueError("Unexpected coverage of the two split-sweep batches")
    if any(r[-2] <= 1.e-7 < r[-1] for r in paired) or sum(r[-1] <= 1.e-7 for r in clipped) < 50:
        raise ValueError("Terminal rail regression")
    print("paired", len(paired), "clipped", len(clipped))
    for i in (-2, -1):
        print(fields[i], sum(r[i] <= 1.e-7 for r in paired),
              "clipped", sum(r[i] <= 1.e-7 for r in clipped), "max", max(r[i] for r in clipped))


def check(args):
    rows = []
    with tempfile.TemporaryDirectory(prefix="ts-rails-") as tmp:
        folder = Path(tmp)
        build(args, folder)
        for seed in (0x5EED031, 0x5EED032):
            cases = list(enumerate(SWEEPS["generate"](seed)))
            batches = [cases[i:i+32] for i in range(0, len(cases), 32)]
            with ThreadPoolExecutor(args.jobs) as pool:
                native = "".join(pool.map(lambda batch: observe(folder, args.smlib, batch), batches))
            local = subprocess.check_output([args.local, "--rails"], input=SWEEPS["encode"](cases),
                                            text=True, timeout=180)
            rows.extend(compare(seed, native, local))
    save(args.output, rows)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("source", "archive", "smlib", "local", "output"):
        parser.add_argument(name, type=Path)
    parser.add_argument("--jobs", type=int, default=2)
    check(parser.parse_args())
