"""Reproduce isolated allocation counts, deformation drags, mirror previews and COW phases."""

import argparse
from collections import Counter, defaultdict
import csv
import io
from math import ceil
from pathlib import Path
import runpy
from statistics import median
import subprocess
from tempfile import TemporaryDirectory

HERE = Path(__file__).resolve().parent
CAPTURE = runpy.run_path(str(HERE / "surface-pair-capture.py"))
READ = runpy.run_path(str(HERE / "surface-pair-report.py"))["read_table"]
BUILDS = ("layer3d", "before", "serial")
ORDERS = (BUILDS, BUILDS[::-1], ("before", "serial", "layer3d"), ("layer3d", "serial", "before"),
          ("before", "layer3d", "serial"), ("serial", "layer3d", "before"))
COW = ("VertexOps.Transform.2", "EdgeOps.Transform", "EdgeOps.Dissolve.2",
       "EdgeOps.Delete.1", "FaceOps.Delete.1")
DRAGS = ("CubizationContext.SetPercentOffset", "LaplaceSmoothingContext.SetPercentOffset",
         "NormalOffsetContext.SetOffset", "TaperContext.SetPercentOffset",
         "SphericizeContext.SetPercentOffset", "SubstantializeContext.SetFrontVerticesOffset",
         "SubstantializeContext.SetBackVerticesOffset")
MIRRORS = tuple(f"XY.{mode}.{n}" for n in (1024, 16384, 102400) for mode in ("clip", "free"))


def capture(programs, work):
    """Launch the isolated pre-change and current programs, never timing a counted process."""
    for build in BUILDS:
        for kind in ("audit", "drag"):
            name = "alloc" if kind == "audit" else "drag-alloc"
            output = work / (build + ("-a.log" if kind == "audit" else "-da.log"))
            args = [work / (build + ".csv"), "5"] if kind == "audit" else []
            with output.open("w") as stream:
                subprocess.run([programs / f"{build}-{name}", *args], stderr=stream, cwd=work,
                               stdout=subprocess.DEVNULL, check=True)
    for number, order in enumerate(ORDERS, 1):
        for build in order:
            with (work / f"{number}-{build}-drag.csv").open("w") as stream:
                subprocess.run([programs / f"{build}-drag"], stdout=stream, check=True)
    for number in range(1, 7):
        for build in (("layer3d", "serial") if number % 2 else ("serial", "layer3d")):
            with (work / f"{number}-{build}-cow.csv").open("w") as stream:
                subprocess.run([programs / f"{build}-cow"], stdout=stream, check=True)


def import_raw(work, output):
    """Preserve raw requested bytes and observations, dropping only the first warmup."""
    allocations = []
    for build in BUILDS:
        for kind, suffix in (("audit", "a"), ("drag", "da")):
            seen = Counter()
            for line in (work / f"{build}-{suffix}.log").read_text().splitlines():
                if not line.startswith("allocation,"):
                    continue
                _, entry, batch, count, size = line.split(",")
                seen[entry] += 1
                if seen[entry] > 1:
                    allocations.append(dict(build=build, kind=kind, entry=entry,
                                            sample=seen[entry] - 1, batch=batch,
                                            requests=count, bytes=size))
    CAPTURE["write_compressed"](output / "allocation-samples.csv.gz", allocations[0], allocations)
    drags = []
    cow = []
    for number, order in enumerate(ORDERS, 1):
        for build in order:
            drags.extend(dict(build=build, round=number, **row)
                         for row in READ(work / f"{number}-{build}-drag.csv"))
            if build != "before":
                cow.extend(dict(build=build, round=number, **row)
                           for row in READ(work / f"{number}-{build}-cow.csv"))
    CAPTURE["write_compressed"](output / "drag-samples.csv.gz", drags[0], drags)
    (output / "cow-cost.csv").write_text(as_csv(cow))


def as_csv(rows):
    """Return stable CSV without locale or platform-specific separators."""
    result = io.StringIO()
    out = csv.DictWriter(result, fieldnames=rows[0], lineterminator="\n")
    out.writeheader()
    out.writerows(rows)
    return result.getvalue()


def summarize_allocations(folder):
    """Check coverage, batch sizes and uniqueness, then compute per-call medians."""
    entries = {r["entry"]: r for r in READ(folder / "comparison.csv")}
    data = defaultdict(dict)
    for r in READ(folder / "allocation-samples.csv.gz"):
        key = r["kind"], r["entry"], r["build"]
        index = int(r["sample"])
        count, size = int(r["requests"]), int(r["bytes"])
        batch = int(r["batch"])
        if batch <= 0 or index in data[key] or min(count, size) < 0:
            raise ValueError(r)
        data[key][index] = batch, count / batch, size / batch
    rows = []
    for kind, keys in (("audit", entries), ("drag", DRAGS + MIRRORS)):
        for name in keys:
            row = dict(kind=kind, entry=name)
            for build in BUILDS:
                group = data.pop((kind, name, build), {})
                mirror = name in MIRRORS
                available = not mirror if kind == "drag" else bool(entries[name]["layer3d_median_ns"])
                values = ["", ""]
                if build != "layer3d" or available:
                    repeats = (7 if mirror else 31) if kind == "drag" else 5
                    expected = (1 if mirror else 127) if kind == "drag" else int(entries[name]["batch"])
                    if set(group) != set(range(1, repeats + 1)) or any(v[0] != expected for v in group.values()):
                        raise ValueError(f"Incomplete allocations {name} {build}")
                    values = [f"{median(x[i] for x in group.values()):.12g}" for i in (1, 2)]
                elif group:
                    raise ValueError(f"Unpaired reference {name}")
                row[build + "_new"], row[build + "_bytes"] = values
            rows.append(row)
    if data or not any(float(r["serial_new"]) > 0 for r in rows):
        raise ValueError("Unexpected or empty allocation data")
    return rows


def check_drags(folder):
    """Compare exact round-trippable geometry or checked display digests across all repetitions."""
    times = defaultdict(dict)
    states = {}
    for r in READ(folder / "drag-samples.csv.gz"):
        name = r["entry"]
        trial = int(r["round"]), int(r["sample"])
        table = times[name, r["build"]]
        mirror = name in MIRRORS
        if (trial in table or int(r["ns"]) <= 0 or int(r["batch"]) != (1 if mirror else 127)
                or not r["state"] or states.setdefault((name, 0 if mirror else trial[1] % 2),
                                                       r["state"]) != r["state"]):
            raise ValueError(f"Result or timing mismatch {name}, {trial}")
        table[trial] = int(r["ns"]) / int(r["batch"])
    rows = []
    for name in DRAGS + MIRRORS:
        mirror = name in MIRRORS
        if not mirror and states[name, 0] == states[name, 1]:
            raise ValueError(f"No movement in {name}")
        row = dict(entry=name)
        for build in BUILDS:
            data = times.pop((name, build), {})
            if mirror and build == "layer3d":
                if data:
                    raise ValueError("Unexpected legacy mirror timings")
                row[build + "_ns"] = row[build + "_p95_ns"] = ""
                continue
            expected = {(n, s) for n in range(1, 7) for s in range(1, 8 if mirror else 32)}
            if data.keys() != expected:
                raise ValueError(f"Missing batches {name} {build}")
            values = sorted(data.values())
            row[build + "_ns"] = f"{median(values):.4f}"
            row[build + "_p95_ns"] = f"{values[ceil(.95 * len(values)) - 1]:.4f}"
        rows.append(row)
    if times:
        raise ValueError("Unexpected measurements")
    return rows


def check_cow(folder):
    """Compare the control, shared edit and their sum on exactly matching output states."""
    digests = {(r["build"], r["entry"]): r["digest"] for r in READ(folder / "large-samples.csv")}
    times = defaultdict(dict)
    for r in READ(folder / "cow-cost.csv"):
        key = r["build"], r["entry"]
        trial = int(r["round"]), int(r["sample"]), int(r["detached"])
        fork, prepare, edit = (int(r[x + "_ns"]) for x in ("snapshot", "prepare", "edit"))
        if (r["digest"] != digests[key] or trial in times[key] or min(fork, edit) < 0 or
                (prepare > 0) != bool(trial[2])):
            raise ValueError(r)
        times[key][trial] = fork, edit, fork + edit, prepare
    rows = []
    for name in COW:
        row = dict(entry=name)
        for build in ("layer3d", "serial"):
            data = times.pop((build, name))
            if data.keys() != {(n, s, d) for n in range(1, 7) for s in range(1, 6) for d in (0, 1)}:
                raise ValueError(f"Missing COW observations {name} {build}")
            for column, detached, i in (("fork", 0, 0), ("shared", 0, 1), ("sum", 0, 2),
                                        ("unique", 1, 1), ("prepare", 1, 3)):
                row[f"{build}_{column}"] = median(v[i] for k, v in data.items() if k[2] == detached)
        rows.append(row)
    if times:
        raise ValueError("Unrecognized COW samples")
    return rows


def render(allocations, drags, cow):
    """Report clock and allocation measurements side by side, keeping scope changes explicit."""
    alloc = {(r["entry"], r["kind"]): r for r in allocations}
    lines = [
        "# 拖动、镜像和写时复制的分项成本", "",
        "[全部耗时](all.md) · [全部分配](allocations.csv) · [分配原始计数](allocation-samples.csv.gz) · "
        "[连续拖动 P50 与 P95](drag-cost.csv) · [逐批状态](drag-samples.csv.gz) · [回滚记录](history.md)", "",
        "## 同一上下文连续拖动", "",
        "对照 Layer3D、改动前留存的串行程序和当前串行程序。交替执行 6 种启动顺序，每轮预热后记录 "
        "31 批，每批交替写入 127 次绝对参数，取批平均耗时的 P50 和 P95，单位为纳秒。"
        "同一个工具连续使用，不含初始化和编辑器历史。逐批核对原始输入、两个不同端点的坐标和有向面环。"
        "平滑的独立单次计时短于时钟分辨率，连续拖动用本表判断。", "",
        "| 入口 | Layer3D | 改前 | 当前 | 当前 P95 | 当前相对旧版耗时 | 每次申请次数，旧版 / 改前 / 当前 |",
        "| --- | ---: | ---: | ---: | ---: | ---: | ---: |"]
    for r in drags[:len(DRAGS)]:
        item = alloc[r["entry"], "drag"]
        calls = " / ".join(item[b + "_new"] for b in BUILDS)
        times = " | ".join(f"{float(r[b + '_ns']):.2f}" for b in BUILDS)
        delta = float(r["serial_ns"]) / float(r["layer3d_ns"]) - 1
        lines.append(f"| `{r['entry']}` | {times} | {float(r['serial_p95_ns']):.2f} | "
                     f"{delta:+.1%} | {calls} |")
    lines += ["", "## 镜像修改器", "",
              "Layer3D 没有本次双轴预览的同等对照。这里只比较本仓库前后两版。"
              "在带四列标签的网格上预建 X、Y 映射，移动一个共享点。开启裁剪时还施加了垂直于两轴平面的位移。"
              "取 6 轮各 7 次的中位数。逐次对照重新求值后的完整网格状态并检查原控制网格未变。"
              "镜像映射准备、绘制、改变焊接关系后的重建、全量 Doctor 检查均不在当前局部预览计时内。", "",
              "| 输出面数 | Clipping | 改前 μs | 当前 μs | 当前 P95 μs | 改前申请字节 | 当前申请字节 |",
              "| ---: | --- | ---: | ---: | ---: | ---: | ---: |"]
    for r in drags[len(DRAGS):]:
        _, mode, faces = r["entry"].split(".")
        item = alloc[r["entry"], "drag"]
        lines.append(f"| {int(faces):,} | {'开' if mode == 'clip' else '关'} | "
                     f"{float(r['before_ns']) / 1000:,.3f} | {float(r['serial_ns']) / 1000:,.3f} | "
                     f"{float(r['serial_p95_ns']) / 1000:,.3f} | {int(float(item['before_bytes'])):,} | "
                     f"{int(float(item['serial_bytes'])):,} |")
    lines += ["", "旧路径在每个阶段执行完整诊断。现路径复用已验证网格的半边连接、对应表和空间索引，"
              "由 Doctor 检查变动面与保留面以及变动面之间的接触。"
              "逐帧不重新计算整壳方向、体积和全局阈值，因此本表只能说明这些等输出预览的成本变化。"
              "切换镜像轴、分离共用点或改变拓扑后需要重新求值。", "",
              "## 普通 C++ 堆申请", "",
              "分配计数使用独立进程，不进入耗时表。只统计主线程普通 `new`、`new[]` 的请求，"
              "包含返回值处理和首次 COW 写入，不含独立的 C 分配、对齐分配、系统内存和工作线程。"
              "这里的字节代表单次调用累计请求量，无法用来判断峰值、常驻量或泄漏。"
              "每个小模型入口预热后运行 5 批，表内按批次数除以批大小再取中位数。", "",
              "| 入口 | 旧版次数 | 改前次数 | 当前次数 | 旧版字节 | 改前字节 | 当前字节 |",
              "| --- | ---: | ---: | ---: | ---: | ---: | ---: |"]
    for name in (*DRAGS, "DeformationOps.LaplaceSmoothing", "DeformationOps.FillHole",
                 "EdgeOps.DissolveCoplanar", "VertexOps.Transform.2", "EdgeOps.Transform"):
        item = alloc[name, "audit"]
        values = " | ".join(item[b + kind] for kind in ("_new", "_bytes") for b in BUILDS)
        lines.append(f"| `{name}` | {values} |")
    lines += ["", "## 102,400 面，调用者快照与实际编辑", "",
              "单位为微秒。每版交替执行 6 轮，每轮各 5 组共享和独占页实验，"
              "每个状态摘要均与完整大网格测试一致。每格为 Layer3D / 当前串行 P50。"
              "合计按每次实验的快照与编辑之和取中位数。"
              "独占页实验先对测试分支调用 `MakeIndependent`，其开销单列在[原始记录](cow-cost.csv)中。"
              "强制分离可能预热缓存，独占页结果只用于诊断。", "",
              "| 编辑 | 建快照 | 共享后首次编辑 | 快照和编辑合计 | 独占页编辑 |",
              "| --- | ---: | ---: | ---: | ---: |"]
    for row in cow:
        cells = [" / ".join(f"{row[b + '_' + metric] / 1000:.3f}" for b in ("layer3d", "serial"))
                 for metric in ("fork", "shared", "sum", "unique")]
        lines.append(f"| `{row['entry']}` | " + " | ".join(cells) + " |")
    lines += ["", "Layer3D 在建快照时复制页面句柄数组。当前版共享目录，首次写入才分离目录、对应块和数据页。"
              "两边分摊成本的时机不同。主表只统计算子执行时间，快照合计只适用于调用者本来就要保留版本的交互。"]
    return "\n".join(lines) + "\n"


def main():
    """Import a capture or recompute every result from committed observations."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path)
    data = parser.add_mutually_exclusive_group()
    data.add_argument("--raw", type=Path)
    data.add_argument("--programs", type=Path)
    args = parser.parse_args()
    folder = args.folder.resolve()
    if args.programs:
        with TemporaryDirectory(prefix="surface-cost-") as temp:
            capture(args.programs.resolve(), Path(temp))
            import_raw(Path(temp), folder)
    if args.raw:
        import_raw(args.raw, folder)
    alloc = summarize_allocations(folder)
    drags = check_drags(folder)
    cow = check_cow(folder)
    for name, text in (("allocations.csv", as_csv(alloc)), ("drag-cost.csv", as_csv(drags)),
                       ("cost.md", render(alloc, drags, cow))):
        path = folder / name
        if args.programs or args.raw:
            path.write_text(text)
        elif path.read_text() != text:
            raise ValueError(f"Stale report {path}")
    print(f"Verified {len(alloc)} allocation rows, {len(drags)} drag cases and {len(cow)} COW pairs")


if __name__ == "__main__":
    main()
