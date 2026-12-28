"""Observe global and actual trace starts on the four focused SMLib chains."""

import argparse
import csv
import hashlib
import os
from pathlib import Path
import runpy
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
DROP = runpy.run_path(str(HERE / "variable-drop.py"))


def build(args, folder):
    source = (args.source / "src/SmSurfaceDropLib.cpp").read_bytes()
    if hashlib.sha256(source).hexdigest() != DROP["SOURCE"]:
        raise ValueError("Expected fixed surface drop revision")
    text = source.decode()
    marker = '  sStart.m_UVPD[0].Set(sSolutions[0].m_vStart[0], sSolutions[0].m_vStart[1]) ;'
    text = text.replace('SmStatus SmDropPt::GetNextPoint','static thread_local bool tracedStart;\nSmStatus SmDropPt::GetNextPoint')
    text = text.replace(marker,marker+r'''
      tracedStart=false;
      if(GetType()==SmBSplineSurface_TYPE){
        std::fprintf(stderr,"global %u %.17g %.17g %.17g %.17g %.17g %.17g %.17g\n",
           unsigned(sSolutions.GetSize()),sStart.m_dT,sStart.m_CrvPD[0].x,sStart.m_CrvPD[0].y,sStart.m_CrvPD[0].z,
           sStart.m_UVPD[0].x,sStart.m_UVPD[0].y,double(sApproxTol3d));
      }''',1)
    marker = '  // MINIMIZE should always find some solution.'
    text = text.replace(marker,r'''
      if(!tracedStart && crSurface.GetType()==SmBSplineSurface_TYPE){
        tracedStart=true;
        std::fprintf(stderr,"first %.17g %.17g %.17g\n",rStart.m_dT,rStart.m_UVPD[0].x,rStart.m_UVPD[0].y);
      }
    '''+marker,1)
    (folder / "next.cpp").write_text(text)
    main = (HERE / "variable-smlib.cc").read_text()
    marker = "        std::cout << row.id_;"
    if main.count(marker) != 1:
        raise ValueError("Review driver")
    (folder / "main.cc").write_text(main.replace(marker, r'std::cerr << "id " << row.id_ << "\n";' + marker))
    subprocess.run([os.environ.get("CXX", "clang++"), "-std=c++20", "-DNDEBUG", "-O3",
                    "-ffp-contract=off", "-isystem", args.source / "inc", "-I", args.source / "src",
                    "-I", HERE, folder / "main.cc", folder / "next.cpp", args.archive, "-lz",
                    "-o", folder / "observed"], check=True)


def observe(folder, reference):
    rows = []
    for seed, indices in ((0x5EED031, (796, 885)), (0x5EED032, (856, 888))):
        cases = list(DROP["SWEEPS"]["generate"](seed))
        for index in indices:
            logs = DROP["collect"](folder, reference, [(index, cases[index])])[1]
            ordinal = 0
            for line in logs.decode().splitlines():
                tag, *data = line.split()
                if tag == "global" and len(data) == 8:
                    rows.append([f"0x{seed:X}", index, ordinal, *data])
                    ordinal += 1
                elif tag == "first" and len(data) == 3 and ordinal and len(rows[-1]) == 11:
                    rows[-1].extend(data)
                elif tag != "id":
                    raise ValueError("Unexpected start event")
    return rows


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("smlib", "source", "archive", "output"):
        parser.add_argument(name, type=Path)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="ts-global-starts-") as tmp:
        folder = Path(tmp)
        build(args, folder)
        rows = observe(folder, args.smlib)
    with args.output.open("w", newline="") as stream:
        writer = csv.writer(stream, lineterminator="\n")
        writer.writerow(["seed", "id", "ordinal", "count", "t", "x", "y", "z",
                         "global_u", "global_v", "tolerance", "trial_t", "first_u", "first_v"])
        for row in rows:
            writer.writerow(row + [""] * (14 - len(row)))
    trials = [r for r in rows if len(r) == 14]
    if len(rows) != 67 or len(trials) != 19 or any(r[4:5] + r[8:10] != r[11:] for r in trials):
        raise SystemExit("Global start and first local trial disagree")
