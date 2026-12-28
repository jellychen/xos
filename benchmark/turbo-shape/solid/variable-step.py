"""Replay SMLib's through-point parameter adjustment on its own measured world centers."""

import argparse
from concurrent.futures import ThreadPoolExecutor
import csv
from pathlib import Path
import runpy
import subprocess
import tempfile

TRACE = runpy.run_path(str(Path(__file__).with_name("variable-reverse.py")))


def observe(text):
    start = '  double dStep = rNextTSP.m_dCurveParameter - pPrev1->m_dCurveParameter;'
    end = '  rNextTSP.m_dCurveParameter = pPrev1->m_dCurveParameter + dNewStep;'
    if text.count(start) != 1 or text.count(end) != 1:
        raise ValueError("Review sm_UpdateTsectPoint")
    before = """
  const auto trial = rNextTSP.m_dCurveParameter;
  const auto predicted = rNextTSP.CrvPos();
"""
    after = r"""
  const auto& a = pPrev1->CrvPos();
  const auto& b = rNextTSP.CrvPos();
  std::fprintf(stderr, "step %.17g %.17g %.17g %.17g %.17g %.17g %.17g %.17g %.17g %.17g %.17g %.17g %.17g\n",
               pPrev1->m_dCurveParameter, trial, a.x, a.y, a.z, predicted.x, predicted.y, predicted.z,
               b.x, b.y, b.z, dNewStep, rNextTSP.m_dCurveParameter);
"""
    return text.replace(start, before + start).replace(end, end + after)


def compare(seed, log, local):
    rows, inputs, expected = [], [], []
    for line in log.splitlines():
        tag, *v = line.split()
        if tag == "id":
            if v != [str(len(rows))]:
                raise ValueError(line)
            row = dict(seed=hex(seed), id=len(rows), calls=0, nonzero=0,
                       asymmetric=0, step_errors=0, parameter_errors=0)
            rows.append(row)
            continue
        if tag != "step" or not rows or len(v) != 13:
            raise ValueError(line)
        row["calls"] += 1
        row["nonzero"] += float(v[0]) != 0.
        row["asymmetric"] += float(v[5]) != float(v[6])
        inputs.append(" ".join(v[:-2]) + "\n")
        expected.append((row, TRACE["bits"](v[-2]), TRACE["bits"](v[-1])))
    if len(rows) != 1024:
        raise ValueError("Incomplete sweep")
    actual = subprocess.check_output([local, "--through-step"], input="".join(inputs),
                                     text=True, timeout=90)
    for (row, step, parameter), line in zip(expected, actual.splitlines(), strict=True):
        a, b = map(int, line.split())
        row["step_errors"] += a != step
        row["parameter_errors"] += b != parameter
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
        TRACE["build"](args.source, args.archive, folder, observe)
        for seed in (0x5EED031, 0x5EED032):
            cases = list(enumerate(TRACE["SWEEPS"]["generate"](seed)))
            batches = [cases[i:i+32] for i in range(0, len(cases), 32)]
            logs = pool.map(lambda batch: TRACE["capture"](folder, args.reference, batch), batches)
            rows.extend(compare(seed, "".join(logs), args.local))
    with args.output.open("w", newline="") as out:
        writer = csv.DictWriter(out, fieldnames=rows[0], lineterminator="\n")
        writer.writeheader()
        writer.writerows(rows)
    print({key: sum(r[key] for r in rows) for key in list(rows[0])[2:]})
    if any(r["parameter_errors"] or r["step_errors"] for r in rows):
        raise SystemExit("Through-point mismatch")


if __name__ == "__main__":
    main()
