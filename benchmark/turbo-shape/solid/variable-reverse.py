"""Check cumulative parameter reversal on the native trace before each direction change."""

import argparse
import csv
import hashlib
import os
from pathlib import Path
import runpy
import struct
import subprocess
import tempfile
from concurrent.futures import ThreadPoolExecutor

HERE = Path(__file__).resolve().parent
SWEEPS = runpy.run_path(str(HERE / "variable-sweeps.py"))
DIGEST = "d0c03778abd0345e0c1fd85950b5034812c17d10e92e63d8628d6e4c2e8679c0"
BEFORE = r"""
  std::fprintf(stderr, "reverse %u", unsigned(sPnts.GetSize()));
  for (ULONG j = 0; j < sPnts.GetSize(); ++j) {
      std::fprintf(stderr, " %.17g", sPnts[j]->m_dCurveParameter);
  }
  std::fprintf(stderr, "\n");
"""
AFTER = r"""
  for (ULONG j = sPnts.GetSize(); j > 0; --j) {
      std::fprintf(stderr, " %.17g", sPnts[j-1]->m_dCurveParameter);
  }
  std::fprintf(stderr, "\n");
"""


def build(source, archive, folder, observer=None):
    src = source / "src"
    raw = (src / "SmSurfaceIntersector.cpp").read_bytes()
    if hashlib.sha256(raw).hexdigest() != DIGEST:
        raise ValueError("Review the pinned intersection implementation")
    text = raw.decode()
    if observer is None:
        start = text.index("SmSurfaceIntersector::ReverseCurveDirection()")
        before = text.index("  // clear m_vCurvePoints array", start)
        after = text.index("  // all done", before)
        (folder / "reverse.cpp").write_text(text[:before] + BEFORE + text[before:after] + AFTER + text[after:])
    else:
        (folder / "reverse.cpp").write_text(observer(text))
    driver = (HERE / "variable-smlib.cc").read_text()
    marker = "        std::cout << row.id_;"
    if driver.count(marker) != 1:
        raise ValueError("Review sweep driver")
    driver = driver.replace(marker, r'std::cerr << "id " << row.id_ << "\n";' + marker)
    (folder / "main.cc").write_text(driver)
    subprocess.run([os.environ.get("CXX", "clang++"), "-std=c++20", "-O3", "-DNDEBUG",
                    "-ffp-contract=off", "-isystem", source / "inc", "-I", src, "-I", HERE,
                    "-include", "cstdio", folder / "main.cc", folder / "reverse.cpp",
                    archive, "-lz", "-o", folder / "observe"], check=True)


def capture(folder, reference, batch):
    data = SWEEPS["encode"](batch).encode()
    result = subprocess.run([folder / "observe"], input=data, capture_output=True, check=True, timeout=180)
    if result.stdout != subprocess.check_output([reference], input=data, timeout=180):
        raise ValueError("Native fillet output changed")
    return result.stderr.decode()


def bits(value):
    return struct.unpack("=Q", struct.pack("=d", float(value)))[0]


def compare(seed, log, local):
    rows = []
    inputs, expected = [], []
    lines = iter(log.splitlines())
    for line in lines:
        tag, count, *values = line.split()
        if tag == "id":
            if int(count) != len(rows) or values:
                raise ValueError(line)
            row = dict(seed=hex(seed), id=int(count), calls=0, parameters=0,
                       translation_differences=0, mismatches=0)
            rows.append(row)
            continue
        after = next(lines).split()
        if tag != "reverse" or len(values) != int(count) or len(after) != len(values):
            raise ValueError(line)
        row["calls"] += 1
        row["parameters"] += len(values)
        row["translation_differences"] += sum(
            bits(float(values[-1]) - float(x)) != bits(y)
            for x, y in zip(reversed(values), after, strict=True))
        inputs.append(" ".join([count, *values]))
        expected.append((row, list(map(bits, after))))
    if len(rows) != 1024 or not inputs:
        raise ValueError("Incomplete native trace")
    output = subprocess.check_output([local, "--reverse-parameters"], text=True,
                                     input="\n".join(inputs) + "\n", timeout=60)
    for (row, original), line in zip(expected, output.splitlines(), strict=True):
        size, *actual = map(int, line.split())
        if size != len(original):
            raise ValueError(line)
        row["mismatches"] += sum(x != y for x, y in zip(original, actual, strict=True))
    return rows


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("source", "archive", "reference", "local", "output"):
        parser.add_argument(name, type=Path)
    parser.add_argument("--jobs", type=int, default=3)
    args = parser.parse_args()
    rows = []
    with tempfile.TemporaryDirectory() as tmp, ThreadPoolExecutor(args.jobs) as pool:
        folder = Path(tmp)
        build(args.source, args.archive, folder)
        for seed in (0x5EED031, 0x5EED032):
            cases = list(enumerate(SWEEPS["generate"](seed)))
            batches = [cases[i:i+32] for i in range(0, len(cases), 32)]
            logs = pool.map(lambda batch: capture(folder, args.reference, batch), batches)
            rows.extend(compare(seed, "".join(logs), args.local))
    with args.output.open("w", newline="") as out:
        writer = csv.DictWriter(out, fieldnames=rows[0], lineterminator="\n")
        writer.writeheader()
        writer.writerows(rows)
    print({key: sum(r[key] for r in rows) for key in list(rows[0])[2:]})
    if any(r["mismatches"] for r in rows):
        raise SystemExit("Reversal mismatch")


if __name__ == "__main__":
    main()
