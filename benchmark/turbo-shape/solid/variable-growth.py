"""Compare native growth decisions before snapping and retries after failed trials."""

import argparse
import csv
from pathlib import Path
import runpy
import subprocess
import tempfile
from concurrent.futures import ThreadPoolExecutor

HERE = Path(__file__).resolve().parent
TRACE = runpy.run_path(str(HERE / "variable-reverse.py"))


def observe(text):
    """Record inputs before each decision and the actual control path taken."""
    start = text.index("  // increase stepSize geometrically")
    probes = [
        ("dStepSize *= 1.5;", r'std::fprintf(stderr, "grow %.17g %.17g\n", dStepSize, dLastCurveParam);'),
        ("if (pNextTSP->m_dCurveParameter <= dLastCurveParam + SM_EFF_ZERO)",
         r'std::fprintf(stderr, "found %.17g\n", pNextTSP->m_dCurveParameter);'),
        ("dLastCurveParam = pNextTSP->m_dCurveParameter;",
         r'std::fprintf(stderr, "accept %.17g\n", dStepSize);'),
        ("// No: [SMS13]", r'std::fprintf(stderr, "retry %.17g\n", dStepSize);'),
    ]
    for marker, code in probes:
        index = text.index(marker, start)
        text = text[:index] + code + "\n              " + text[index:]
        start = index + len(code) + len(marker)
    return text


def compare(seed, log, local):
    """Compare decision and the exact next step, including cases with no solution."""
    lines = iter(log.splitlines())
    rows, inputs, expected = [], [], []
    for line in lines:
        tag, *fields = line.split()
        if tag == "id":
            if fields != [str(len(rows))]:
                raise ValueError(line)
            row = dict(seed=hex(seed), id=len(rows), growth=0, missing=0, stalled=0,
                       retries=0, rounded=0, decision_errors=0, step_errors=0)
            rows.append(row)
            continue
        if tag != "grow" or len(fields) != 2:
            raise ValueError(line)
        step, previous = fields
        action, value = next(lines).split()
        found = action == "found"
        raw = value if found else "0"
        if found:
            action, value = next(lines).split()
        if action not in ("accept", "retry") or (not found and action != "retry"):
            raise ValueError((line, action))
        retry = action == "retry"
        row["growth"] += 1
        row["missing"] += not found
        row["stalled"] += retry and found
        row["retries"] += retry
        row["rounded"] += retry and TRACE["bits"](step) != TRACE["bits"](value)
        inputs.append(f"{step} {previous} {int(found)} {raw}\n")
        expected.append((row, int(retry), TRACE["bits"](value)))
    if len(rows) != 1024:
        raise ValueError("Incomplete input")
    output = subprocess.check_output([local, "--growth"], text=True,
                                     input="".join(inputs), timeout=90)
    for (row, decision, bits), line in zip(expected, output.splitlines(), strict=True):
        actual, result = map(int, line.split())
        row["decision_errors"] += actual != decision
        row["step_errors"] += result != bits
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
    if any(r["decision_errors"] or r["step_errors"] for r in rows):
        raise SystemExit("Growth mismatch")


if __name__ == "__main__":
    main()
