"""Recheck mirror modes against independent expectations and the archived Blender fixtures."""

import argparse
import csv
import io
from pathlib import Path
import re
import subprocess
import sys

HERE = Path(__file__).resolve().parent
PATHS = (
    ("镜像接口", ()), ("镜像编辑器", ("--editor",)),
    ("棱柱镜像接口", ("--prisms",)), ("棱柱编辑器", ("--prisms", "--editor")),
    ("关闭镜像", ("--plain", "--strict")),
)
FIELDS = ("case", "version", "matched", "exterior", "pinned", "rejected", "max_distance")
PATTERN = re.compile(
    r"Blender ([\d.]+) [^,]+, (\d+) matched controls and evaluated meshes, "
    r"(\d+) matched exterior after inner wall removal, (\d+) pinned torn insets, "
    r"(\d+) overlap rollbacks, peak distance ([\d.e+-]+), 0 unexpected differences"
)


def capture(folder):
    """Test both API paths with the same source data, keeping the modes distinguishable."""
    def run(name, *args):
        return subprocess.check_output([folder / f"ts-{name}-test", *args], text=True)

    data = io.StringIO()
    writer = csv.writer(data, lineterminator="\n")
    writer.writerow(FIELDS)
    for label, options in PATHS:
        summary = subprocess.check_output(
            [sys.executable, "-B", HERE / "mirror-reference.py", folder / "ts-mirror-test", *options],
            text=True).strip()
        match = PATTERN.fullmatch(summary)
        if not match:
            raise ValueError(summary)
        writer.writerow((label, *match.groups()))
    print(f"Checked both Blender paths for {folder}", flush=True)
    modes = run("mirror-effect")
    geometry = run("operator-geometry", "100000")
    if not geometry.startswith("Verified 100000 analytic boxes"):
        raise ValueError(geometry)
    checks = run("mirror-editor", "--stress")
    if not all(phrase in checks for phrase in ("1000 prepared transform comparisons",
                                                "7680 disabled operator comparisons",
                                                "10000 paired prism edits")):
        raise ValueError(checks)
    return {"mirror-modes.csv": modes, "mirror-blender.csv": data.getvalue(),
            "mirror-cases.txt": geometry + checks}


def render(folder):
    """Keep analytic counts, the reference differences and the three editing paths separate."""
    with (folder / "mirror-modes.csv").open() as stream:
        modes, = csv.DictReader(stream)
    if modes != dict(copies="416", bisects="56", regions="84", seams="36"):
        raise ValueError("Incomplete mode matrix")
    evidence = (folder / "mirror-cases.txt").read_text()
    if any(word not in evidence for word in ("100000 analytic boxes", "10000 paired prism edits",
                                             "7680 disabled operator", "1000 prepared transform")):
        raise ValueError("Incomplete geometry checks")
    with (folder / "mirror-blender.csv").open() as stream:
        reference = list(csv.DictReader(stream))
    lines = [
        "# 镜像修改器与算子效果验收", "",
        "[模式计数](mirror-modes.csv) · [Blender 对照](mirror-blender.csv) · "
        "[原始输出](mirror-cases.txt) · [操作前后恢复](history-stress.md) · [拖动与分配](cost.md)", "",
        "## 独立几何预期", "",
        "[592 个镜像用例](../../mirror-effect-test.cc)从输入坐标、选中的轴和参数直接计算目标，"
        "不把另一条镜像实现的输出当作唯一依据。串行和并行分别执行同一组，计数只取一次。", "",
        "| 组合 | 用例 | 验收条件 |", "| --- | ---: | --- |",
        "| 七种非空轴组合 | 416 | 每根轴分别选正负侧，非零原点，Clipping 开关，零和非零焊接距离，"
        "U、V 独立翻转。核对预览、应用、拖动、提交、撤销和重做，检查每个顶点坐标、面环绕序、"
        "接缝唯一顶点、四类标签、顶点颜色和逐面角 UV |",
        "| Bisect 和 Flip | 56 | 对不对称盒体逐轴选切半方向，检查六面位置、绕序、各面面积、"
        "内部面与重复接缝顶点。未启用所需切半的输入应原样保留 |",
        "| 内插后挤出 | 84 | 三个外法向、开口边参与开关和 Clipping 开关。核对顶面四个角、"
        "内插宽度、挤出高度和体积，检查内壁及三次版本切换 |",
        "| 接缝脱离与焊接 | 36 | 逐轴向正负两侧拖动，在焊接半径的 0.5 倍、恰好等于和 2 倍处检查"
        "控制点、显示坐标、6 或 8 个顶点以及一个或两个边界环。要求闭合时拒绝开口片并保留输入 |",
        "", "反例中只改动一个点、一个面角 UV、一个边标签或一个面标签。四个结果仍是闭合流形，"
        "效果检查都必须识别出错误。", "",
        "[23 类编辑的几何断言](../../surface-history-effects.h)和[20,011 条带属性记录](history-attributes.csv.gz)"
        "逐项核对选区位移、删除后保留的面环、环切路径与插值、挤出方向和高度、内插宽度、"
        "翻边与溶解的对角线、中心扇区、三角形归属、线性与 Catmull-Clark 细分位置。"
        "[另测 100,000 个解析盒体](../../operator-geometry-test.cc)，核对切面、反射、中心点和挤出。", "",
        "## 已保存的 Blender 参考结果", "",
        "使用[本地对照程序](../../mirror-reference.py)检查控制网格和求值网格的坐标、边数及有向面环。"
        "同一批输入分别走镜像接口和编辑器，不能把两条路径相加当作不同模型。"
        "采用仓库已有参考数据，本轮没有重新运行 Blender 生成样本。", "",
        "| 路径 | Blender | 直接匹配 | 去内壁后匹配 | 固定开裂接缝 | 拒绝并回滚 | 最大坐标距离 |",
        "| --- | --- | ---: | ---: | ---: | ---: | ---: |",
    ]
    for index, ((label, _), record) in enumerate(zip(PATHS, reference, strict=True)):
        counts = tuple(int(record[key]) for key in FIELDS[2:6])
        expected = (459, 72, 56, 3) if index < 2 else (540 if index < 4 else 384, 0, 0, 0)
        if (record["case"] != label or counts != expected or
                not 0 <= float(record["max_distance"]) < 1.e-5):
            raise ValueError(f"Review changed Blender outcome {record}")
        lines.append("| " + " | ".join(record[k] for k in FIELDS) + " |")
    lines += ["", "每条启用镜像的路径有 1,130 个输入，999 个直接匹配。另有 131 个原始输出不同。"
              "72 个未裁剪挤出移除多余内壁，56 个多面内插保留接缝连接，3 个跨平面重叠的旧参考操作"
              "在当前接口被拒绝。后三类按明示差异核对，未纳入直接匹配。", "",
              "## 适配算子与耗时", "",
              "[直接操作、关闭镜像和启用镜像](../../mirror-operator-test.cc)分别执行 20 项操作。"
              "每项 5,000 组，合计 100,000 组，含预热。核对控制网格和显示网格，检查失败输入、"
              "撤销和重做。求值后的有向面环及坐标按元素对应关系比较，倒角另验属性。"
              "下表列出串行构建的 4,999 次有效计时中位数，单位微秒。"
              "开启镜像时用 Z 轴和 Clipping，该列包含对应编辑工作，无法直接用作 Layer3D 加速比。"
              "[原版逐项对照](all.html)另列。", "",
              "| 操作 | 直接 | 关闭镜像 | 开启镜像 |",
              "| --- | ---: | ---: | ---: |"]
    with (folder / "mirror-operators.csv").open() as stream:
        samples = list(csv.DictReader(stream))
    if len(samples) != 20 or len({r["operation"] for r in samples}) != 20:
        raise ValueError("Missing adapted operator")
    for row in samples:
        values = [float(row[key]) for key in ("direct_us", "disabled_us", "mirror_us")]
        if row["repeats"] != "4999" or not all(x > 0 for x in values):
            raise ValueError(row)
        lines.append(f"| `{row['operation']}` | " + " | ".join(f"{x:.3f}" for x in values) + " |")
    return "\n".join(lines) + "\n"


def main():
    """Rerun both builds or check the archived observations."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path)
    parser.add_argument("--programs", nargs=2, type=Path, metavar=("SERIAL", "PARALLEL"))
    args = parser.parse_args()
    if args.programs:
        serial, parallel = (p.resolve() for p in args.programs)
        first, second = capture(serial), capture(parallel)
        if first != second:
            raise ValueError("Serial and parallel mirror effects differ")
        for name, record in first.items():
            (args.folder / name).write_text(record)
        for build in (serial, parallel):
            results = subprocess.check_output([build / "ts-mirror-operator-test", "--brute"], text=True)
            if len(results.splitlines()) != 21:
                raise ValueError("Incomplete mirror sweep")
            if build == serial:
                (args.folder / "mirror-operators.csv").write_text(results)
    report = render(args.folder)
    path = args.folder / "mirror-effects.md"
    if args.programs:
        path.write_text(report)
    elif path.read_text() != report:
        raise ValueError("Stale mirror effects summary")
    print("Verified analytic modes, five Blender runs and twenty routed operator sweeps")


if __name__ == "__main__":
    main()
