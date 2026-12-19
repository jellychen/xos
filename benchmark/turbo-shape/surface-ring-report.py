"""Audit ring length, page locality and attribute-preserving topology across three builds."""

import argparse
from collections import defaultdict
import csv
import io
from itertools import permutations
from pathlib import Path
import runpy
import subprocess

HERE = Path(__file__).resolve().parent
REPORT = runpy.run_path(str(HERE / "surface-pair-report.py"))
BUILDS = ("layer3d", "prior", "serial")
LENGTHS = (4, 32, 128, 320)
ORDER = tuple(permutations(BUILDS))
FIELDS = ("build", "round", "length", "strided", "sample", "ns", "requests", "bytes",
          "parent", "digest")


def capture(programs):
    """Count allocations separately, then interleave all possible orders of timing runs."""
    text = io.StringIO()
    writer = csv.DictWriter(text, fieldnames=FIELDS, lineterminator="\n")
    writer.writeheader()
    for number, order in enumerate((BUILDS, *ORDER)):
        for build in order:
            name = f"{build}-ring" + ("" if number else "-alloc")
            result = subprocess.run([programs / name], text=True, stdout=subprocess.PIPE, check=True)
            for row in csv.DictReader(io.StringIO(result.stdout)):
                writer.writerow(dict(row, build=build, round=number))
    return text.getvalue()


def summarize(folder, text):
    """Require all case counts, identical parent and result digests, and the scale-test anchor."""
    baseline, = {r["digest"] for r in REPORT["read_table"](folder / "large-samples.csv")
                 if r["entry"] == "EdgeOps.RingCut"}
    states, alloc, times = {}, {}, defaultdict(dict)
    for row in csv.DictReader(io.StringIO(text)):
        case = int(row["length"]), int(row["strided"])
        key = *case, row["build"]
        trial = int(row["round"]), int(row["sample"])
        ns, count, size = (int(row[name]) for name in ("ns", "requests", "bytes"))
        record = row["parent"], row["digest"]
        if (states.setdefault(case, record) != record or record[0] == record[1] or
                (case == (320, 0) and record[1] != baseline)):
            raise ValueError(f"Ring output mismatch {row}")
        if not trial[0]:
            if key in alloc or trial[1] != 1 or ns or min(count, size) <= 0:
                raise ValueError(f"Invalid allocation observation {row}")
            alloc[key] = (count, size)
        else:
            if trial in times[key] or count or size or ns <= 0:
                raise ValueError(f"Invalid timing {row}")
            times[key][trial] = ns
    expected = {(length, direction, build) for length in LENGTHS for direction in (0, 1)
                for build in BUILDS}
    trials = {(r, s) for r in range(1, 7) for s in range(1, 6)}
    if (times.keys() != expected or alloc.keys() != expected or
            any(group.keys() != trials for group in times.values()) or
            states[320, 0][0] != states[320, 1][0]):
        raise ValueError("Incomplete ring experiment")
    return {k: REPORT["measure"](v, 1) for k, v in times.items()}, alloc


def render(times, alloc):
    """Keep topology setup distinct from interactive position updates."""
    lines = [
        "# 环切长度与访问方向", "",
        "[逐轮读数及状态摘要](ring.csv) · [驱动](../../surface-operator-ring.cc) · "
        "[连续拖动](context.md) · [回滚与重做](history.md) · [大网格独立复测](repeat.md)", "",
        "所有输入均为 102,400 面的四边形环面，按行建网，带点、边、半边和面四类属性标记。"
        "同一行相邻的面在存储中相近，跨行时相关半边可能分散在许多页。320 面的两条环来自同一个模型，"
        "只改变起切边。其余长度通过调整行列数保持总面数不变。", "",
        "只计首次建拓扑的 RingCut，空上下文，快照在计时前创建并保留。每次穿过 N 个面会增加 N 个顶点、"
        "2N 条边和 N 个面。串行对比 Layer3D、本轮分边与 COW 优化前留存的程序、当前版本。"
        "六种运行顺序各预热一次，再测五次。每格为 30 次的 P50 / P95，单位是微秒，1 毫秒等于 1,000 微秒。", "",
        "| 环长 | 方向 | Layer3D | 改前 | 当前 | 相对原版耗时 | 相对改前耗时 | 原版对照判断 |",
        "| ---: | --- | ---: | ---: | ---: | ---: | ---: | --- |",
    ]
    memory = ["", "## 每次调用的堆申请", "",
              "单独编译计数程序，预热后采集一次主线程普通 C++ new 和 new[] 的请求。按次数 / 字节显示。"
              "字节数包含拓扑和属性页分离以及工作网格，不能用来推断峰值或泄漏。", "",
              "| 环长 | 方向 | Layer3D | 改前 | 当前 |", "| ---: | --- | ---: | ---: | ---: |"]
    for length in LENGTHS:
        for direction, label in enumerate(("行内", "跨行")):
            keys = [(length, direction, b) for b in BUILDS]
            old, prior, new = [times[k] for k in keys]
            pairs = [f"{item['median']/1000:.3f} / {item['p95']/1000:.3f}"
                     for item in (old, prior, new)]
            deltas = [f"{100 * (new['median']/item['median'] - 1):+.1f}%" for item in (old, prior)]
            verdict = REPORT["compare"](old, new, 1, True)[1]
            lines.append("| " + " | ".join([str(length), label, *pairs, *deltas, verdict]) + " |")
            cells = [f"{alloc[k][0]:,} / {alloc[k][1]:,}" for k in keys]
            memory.append("| " + " | ".join([str(length), label, *cells]) + " |")
    lines.extend(memory)
    lines.extend(["", "检查在计时区间外执行。每次独立检查闭合拓扑、顶点扇区、欧拉数和元素数量，"
                  "逐字比对保留的父版本，跨程序比较输入输出摘要。行内 320 面还须与完整大模型测试吻合。"
                  "逐帧 UV、颜色和法线另见拖动与回滚测试。", ""])
    return "\n".join(lines)


def main():
    """Validate an archived run, or sample freshly built drivers on request."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path)
    parser.add_argument("--programs", type=Path)
    args = parser.parse_args()
    raw, page = args.folder / "ring.csv", args.folder / "ring.md"
    text = capture(args.programs.resolve()) if args.programs else raw.read_text()
    result = render(*summarize(args.folder, text))
    if args.programs:
        raw.write_text(text)
        page.write_text(result)
    elif page.read_text() != result:
        raise ValueError(f"Stale report {page}")
    print("Checked 8 strips across 3 builds, 720 timings and 24 allocation observations")


if __name__ == "__main__":
    main()
