# 曲线反转与直线构造

[实现](../../../components/turbo-shape/solid/curve/curve.cc)对照 NVIDIA USD BRep v1.0.1，固定提交 `3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5`。[测试适配器](../solid-curve-compare.cc)另行编译和链接原版。生产代码独立运行。

| 本地接口 | 原版和核对范围 |
| --- | --- |
| ReversedData、Reversed | [N_CrvReverse](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/NL_CrvNurb.cpp#L2430) 分配新曲线，倒序复制齐次控制点。前者保留原始数据，后者要求结果能构造基函数 |
| ReversedMetadata | 与原版就地反转的节点和权重对照。两个反转入口共享 [节点计算](../../../components/turbo-shape/solid/nurbs/reverse-knots.h)，遵循 [NI_ReverseKnots](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/inc/NLI_Math.h#L87) |
| Line | [N_CrvLineFrom2Pts](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/NL_CrvNurb.cpp#L4182) 直接保留两点，非有理标志统一写作单位权重 |
| LineFromVector | [N_CrvLineFromPtAndVector](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/NL_CrvNurb.cpp#L1883) 先计算位置与位移之和，再写入一次曲线 |

旧版取负参数。现在先求完整节点序列的首尾之和，反序遍历时直接交换端点值，其余节点用该和减去原值。非夹持输入也使用最外节点。这一选择与 [SolidCore 的负参数约定](curves.md)产生 4,096 处元数据差异，权重顺序不变。旧调用方需按新参数域取点。

## 原始数据和建模验收

[生成器](smlib-orientation.py)在每组输入上对照完整曲线、就地反转元数据、直线和位移两种构造。比较流中包含原始节点、权重和控制点。另核对次数、输出长度和拒绝状态。对每个可构造且未合并区间的结果独立用 Cox–de Boor 递推，选首、中、末非空区间的对应位置，把节点平移到各自区间起点以减少取样误差。距离除以原位置长度和 1 中的较大者，阈值 1e-10。这是抽样误差，不证明整个参数域或实体有效。

| 批次 | 输入 | 旧版反转差异 | 现版原始数据差异 | 不能构造曲线 | 建模反转通过 |
| --- | ---: | ---: | ---: | ---: | ---: |
| [常规](results/release/smlib-orientation-base.json) | 16,384 | 14,336 | 0 | 0 | 16,384 |
| [独立种子](results/release/smlib-orientation-holdout.json) | 65,536 | 57,344 | 0 | 0 | 65,536 |
| [极端](results/release/smlib-orientation-stress.json) | 8,192 | 8,192 | 0 | 4,096 | 1,024 |
| 合计 | 90,112 | 79,872 | 0 | 4,096 | 82,944 |

248,295 个采样位置的最大归一化误差为 1.33e-14 以内。原始数组里的无穷值也逐字节核对，不能直接作为曲线使用。4,096 组原始结果含非法节点重数或首尾求和溢出，`Reversed()` 抛出异常。建模用的 `ReversedChecked()` 返回空值，还拒绝 1,024 组区间合并和 2,048 组求值时会跳过端部支撑的输入。比较脚本对极端批次保留失败退出码。两端点重合的直线共 18,024 组，`LineChecked` 每次都拒绝，`Line` 和 SMLib 均保留原始数据。位移分支只覆盖有限坐标及有限和。

常规与极端批次在串行、oneTBB 和 ASan/UBSan 下得到相同摘要和逐组计数。macOS leaks 分别检查这两批中的原始、普通、建模入口，6 个进程均为 0 字节泄漏。独立种子只测串行。[弧长对照](smlib-lengths.md)保留了旧负参数域样本，也验证新单位域反向曲线的参数和取点。

## 路径和实体历史

[建模回归](../solid-test.cc)生成 1,024 个不同的三角形轮廓，分别拉伸到两个高度并提交。撤销一次后，在轮廓中插入零长边，再次拉伸和提交均应失败。测试检查当前壳仍是原对象，重做后仍指向第二次提交的壳。正向和反向的 `PathCurves` 都应拒绝插入零长边的轮廓，正常轮廓均保留三条边。

另用不同齐次权重表示同一点，核对一次折线和二次曲线均被拒绝，闭合整圆仍能进入路径。串行、oneTBB 和 ASan/UBSan 构建均通过以上回归。

## 复现

按[构建步骤](README.md#复现)生成两个二进制程序。可选参数 `--before` 需要带 orientation 测试入口的旧程序，仅用于核对修正前结果。最后一项发现上述无效数据时写出报告并返回 1。

```bash
run_orientation() {
    local name="$1"
    shift
    python3 -B "$SUITE/smlib-orientation.py" "$OUT/curve-serial" "$OUT/smlib-curves" "$OUT/smlib-orientation-$name.json" "$@"
}
run_orientation base
run_orientation holdout --count 65536 --seed 59167
run_orientation stress --stress --count 8192 --seed 8753
```
