"""Check every Layer3D/Turbo Shape trial and reproduce the per-overload comparison tables."""

import argparse
from collections import Counter, defaultdict
import csv
from functools import lru_cache
import gzip
import io
import math
from pathlib import Path
import runpy
import statistics


HERE = Path(__file__).resolve().parent
AUDIT = runpy.run_path(str(HERE / "surface-operator-audit.py"))
CAPTURE = runpy.run_path(str(HERE / "surface-pair-capture.py"))
BUILDS = CAPTURE["BUILDS"]
REPORT = HERE / "surface-operator-report"
NEW = {"DeformationOps.SetShrinkTarget", "DeformationOps.ShrinkWrap.2", "EdgeOps.BridgeLoops"}
DECLARED = {"EdgeOps.Cut", "EdgeOps.Extrusion.1", "EdgeOps.Extrusion.2"}
EXTRA = {"ExtractContext.SetOffset", "ExtrusionContext.SetOffset",
         "SubstantializeContext.TrySetOffsets", "Shell.AcceptShell"}
EXTENSIONS = ("WeightedSubdivision.", "Knife.", "KnifePreview.", "Solidify.", "PlanarShell.")
NOISE = {"VertexOps.NoiseGaussian.1", "VertexOps.NoiseGaussian.2"}
HULL = "DeformationOps.ConvexHull"
STUBS = {"DeformationOps.ShrinkWrap.1", "OPCutPerformer.Calc"}
DIAGNOSIS = {
    "Closed shell inverted": "旧版闭壳绕序反转",
    "Control differs from direct evaluation": "旧版拖动与直接求值不一致",
    "Duplicate directed edge": "旧版有重复有向边",
    "Collapsed geometric edge": "旧版产生零长边",
    "Unexpected open contour count": "旧版边界环数量异常",
    "Drag did not move": "旧版拖动未移动顶点",
    "Absolute drag accumulated": "旧版重复拖动累积",
    "Polygon valence overflow": "旧版将 256 个角导出为 0",
}
EFFECT = {"FaceOps.Extract": "旧版已建面却返回失败",
          "FaceOps.PlanarizationCircular": "旧版未通过共面断言"}


def inventory():
    """Bind every current overload to its declaration and original header, if present."""
    ops = AUDIT["inventory"]()
    with (REPORT / "operator-signatures.csv").open() as stream:
        declarations = {row["header"]: row for row in csv.DictReader(stream)}
    with (REPORT / "summary.csv").open() as stream:
        entries = {row["entry"] for row in csv.DictReader(stream)}
    missing = NEW | DECLARED | EXTRA | {k for k in entries if k.startswith(EXTENSIONS)}
    if (len(ops), len(entries), len(missing)) != (135, 204, 30) or not ops.keys() <= entries:
        raise ValueError("Review changed Surface entry inventory")
    result = {}
    for name in entries:
        signature, location = ops.get(name, ("", ""))
        row = declarations.get(location, {})
        if signature != row.get("entry", ""):
            raise ValueError(f"Stale signature for {name}")
        if name in ops and bool(row["legacy_entry"]) == (name in NEW):
            raise ValueError(f"Wrong Layer3D mapping for {name}")
        result[name] = (location, signature, row.get("legacy_header", ""), row.get("legacy_entry", ""))
    return result, missing


def read_table(path):
    """Decode stored observations. Fail before publishing a summary of a malformed run."""
    opener = gzip.open if path.suffix == ".gz" else open
    with opener(path, "rt", encoding="utf-8", newline="") as stream:
        yield from csv.DictReader(stream)


@lru_cache(maxsize=2048)
def geometry(text):
    """Read live vertex slots, coordinate tuples, optional UVs and oriented polygons."""
    points = {}
    faces = []
    for record in text.split(";"):
        if not record:
            continue
        label, *values = record.split()
        if label.startswith("v"):
            slot = int(label[1:])
            coords = tuple(map(float, values))
            if slot in points or len(coords) not in (3, 5) or not all(map(math.isfinite, coords)):
                raise ValueError("Invalid captured vertex")
            points[slot] = coords
        elif label == "f":
            ring = tuple(map(int, values))
            if len(ring) < 3 or len(set(ring)) != len(ring) or not set(ring) <= points.keys():
                raise ValueError("Invalid captured face")
            faces.append(ring)
        else:
            raise ValueError(f"Unknown mesh token {label}")
    return points, faces


def check_noise(name, source, output):
    """Independent time seeds may change directions, but never selection, amplitude or incidence."""
    original, rings = geometry(source)
    edited, after = geometry(output)
    if len(original) != 8 or original.keys() != edited.keys() or rings != after:
        raise ValueError("Noise changed topology")
    for slot, point in original.items():
        moved = math.dist(point, edited[slot])
        expected = .001 if slot == 0 or name.endswith(".1") else 0
        if abs(moved - expected) > 2e-7:
            raise ValueError(f"Incorrect noise amplitude on vertex {slot}")


def check_hull(output):
    """Certify the outward triangulated boundary of the unit cube, allowing different diagonals."""
    points, faces = geometry(output)
    if (len(points) != 8 or len(set(points.values())) != 8 or len(faces) != 12 or
            any(len(p) != 3 or set(p) - {0, 1} for p in points.values())):
        raise ValueError("Incorrect hull corners or triangle count")
    sides = Counter()
    for ring in faces:
        a, b, c = [points[index] for index in ring]
        axes = [i for i in range(3) if a[i] == b[i] == c[i]]
        if len(axes) != 1:
            raise ValueError("Hull triangle is not on a cube side")
        axis = axes[0]
        u, v = (axis + 1) % 3, (axis + 2) % 3
        cross = (b[u] - a[u]) * (c[v] - a[v]) - (b[v] - a[v]) * (c[u] - a[u])
        if cross != 2 * a[axis] - 1:
            raise ValueError("Incorrect orientation or triangle area")
        sides[axis, a[axis]] += 1
    if len(sides) != 6 or set(sides.values()) != {2}:
        raise ValueError("Incomplete cube hull")


def verify_small(folder, entries, missing):
    """Verify input identity, outputs, calls per interval and the entire Cartesian sample grid."""
    models = {}
    for row in read_table(folder / "models.csv.gz"):
        key = row["id"]
        if not key or key in models:
            raise ValueError("Duplicate model id")
        geometry(row["geometry"])
        models[key] = row["geometry"]
    if len(set(models.values())) != len(models):
        raise ValueError("Duplicate model records")
    times = defaultdict(dict)
    states = {}
    sizes = {}
    rounds = len(CAPTURE["SMALL_ORDERS"])
    passes = CAPTURE["PASSES"]
    required = {(r, p) for r in range(1, rounds + 1) for p in range(1, passes + 1)}
    for row in read_table(folder / "timings.csv.gz"):
        build, name = row["build"], row["entry"]
        batch, elapsed = int(row["batch"]), int(row["ns"])
        key = int(row["round"]), int(row["pass"])
        bucket = times[build, name]
        if (build not in BUILDS or name not in entries or key in bucket or elapsed < 0 or
                batch < 1 or sizes.setdefault(name, batch) != batch or
                (build == "layer3d" and name in missing)):
            raise ValueError(f"Invalid measurement {row}")
        bucket[key] = elapsed
        status = row["status"]
        if not status or (build != "layer3d" and status != "checked"):
            raise ValueError(f"Current operation failed {name}")
        source, output = row["input"], row["output"]
        if (source and source not in models) or (output and output not in models):
            raise ValueError(f"Missing evidence for {name}")
        if name in NOISE:
            check_noise(name, models[source], models[output])
            output = "noise"
        if name == HULL:
            check_hull(models[output])
        record = source, output, status
        if states.setdefault((build, name), record) != record:
            raise ValueError(f"Unstable output or status {build} {name}")

    results = {}
    for name in entries:
        for build in BUILDS:
            if build == "layer3d" and name in missing:
                continue
            if times[build, name].keys() != required:
                raise ValueError(f"Missing trials for {name} on {build}")
        current = states["serial", name]
        if states["parallel", name] != current:
            raise ValueError(f"Serial and parallel outputs differ for {name}")
        if name in missing:
            note = "仅新版提供"
            if name in DECLARED:
                note = "旧版仅有声明"
            if name == "ExtrusionContext.SetOffset":
                note = "旧版缺少挤边实现"
            results[name] = (False, note)
            continue
        source, output, status = states["layer3d", name]
        if name in STUBS:
            results[name] = (False, "旧版直接返回 false")
        elif source != current[0]:
            raise ValueError(f"Input mismatch for {name}")
        elif status != "checked":
            note = EFFECT[name] if status == "Operation failed its effect check" else DIAGNOSIS[status]
            results[name] = (False, note)
        elif name == HULL and output != current[1]:
            results[name] = (False, "同一立方体，三角剖分不同")
        elif output != current[1]:
            results[name] = (False, "两版输出几何不同")
        elif name in NOISE:
            results[name] = (True, "选区、位移幅度和面环相符")
        elif name == "StatisticsOps.PropagateConnected":
            results[name] = (True, "双组件计数，不导出")
        else:
            results[name] = (True, "几何一致" if output else "专项断言通过")
    return times, sizes, results


def verify_large(folder, entries):
    """Each distinct version, round and trial must agree with the archived 102400-quad state."""
    expected = {}
    fields = ("vertices", "edges", "faces", "digest")
    for row in read_table(REPORT / "scale.csv"):
        key = row["entry"]
        state = tuple(row[k] for k in fields)
        if expected.setdefault(key, state) != state or key not in entries:
            raise ValueError(f"Stale large geometry record {key}")
    if len(expected) != 19:
        raise ValueError("Missing large geometry records")
    times = defaultdict(dict)
    for row in read_table(folder / "large-samples.csv"):
        build, name = row["build"], row["entry"]
        key = int(row["round"]), int(row["sample"])
        ns = int(row["ns"])
        if (ns <= 0 or key in times[build, name] or build not in BUILDS or
                tuple(row[k] for k in fields) != expected[name]):
            raise ValueError(f"Invalid result for {build} {name}")
        times[build, name][key] = ns
    required = {(r, p) for r in range(1, len(CAPTURE["LARGE_ORDERS"]) + 1)
                for p in range(1, CAPTURE["SCALE_PASSES"] + 1)}
    results = {}
    for name in expected:
        for build in BUILDS:
            if build == "layer3d" and name == "WeightedSubdivision.Apply":
                if (build, name) in times:
                    raise ValueError("Unexpected Layer3D weighted subdivision")
            elif times[build, name].keys() != required:
                raise ValueError(f"Incomplete large benchmark {name}")
        shared = name != "WeightedSubdivision.Apply"
        results[name] = (shared, "状态摘要一致" if shared else "仅新版提供")
    return times, {k: 1 for k in expected}, results


def measure(samples, batch):
    """Use pooled medians, retaining each round, nearest-rank P95 and sub-clock samples."""
    groups = defaultdict(list)
    for (number, _), elapsed in samples.items():
        groups[number].append(elapsed / batch)
    values = sorted(value / batch for value in samples.values())
    if not values:
        return None
    return {"median": statistics.median(values),
            "p95": values[math.ceil(.95 * len(values)) - 1],
            "zeros": values.count(0),
            "rounds": [statistics.median(groups[r]) for r in sorted(groups)]}


def compare(old, new, batch, qualified):
    """A single clock tick or an inconsistent result cannot support a reliable speedup."""
    if not old:
        return "", "无基线"
    if not qualified:
        return "", "结果有差异"
    if min(old["median"], new["median"]) * batch < 82:
        return "", "计时过短"
    ratio = old["median"] / new["median"]
    pairs = list(zip(old["rounds"], new["rounds"], strict=True))
    votes = math.ceil(len(pairs) * .8)
    if ratio > 1.05 and sum(a > b for a, b in pairs) >= votes:
        verdict = "较快"
    elif ratio < 1 / 1.05 and sum(a < b for a, b in pairs) >= votes:
        verdict = "较慢"
    elif 1 / 1.05 <= ratio <= 1.05:
        verdict = "相近"
    else:
        verdict = "波动"
    return f"{ratio:.6f}", verdict


def records(entries, measurements, trials, case, orders):
    """Attach the exact original and current C++ declarations to every reported public timing."""
    times, batches, outcomes = measurements
    rows = []
    for name, (qualified, note) in outcomes.items():
        batch = batches[name]
        location, signature, old_location, old_signature = entries[name]
        stats = {b: measure(times[b, name], batch) for b in BUILDS}
        for i, order in enumerate(orders):
            trial = {"case": case, "entry": name, "round": i + 1, "order": " ".join(order)}
            for build, sample in stats.items():
                trial[f"{build}_median_ns"] = f"{sample['rounds'][i]:.6f}" if sample else ""
            trials.append(trial)
        row = {"entry": name, "public": int(bool(signature)), "batch": batch,
               "samples_per_build": len(times["serial", name]), "check": note}
        for build, sample in stats.items():
            for metric in ("median", "p95"):
                row[f"{build}_{metric}_ns"] = f"{sample[metric]:.6f}" if sample else ""
            row[f"{build}_zeros"] = sample["zeros"] if sample else ""
        for build in ("serial", "parallel"):
            ratio, verdict = compare(stats["layer3d"], stats[build], batch, qualified)
            row[f"layer3d_over_{build}"] = ratio
            row[f"{build}_result"] = verdict
        row.update(legacy_header=old_location, legacy_signature=old_signature,
                   current_header=location, current_signature=signature)
        rows.append(row)
    return rows


def render_csv(rows):
    """Export raw-unit medians and P95 without losing sub-microsecond query timings."""
    stream = io.StringIO()
    writer = csv.DictWriter(stream, fieldnames=list(rows[0]), lineterminator="\n")
    writer.writeheader()
    writer.writerows(rows)
    return stream.getvalue()


def time_cell(row, build, large):
    """Report small timings in ns, large timings in microseconds, and never equate 0 to free."""
    value = row[f"{build}_median_ns"]
    if not value:
        return "—"
    if not float(value):
        return "低于分辨率"
    return f"{float(value) / 1000:,.3f}" if large else f"{float(value):,.2f}"


def ratio_cell(row, build):
    """Show the ratio only when both datasets support it."""
    ratio = row[f"layer3d_over_{build}"]
    if not ratio:
        return "—"
    return f"{float(ratio):.4f}×" if float(ratio) < .1 else f"{float(ratio):.2f}×"


def table(rows, large=False):
    """Use the same rows and units for every category of the report."""
    lines = ["| 入口 | Layer3D | 当前串行 | 当前并行 | 旧 / 串 | 旧 / 并 | 串行判断 | 验收 |",
             "| --- | ---: | ---: | ---: | ---: | ---: | --- | --- |"]
    for row in rows:
        times = " | ".join(time_cell(row, b, large) for b in BUILDS)
        serial, parallel = (ratio_cell(row, b) for b in ("serial", "parallel"))
        lines.append(f"| `{row['entry']}` | {times} | {serial} | {parallel} | "
                     f"{row['serial_result']} | {row['check']} |")
    return [*lines, ""]


def overview(rows, by_group=False):
    """Keep rejected and unimplemented operators visible in all counts."""
    lines = ["| 范围 | 总数 | 旧版有耗时 | 较快 | 较慢 | 相近 | 波动 | 计时过短 | 结果有差异 | 无基线 |",
             "| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |"]
    groups = defaultdict(list)
    for row in rows:
        if row["public"]:
            groups[row["entry"].split(".")[0] if by_group else "公开重载"].append(row)
        elif not by_group:
            groups["补充入口"].append(row)
    for title, selection in groups.items():
        counts = Counter(r["serial_result"] for r in selection)
        cells = " | ".join(str(counts[k]) for k in
                           ("较快", "较慢", "相近", "波动", "计时过短", "结果有差异", "无基线"))
        lines.append(f"| {title} | {len(selection)} | {len(selection) - counts['无基线']} | {cells} |")
    return [*lines, ""]


def render_small(rows):
    """Display public overloads by group followed by supporting commands and contexts."""
    lines = ["# Surface 逐项对比 Layer3D", "",
             "小模型每次调用的中位数，单位为纳秒。旧版关闭并行。倍率大于 1 表示当前用时更少。"
             "判断列采用串行对串行的结果。名称末尾的数字表示当前头文件内的重载顺序。", "",
             "[大网格](large.md) · [较慢项](slower.md) · [完整签名、P95 和零读数](comparison.csv)"
             " · [各轮中位数](rounds.csv) · [测试条件与差异说明](README.md)", "",
             *overview(rows), "## 公开重载分组统计", "", *overview(rows, by_group=True)]
    groups = defaultdict(list)
    for row in rows:
        group = row["entry"].split(".")[0] if row["public"] else "补充入口与交互更新"
        groups[group].append(row)
    for group in sorted(groups):
        lines.extend([f"## {group}", "", *table(groups[group])])
    return "\n".join(lines)


def render_large(rows):
    """Display the three builds on the same large labeled mesh."""
    rounds, passes = len(CAPTURE["LARGE_ORDERS"]), CAPTURE["SCALE_PASSES"]
    return "\n".join(["# 102,400 面环体逐项对照", "",
        f"每项每版 {rounds} 轮，每轮预热后测 {passes} 次，表中为 {rounds * passes} 个读数的中位数，单位为微秒。"
        "旧版关闭并行。倍率大于 1 表示当前用时更少。判断列按串行对串行统计。", "",
        "所有共同入口的模型计数以及包含坐标位模式、连接、删除槽和四个标签列的状态摘要，"
        "均与另两版和历史存档一致。", "",
        "[小模型](comparison.md) · [逐样本数据](large-samples.csv) · [统计表](large.csv)"
        " · [各轮中位数](rounds.csv)"
        " · [计时边界](README.md)", "", *overview(rows), *table(rows, True)])


def render_slow(small, large):
    """Sort slower cases by absolute elapsed time added, keeping interactive updates separate."""
    lines = ["# 相同线程设置下较慢的入口", "",
             "仅列出通过结果对照，且串行用时增加超过 5% 并在至少 80% 的轮次中更慢的项目。"
             "各组按单次多花的时间从高到低排列。倍率为旧版用时除以当前用时。", "",
             "[全部小模型](comparison.md) · [全部大网格](large.md) · [方法](README.md)", ""]
    for name, rows, full in (("102,400 面，微秒", large, True),
                             ("小模型公开重载，纳秒", [r for r in small if r["public"]], False),
                             ("小模型补充入口，纳秒", [r for r in small if not r["public"]], False)):
        selected = [r for r in rows if r["serial_result"] == "较慢"]
        selected.sort(key=lambda r: float(r["layer3d_median_ns"]) - float(r["serial_median_ns"]))
        lines.extend([f"## {name}（{len(selected)} 项）", "", *table(selected, full)])
    return "\n".join(lines)


def generate(folder, write):
    """Regenerate summaries from measured rows or fail if archived documents have drifted."""
    entries, missing = inventory()
    trials = []
    small = records(entries, verify_small(folder, entries, missing), trials, "small",
                    CAPTURE["SMALL_ORDERS"])
    small.sort(key=lambda r: (not r["public"], r["entry"]))
    large = records(entries, verify_large(folder, entries), trials, "large", CAPTURE["LARGE_ORDERS"])
    trials.sort(key=lambda t: (t["case"], t["entry"], t["round"]))
    files = {"comparison.csv": render_csv(small), "large.csv": render_csv(large),
             "rounds.csv": render_csv(trials),
             "comparison.md": render_small(small), "large.md": render_large(large),
             "slower.md": render_slow(small, large)}
    for name, contents in files.items():
        path = folder / name
        if write:
            path.write_text(contents)
        elif path.read_text() != contents:
            raise ValueError(f"Stale comparison {path}")
    for rows in small, large:
        print("\n".join(overview(rows)))


def main():
    """Check saved raw records without requiring either binary or the original source tree."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    parser.add_argument("--write", action="store_true", help="Update tables after verification")
    args = parser.parse_args()
    generate(args.output, args.write)


if __name__ == "__main__":
    main()
