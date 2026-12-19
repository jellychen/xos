"""Time checked Surface operations in alternating Release processes and audit every OP overload."""

import argparse
from collections import Counter, defaultdict
import csv
import gzip
import io
import math
from pathlib import Path
import re
import runpy
import statistics
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
COVERAGE = runpy.run_path(str(HERE / "operator-coverage.py"))
KERNEL = COVERAGE["KERNEL"]
BUILDS = ("serial", "parallel")
FIELDS = ("build", "round", "pass", "entry", "batch", "ns")


def inventory():
    """Keep the header overload order in the time keys and reject ambiguous signatures."""
    entries = [item for item in COVERAGE["declarations"](KERNEL) if item[0][0] != "Soup"]
    sizes = Counter(key for key, _, _ in entries)
    seen = Counter()
    result = {}
    for key, signature, location in entries:
        seen[key] += 1
        suffix = f".{seen[key]}" if sizes[key] > 1 else ""
        result[".".join(key) + suffix] = (signature, location)
    return result


def check_dump(output, passes):
    """Decode the real C++ export, including both sides of the byte-count limit."""
    arrays = re.findall(r"const (\w+) (\w+)\[\] = \{\s*([^}]+)\};", output)
    if len(arrays) != 6 * passes:
        raise ValueError(f"Missing exported arrays: {len(arrays)}")
    for index, (kind, name, text) in enumerate(arrays):
        count = 4 if index % 6 < 3 else 256
        tag = ("vb", "fb", "fv")[index % 3]
        values = text.replace(",", " ").split()
        expected = ("float", "uint32_t", "uint8_t" if count == 4 else "uint32_t")[index % 3]
        if (kind, name) != (expected, tag):
            raise ValueError(f"Wrong declaration: {kind} {name}")
        if name == "vb":
            for i, value in enumerate(map(float, values)):
                angle = math.tau * (i // 3) / count
                reference = (math.cos(angle), math.sin(angle), 0)[i % 3]
                if not math.isclose(value, reference, abs_tol=1e-7):
                    raise ValueError(f"Export coordinate mismatch at {i}")
            if len(values) != 3 * count:
                raise ValueError("Incomplete vertex buffer")
        elif name == "fb":
            indices = list(map(int, values))
            if not indices or indices != [(indices[0] + i) % count for i in range(count)]:
                raise ValueError("Incorrect oriented polygon")
        elif list(map(int, values)) != [count]:
            raise ValueError("Polygon valence overflow")


def capture(programs, rounds, passes):
    """Run each build in isolation and retain the measurements only after validation."""
    rows = []
    with tempfile.TemporaryDirectory(prefix="ts-operators-") as temp:
        path = Path(temp) / "timing.csv"
        for number in range(1, rounds + 1):
            for build in BUILDS if number % 2 else reversed(BUILDS):
                result = subprocess.run([programs[build], path, str(passes)], cwd=temp,
                                        check=True, stdout=subprocess.PIPE, text=True)
                check_dump(result.stdout, passes + 1)
                with path.open() as stream:
                    rows.extend(dict(row, build=build, round=number) for row in csv.DictReader(stream))
                path.unlink()
    return rows


def summary(rows, entries, rounds, passes):
    """Reject incomplete rounds, missing overloads, duplicates and mismatched batch sizes."""
    sizes = {}
    timings = defaultdict(list)
    trials = defaultdict(set)
    for row in rows:
        build, entry = row["build"], row["entry"]
        number, sample, batch, elapsed = (int(row[k]) for k in ("round", "pass", "batch", "ns"))
        if build not in BUILDS or not 1 <= number <= rounds or not 1 <= sample <= passes:
            raise ValueError(f"Invalid trial {row}")
        if elapsed < 0 or batch < 1 or sizes.setdefault(entry, batch) != batch:
            raise ValueError(f"Invalid sample {row}")
        bucket = trials[build, number, sample]
        if entry in bucket:
            raise ValueError(f"Duplicate entry {row}")
        bucket.add(entry)
        timings[entry, build, number].append(elapsed / batch)
    if len(trials) != len(BUILDS) * rounds * passes:
        raise ValueError("Missing build, round or sample")
    if missing := entries.keys() - sizes.keys():
        raise ValueError(f"Unmeasured Surface declarations: {missing}")
    if len(sizes.keys() - entries.keys()) != 69:
        raise ValueError("Review the list of supplementary cases")
    for key, observed in trials.items():
        if observed != sizes.keys():
            raise ValueError(f"Missing entries in {key}: {sizes.keys() - observed}")

    result = []
    for name in sorted(sizes):
        signature, source = entries.get(name, ("", ""))
        record = [name, signature, source, sizes[name], rounds * passes]
        for build in BUILDS:
            groups = [timings[name, build, i] for i in range(1, rounds + 1)]
            samples = sorted(value for group in groups for value in group)
            median = statistics.median(map(statistics.median, groups))
            high = samples[math.ceil(len(samples) * .95) - 1]
            record += [f"{median:.3f}", f"{high:.3f}", samples.count(0)]
        result.append(record)
    return result


def write_raw(path, rows):
    """Preserve the integer clock readings with deterministic compression metadata."""
    data = io.StringIO()
    writer = csv.DictWriter(data, fieldnames=FIELDS, lineterminator="\n")
    writer.writeheader()
    writer.writerows(rows)
    path.write_bytes(gzip.compress(data.getvalue().encode(), mtime=0))


def render(records):
    """Make each median and tail latency easy to locate in the repository viewer."""
    lines = ["# Surface 算子逐项耗时", "",
             "单位为微秒。每行的中位数取各轮中位数的中位数，P95 汇总全部计时样本。"
             "低于一个时钟刻度的单次读数只给出上界。查询批量计时后除以调用次数。"
             "所有列出的用例都通过了对应断言。详见[输入与验收条件](README.md)。", ""]
    sections = defaultdict(list)
    for entry, signature, _, batch, _, serial, p95s, _, parallel, p95p, _ in records:
        group, method = entry.split(".", 1)
        section = group if signature else "独立算子、交互控制与内部辅助函数"
        def micros(value):
            ns = float(value)
            if ns == 0 or (batch == 1 and ns <= 42):
                return "≤0.042" if batch == 1 else "未分辨"
            return f"{ns / 1000:.4f}"
        numbers = " | ".join(micros(value) for value in (serial, p95s, parallel, p95p))
        sections[section].append(f"| `{method if signature else entry}` | {batch} | {numbers} |")
    for section in sorted(sections):
        lines.extend([f"## {section}", "",
                      "| 入口 | 每批调用数 | 串行中位 | 串行 P95 | 并行中位 | 并行 P95 |",
                      "| --- | ---: | ---: | ---: | ---: | ---: |", *sections[section], ""])
    return "\n".join(lines)


def scales(folder, programs, entries):
    """Compare the full-size outputs between builds and across independent executions."""
    path = folder / "scale.csv"
    fields = ["build", "round", "entry", "sample", "ns", "vertices", "edges", "faces", "digest"]
    rows = []
    if programs:
        for number in range(1, 4):
            order = BUILDS if number % 2 else reversed(BUILDS)
            for build in order:
                result = subprocess.run([programs[build], "3"], check=True, text=True,
                                        stdout=subprocess.PIPE)
                table = csv.DictReader(io.StringIO(result.stdout))
                rows.extend(dict(row, build=build, round=number) for row in table)
    elif path.is_file():
        with path.open() as stream:
            rows = list(csv.DictReader(stream))
    else:
        return
    states = {}
    timings = defaultdict(dict)
    for row in rows:
        op, build = row["entry"], row["build"]
        state = tuple(row[field] for field in fields[-4:])
        if states.setdefault(op, state) != state:
            raise ValueError(f"Large result mismatch: {op}")
        key = (int(row["round"]), int(row["sample"]))
        if op not in entries or build not in BUILDS or key in timings[op, build]:
            raise ValueError(f"Unexpected large sample: {row}")
        ns = int(row["ns"])
        if ns <= 0:
            raise ValueError(f"Invalid large timing: {row}")
        timings[op, build][key] = ns
    if len(states) != 19:
        raise ValueError("Expected 19 full-size operations")
    lines = ["# 102,400 个四边面的环体", "",
             "单位为毫秒。每版 3 轮，每轮预热后测 3 次。每项取 9 个读数的中位数。"
             "每次测量都检查输出拓扑和原网格，表中的面数为输出面数。详见[方法](README.md)。", "",
             "| 入口 | 串行 | 并行 | 输出顶点 | 输出边 | 输出面 |",
             "| --- | ---: | ---: | ---: | ---: | ---: |"]
    for name, (vertices, edges, faces, _) in states.items():
        medians = []
        for build in BUILDS:
            values = timings[name, build]
            if values.keys() != {(i, j) for i in range(1, 4) for j in range(1, 4)}:
                raise ValueError(f"Incomplete large run: {name}")
            medians.append(statistics.median(values.values()) / 1e6)
        lines.append(f"| `{name}` | {medians[0]:.5f} | {medians[1]:.5f} | "
                     f"{vertices} | {edges} | {faces} |")
    report = folder / "scale.md"
    expected = "\n".join(lines) + "\n"
    if programs:
        with path.open("w") as stream:
            writer = csv.DictWriter(stream, fieldnames=fields, lineterminator="\n")
            writer.writeheader()
            writer.writerows(rows)
        report.write_text(expected)
    elif report.read_text() != expected:
        raise ValueError(f"Stale large model summary: {report}")
    print(f"Verified {len(states)} large operations, {len(rows)} measurements")


def coverage(folder, profile, entries):
    """Match measured declarations against the LLVM counters from the same source tree."""
    for name in ("operator-signatures.csv", "operator-lines.csv"):
        target = folder / name
        if not profile and not target.is_file():
            continue
        with ((profile or folder) / name).open() as stream:
            reader = csv.DictReader(stream)
            fields = reader.fieldnames
            rows = [row for row in reader
                    if (row.get("file") or row["header"]).startswith("surface/operator/")]
        if "header" in fields:
            actual = Counter((row["entry"], row["header"]) for row in rows)
            if actual != Counter(entries.values()):
                raise ValueError("LLVM and OP header inventories disagree")
            for row in rows:
                if int(row["calls"]) < 1 or "surface-operator-audit" not in row["tests"].split():
                    raise ValueError(f"Missing direct audit execution: {row['header']}")
            print(f"{len(rows)} Surface declarations reached by the audit executable")
        else:
            for metric in ("functions", "lines", "regions", "branches"):
                hit = sum(int(row[metric + "_hit"]) for row in rows)
                total = sum(int(row[metric]) for row in rows)
                print(f"{metric}: {hit}/{total} ({hit / total:.2%})")
        if profile:
            with target.open("w") as stream:
                writer = csv.DictWriter(stream, fieldnames=fields, lineterminator="\n")
                writer.writeheader()
                writer.writerows(rows)


def main():
    """Measure current binaries, or validate an archived run without recompilation."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    parser.add_argument("--serial", type=Path)
    parser.add_argument("--parallel", type=Path)
    parser.add_argument("--scale", type=Path, nargs=2, metavar=("SERIAL", "PARALLEL"))
    parser.add_argument("--profile", type=Path, help="Directory produced by operator-profile.py")
    parser.add_argument("--rounds", default=5, type=int)
    parser.add_argument("--passes", default=31, type=int)
    args = parser.parse_args()
    if bool(args.serial) != bool(args.parallel) or args.rounds < 1 or args.passes < 1:
        parser.error("Specify both executables and positive counts, or neither executable")
    entries = inventory()
    archive = args.output / "timings.csv.gz"
    if args.serial:
        programs = {build: getattr(args, build).resolve() for build in BUILDS}
        rows = capture(programs, args.rounds, args.passes)
    else:
        with gzip.open(archive, "rt") as stream:
            rows = list(csv.DictReader(stream))
    records = summary(rows, entries, args.rounds, args.passes)
    stream = io.StringIO()
    writer = csv.writer(stream, lineterminator="\n")
    writer.writerow(["entry", "signature", "declaration", "batch", "samples_per_build",
                     "serial_ns", "serial_p95_ns", "serial_zero_samples",
                     "parallel_ns", "parallel_p95_ns", "parallel_zero_samples"])
    writer.writerows(records)
    files = {"summary.csv": stream.getvalue(), "timings.md": render(records)}
    if args.serial:
        args.output.mkdir(exist_ok=True, parents=True)
        write_raw(archive, rows)
    for name, expected in files.items():
        path = args.output / name
        if args.serial:
            path.write_text(expected)
        elif not path.is_file() or path.read_text() != expected:
            raise ValueError(f"Stale audit or changed declarations: {path}")
    coverage(args.output, args.profile, entries)
    scale_bins = dict(zip(BUILDS, args.scale, strict=True)) if args.scale else {}
    scales(args.output, scale_bins, {row[0] for row in records})
    print(f"{len(entries)} OP overloads, {len(records) - len(entries)} supplementary cases, "
          f"{len(rows)} measurements verified")


if __name__ == "__main__":
    main()
