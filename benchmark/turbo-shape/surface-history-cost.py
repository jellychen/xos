"""Compare retention, first topology writes and restore with identical input versions."""

import argparse
import csv
import io
import math
from pathlib import Path
from statistics import median
import subprocess

BUILDS = ("layer3d", "serial", "parallel", "managed")
ORDERS = tuple(seq[i:] + seq[:i] for seq in (BUILDS, BUILDS[::-1]) for i in range(len(seq)))
FIELDS = ("faces", "sample", "save_ns", "edit_ns", "restore_ns", "before", "edited")


def capture(programs):
    """Interleave both kernels, with one full warmup and five measured updates per size."""
    output = io.StringIO()
    writer = csv.writer(output, lineterminator="\n")
    writer.writerow(("round", "order", "build", *FIELDS))
    for number, order in enumerate(ORDERS, 1):
        for position, build in enumerate(order, 1):
            print(f"History round {number} {build}", flush=True)
            binary = "serial" if build == "managed" else build
            command = [programs / f"{binary}-history-cost"]
            if build == "managed":
                command.append("--managed")
            result = subprocess.run(command, text=True, stdout=subprocess.PIPE, check=True)
            rows = csv.reader(io.StringIO(result.stdout))
            if tuple(next(rows)) != FIELDS:
                raise ValueError("Unexpected history timing schema")
            for row in rows:
                writer.writerow((number, position, build, *row))
    return output.getvalue()


def validate(text):
    """Require the same complete set of measured states in every process."""
    expected = {(r, pos, build, size, sample)
                for r, order in enumerate(ORDERS, 1)
                for pos, build in enumerate(order, 1)
                for size in (1024, 102400) for sample in range(1, 6)}
    states = {}
    results = {}
    for row in csv.DictReader(io.StringIO(text)):
        size, sample = int(row["faces"]), int(row["sample"])
        key = (int(row["round"]), int(row["order"]), row["build"], size, sample)
        if key not in expected:
            raise ValueError(f"Unexpected timing {key}")
        expected.remove(key)
        evidence = (int(row["before"]), int(row["edited"]))
        if evidence[0] == evidence[1] or states.setdefault((size, sample), evidence) != evidence:
            raise ValueError(f"Mismatched mesh or labels at {key}")
        phases = tuple(int(row[name]) for name in ("save_ns", "edit_ns", "restore_ns"))
        if min(phases) <= 0:
            raise ValueError(f"Unresolved timestamp at {key}")
        results.setdefault((size, row["build"]), []).append((*phases, sum(phases)))
    if expected or len(set(states.values())) != 10:
        raise ValueError("Missing measurements or repeated input labels")
    return results


def render(results):
    """Separate equal caller policy from the bounded API, reporting unpooled tails."""
    lines = [
        "# 保存、环切与回滚分项对照", "",
        "[原始计时](history-cost.csv) · [驱动](../../surface-history-cost.cc) · "
        "[逐步正确性](history.md) · [全部算子](all.html)", "",
        "每种构建先存满 8 个快照，再修改一个顶点标签，让新旧版本占用不同数据页。"
        "保存计时包含淘汰最早的快照。沿环面的一行切过 32 或 320 个面，随后恢复到本次保存的版本。"
        "输入含点、边、半边和面四列独立标签。每次环切和回滚后在计时区间外检查流形。"
        "回滚逐字比对保存前的全部槽位、连接、坐标、属性名和四列标签。"
        "跨进程比对输入和编辑后的摘要。", "",
        "两边使用同一调用方队列管理快照，原地赋值回滚。另测当前串行版的 "
        "`History(mesh, 8)` 和按编号恢复，标为“限量 API”。Layer3D 未提供同等的编号接口。"
        "四组按正逆顺序轮换共 8 轮，每轮每种大小预热 1 次、实测 5 次。"
        "每格为 40 次的 P50 / P95，单位微秒。合计先逐次相加再取分位数，排除检查和标签准备。", "",
        "| 面数 | 实现 | 保存含淘汰 | 环切 | 回滚 | 合计 | 合计 P50 相对旧版 |",
        "| ---: | --- | ---: | ---: | ---: | ---: | ---: |",
    ]
    for size in (1024, 102400):
        baseline = median(row[3] for row in results[size, "layer3d"])
        for build, label in zip(BUILDS, ("Layer3D", "当前串行", "当前并行", "限量 API"), strict=True):
            values = results[size, build]
            cells = []
            for i in range(4):
                column = sorted(row[i] for row in values)
                p95 = column[math.ceil(.95 * len(column)) - 1]
                cells.append(f"{median(column)/1000:.3f} / {p95/1000:.3f}")
            ratio = median(row[3] for row in values) / baseline
            change = "—" if build == "layer3d" else f"{ratio - 1:+.2%}"
            lines.append(f"| {size:,} | {label} | {' | '.join(cells)} | {change} |")
    lines += ["", "独立回滚计时包含替换属性描述和释放当前编辑页的开销。"
              "每次回滚前已读取修改后的状态，缓存条件与连续拖动不同。"
              "固定容量下的分项数据不能推断无限历史的峰值内存。"]
    return "\n".join(lines) + "\n"


def main():
    """Recheck stored evidence or collect a new controlled experiment."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path)
    parser.add_argument("--programs", type=Path)
    parser.add_argument("--write", action="store_true")
    args = parser.parse_args()
    raw = args.folder / "history-cost.csv"
    report = args.folder / "history-cost.md"
    text = capture(args.programs.resolve()) if args.programs else raw.read_text()
    table = render(validate(text))
    if args.programs:
        raw.write_text(text)
    if args.programs or args.write:
        report.write_text(table)
    elif report.read_text() != table:
        raise ValueError("Stale checkpoint report")
    print("Verified 320 complete save, edit and restore sequences")


if __name__ == "__main__":
    main()
