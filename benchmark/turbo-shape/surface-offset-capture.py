"""Compare complete face edits and sustained drags using the independent Surface drivers."""

import argparse
from collections import defaultdict
import csv
import io
from pathlib import Path
import runpy
import subprocess


HERE = Path(__file__).resolve().parent
REPORT = runpy.run_path(str(HERE / "surface-pair-report.py"))
BUILDS = REPORT["BUILDS"]
ORDERS = REPORT["CAPTURE"]["LARGE_ORDERS"]
BATCH = {"Extrude.first": 32, "Extrude.drag": 257, "Inset.first": 32, "Inset.drag": 257}
FIELDS = ("build", "round", "entry", "sample", "batch", "ns", "digest", "expected_digest")


def capture(programs):
    """Alternate launch order, warming up once per tool in each independent process."""
    for number, order in enumerate(ORDERS, 1):
        for build in order:
            result = subprocess.run([programs / f"{build}-offset"], check=True, text=True,
                                    stdout=subprocess.PIPE)
            for row in csv.DictReader(io.StringIO(result.stdout)):
                yield dict(row, build=build, round=number)


def summarize(rows):
    """Refuse incomplete sets, altered batch sizes, or inconsistent topology and attributes."""
    times = defaultdict(dict)
    digests = {}
    raw = {}
    inherited = None
    for row in rows:
        entry = row["entry"]
        build = row["build"]
        elapsed = int(row["ns"])
        key = int(row["round"]), int(row["sample"])
        digest = int(row["digest"])
        if inherited is None:
            inherited = "expected_digest" in row
        if inherited != ("expected_digest" in row):
            raise ValueError("Mixed driver versions")
        expected_digest = int(row["expected_digest"]) if inherited else digest
        if build != "layer3d" and digest != expected_digest:
            raise ValueError(f"Changed actual state for {entry} {build} {key}")
        if raw.setdefault((entry, build), digest) != digest:
            raise ValueError(f"Unstable raw state for {entry} {build} {key}")
        if build not in BUILDS or int(row["batch"]) != BATCH[entry] or elapsed <= 0:
            raise ValueError(f"Bad timing for {entry} {build} {key}")
        if digests.setdefault(entry, expected_digest) != expected_digest or key in times[entry, build]:
            raise ValueError(f"State mismatch or duplicate timing for {entry} {build} {key}")
        times[entry, build][key] = elapsed
    expected = {(r, i) for r in range(1, len(ORDERS) + 1) for i in range(1, 32)}
    lines = [
        "# 挤出与内插的首次操作和连续拖动",
        "",
        "[全量对比](README.md) · [原始批次与状态摘要](offsets.csv) · [测试代码](../../surface-operator-offset.cc)",
        "",
        "单位为微秒。每格依次给出单次耗时的 P50 和 P95。最后两列是相对 Layer3D 的判定。",
        "",
        "| 工具 | 阶段 | Layer3D | 当前串行 | 当前并行 | 串行判断 | 并行判断 |",
        "| --- | --- | ---: | ---: | ---: | --- | --- |",
    ]
    if inherited:
        lines[2] = ("[本轮实测](README.md) · [原始批次和两种状态摘要](offsets.csv) · "
                    "[独立驱动](../surface-operator-offset.cc)")
        lines[4] = ("单位为微秒。每格依次给出单次耗时的 P50 和 P95。"
                    "新增元素的属性语义不同，只列实测耗时。")
        lines[6] = "| 工具 | 阶段 | Layer3D | 当前串行 | 当前并行 |"
        lines[7] = "| --- | --- | ---: | ---: | ---: |"
    for entry, batch in BATCH.items():
        stats = []
        for build in BUILDS:
            data = times[entry, build]
            if data.keys() != expected:
                raise ValueError(f"Missing samples for {entry} {build}")
            stats.append(REPORT["measure"](data, batch))
        cells = ["挤出" if entry.startswith("Extrude") else "内插",
                 "创建到首次位移" if entry.endswith("first") else "连续拖动每次"]
        cells.extend(f"{s['median'] / 1000:.5f} / {s['p95'] / 1000:.5f}" for s in stats)
        if not inherited:
            cells.extend(REPORT["compare"](stats[0], s, batch, True)[1] for s in stats[1:])
        lines.append("| " + " | ".join(cells) + " |")
    lines.extend([
        "",
        "输入为带顶点、边、半边和面属性的单位立方体。三种程序轮换六种启动顺序，每轮预热一次，记录 31 批。每个阶段每个版本共有 186 批。",
        "",
        "- 首次操作的每批 32 个分支在计时前准备好。计时包含创建上下文、单面建壁和首次位移 1/16。每个分支独立检查数量、半边、顶点扇区、欧拉数和有向体积，再逐字核对分支状态。",
        "- 连续拖动复用最后一个分支的工具，每批在 1/8 和 1/16 之间切换 257 次。按整批耗时除以调用次数计算，P95 表示批平均值的第 95 百分位。未计入输入事件、渲染、快照和 Doctor。",
        "- 每批最后核对闭合拓扑、体积、父版本和保留分支。三个版本中同一阶段的状态摘要须一致，涵盖坐标位模式、连接、删除槽和属性标签。结果只适用于这组输入。",
        "",
    ])
    if inherited:
        lines[-2] = ("- 每批核对闭合拓扑、体积、父版本与独立分支。原始摘要 `digest` 保留每个版本的完整输出，"
                     "串行和并行的原始摘要必须一致。Layer3D 新建元素的标签为零，当前版本会继承来源标签。")
        lines.extend([
            "计时结束后，参考驱动另取 Layer3D 的副本，确认新增标签为零，再根据原面环独立推导 4 个顶点、"
            "4 条顶边、16 个半边和 4 个侧面的标签。竖边保留默认值。"
            "副本的 `expected_digest` 必须与当前两种构建的原始摘要一致。"
            "摘要覆盖坐标位模式、半边连接、删除槽、属性列及标签。"
            "同时逐字确认原参考网格没有被副本修改。", "",
        ])
    return "\n".join(lines)


def main():
    """Capture new results or check a saved report independently of the build products."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    parser.add_argument("--programs", type=Path, help="Run three freshly linked offset drivers")
    args = parser.parse_args()
    raw = args.output / "offsets.csv"
    summary = args.output / "offsets.md"
    if args.programs:
        rows = list(capture(args.programs.resolve()))
        report = summarize(rows)
        args.output.mkdir(exist_ok=True, parents=True)
        with raw.open("w", newline="") as stream:
            writer = csv.DictWriter(stream, fieldnames=FIELDS, lineterminator="\n")
            writer.writeheader()
            writer.writerows(rows)
        summary.write_text(report)
    else:
        with raw.open() as stream:
            report = summarize(csv.DictReader(stream))
        if summary.read_text() != report:
            raise ValueError("Offset report is out of date")
    print(report)


if __name__ == "__main__":
    main()
