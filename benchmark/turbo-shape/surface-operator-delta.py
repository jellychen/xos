"""Verify comparable evidence across two Surface runs and report latency changes per entry."""

import argparse
import csv
import io
from pathlib import Path
import runpy

HERE = Path(__file__).resolve().parent
REPORT = runpy.run_path(str(HERE / "surface-pair-report.py"))
READ = REPORT["read_table"]


def evidence(folder):
    """Expand local model ids before comparing input and output across processes."""
    models = {row["id"]: row["geometry"] for row in READ(folder / "models.csv.gz")}
    states = {}
    for row in READ(folder / "timings.csv.gz"):
        if row["build"] != "serial" or row["round"] != "1" or row["pass"] != "1":
            continue
        name = row["entry"]
        source = models.get(row["input"])
        target = models.get(row["output"])
        label = "geometry" if target else "assertions"
        if name in REPORT["NOISE"]:
            REPORT["check_noise"](name, source, target)
            target = None
            label = "noise_limits"
        states["small", name] = (label, source, target)
    for row in READ(folder / "large-samples.csv"):
        if row["build"] == "serial":
            states["large", row["entry"]] = ("state_digest", row["digest"])
    return states


def change(previous, current):
    """Return percentage change in time, with negative values indicating lower latency."""
    return f"{100 * (float(current) / float(previous) - 1):.3f}"


def compare(before, after):
    """Compare only measured rows of identical contracts, retaining all exclusions."""
    for folder in before, after:
        REPORT["generate"](folder, False)
    prior = evidence(before)
    current = evidence(after)
    if prior.keys() != current.keys():
        raise ValueError("Different audit inventories")
    out = io.StringIO()
    writer = csv.writer(out, lineterminator="\n")
    writer.writerow(("case", "entry", "public", "evidence", "layer3d_ns", "before_ns",
                     "serial_ns", "parallel_ns", "serial_vs_layer3d_pct",
                     "parallel_vs_layer3d_pct", "serial_vs_before_pct", "serial_result",
                     "parallel_result", "check"))
    for case, table in (("small", "comparison.csv"), ("large", "large.csv")):
        old = {row["entry"]: row for row in READ(before / table)}
        for row in READ(after / table):
            name = row["entry"]
            baseline = old[name]
            key = case, name
            if (prior[key] != current[key] or baseline["batch"] != row["batch"] or
                    row["current_signature"] != baseline["current_signature"]):
                raise ValueError(f"Changed contract for {case} {name}")
            ref = row["layer3d_median_ns"]
            original = baseline["serial_median_ns"]
            serial = row["serial_median_ns"]
            parallel = row["parallel_median_ns"]
            resolved = min(float(serial), float(original)) * int(row["batch"]) >= 82
            writer.writerow((case, name, row["public"], prior[key][0], ref, original, serial,
                             parallel, change(ref, serial) if row["layer3d_over_serial"] else "",
                             change(ref, parallel) if row["layer3d_over_parallel"] else "",
                             change(original, serial) if resolved else "", row["serial_result"],
                             row["parallel_result"], row["check"]))
    return out.getvalue()


def repeat_measurements(folder):
    """Summarize a separate two-program run without pooling the first comparison into it."""
    known = {}
    for row in READ(folder / "large-samples.csv"):
        if row["build"] != "parallel":
            key = row["build"], row["entry"]
            known[key] = tuple(row[k] for k in ("vertices", "edges", "faces", "digest"))
    times = {k: {} for k in known}
    for row in READ(folder / "repeat.csv"):
        key = row["build"], row["entry"]
        trial = int(row["round"]), int(row["sample"])
        order = 1 if (trial[0] % 2 == 1) == (key[0] == "layer3d") else 2
        state = tuple(row[k] for k in ("vertices", "edges", "faces", "digest"))
        if (state != known[key] or trial in times[key] or int(row["order"]) != order or
                int(row["ns"]) <= 0):
            raise ValueError(f"Invalid repeat measurement {row}")
        times[key][trial] = int(row["ns"])
    expected = {(n, i) for n in range(1, 7) for i in range(1, 8)}
    if any(t.keys() != expected for t in times.values()):
        raise ValueError("Incomplete repeat run")

    for item in READ(folder / "large.csv"):
        name = item["entry"]
        new = REPORT["measure"](times["serial", name], 1)
        old = REPORT["measure"](times.get(("layer3d", name), {}), 1)
        _, verdict = REPORT["compare"](old, new, 1, True)
        yield name, old, new, verdict


def repeat_check(folder):
    """Present both latency percentiles and each round's direction."""
    lines = ["# 102,400 面串行复测", "",
             "[三套构建的首轮对照](large.md) · [复测原始读数](repeat.csv) · [测试说明](README.md)", "",
             "单独启动旧版与当前串行版，逐轮交换先后顺序。每轮预热 1 次，再测 7 次，"
             "每个可比入口共 6 轮，每版 42 次。复测的计数与状态摘要均已对照首轮记录。"
             "耗时单位为微秒。领先轮数根据每轮中位数统计，耗时变化的负值表示当前更快。", "",
             "| 入口 | Layer3D P50 | 当前 P50 | 旧版 P95 | 当前 P95 | 耗时变化 | 领先轮数 | 复测判断 |",
             "| --- | ---: | ---: | ---: | ---: | ---: | ---: | --- |"]
    for name, old, new, verdict in repeat_measurements(folder):
        if old:
            votes = sum(a > b for a, b in zip(old["rounds"], new["rounds"], strict=True))
            values = [f"{record[metric] / 1000:,.3f}" for metric in ("median", "p95")
                      for record in (old, new)]
            delta = change(old["median"], new["median"]) + "%"
            lines.append(f"| `{name}` | {' | '.join(values)} | {delta} | {votes}/6 | {verdict} |")
        else:
            lines.append(f"| `{name}` | — | {new['median'] / 1000:,.3f} | — | "
                         f"{new['p95'] / 1000:,.3f} | — | — | {verdict} |")
    return "\n".join(lines) + "\n"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("before", type=Path)
    parser.add_argument("after", type=Path)
    parser.add_argument("--write", action="store_true")
    args = parser.parse_args()
    files = {"before-after.csv": compare(args.before, args.after)}
    if (args.after / "repeat.csv").exists() or (args.after / "repeat.md").exists():
        files["repeat.md"] = repeat_check(args.after)
    for name, result in files.items():
        path = args.after / name
        if args.write:
            path.write_text(result)
        elif result != path.read_text():
            raise ValueError(f"Stale data in {path}")


if __name__ == "__main__":
    main()
