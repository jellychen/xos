"""Collect and verify paired Surface undo, sibling-write and redo observations."""

import argparse
import csv
import io
from pathlib import Path
import runpy
import subprocess

HERE = Path(__file__).resolve().parent
COST = runpy.run_path(str(HERE / "surface-cost-report.py"))
FIELDS = ("build", "entry", "input_faces", "output_faces", "before", "after",
          "attributes_before", "attributes_after")
BUILDS = ("serial", "parallel")


def capture(programs):
    """Only keep records emitted after both exact comparisons succeeded."""
    out = io.StringIO()
    writer = csv.writer(out, lineterminator="\n")
    writer.writerow(FIELDS)
    for mode in BUILDS:
        for tool, args in (("drag", []), ("scale", ["0"])):
            result = subprocess.run([programs / f"{mode}-history-{tool}", *args],
                                    stdout=subprocess.DEVNULL, stderr=subprocess.PIPE,
                                    text=True, check=True)
            for line in result.stderr.splitlines():
                if line.startswith("rollback,"):
                    writer.writerow([mode, *line.split(",")[1:]])
    return out.getvalue()


def verify(folder, content):
    """Reject missing cases, stationary edits, duplicate records and cross-build differences."""
    large = [r["entry"] for r in COST["READ"](folder / "large.csv")]
    expected = [*large, "DeformationOps.Substantialize", *COST["DRAGS"], *COST["MIRRORS"]]
    seen = {mode: {} for mode in BUILDS}
    rows = csv.reader(io.StringIO(content))
    if tuple(next(rows)) != FIELDS or len(set(expected)) != 33:
        raise ValueError("Unexpected history schema or case count")
    for mode, name, start, end, *digests in rows:
        if (name in seen[mode] or min(int(start), int(end)) < 1 or len(digests) != 4 or
                any(len(value) != 16 or int(value, 16) < 0 for value in digests) or
                digests[0] == digests[1] or (name in large and int(start) != 102400)):
            raise ValueError(f"Invalid history record for {mode} {name}")
        seen[mode][name] = (int(start), int(end), *digests)
    if seen["serial"] != seen["parallel"] or set(seen["serial"]) != set(expected):
        raise ValueError("Mismatched or incomplete serial and parallel runs")
    return [(name, *seen["serial"][name][:2]) for name in expected]


def render(cases):
    """Describe the validation boundary separately from timing and leak probes."""
    lines = [
        "# Surface 调用者快照、回滚与重做", "",
        "[两种构建的记录](history.csv) · [逐项检查代码](../../surface-operator-rollback.h) · "
        "[大网格驱动](../../surface-operator-scale.cc) · [拖动与镜像驱动](../../surface-operator-drag.cc) · "
        "[保存与回滚耗时](history-cost.md) · [分配和拖动](cost.md) · [逐步压力测试](history-stress.md)", "",
        "串行、并行各通过 33 项，逐项输入、输出和属性摘要一致。19 项在 102,400 面的闭合环面上执行。"
        "另有 7 项连续拖动、1 项创建厚度和 6 项双轴镜像。镜像名称末尾为显示网格的面数，"
        "面数列统计实际编辑的控制网格。", "",
        "1. 调用方在编辑前保存 COW 快照，独立记录坐标位模式、半边连接、删除槽、属性表和四类标签，"
        "另存点、边、半边、面选择标记、面角和顶点 UV、顶点颜色、顶点和面法线。",
        "2. 操作后要求状态确实改变且原快照未变，保存重做版本。回滚到同一网格对象，"
        "逐字比较两组数据并验证半边拓扑。",
        "3. 在回滚后的分支写入坐标、选择标记和 UV，再重做。逐字比对编辑结果和父版本，"
        "检查共享状态及拓扑。CSV 的摘要用于跨进程复核，程序内的比较保留完整数据。",
        "4. 7 个拖动工具各自执行 32 批，每批 127 次绝对参数更新。每次更新后独立检查流形和对应端点。"
        "挤出和内插刚建立侧壁时也检查连接，允许坐标暂时重合。",
        "5. 镜像同时覆盖 Clipping 开关，逐步核对控制网格和恢复后的预览。"
        "只验证拓扑流形，不检查穿模。测试与计时分开运行，"
        "未测的属性类型、选区和操作序列仍需独立验证。", "",
        "| 操作 | 操作前面数 | 重做后面数 | 串行回滚与重做 | 并行回滚与重做 |",
        "| --- | ---: | ---: | --- | --- |",
    ]
    for name, start, end in cases:
        lines.append(f"| `{name}` | {start:,} | {end:,} | 通过 | 通过 |")
    return "\n".join(lines) + "\n"


def main():
    """Run both history drivers or validate the archived records."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path)
    parser.add_argument("--programs", type=Path)
    args = parser.parse_args()
    raw = args.folder / "history.csv"
    page = args.folder / "history.md"
    content = capture(args.programs.resolve()) if args.programs else raw.read_text()
    cases = verify(args.folder, content)
    summary = render(cases)
    if args.programs:
        raw.write_text(content)
        page.write_text(summary)
    elif page.read_text() != summary:
        raise ValueError(f"Stale report {page}")
    print(f"Verified {len(cases)} paired rollback records")


if __name__ == "__main__":
    main()
