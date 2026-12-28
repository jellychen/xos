# 双半径倒圆的整件回归

[步进器](../../../components/turbo-shape/solid/blend/fillet-mitre.cc) · [批量复核](mitre-boundary.py) · [结果摘要](results/release/mitre-boundary.json) · [全部超差实体及输入](results/release/mitre-boundary.csv) · [耗时](results/release/mitre-boundary-time.json)

本页保留旧步进器的基线和差异样本。当前版本见[从箱体重新求解导轨和交线](mitre-march.md)。

## 范围和判据

参考为未经插桩的 NVIDIA USD BRep `3fd5b954`。以种子 711309 生成相邻边半径不同的长方体，改变尺寸、选择次序、角点和边方向。前 4,000 件与[历史基线](surface-pairs.md)相同，后 4,000 件来自同一生成器后续互不重叠的输入。三套程序只接收尺寸、拾取点和半径，分别执行从建模到输出的完整流程。未向本地步进器提供任何原版中间结果。

当直角交会的三张平面均与坐标轴对齐，预测步触及边界且需要迭代时，从角点与半径重建接触线，按 `SmMath.cpp` 的顺序清理平面参数，再进行[法平面迭代](roll-step.md)和[二次校正](roll-correction.md)。保留其余方向的原有分支。选取切点、继承前一站的参数和切向量仍然影响最后的节点与控制点。

每件检查 12 个顶点、18 条边、8 个有向面环。逐边检查两次使用方向相反，验证实体、顶点对应、交线端点和三次样条结构。按[原判据](mitres.py)比较节点、齐次控制点和顶点，绝对容差为 1e-9。面积和体积采用相对误差，重心按坐标分量取绝对误差，阈值均为 1e-9。额外报告 65 个参数点及 65 个弦向截面的偏差，不能用采样误差取代控制点检查。

| 指标 | 前 4,000 件 | 后 4,000 件 | 合计 |
| --- | ---: | ---: | ---: |
| 有向拓扑一致且顶点符合容差 | 4,000 | 4,000 | 8,000 |
| 修改前满足全部阈值 | 3,848 | 3,839 | 7,687 |
| 修改后满足全部阈值 | 3,858 | 3,849 | 7,707 |
| 修复的超差实体 | 10 | 10 | 20 |
| 新增超差实体 | 0 | 0 | 0 |
| 交线控制点数量不同 | 75 | 83 | 158 |
| 控制点数量相同但交线超差 | 67 | 68 | 135 |
| 以上超差中质量属性也超差 | 5 | 7 | 12 |

最坏体积相对误差为 2.614e-9，重心分量最大绝对误差为 3.338e-8。串行、TBB 和全量 ASan、UBSan 联合插桩构建的 8,000 行输出逐字节相同。该结论只覆盖本表中的正交长方体。未验证任意旋转平面上的参数清理、三条不同半径边的交会、全局自交或所有 UV 边界。单独的[分面与方向记录](mitres.md)保留先前的样本范围。

## 检测与性能

- 每个 Release 构建另跑 2,000 组[内核测试](../solid-mitre-test.cc)，包括指定的 SMLib 交线、实体有效性、错误输入和中断恢复。新增固定样例 106、20788、27238。
- 首次混用普通静态库与插桩对象时，ASan 在 `TensorEvaluator::Load` 报告容器越界。全部单元统一插桩后没有复现。预编译头全局关闭浮点收缩时，7,174 件的质量属性末位有变化。移除该预编译头，保留各源文件的浮点设置后，402 个单元整体使用 Apple Clang 21、`-O2 -fsanitize=address,undefined -fno-sanitize-recover=all` 编译并通过上述逐字节比较。
- macOS `leaks --atExit` 分别检查 177,002 次法平面求解及 23 件轴向识别诊断输入，均报告 0 字节泄漏。此检查仅覆盖这两次进程运行。
- 前 1,000 件在同一台 macOS arm64 机器上交替运行两套串行构建，各五轮。使用 `solid-operation-compare.cc` 内部的 `operation_ns`，核对每轮输出。修改前的中位数为每件 1.840 毫秒，修改后为 1.825 毫秒。耗时范围重叠，未观察到明确提速。完整编辑仍需改进交线一致性。

## 复测

按[构建说明](README.md)准备原版、串行和 TBB 程序。在本目录运行下列命令。已有旧版及插桩版输出时追加 `--before` 和 `--sanitized`。旧版来自接入截面求解前的同一批输入，脚本会检查新增超差和质量属性回退。

```bash
set -e
python3 -B - <<'PY' > "$OUT/boundary.in"
import radii
for kind, source, _ in radii.cases(48000):
    if kind == "two_distinct":
        print(source)
PY
for exe in smlib-operations operation-serial operation-tbb
do
    "$OUT/$exe" --mitres < "$OUT/boundary.in" > "$OUT/$exe.boundary"
done
python3 -B mitre-boundary.py -j 4 --reference "$OUT/smlib-operations.boundary" \
    --serial "$OUT/operation-serial.boundary" --tbb "$OUT/operation-tbb.boundary" \
    --output "$OUT/mitre-boundary.json" --differences "$OUT/mitre-boundary.csv"
```
