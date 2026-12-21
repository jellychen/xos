"""Check independent geometry results before reporting wall-clock performance ratios."""

import argparse
from array import array
from collections import Counter, defaultdict
import csv
import gzip
import hashlib
import json
import math
import os
from pathlib import Path
import statistics
import subprocess
import tempfile


def run(executable, source, path, repeats, extra=(), threads=1):
    """Time geometry only in each process and validate its output file outside the timer."""
    command = [executable, source, path, str(repeats), *map(str, extra)]
    result = subprocess.run(command, env=dict(os.environ, RAYON_NUM_THREADS=str(threads)),
                            check=True, text=True, capture_output=True)
    rows = [line.split() for line in result.stdout.splitlines() if line.startswith(("jet ", "mesh ", "cut "))]
    if not rows or not path.stat().st_size:
        raise RuntimeError((command, result.stderr))
    for line in rows:
        if line[0] == "mesh" and len(line) == 6 and line[4:] != ["0", "0"]:
            raise ValueError(f"Unmet reference tolerance: {line}")
    return rows


def errors(a, b):
    """Track absolute and scale-relative component errors with no rounding before comparison."""
    x, y = array("d", a.read_bytes()), array("d", b.read_bytes())
    if not x or len(x) != len(y) or len(x) % 18:
        raise ValueError("Different or incomplete derivative buffers")
    worst = [[0.0, 0.0, 0] for _ in range(3)]
    for i, (u, v) in enumerate(zip(x, y)):
        if not math.isfinite(u) or not math.isfinite(v):
            raise ValueError((i, u, v))
        term = i % 18
        row = worst[0 if term < 3 else 1 if term < 9 else 2]
        absolute = abs(u-v)
        relative = absolute / max(1., abs(u), abs(v))
        row[0] = max(row[0], absolute)
        row[1] = max(row[1], relative)
        row[2] += int(relative > 1.e-8)
    return worst


def check_cuts(source, producers, scratch, count):
    """Compare every knot and homogeneous control, retaining a reproducible digest."""
    outputs = {}
    shape = None
    for name in ("rust", "serial", "parallel"):
        path = scratch / (name + "-cut")
        rows = run(producers[name], source, path, 1, ("cut",))
        if len(rows) != count or any(row[0] != "cut" for row in rows):
            raise ValueError("Incomplete tensor cuts")
        if shape is not None and rows != shape:
            raise ValueError("Different cut dimensions")
        shape = rows
        outputs[name] = path.read_bytes()
    values = array("d", outputs["rust"])
    if not all(map(math.isfinite, values)):
        raise ValueError("Invalid reference net")
    if outputs["serial"] != outputs["parallel"]:
        raise ValueError("Parallel edit drift")
    actual = array("d", outputs["serial"])
    if len(values) != len(actual) or not all(map(math.isfinite, actual)):
        raise ValueError("Invalid restricted net")
    worst = max(abs(x-y) / max(1., abs(x), abs(y)) for x, y in zip(values, actual))
    if worst > 1.e-12:
        raise ValueError(f"Control net mismatch {worst}")
    return {"surfaces": count, "doubles": len(values), "max_scaled": worst,
            "identical": outputs["serial"] == outputs["rust"],
            "sha256": {k: hashlib.sha256(v).hexdigest() for k, v in outputs.items()}}


def inspect(path, kind):
    """Measure geometry with exact implicit equations, independent of either mesher's UVs."""
    data = array("d", path.read_bytes())
    if not data or len(data) % 9:
        raise ValueError("Missing triangles")
    directed = Counter()
    vertices = set()
    worst = 0.
    volume = 0.
    for i in range(0, len(data), 9):
        a, b, c = (tuple(data[j:j+3]) for j in (i, i+3, i+6))
        ab, ac = ([y-x for x, y in zip(a, t)] for t in (b, c))
        n = [ab[k-2]*ac[k-1] - ab[k-1]*ac[k-2] for k in range(3)]
        if not math.hypot(*n) > 0:
            raise ValueError("Degenerate display triangle")
        volume += sum(x * y for x, y in zip(a, n)) / 6.
        vertices.update((a, b, c))
        directed.update(((a, b), (b, c), (c, a)))
        for tri in ((a,), (b,), (c,), (a,b), (b,c), (c,a), (a,b,c)):
            x, y, z = [sum(q)/len(q) for q in zip(*tri)]
            if kind == "sphere":
                error = abs(math.hypot(x, y, z-1.) - 4.)
            else:
                error = abs(math.hypot(math.hypot(x,y)-6., z) - 1.5)
            if not math.isfinite(error):
                raise ValueError("Invalid coordinate")
            worst = max(worst, error)
    bad = sum(count != 1 or directed[b,a] != 1 for (a,b),count in directed.items())
    faces = len(data)//9
    euler = len(vertices) - len(directed)//2 + faces
    exact = 4*math.pi*64/3 if kind=="sphere" else 2*math.pi**2*6*1.5**2
    return {"faces": faces, "unpaired": bad, "euler": euler, "max_sample": worst,
            "relative_volume": (volume - exact)/exact}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for field in ("data", "rust", "smlib", "serial", "parallel", "solidcore", "output"):
        parser.add_argument(field, type=Path)
    parser.add_argument("--repeats", type=int, default=9)
    parser.add_argument("--batches", type=int, default=3)
    args = parser.parse_args()
    args.workers = os.cpu_count() or 1
    if args.repeats < 1 or args.batches < 1:
        parser.error("Positive repeat and batch counts are required")
    args.output.mkdir(parents=True, exist_ok=True)
    reference = args.solidcore / "crates/solidcore-tess/tests/data"
    result = {"threads": args.workers, "batches": args.batches, "repeats": args.repeats, "errors": {}, "render": {}, "median_ms": {}}
    with tempfile.TemporaryDirectory() as scratch, (args.output / "timings.csv").open("w", newline="") as log:
        scratch = Path(scratch)
        writer = csv.writer(log, lineterminator="\n")
        writer.writerow(("case","implementation","batch","round","milliseconds","nx_or_vertices","ny_or_faces","sha256"))
        producers = {"rust":args.rust, "smlib":args.smlib, "serial":args.serial,
                     "parallel":args.parallel, "scalar":args.serial}
        random = args.data / "random.txt"
        for name, exe in producers.items():
            rows = run(exe, random, scratch/name, 1, ("scalar",) if name=="scalar" else ())
            n = sum(int(row[1])*int(row[2]) for row in rows)
            if (scratch/name).stat().st_size != n*18*8:
                raise ValueError("Inconsistent output count")
            if "samples" in result and (len(rows), n) != (result["surfaces"], result["samples"]):
                raise ValueError("Fixture coverage differs between evaluators")
            result["surfaces"], result["samples"] = len(rows), n
        for a,b in (("serial","rust"),("serial","smlib"),("rust","smlib"),("scalar","serial")):
            result["errors"][a+"-"+b] = errors(scratch/a, scratch/b)
        if (scratch/"serial").read_bytes() != (scratch/"smlib").read_bytes():
            raise ValueError("Different SMLib derivative bits")
        if (scratch/"serial").read_bytes() != (scratch/"parallel").read_bytes():
            raise ValueError("Parallel drift")
        print(result["errors"], flush=True)
        if any(row[2] for rows in result["errors"].values() for row in rows):
            raise ValueError("Unverified geometry")
        result["cuts"] = check_cuts(random, producers, scratch, result["surfaces"])
        print("cuts", result["cuts"], flush=True)
        sizes = json.loads((reference/"sizes.json").read_text())
        for case in ["grid-2","grid-3","grid-5","grid-8","grid-16","sphere","torus"]:
            spline = case.startswith("grid-")
            timings = defaultdict(list)
            if spline:
                source = args.data / (case+".txt")
                tests = [(name,exe,source,("scalar",) if name=="scalar" else (),1)
                         for name,exe in producers.items()]
                tests.append(("rust-parallel",args.rust,source,(),args.workers))
            else:
                key = "sphere_r4" if case == "sphere" else "torus_6_1_5"
                source = scratch/(case+".json")
                source.write_bytes(gzip.decompress((reference/(key+".json.gz")).read_bytes()))
                tests = [("rust",args.rust,source,(.01,sizes[key]),1),("serial",args.serial,case,(.01,),1)]
            for batch in range(args.batches):
                shift = batch * len(tests) // args.batches
                for name,exe,fixture,extra,threads in tests[shift:] + tests[:shift]:
                    dst = scratch/name
                    rows = run(exe,fixture,dst,args.repeats+1,extra,threads)
                    if len(rows)!=args.repeats+1:
                        raise ValueError("Wrong timing count")
                    sha = hashlib.sha256(dst.read_bytes()).hexdigest()
                    for i,(_,x,y,time,*_) in enumerate(rows):
                        writer.writerow((case,name,batch,i,time,x,y,sha))
                        if i:
                            timings[name].append(float(time))
                    if not spline:
                        metrics = inspect(dst,case)
                        if (metrics["max_sample"] > .01 or metrics["unpaired"] or
                            metrics["euler"] != (2 if case=="sphere" else 0) or
                            abs(metrics["relative_volume"])>.02):
                            raise ValueError((name,case,metrics))
                        result["render"][case+"-"+name] = metrics
                if spline:
                    for a,b in (("serial","rust"),("serial","smlib")):
                        if any(row[2] for row in errors(scratch/a,scratch/b)):
                            raise ValueError((case,a,b))
                    for a,b in (("serial","parallel"),("rust","rust-parallel"),("scalar","serial"),("serial","smlib")):
                        if (scratch/a).read_bytes() != (scratch/b).read_bytes():
                            raise ValueError((case,a,b,"different grid output"))
            result["median_ms"][case]={name:statistics.median(times) for name,times in timings.items()}
            print(case,result["median_ms"][case],flush=True)
    (args.output/"summary.json").write_text(json.dumps(result,indent=2)+"\n")


if __name__=="__main__":
    main()
