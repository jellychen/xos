# 半径样条与 NVIDIA SMLib 的独立对照

[原生对照程序](radius-audit.cc)同时链接本地串行库及 NVIDIA USD BRep 的 SMLib 3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5。两边从相同的输入结点和控制半径各自创建曲线。反向和插结各用新的原生曲线，编辑后另行检查本地输入结点与控制点未变。[逐阶结果](radius-before.csv)保留每个操作的字段数、逐位差异数、最大差和对应的输入编号。

## 样本

共 108,000 条归一化非有理样条，一至三次各 36,000 条。控制半径数量从次数加一至 99，插结后最多 100。内结点覆盖等距、非均匀、参数平方聚集和最高重数，半径取自 [0.25, 32.25)，每九件中有一件的一个端点为零。插结位置与已有结点至少相距 1e−5。每阶使用独立的 `mt19937_64` 序列，种子为 0x4D57414C 加次数。每条曲线取两端、所有不同的内结点、各非零跨度的中点和随机插结位置。反向曲线使用镜像参数，插结后另外取两个新跨度的中点。

## 修正后

[新结果](radius-audit.csv)逐位比较了 119,286,718 个字段，差异从 3,025,213 个降至 0。覆盖创建、Greville 横坐标、半径求值、反向及插结。反向和插结后另行求值。核对范围限于本表的样本，实体倒圆的拓扑和质量属性见[整件对照](variable-results.md)。

标量 `Evaluate` 采用原生无权重表的 `CreateCanonical` 路径，只累加活动跨度内最多四个控制半径。映射 `Jet` 的基准驱动传入齐次控制点，继续采用有理基函数及其导数。两个构造入口的单位权重并不保证末位舍入相同。6,000 条映射样本的半径、一阶和二阶导数保持逐位一致。

`Insert` 先计算左权重，按最终长度预留结点和控制半径的空间。与 Rust 编辑器的 930 条有效输入对比，215 条插结后的控制值有差异。保留 NVIDIA 的顺序，独立复算这部分值，其他编辑字段继续直接比较。

## 修正前

| 本地操作 | NVIDIA 入口 | 比较字段 | 逐位不同字段 | 有差异的样条 | 最大绝对差 |
| --- | --- | ---: | ---: | ---: | ---: |
| Create 完整结点和控制点 | SmBSplineCurve::CreateCanonical | 27,864,665 | 0 | 0 | 0 |
| Greville | SmBSplineCurve::GetGrevilleAbscissae | 5,508,133 | 0 | 0 | 0 |
| Evaluate | SmBSplineFilletLaw::Evaluate | 9,809,530 | 987,245 | 66,553 | 1.777e−14 |
| Reversed 返回曲线 | SmBSplineCurve::ReverseParameterization | 27,864,665 | 0 | 0 | 0 |
| Reversed 后求值 | SmBSplineFilletLaw::Evaluate | 9,809,530 | 909,131 | 60,085 | 1.422e−14 |
| Insert 返回曲线 | SmBSplineCurve::InsertKnots | 28,404,665 | 47,367 | 39,475 | 7.106e−15 |
| Insert 后求值 | SmBSplineFilletLaw::Evaluate | 10,025,530 | 1,081,470 | 76,813 | 1.777e−14 |

每个控制点比较 x、y、z 和权重，还检查次数、控制点数量及完整结点数量。原生曲线的三个坐标取半径、零、零。求值调用 [SmBSplineFilletLaw::Evaluate](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/SmFilletExecutive.cpp#L6054-L6163)，边域和半径映射均取 [0,1]，只比较返回值的第一个分量。原始三次曲线第 7227 件的峰值分别为 29.357264130069936 和 29.357264130069954。该差异在任何编辑之前已经存在。

[原生结点细化](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/NL_CrvTool.cpp#L1369-L1510)先算左权重 `(right-x)/(right-left)`，再用 1 减去左权重。修正前本地 `Insert` 先算右权重 `(x-left)/(right-left)`，由此存在不同的浮点舍入路径。反向操作直接核对 [ReverseParameterization](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/SmBSplineCurve.cpp#L5960-L5983) 返回曲线的完整结点和控制网，后续求值单独计数。

本组只覆盖双方都合法的输入。未验证无效数据和域外参数的拒绝策略，未验证任意权重、删点或整件倒圆。逐位相同只用于对应列，不推断算法等价。此组与旧 Jet 试验的参数和检查字段不同。

## 单点求值耗时

[串行实测](radius-timing.csv)比较 `SmBSplineCurve::EvaluatePoint` 返回的 X 坐标和 `RadiusSpline::Evaluate`。每个次数分别使用 4、32、99 个控制半径及平方分布的内结点。先逐位核对 2,048 个参数，再重复 32 遍，每轮 65,536 次求值。两边交替计时，检查累计和。单次进程测 9 轮取中位，重复启动 9 次后对两列分别取中位。排除样条创建和随机数生成。

这 9 组本地用时约 7.0 至 17.5 纳秒，原版用时约 14.1 至 35.1 纳秒，逐组比值为 1.83 到 3.03。原版同时生成三个坐标，本地只输出标量半径。结果仅适用于这一组标量查询，不能推算完整导数或实体倒圆的加速比。

## 内存与回归

串行和 TBB 构建都复现了 108,000 条曲线的全部字段及 6,000 条映射导数。macOS leaks 分别检查两种构建的 6,000 条映射查询，两个进程均报告零泄漏。串行 ASan、UBSan 构建复测变半径冒烟、6,000 条映射及 1,024 条编辑器输入，没有诊断。

## 复测

从仓库根运行，`KERNEL` 指向被测串行库，`GLM` 指向 glm 头文件根目录，`SMLIB` 和 `SM_ARCHIVE` 指向固定版 source/SMLib 与 libSMLib.a。

```sh
set -e
work=$(mktemp -d)
b=benchmark/turbo-shape/solid
clang++ -std=c++20 -O3 -DNDEBUG -DGLM_ENABLE_EXPERIMENTAL -DTS_SERIAL=1 \
  -ffp-contract=off -Wall -Wextra -Werror -Icomponents/turbo-shape \
  -isystem "$GLM" -isystem "$SMLIB/inc" "$b/radius-audit.cc" \
  "$KERNEL" "$SM_ARCHIVE" -lz -o "$work/check"
"$work/check" 36000 > "$work/actual.csv"
cmp "$work/actual.csv" "$b/radius-audit.csv"
"$work/check" --time
```

当前 CSV 的 SHA-256 为 `f12d317db12d392a6122b5ae39cc714f6b8c3f2fd27ebbe2ef68b275d75a2161`，原始 CSV 的 SHA-256 为 `f257a2420b812df07bae85d25ba8aa22ece78e639d49c22049ecc52e20027cd9`。程序遇到任一操作失败、非有限值、维度不符或原输入改变会中止。数值差异如实写出，重放时以 `cmp` 判断结果是否改变。
