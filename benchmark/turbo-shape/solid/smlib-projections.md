# 曲线投影与 SMLib 对照

[原版 SmCurve.cpp](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/SmCurve.cpp) 使用 NVIDIA USD BRep v1.0.1 的固定版本。两个独立程序编译同一份[测试入口](../solid-projection-compare.cc)，只有参考程序链接 SMLib。本地接口见 [closest.h](../../../components/turbo-shape/solid/curve/closest.h)。

## 已有路径的变更

- 原来的 ClosestPoint 用 Bernstein 多项式搜索距离驻点。相同的 1,024 个输入中，[旧实现](results/release/smlib-projections-before.json)有 440 条记录与 SMLib 不同，[本次实现](results/release/smlib-projections-after.json)逐位差异为零。旧版在第 21 号输入上给出了更小的距离。射线专用 ClosestToRay 仍使用原算法，未纳入本次核对。
- [局部求解](../../../components/turbo-shape/solid/curve/local-extremum.h) 对照 SmCurve::LocalPointSolve、SmFindPCExtremaEFO 和 SmLocalSolve1d。核对初值裁剪、近零切线、距离导数缩放、边界命中、振荡检测和区间细化。曲面直线求交中的一维截线极小值也调用相同的求解器。最小值、最大值和法向均为局部查询，初始位置已经平稳时可以直接返回。
- [全局求解](../../../components/turbo-shape/solid/curve/global-point.cc) 对照自然参数域、无初值、无指定端点、容差 1e-5、SM_SO_MINIMIZE 和 SM_SR_SINGLE。直线及[圆弧](../../../components/turbo-shape/solid/curve/arc-projection.cc)按解析分支处理。普通曲线复用弧长测量的[贝塞尔分段](../../../components/turbo-shape/solid/curve/curve-partition.h)，单独采用 15 度转角限制和原版的弦高参数。保留相邻节点配对、奇数末项提升、[有向包围盒](../../../components/turbo-shape/solid/curve/projection-box.cc)筛选、弦投影种子、区间端点连续性和等距候选顺序。
- ProjectCurvePoint 返回完成标志和可选结果，区分求解报错与正常无解。ClosestPoint 保留原接口，将这两种结果都映射为空值。对照程序在计时段外检查两个入口的返回点、参数和距离，包括浮点零的符号。
- 单重内节点圆弧在[补齐插结前](results/release/smlib-projections-refined-before.json)有 961 条输出不同。现在按 SmBSplineCurve::CreateAnalyticCurve 对单重内节点再插一次，极角反求和首轮距离使用临时曲线，局部修正和最终坐标使用原曲线。临时曲线只在需要插结时分配。
- 全局路径仍标为部分核对。一般等距区间的合并、周期参数转换边界和非标准权重的解析分支仍需独立核对。本次范围也没有覆盖全局最大值、相交、带初始猜测或指定端点等其他 DropPoint 选项。

## 逐位比较

[输入生成器](smlib-projections.py)构造 1 到 16 次正权夹持曲线，含多重节点、非单位参数域、极短区间、闭合曲线、常量曲线、零切线、曲线上目标及域外种子。每条输出为六个双精度值，依次记录状态、原参数、距离和三个世界坐标。状态 1 表示成功，0 表示无解，−1 表示错误。对照每一行的完整字节，并保存输入及两份输出的 SHA-256。局部三个模式共用同一批曲线，统计单位为调用次数。

| 数据集 | 调用 | 有解 | 正常无解 | 报错 | 位型差异 | 采样点更近 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| [局部三种操作，84433](results/release/smlib-projections-local.json) | 300,000 | 267,387 | 32,613 | 0 | 0 | 不适用 |
| [局部三种操作，77377](results/release/smlib-projections-local-holdout.json) | 30,000 | 26,740 | 3,260 | 0 | 0 | 不适用 |
| [全局，84433](results/release/smlib-projections-global.json) | 100,000 | 99,968 | 31 | 1 | 0 | 183 |
| [全局，77377](results/release/smlib-projections-global-holdout.json) | 10,000 | 9,997 | 3 | 0 | 0 | 17 |
| [圆弧、轴心及接缝](results/release/smlib-projections-arcs.json) | 10,000 | 10,000 | 0 | 0 | 0 | 0 |
| [空间圆弧，65659](results/release/smlib-projections-spatial.json) | 10,000 | 10,000 | 0 | 0 | 0 | 0 |
| [单重节点圆弧，71719](results/release/smlib-projections-refined.json) | 10,000 | 10,000 | 0 | 0 | 0 | 0 |

串行 Release 与原版比较 470,000 次。oneTBB Release 和 ASan、UBSan 分别重放 100,000 次全局查询、2,048 次平面圆弧、10,000 次单重节点圆弧和 30,000 次局部查询。macOS leaks 检查覆盖圆弧对照、弧长对照、实体基础和曲面实体测试，四次均报告 0 字节泄漏。没有在投影函数内部增加并行归约。

## 独立几何检查

用 de Boor 插值重新计算每个有效参数的位置和到目标点的距离，按目标和位置长度的较大值缩放，分母最小为 1。各组最大相对残差小于 4e-14，未发生参数越界。这只能验证返回点和距离自洽。

全局查询另取含端点的 33 个等距参数和所有节点。任一采样点的距离都是全局最小距离的上界。当返回距离超过这个上界加 1e-8 倍模型尺度时，测试返回失败。两边在普通曲线的 110,000 次查询中共有 200 个相同反例，其中 179 个来自起点重复控制点组。逐例编号见 JSON 的 `sampled_minimum.indices`，从零计数。该测试只提供反例下界，不能证明其余结果全局最优。

例如种子 84433 的第 21 号输入，两边返回距离约 20,401.386，曲线上存在距离约 20,050.019 的采样点。第 32,999 号输入为常量曲线，原版报错，本地返回未完成。保留原版行为，未增加额外搜索或自动更换算法。高层选择和建模操作仍需单独验证几何和拓扑。

## 耗时

本机 Apple Clang，arm64 Release，双精度，禁用乘加收缩。程序交替执行六轮，舍弃第一轮后取五轮中位数，核对各轮输出摘要。输入解析、构造外层曲线、比较和文件读写均在计时段外。每次查询使用新曲线，计入查询内部的缓存建立。SMLib 执行投影后再求位置，两边返回相同字段。

| 测试 | SMLib 毫秒 | 本地毫秒 | 比值 |
| --- | ---: | ---: | ---: |
| 局部三种操作共 30,000 次 | 70.512 | 52.287 | 1.35 倍 |
| 固定平面圆弧 10,000 次 | 106.492 | 6.052 | 17.60 倍 |

圆弧计时仅代表这组解析查询。普通全局查询的独立几何检查失败，未报告加速比。没有测量长期复用同一个 SMLib 曲线缓存的性能。

## 复现

按 [构建说明](README.md)准备外部参考程序和串行测试程序。最后两条命令分别执行，当前均因采样点更近返回 1。报告会在退出前写入。

```sh
probe="$OUT/projection-serial"
ref="$OUT/smlib-projections"
python3 -B "$SUITE/smlib-projections.py" "$probe" "$ref" "$OUT/smlib-projections-local.json" --count 100000
python3 -B "$SUITE/smlib-projections.py" "$probe" "$ref" "$OUT/smlib-projections-local-holdout.json" --seed 77377 --runs 6
python3 -B "$SUITE/smlib-projections.py" "$probe" "$ref" "$OUT/smlib-projections-arcs.json" --arcs --runs 6
python3 -B "$SUITE/smlib-projections.py" "$probe" "$ref" "$OUT/smlib-projections-spatial.json" --varied-arcs --seed 65659
python3 -B "$SUITE/smlib-projections.py" "$probe" "$ref" "$OUT/smlib-projections-refined.json" --refined-arcs --seed 71719
python3 -B "$SUITE/smlib-projections.py" "$probe" "$ref" "$OUT/smlib-projections-global.json" --global-only --count 100000
python3 -B "$SUITE/smlib-projections.py" "$probe" "$ref" "$OUT/smlib-projections-global-holdout.json" --global-only --seed 77377
```
