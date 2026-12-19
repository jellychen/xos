"""Verify Surface drag batches and summarize the comparison with the previous replay path."""

import argparse
import csv
import gzip
import io
from itertools import permutations
from pathlib import Path
import runpy
import subprocess


HERE = Path(__file__).resolve().parent
REPORT = runpy.run_path(str(HERE / "surface-pair-report.py"))
VERSIONS = ("before-serial", "after-serial", "after-parallel")
CASES = {"Ring": 8, "Ring.labels": 8, "Ring.uv": 8, "Drift": 128}
FIELDS = ("build", "round", "entry", "sample", "batch", "ns", "initial", "left", "right")


def capture(directory):
    """Retain end-state digests and every raw duration from all six program orders."""
    for number, order in enumerate(permutations(VERSIONS), 1):
        for build in order:
            result = subprocess.run([directory / f"ctx-{build}"], check=True, text=True,
                                    capture_output=True)
            digests = {}
            for name, first, left, right in csv.reader(io.StringIO(result.stderr)):
                digests[name] = dict(initial=first, left=left, right=right)
            for row in csv.DictReader(io.StringIO(result.stdout)):
                yield dict(row, build=build, round=number, **digests[row["entry"]])


def verify_cases(path):
    """Count complete cuts and check retained middle positions in the multi-topology corpus."""
    with gzip.open(path, "rt") as stream:
        cases = list(csv.DictReader(stream))
    if len(cases) != 3072 or {int(r["seed"]) for r in cases} != set(range(1024)):
        raise ValueError("Missing ring cases")
    cuts = 0
    for case in cases:
        states = [case[key] for key in ("initial", "left", "right", "near", "return")]
        if not any(states):
            continue
        if not all(states) or states[0] != states[-1] or len(set(states)) != 4:
            raise ValueError(f"Incorrect return to the midpoint {case}")
        cuts += 1
    return cuts


def summarize(rows, cuts):
    """Require stable state digests and exactly 31 batches per program and round."""
    stats = {(e, v): {} for e in CASES for v in VERSIONS}
    states = {}
    for row in rows:
        name = row["entry"]
        key = int(row["round"]), int(row["sample"])
        data = stats[name, row["build"]]
        digests = tuple(int(row[k]) for k in ("initial", "left", "right"))
        if len(set(digests)) != 3 or states.setdefault(name, digests) != digests:
            raise ValueError(f"Inconsistent rail states {row}")
        duration = int(row["ns"])
        if duration <= 0 or key in data or int(row["batch"]) != CASES[name]:
            raise ValueError(f"Invalid rail sample {row}")
        data[key] = duration
    expected = {(r, i) for r in range(1, 7) for i in range(1, 32)}
    if any(series.keys() != expected for series in stats.values()):
        raise ValueError("Missing samples")
    lines = [
        "# 连续拖动的网格与属性对照",
        "",
        "[全部入口](all.html) · [原始批次](context-samples.csv.gz) · "
        "[逐帧摘要](ring-controls.csv.gz) · [驱动代码](../../surface-context-drag.cc)",
        "",
        "本表只比较 Turbo Shape 在移除拖动期间的网格复制前后。"
        "旧路径的环切每帧重建条带，滑边每帧复制网格描述。Layer3D 单列在[逐项表](comparison.md)中，"
        "其环切上下文在该对照输入上未移动顶点，无法作为有效拖动的速度基线。",
        "",
        "下表单位为微秒，每格显示 P50 / P95。最后一列为同一线程设置下改动前的耗时除以改动后的耗时。",
        "",
        "| 102,400 面输入 | 改动前串行 | 当前串行 | 当前并行 | 串行倍率 |",
        "| --- | ---: | ---: | ---: | ---: |",
    ]
    labels = ("环切，纯坐标", "环切，含四类标签", "环切，另含 UV 接缝与顶点色", "单边滑移")
    for label, (entry, batch) in zip(labels, CASES.items(), strict=True):
        items = [REPORT["measure"](stats[entry, build], batch) for build in VERSIONS]
        cells = [f"{item['median'] / 1000:.4f} / {item['p95'] / 1000:.4f}" for item in items]
        ratio, verdict = REPORT["compare"](items[0], items[1], batch, True)
        summary = f"{float(ratio):.2f}×" if verdict in ("较快", "较慢") else verdict
        lines.append("| " + " | ".join([label, *cells, summary]) + " |")
    lines.extend([
        "",
        "在 320 × 320 的四边形网格上建好工具后才开始计时。一次环切增加 320 个面，移动 321 个顶点。"
        "每批环切 8 次、滑边 128 次，在 0.75 和 0.25 之间交替。"
        "每次启动先预热一批，再测 31 批。三种构建交换全部六种运行顺序。"
        "每格来自 186 个批平均值，不能直接当成一次完整建模或渲染的帧时间。",
        "",
        "每次启动都核对初始、左、右三个状态的摘要，保留父版本并验证返回同一比例时结果相同。"
        "在正式采样之外，另用方格片、管、环面和封口棱柱测试三角形、四边形和多边形混合的网格。",
        "",
        f"1,024 个模型各选三条边，共 3,072 次。成功起切 {cuts:,} 次，"
        f"拒绝 {3072 - cuts:,} 次并验证输入未变。成功项各核对五帧，共 {5*cuts:,} 帧。"
        "串行旧路径、当前串行和当前并行均须通过独立半边检查。"
        "三份输出摘要文件逐字节相同，只收录其中一份。摘要覆盖连接、坐标位模式、标签、UV 和颜色。",
        "",
    ])
    return "\n".join(lines)


def main():
    """Check retained results, optionally capturing independent old and new executables."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path)
    parser.add_argument("--programs", type=Path)
    args = parser.parse_args()
    folder = args.folder
    data = folder / "context-samples.csv.gz"
    cases = folder / "ring-controls.csv.gz"
    page = folder / "context.md"
    if args.programs:
        folder.mkdir(parents=True, exist_ok=True)
        versions = [(args.programs / f"ctx-{v}.csv").read_bytes() for v in VERSIONS]
        if not versions[0] == versions[1] == versions[2]:
            raise ValueError("Replayed and cached rails produced different results")
        cases.write_bytes(gzip.compress(versions[0], mtime=0))
        REPORT["CAPTURE"]["write_compressed"](data, FIELDS, capture(args.programs.resolve()))
    with gzip.open(data, "rt") as stream:
        report = summarize(csv.DictReader(stream), verify_cases(cases))
    if args.programs:
        page.write_text(report)
    elif page.read_text() != report:
        raise ValueError("Stale context report")
    print(report)


if __name__ == "__main__":
    main()
