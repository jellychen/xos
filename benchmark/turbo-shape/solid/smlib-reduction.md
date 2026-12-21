# 曲线降阶的 SMLib 对照

[平面降阶](../../../components/turbo-shape/solid/curve/joints.cc)与[空间降阶](../../../components/turbo-shape/solid/nurbs/reduction.cc)共用一套单次降阶计算。八批 111,488 次调用的原始记录均与 NVIDIA USD BRep v1.0.1 SMLib 逐位一致。**极短区间仍有两次位移超过公差，有理曲线有 1,336 次出现非正权重。** 编辑几何时请使用带位移检查的入口，并处理返回空值的情况。

## 参考算法

- [N_CrvReduceDegreeOnce](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/NL_CrvTool.cpp#L3636) 逐段提取 Bézier 多边形，降低一次，消去临时节点。每个不同节点的重数减一，简单内节点消失。复用[升阶的节点插入](../../../components/turbo-shape/solid/nurbs/degree-span.h)，输出只分配最终节点和控制点所需的空间。一次消元只影响最近至多 17 个节点下标，按原顺序累加到循环数组。单个控制点的乘加不收缩。
- [N_BezDegreeReduceCoefs 与 N_BezReduceDegree](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/NL_Bezier.cpp#L2476) 分别从两端反演控制点，奇数次在中间合并。按原版 Bernstein 递推和齐次距离计算最大残差。有理输入的 [N_CrvGetMinMaxWeightsAndPts](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/NL_CrvNurb.cpp#L1480) 在返回前把最大半径置零，原生公差因此只乘最小权重。
- 恢复连续性时，[局部极值计算](../../../components/turbo-shape/solid/nurbs/basis-extrema.cc)对照 [N_BasisFindGlobalMax 与 N_BasisFindAllSpanMaxima](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/NL_BasisBasic.cpp#L1751)、[N_BasisIEval](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/NL_BasisBasic.cpp#L3206) 和 [N_BasisIDerivs](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/NL_BasisBasic.cpp#L3394)。保留初始步长、两层 20 次迭代上限、十等分查找、越界失败、单位区间回退以及最后一次搜索的错误状态。若双精度步长无法推进，本地退出这次搜索，避免原版循环停滞。
- [N_CrvReduceDegree](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/NL_CrvTool.cpp#L4195) 在剩余预算内持续尝试降阶。超出公差时返回最近一次成功结果，可能仍是原曲线。遇到原版返回的计算错误则返回空值。一次输入不会再降阶，也不读取原版未写入的残差值。
- 支持两端夹紧、内部连续、正权重的 1 至 16 次曲线。平面 `DegreeReduced` 保留原有单位权重约束，用最大有限双精度数作为公差。原生接口不把曲线发布到实体。测试未涉及曲面降阶、原版内存栈状态和错误消息文本。

## 逐位对照与保形检查

[对照程序](../solid-elevation-compare.cc)的 `--reduce` 选项读取相同二进制输入，分别调用独立链接的 SMLib 和生产代码。平面点的 `NL_NOZ` 还原为零，非有理点的 `NL_NOW` 还原为单位权重。逐条比较有无结果、次数、完整节点和全部控制点分量。单次空间降阶还比较成功或拒绝时返回的最大残差。原版错误和不接受候选均映射为空值，连续降阶通过最终是否有曲线来区分两种路径。

[独立校验](smlib-reduction.py)检查节点重数、端点、权重、未改动的原曲线和笛卡尔位移。在原曲线每个非空区间用 Cox–de Boor 递推与高精度求和计算对应点，五次及以下八等分，较高次数四等分，另查终点。采样无法排除站点之间的异常。平面接口没有位移承诺。混合与扩展集跳过了生成器中用于升阶的间断曲线，间断输入的本地拒绝另由[内核测试](../solid-patch-test.cc)覆盖。各批计数按调用统计，同一输入可用于多个接口。

| 数据 | 调用 | 共同无结果 | 逐位差异 | 独立采样点 | 权重或位移异常 | 非预期无结果 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| [混合次数](results/release/smlib-reduction-general.json) | 11,088 | 2,732 | 0 | 123,381 | 222 | 0 |
| [独立种子](results/release/smlib-reduction-holdout.json) | 11,088 | 2,728 | 0 | 121,673 | 221 | 0 |
| [扩展集](results/release/smlib-reduction-extended.json) | 44,256 | 10,842 | 0 | 497,338 | 843 | 0 |
| [极短区间](results/release/smlib-reduction-stress.json) | 12,288 | 3,950 | 0 | 104,036 | 2 | 160 |
| [常用次数](results/release/smlib-reduction-modeling.json) | 12,288 | 3,567 | 0 | 191,754 | 50 | 0 |
| [公差边界](results/release/smlib-reduction-edges.json) | 12,288 | 4,096 | 0 | 73,728 | 0 | 0 |
| [拼接常规集](results/release/smlib-reduction-joints.json) | 4,096 | 575 | 0 | 83,549 | 0 | 0 |
| [拼接非均匀集](results/release/smlib-reduction-irregular.json) | 4,096 | 579 | 0 | 84,509 | 0 | 0 |
| 合计 | 111,488 | 29,069 | 0 | 1,279,968 | 1,338 | 160 |

- 三个入口分别为单次空间降阶 42,624 次、连续降阶 30,336 次、平面降阶 38,528 次。连续降阶有 21,447 次保留原曲线。
- 迁移前两批平面曲线的[常规集](results/release/smlib-reduction-old.json)有 57 次差异，[非均匀集](results/release/smlib-reduction-old-irregular.json)有 142 次差异。迁移后两批都归零。[SolidCore 对照](joints.md)中平面降阶的最大分量偏差也归零。
- 极短区间集的 7596 与 7597 号为同一个输入，公差 1e8，实际采样位移约 1.018e8。两端另有 58 次连续降阶和 102 次平面降阶未返回预期曲线，包含在共同无结果一列。诊断连续降阶 8077 号时，原版细分搜索参数到达 1.0000000000000004，触发域检查。补齐此判断后，连续降阶的 4 次状态差异消失。
- [独立位移检查](../../../components/turbo-shape/solid/nurbs/elevation-check.cc)使用两条曲线的公共区间，在较高次数的每个区间上约束齐次差。通过的结果保留原始位型。空间接口返回的 47,607 个候选中，检查通过 32,085 个，其中 14,979 个实际降阶。拒绝 15,522 个，包含全部 1,338 个已发现异常、4,647 个零预算以及 9,537 个未能证明达标的候选。检查不涉及实体闭合、方向和自交。
- 公差边界集使用 4,096 条二次抛物线，每条测试真实最大位移、略小一个浮点间隔、略大一个浮点间隔。原生单次降阶在后两种情况分别拒绝和接受，恰好相等也接受。额外检查使用保守的控制多边形上界，拒绝了此组全部 8,192 个合格候选。需要原生判定的调用方可直接使用 `ReduceDegreeOnce`，仍要独立保证几何安全。

## 耗时与复现

macOS arm64、Apple Clang 21、串行 Release。常用次数集一至五次输入，三个入口各 4,096 次，包含拒绝和保持不变的情况。预热一轮后交替运行两端九轮，各轮再次比对输出。计时包括调用和结果构造，排除外部准备、序列化和析构。原始调用合计中位数为本地 16.272 ms，SMLib 104.218 ms，约 6.40 倍。将两个空间入口换成带验收版本、平面入口保持原样时合计 21.632 ms。带验收入口的工作量不同。本数据不能直接推算单个接口、实体编辑或其他输入的耗时。

ASan 加 UBSan 回放全部八批和原有五批升阶数据，逐位对齐串行输出。oneTBB 构建回放除扩展集外的七批降阶和五批升阶。降阶递推本身串行执行。macOS leaks 对串行常用次数、混合次数、极短区间三批的额外检查均未报告泄漏。

按[构建说明](README.md)生成两个程序。各条命令可独立运行。出现位型差异、非预期状态或原始结果权重及位移异常时，脚本保存报告并返回 1。公差边界和两批拼接通过脚本的全部原始判据，其余五批仍返回 1。

```sh
run_reduction() {
    local name="$1"
    shift
    python3 -B "$SUITE/smlib-reduction.py" "$OUT/elevation-serial" "$OUT/smlib-elevation" "$OUT/smlib-reduction-$name.json" "$@"
}
run_reduction general
run_reduction holdout --seed 81899
run_reduction extended --seed 27617 --count 16384
run_reduction stress --stress --seed 65713
run_reduction modeling --modeling --seed 13313 --runs 10
run_reduction edges --boundaries
run_reduction joints --joints regular --seed 549133
run_reduction irregular --joints irregular --seed 928714
```
