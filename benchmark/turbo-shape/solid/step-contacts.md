# 圆柱端口倒角的 STEP 交换

[公开操作](operations.md) · [STEP 接触曲线](../../../components/turbo-shape/solid/io/step-contact.cc) · [回归程序](rail-compare.cc) · [独立导入](step-contacts.py) · [结果](results/release/step-contacts.json)

## 支持范围

`HeldKernel::Chamfer` 对以原点为底面中心、+Z 为轴、+X 为起始半径的实心圆柱采用三次接触轨迹。可拾取上端、下端或同时拾取两端，使用同一个退距。其他位姿、圆管及倒圆保留已有路径。按边号的解析倒角仍可独立使用。

STEP 写出保留空间边、支撑面、两个方向的参数曲线和接缝。闭合环使用 `SURFACE_CURVE`，同面两侧的接缝使用 `SEAM_CURVE`。每侧的 `PCURVE` 指向相应的支撑面及二维参数表示。端盖平面参数按坐标轴长度转换。文件无需自定义建模指令。

专用读取器只识别上述局部圆柱的完整记录。按高度排序母线顶点，从端面半径和柱壁高度恢复退距。直接相减会使 63 个用例出现舍入差异。读取器在径向与轴向两个反算值之间查找能精确恢复两个输入坐标的浮点数，再核对顶点、有向环、成对共边、曲面、节点、权重、空间曲线和参数曲线。面列表可以重新排序。篡改方向、参数上下文、控制点或接缝的固定样例均要求拒绝。此范围不保证接受其他软件重新参数化的文件。

## 结果

- [与 SMLib 核对的同一批输入](rim-shell.md)包括 1,124 个模型。通过拾取创建、历史提交、撤销、非法编辑拒绝和重做。撤销与重做检查原始壳的身份。
- 内存回读后核对面积、体积、质心、中心惯量、顶点和边。再次写出的文件逐字节相同。文件接口另检验读取的实体数和体积。两套 Release 配置回读后的壳记录均与已对照的本地记录逐字节相同。100 例还通过了 ASan、UBSan 和 macOS leaks，泄漏报告为 0 字节。
- 独立测试使用 Python 3.12 和 `cadquery-ocp-novtk 8.0.1.1.0`。Open CASCADE 在默认传输设置下，每份文件均读到一个实体，全部通过 BRepCheck，去重后的顶点、边和面计数相同。导入器可能进行自动修复。
- 直接读取导入后的三次倒角支撑面，按高度与写出前配对。1,512 张面各采 129 × 9 个点，共 1,755,432 对，最大空间距离 1.138e-14。该采样没有覆盖柱壁和端盖上的裁剪曲线，不能排除这些区域对积分的影响。
- 独立导入体积全部为正。以本地回读体积为分母，1,122 例相对差大于 1e-7，最大 6.306e-6，出现在第 497 例。这个指标包含外部导入和积分的共同影响，原因尚未分离。不能据此认定外部软件回读的几何逐位相同。
- 在固定版本 SMLib 中未找到相同的 STEP 读写入口。原版验收仅覆盖实体建模输出。Open CASCADE 仅用于独立交换检查，产品不链接它。

## 复测

按[构建说明](README.md)准备程序。下面的 `OUT` 和 `SUITE` 使用绝对路径。每次创建新的输出目录以免覆盖原文件。最后一条命令需要在装有上述 OCP 包的外部测试环境运行。

```sh
cd "$SUITE"
work=$(mktemp -d "$OUT/contacts.XXXXXXXX")
python3 -B - "$work" <<'PY'
from pathlib import Path
import runpy
import sys

directory = Path(sys.argv[1])
native, local = runpy.run_path("rim-shell.py")["fixtures"](1024)
(directory / "cases").write_text(local)
(directory / "picks").write_text(native)
PY
"$OUT/operation-serial" --profiles < "$work/picks" > "$work/profiles"
"$OUT/rail-serial" --step-shell "$work" < "$work/cases" > "$work/serial"
"$OUT/rail-tbb" --step-shell < "$work/cases" > "$work/tbb"
cmp "$work/serial" "$work/tbb"
python3 -B step-contacts.py "$work" "$work/serial" "$work/profiles" "$work/step-contacts.json"
```
