# 张量曲面降阶的 SMLib 对照

[内核实现](../../../components/turbo-shape/solid/nurbs/tensor-reduction.cc)和独立编译的 NVIDIA USD BRep v1.0.1 SMLib 共处理 36,864 张输入曲面，110,592 次原始调用记录逐字节一致。其中 50,898 次未返回候选，20,109 次返回原曲面，39,585 次返回降阶曲面。**两边均有 2,356 次候选未通过独立几何检查。**

## 对照分支

- [N_SrfReduceDegree](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/NL_SrfTool.cpp#L4908) 沿选定轴逐段拆分，按原顺序遍历控制线。还原接头时累计对应区间的残差，保留首个超限处的返回状态和当时的最大残差。相同节点的系数在控制线间共享。
- [N_BezSrfReduceDegree](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/NL_Bezier.cpp#L2696) 从两端反推低一次的控制点，奇偶次数分开处理。与曲线降阶共用[残差计算](../../../components/turbo-shape/solid/nurbs/reduction-rule.h)。
- [N_SrfMinMaxWeightPosVectors](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/NL_SrfNurb.cpp#L2188) 取最小权重和最大位置向量长度，按原版次序把输入公差换算为齐次预算。多项式曲面保留原公差。
- [N_SrfReduceDegreeToTol](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/NL_SrfTool.cpp#L5987) 从 U 开始交替尝试，某方向失败后仅继续另一方向。累计成功步骤的齐次残差，预算用尽仍允许零残差步骤。一次也未成功时复用输入句柄。

适用范围为两端夹紧、连续、正权重的一至十六次张量曲面，公差有限且非负。原始单次入口返回空句柄表示拒绝或失败。对照包含原始候选有无、单次残差、两轴次数、全部节点和齐次控制点，原版的隐含单位权重写为 1。未比较内部错误码、分配器、临时控制网和无效输入上的未定义行为。

## 独立检查

[测试脚本](smlib-tensor-reduction.py)和[双端驱动](../solid-elevation-compare.cc)分别检查原版一致性和几何性质。除临界组外，每张曲面各运行一次 U、V 和交替降阶。覆盖重复节点、常量网、平面、曲面、非单位权重、零预算和极短区间。检查降阶方向、节点重数和四角控制点，在原节点及每个非空区间中点组成的网格上独立求值，共比较 1,485,151 对位置。采样只能发现反例。

| 输入 | 调用 | 无候选 | 非正权重 | 采样超限 | 通过验收且降阶 |
| --- | ---: | ---: | ---: | ---: | ---: |
| [一至五次](results/release/smlib-tensor-reduction-modeling.json) | 12,288 | 5,834 | 224 | 33 | 3,183 |
| [扩大样本](results/release/smlib-tensor-reduction-extended.json) | 73,728 | 34,982 | 1,492 | 176 | 19,213 |
| [一至十六次混合](results/release/smlib-tensor-reduction-general.json) | 4,608 | 2,160 | 177 | 6 | 1,122 |
| [独立种子](results/release/smlib-tensor-reduction-holdout.json) | 4,608 | 2,152 | 177 | 4 | 1,131 |
| [极短区间](results/release/smlib-tensor-reduction-stress.json) | 3,072 | 1,674 | 36 | 31 | 508 |
| [公差临界](results/release/smlib-tensor-reduction-edges.json) | 12,288 | 4,096 | 0 | 0 | 0 |

250 次采样超限含 34 次零预算下的非零误差。对临界组的 4,096 张二次曲面，分别使用解析最大位移的前一浮点值、该值、后一浮点值。两端均拒绝第一档，接受后两档。所有单次残差都等于解析最大位移。

`ReduceDegreeOnceChecked` 和 `ReduceDegreeChecked` 使用[独立的位移上界](../../../components/turbo-shape/solid/nurbs/elevation-check.cc)，在原分区上对齐次数后验收最终候选。45,266 次返回结果，其中 25,157 次完成降阶，其余保持原状。验收拦截了全部已发现的异常，也保守拒绝了包括临界组 8,192 次在内的其他候选。通过时原始记录不变。位移合格无法保证裁剪、闭壳或无自交，见[使用说明](../../../components/turbo-shape/doc/solid/guide.md)。

## 性能

macOS arm64，Apple Clang 21，串行 Release。交替运行两端，去掉第一轮预热，取每批调用耗时中位数。包含失败和不变结果，排除输入准备、输出写入、析构及额外位移验收。每轮复核输出摘要。

| 输入 | 计时轮数 | 本地 ms | SMLib ms | 速度比 |
| --- | ---: | ---: | ---: | ---: |
| 一至五次，12,288 次调用 | 9 | 10.380 | 98.205 | 9.46× |
| 混合次数，4,608 次调用 | 5 | 77.900 | 292.173 | 3.75× |

临时存储仅保留下一段所需的控制点和每条线的滚动残差。首个控制多边形通过预算后再分配结果。串行、oneTBB 构建和 ASan 加 UBSan 重放六组输入的原始和附加验收结果。降阶内部按原序执行。macOS leaks 检查常用次数、极短区间、临界组的带验收入口，三次报告均为零泄漏，系统限制了受保护进程内存内容的可见性。

## 复现

按[构建说明](README.md)分别生成两端驱动。以下各组独立执行。脚本遇到原始记录差异或几何异常时保存报告并返回 1。当前只有临界组同时通过全部检查。

```sh
run_tensor_reduction() {
    local key="$1"
    shift
    python3 -B "$SUITE/smlib-tensor-reduction.py" "$OUT/elevation-serial" "$OUT/smlib-elevation" "$OUT/smlib-tensor-reduction-$key.json" "$@"
}
run_tensor_reduction edges --boundaries --count 4096
run_tensor_reduction modeling --modeling --count 4096 --runs 10 --seed 23267
run_tensor_reduction general --count 1536 --runs 6
run_tensor_reduction holdout --count 1536 --seed 81703
run_tensor_reduction stress --stress --count 1024 --seed 13147
run_tensor_reduction extended --modeling --count 24576 --seed 76391
```
