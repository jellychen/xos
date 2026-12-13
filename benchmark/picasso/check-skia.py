"""Require a complete, unique, pixel-accurate smoke matrix against native Skia targets."""

from __future__ import annotations

import argparse
import csv
from pathlib import Path
import re
import subprocess
import sys

from smoke_matrix import required_matrix

BACKENDS = ("cpu", "metal")
WIDTH, HEIGHT = 79, 59
FIELDS = ("family variant operation mode backend different over_limit peak x y picasso skia "
          "picasso_changed skia_changed limit result").split()
REFERENCE_FIELDS = ["reference_conflicts", "compatible_errors"]


def verify_row(row: dict[str, str], limit: int) -> None:
    """Cross-check the reported worst pixel and both draw counts before accepting a result."""
    different, over, peak, x, y, drawn, reference = (
        int(row[key]) for key in ("different", "over_limit", "peak", "x", "y",
                                  "picasso_changed", "skia_changed"))
    if (int(row["limit"]) != limit or not 0 <= over <= different <= WIDTH * HEIGHT
            or not 0 <= drawn <= WIDTH * HEIGHT or not 0 <= reference <= WIDTH * HEIGHT
            or abs(drawn - reference) > different or bool(over) != (peak > limit)
            or (limit == 0 and over != different)):
        raise ValueError(f"Inconsistent pixel counts {row}")
    a, b = row["picasso"], row["skia"]
    if not all(re.fullmatch("[0-9a-f]{8}", word) for word in (a, b)):
        raise ValueError(f"Invalid premultiplied words {row}")
    delta = max(abs(u - v) for u, v in zip(bytes.fromhex(a), bytes.fromhex(b)))
    if (peak != delta or bool(different) != bool(peak)
            or (peak and not (0 <= x < WIDTH and 0 <= y < HEIGHT))
            or (not peak and (x, y, a, b) != (-1, -1, "00000000", "00000000"))):
        raise ValueError(f"Invalid worst pixel {row}")
    preserve = (row["family"], row["variant"]) == ("blend", "destination")
    failed = over > 0 or (drawn == 0) != preserve or (reference == 0) != preserve
    if row["result"] != ("fail" if failed else "pass"):
        raise ValueError(f"Incorrect verdict {row}")
    if "reference_conflicts" in row:
        conflicts, compatible = (int(row[key]) for key in REFERENCE_FIELDS)
        if not (0 <= compatible <= over and 0 <= over - compatible <= conflicts <= WIDTH * HEIGHT
                and compatible <= WIDTH * HEIGHT - conflicts):
            raise ValueError(f"Invalid reference partition {row}")


def check_results(path: Path, limit: int, require_references: bool = False) -> int:
    """Reject missing, unknown and duplicate cases and summarize the entire failing run."""
    expected = {(*key, backend) for key in required_matrix() for backend in BACKENDS}
    with path.open(newline="") as stream:
        reader = csv.DictReader(stream, strict=True)
        paired = reader.fieldnames == FIELDS + REFERENCE_FIELDS
        if not paired and (require_references or reader.fieldnames != FIELDS):
            raise ValueError(f"Invalid Skia CSV header in {path}")
        rows = []
        for row in reader:
            if None in row or None in row.values():
                raise ValueError(f"Truncated or extra fields on line {reader.line_num}")
            key = tuple(row[field] for field in FIELDS[:5])
            if key not in expected:
                raise ValueError(f"Unexpected or duplicate comparison {key}")
            expected.remove(key)
            verify_row(row, limit)
            rows.append(row)
    if expected:
        raise ValueError(f"Missing {len(expected)} comparisons including {sorted(expected)[:3]}")

    summary = [
        "# Picasso 与 Skia m144 像素对照", "",
        f"每种后端均执行 {len(rows) // 2} 个场景。每帧检查 {WIDTH} × {HEIGHT} 个预乘 ARGB 像素，"
        f"每个通道允许的最大绝对差为 {limit}。任一像素超限或绘制意外为空都会导致该场景失败。",
        "",
        "| 后端 | 场景 | 已执行 | 完全一致 | 通过 | 失败 | 超限像素 | 通道最大差 |",
        "| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: |",
    ]
    failures = 0
    for backend in BACKENDS:
        target = [r for r in rows if r["backend"] == backend]
        for family in [*sorted({r["family"] for r in target}), None]:
            group = [r for r in target if not family or r["family"] == family]
            failed = sum(r["result"] == "fail" for r in group)
            exact = sum(r["different"] == "0" and r["result"] == "pass" for r in group)
            over = sum(int(r["over_limit"]) for r in group)
            peak = max(int(r["peak"]) for r in group)
            summary.append(f"| {backend} | {family or '合计'} | {len(group)} | {exact} | "
                           f"{len(group) - failed} | {failed} | {over:,} | {peak} |")
            if not family:
                failures += failed
    if paired:
        samples = {}
        for row in rows:
            key = tuple(row[field] for field in FIELDS[:4])
            value = int(row["reference_conflicts"])
            if samples.setdefault(key, value) != value:
                raise ValueError(f"Different reference counts for the same frame {key}")
        summary.extend([
            "", "## 两个 Skia 后端的差异", "",
            f"在 {len(samples):,} 个场景中，{sum(bool(n) for n in samples.values()):,} 个场景"
            f"共 {sum(samples.values()):,} 个像素在 Raster 与 Graphite 间至少有一个通道相差超过 "
            f"{2 * limit}。这些像素无法用同一个输出同时满足两端容差。上表保留全部失败。",
            "", "下表单独列出两个参考值的容差有交集时，Picasso 对各自参考仍超限的像素数。",
            "", "| 场景 | 参考值冲突像素 | CPU 超限 | Metal 超限 |",
            "| --- | ---: | ---: | ---: |",
        ])
        for family in sorted({key[0] for key in samples}):
            conflicts = sum(n for key, n in samples.items() if key[0] == family)
            cpu, metal = (sum(int(r["compatible_errors"]) for r in rows
                              if r["backend"] == backend and r["family"] == family)
                          for backend in BACKENDS)
            summary.append(f"| {family} | {conflicts:,} | {cpu:,} | {metal:,} |")
    summary.extend([
        "", "CPU 对照 Skia Raster，Metal 对照 Skia Graphite。两端从原图独立生成效果。"
        "Saturate 使用 SkSL 实现的 Porter-Duff 公式。两种模糊质量均对照 Skia Gaussian Blur。",
        "", "本表只统计固定场景矩阵。接口执行、随机回放、布尔命令和三角网格分别验证。",
        "", f"[逐项结果和最大偏差坐标]({path.name})", "",
    ])
    path.with_suffix(".md").write_text("\n".join(summary), encoding="utf-8")
    print(f"skia_comparisons={len(rows)} passed={len(rows) - failures} failed={failures} limit={limit}")
    return failures


def main() -> int:
    """Run the native gate or verify its saved results without accepting a partial file."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--results", type=Path, required=True, help="CSV to validate or regenerate")
    parser.add_argument("--bin-dir", type=Path, help="run picasso-xpu-skia-tests before validation")
    parser.add_argument("--exact", action="store_true", help="require byte-identical pixels")
    args = parser.parse_args()
    status = 0
    if args.bin_dir:
        command = [args.bin_dir.resolve() / "picasso-xpu-skia-tests"]
        if args.exact:
            command.append("--exact")
        args.results.parent.mkdir(parents=True, exist_ok=True)
        with args.results.open("w") as stream, args.results.with_suffix(".log").open("w") as log:
            status = subprocess.run(command, stdout=stream, stderr=log).returncode
        if status not in (0, 1):
            raise ValueError(f"Reference executable failed with status {status}")
    failures = check_results(args.results, 0 if args.exact else 1, bool(args.bin_dir))
    return int(bool(status or failures))


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (ValueError, OSError, csv.Error) as error:
        print(error, file=sys.stderr)
        sys.exit(2)
