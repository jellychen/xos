# 曲线和张量面升阶

本次在 58,592 次调用中得到与 SMLib 一致的原始返回状态和数据。**原版也会明显改变形状。** 需要控制位移的建模操作请用 `ElevateDegreeChecked` 并处理失败。它只验收原始结果，不更改任何控制点。实体仍须独立检查流形、方向和自交。

## 计算顺序和边界

[本地升阶](../../../components/turbo-shape/solid/nurbs/elevation.cc)对照 NVIDIA USD BRep v1.0.1 的以下实现。

- [N_CrvElevateDegree](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/NL_CrvTool.cpp#L3285) 和 [N_SrfElevateDegree](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/NL_SrfTool.cpp#L4224) 对每段插入节点、直接升至目标次数并消去临时节点。每个不同节点的重数增加目标次数和原次数之差。曲线与曲面分别采用原函数右侧消元的系数选择分支。移除了原有曲线逐次转换和短区间备用算法。
- [N_BezGetDegreeElevationMatrix](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/NL_Bezier.cpp#L58) 从二项式表计算系数，按分母的倒数、原次数系数、增量系数依次相乘，再镜像补全。[曲线](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/NL_Bezier.cpp#L301)和[曲面](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/NL_Bezier.cpp#L1509)按原控制点下标递增累加。不同控制行可并发，行内计算次序不变，Clang 关闭乘加收缩。
- [节点有效性](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/NL_BasisBasic.cpp#L172)要求两端夹紧、内节点重数不高于次数。这里比较正权重输入，单位权重的整张网按非有理形式处理。目标次数上限为 16，未覆盖 SMLib 的 17 次。本地还有节点数量上限。曲面仅支持张量控制网，轴 0 和 1 分别为 U 和 V。

[对照程序](../solid-elevation-compare.cc)单独构建 SMLib 参考端。统一 U 快变顺序，并把非有理点的 `NL_NOW` 标志还原为单位权重。随后比较返回状态、次数、尺寸、节点和每个控制点的四个双精度分量。报告保存输入及两端输出的 SHA-256。参考库只用于对照测试。

## 保形和回归

[独立脚本](smlib-elevation.py)核对次数和重数，再用 Cox–de Boor 递推与 `math.fsum` 计算升阶前后的笛卡尔坐标。沿升阶方向检查每个不同节点和每段中点。张量面在另一轴的 −1、0.137、2 三处取截面。位移超过 1e-10 个模型单位、分母为零或出现非正权重均计为异常，每次调用最多计一次。采样通过仍可能漏掉区间内部的极值。

| 数据 | 调用 | 共同拒绝 | 逐位差异 | 采样点 | 原始结果异常 | 公差验收通过 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| [混合次数](results/release/smlib-elevation-regular.json) | 10,080 | 1,008 | 0 | 194,808 | 140 | 8,889 |
| [独立种子](results/release/smlib-elevation-holdout.json) | 10,080 | 1,008 | 0 | 193,846 | 148 | 8,878 |
| [曲线](results/release/smlib-elevation-curves.json) | 10,080 | 1,008 | 0 | 83,736 | 177 | 8,876 |
| [常用次数](results/release/smlib-elevation-modeling.json) | 10,080 | 0 | 0 | 213,798 | 0 | 10,080 |
| [极短区间](results/release/smlib-elevation-stress.json) | 10,080 | 0 | 0 | 211,680 | 7,370 | 2,478 |
| [拼接常规集](results/release/smlib-elevation-joints-regular.json) | 4,096 | 0 | 0 | 32,016 | 0 | 4,096 |
| [拼接非均匀集](results/release/smlib-elevation-joints-irregular.json) | 4,096 | 0 | 0 | 32,284 | 2 | 4,092 |
| 合计 | 58,592 | 3,024 | 0 | 962,168 | 7,837 | 47,389 |

- [迁移前的同一曲线集](results/release/smlib-elevation-old.json)有 7,308 次与 SMLib 不同。改用原版计算顺序后差异归零，但采样异常从 118 增至 177，最大位移从 1.21e-7 增至 4.81。常用次数集从 1 至 5 次升至最高 8 次，最大位移约 6.82e-13。
- 极短区间集中有 2,253 组出现非正权重，最大采样位移约 1.44e70。另一个[固定短区间回归](../solid-patch-test.cc)的 48 组中有 34 组原始位移超限，公差入口仅接受 11 组。默认回归逐例要求原先达标的 14 组保持达标、原先可验收的 11 组仍可验收，并禁止验收任何采样超限结果。严格模式对原始输出执行零超限要求，仍返回失败。
- [拼接测试](joints.md)中非均匀集的 253 和 2916 号升阶超限，复跑 SMLib 得到相同结果。两组拼接数据仅对照其中的升阶步骤。

[公差验收](../../../components/turbo-shape/solid/nurbs/elevation-check.cc)是额外的本地操作，没有计入 SMLib 原始接口对照。沿用有理曲线和曲面偏差上界的计算方法，通过向外舍入的区间提取每段 Bézier 控制点，以局部坐标计算齐次差。对原曲面点 P 和候选点 Q，利用 `Q − P = (ΔXYZ − P ΔW) / Wq`，其中 Wq 是候选分母。用相邻支撑行的控制点范围包围原曲面位置，用候选网的正权重范围包围分母。无法验证时返回空值。

在 55,568 次有输出的调用中，公差入口拒绝全部 7,837 组已发现的异常，另有 342 组采样未发现异常但无法确认满足公差。其余 47,389 组保留原始输出的每一位。[不同次数曲线拼接](../../../components/turbo-shape/solid/curve/join.cc)已在拼接前使用该检查。检查范围只涵盖升阶，后续端点调整仍应另行验收。

## 性能与复现

macOS arm64，Clang 21 串行 Release，常用次数集 10,080 次调用。预热一轮后交替运行两端五轮，每轮另测带验收的本地入口，复核各轮输出。中位数如下。计时包括结果构造，排除输入准备、库初始化、序列化和结果销毁。

| 入口 | 总耗时 |
| --- | ---: |
| SMLib 原始升阶 | 18.427 ms |
| 本地原始升阶 | 10.058 ms |
| 本地升阶和公差验收 | 172.963 ms |

同一批原始升阶约为 SMLib 的 1.83 倍速度。额外验收开销明显，不能套用原始升阶的加速比。串行、内置线程池、oneTBB 及 ASan 加 UBSan 回放前五批时，原始和验收输出均与对应串行结果一致。七次 macOS leaks 检查未报告泄漏。

按[构建说明](README.md)生成本地和外部参考程序。以下各条测试可独立执行。存在原始结果差异、非预期状态或保形异常时，脚本保存报告并返回 1。当前只有常用次数集与拼接常规集同时通过全部判据。

```sh
run_elevation() {
    local name="$1"
    shift
    python3 -B "$SUITE/smlib-elevation.py" "$OUT/elevation-serial" "$OUT/smlib-elevation" "$OUT/smlib-elevation-$name.json" "$@"
}
run_elevation regular
run_elevation holdout --seed 89089
run_elevation curves --curves
run_elevation modeling --modeling --seed 31153 --runs 6
run_elevation stress --stress --seed 41333
run_elevation joints-regular --count 4096 --seed 549133 --joints regular
run_elevation joints-irregular --count 4096 --seed 928714 --joints irregular
"$OUT/generator-serial" --strict-elevation
```
