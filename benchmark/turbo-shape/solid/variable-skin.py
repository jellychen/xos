"""Replay the two skin insertion lists and the constrained sweep on identical native inputs."""

import argparse
from concurrent.futures import ThreadPoolExecutor
import csv
import hashlib
import os
from pathlib import Path
import runpy
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
SWEEPS = runpy.run_path(str(HERE / "variable-sweeps.py"))
SOURCE = "00e24340417dd111d4abb0258eae2a42649290043d6a4c23be682132a9a3eace"
PROBE = r"""{
    auto values = [](NL_INDEX last, const NL_REAL* knots) {
        std::fprintf(stderr, "%d", int(last + 1));
        for (int i = 0; i <= last; ++i) {
            std::fprintf(stderr, " %.17g", knots[i]);
        }
        std::fprintf(stderr, "\n");
    };
    NL_INDEX last;
    NL_REAL* raw;
    N_KnotVectorGetKnots(knt, &last, &raw);
    values(last, raw);
    values(mxt, XT);
    values(mxr, XR);
    values(mr, UR);

    auto net = [&]() {
        NL_INDEX n, m, r, s;
        NL_DEGREE p, q;
        NL_CPOINT** poles;
        NL_REAL *u, *v;
        N_SrfGetCPtsDegreesAndKnots(sur, &n, &m, &poles, &p, &q, &r, &s, &u, &v);
        std::fprintf(stderr, "%d ", int(p));
        values(r, u);
        std::fprintf(stderr, "%d ", int(q));
        values(s, v);
        for (int j = 0; j <= m; ++j) {
            for (int i = 0; i <= n; ++i) {
                const auto a = poles[i][j];
                std::fprintf(stderr, "%.17g %.17g %.17g %.17g\n",
                             a.x, a.y, a.z, a.w == NL_NOW ? 1. : a.w);
            }
        }
    };
    net();
    std::fprintf(stderr, "%.17g\n", ES);
@call@
    net();
}
"""


def build(args, folder):
    """Observe the exact input and output of each in-place native edit."""
    src = args.source / "src"
    raw = (src / "NL_SrfAdv.cpp").read_bytes()
    if hashlib.sha256(raw).hexdigest() != SOURCE:
        raise ValueError("Review the pinned skin implementation")
    call = "            error = N_SrfRemoveKnotsConstraints( sur, UR, mr, NULL, 0, ES, NL_UDIR, sur, SS );"
    driver = (HERE / "variable-smlib.cc").read_text()
    entry = "int main(int argc, char** argv) {"
    if driver.count(entry) != 1:
        raise ValueError("Review the driver entry")
    driver = driver.replace(entry, entry + """
    static char buffer[65536];
    if (std::setvbuf(stderr, buffer, _IOFBF, sizeof(buffer))) {
        return 1;
    }
""")
    marker = "        std::cout << row.id_;"
    if raw.decode().count(call) != 1 or driver.count(marker) != 1:
        raise ValueError("Review the native observation points")
    (folder / "skin.cpp").write_text(raw.decode().replace(call, PROBE.replace("@call@", call)))
    (folder / "main.cc").write_text(driver.replace(marker, r'std::cerr << "id " << row.id_ << "\n";' + marker))
    subprocess.run([os.environ.get("CXX", "clang++"), "-std=c++20", "-O3", "-DNDEBUG",
                    "-ffp-contract=off", "-isystem", args.source / "inc", "-I", src, "-I", HERE,
                    "-include", "cstdio", folder / "main.cc", folder / "skin.cpp", args.archive,
                    "-lz", "-o", folder / "observe"], check=True)


def check(args):
    fields = "seed id band inner outer merged kept poles insert_equal basis_equal removal_equal poles_equal".split()
    rows = []
    def replay(batch):
        data = SWEEPS["encode"](batch).encode()
        observed = subprocess.run([folder / "observe"], input=data, capture_output=True,
                                  timeout=120, check=True)
        if observed.stdout != subprocess.check_output([args.smlib], input=data, timeout=120):
            raise ValueError(("native output changed", seed, batch[0][0]))
        output = subprocess.check_output([args.local], input=observed.stderr, timeout=120)
        ids, records = [], []
        for line in output.decode().splitlines():
            if line.startswith("id "):
                ids.append(int(line.split()[1]))
                band = 0
            else:
                row = [f"0x{seed:X}", ids[-1], band, *map(int, line.split())]
                if len(row) != len(fields):
                    raise ValueError(row)
                records.append(row)
                band += 1
        if ids != [k for k, _ in batch]:
            raise ValueError(("missing models", seed, ids))
        return records

    with tempfile.TemporaryDirectory(prefix="ts-skin-") as tmp:
        folder = Path(tmp)
        build(args, folder)
        for seed in (0x5EED031, 0x5EED032):
            cases = list(enumerate(SWEEPS["generate"](seed)))
            batches = [cases[i:i+16] for i in range(0, len(cases), 16)]
            with ThreadPoolExecutor(args.jobs) as pool:
                for records in pool.map(replay, batches):
                    rows.extend(records)
            print(hex(seed), len(rows), "cumulative bands", flush=True)
    with args.output.open("w", newline="") as stream:
        writer = csv.writer(stream, lineterminator="\n")
        writer.writerow(fields)
        writer.writerows(rows)
    failures = [r for r in rows if r[-4:] != [1] * 4]
    if not rows or failures:
        raise SystemExit(f"{len(failures)} mismatches, first records {failures[:4]}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("source", "archive", "smlib", "local", "output"):
        parser.add_argument(name, type=Path)
    parser.add_argument("--jobs", type=int, default=3)
    check(parser.parse_args())
