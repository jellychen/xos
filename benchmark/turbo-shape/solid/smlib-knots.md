# 曲线节点移除的 SMLib 对照

[生产实现](../../../components/turbo-shape/solid/nurbs/knot-removal.cc)与 [SMLib 驱动](../solid-knot-compare.cc)的 118,784 条原始记录逐位相同，包含原版计算失败和不做编辑的情况。**两边都出现了位移超限和受约束导数变化。** 用于建模时请对候选执行 [IsKnotRemovalWithin](../../../components/turbo-shape/solid/nurbs/elevation-check.cc)，再检查编辑后的实体。调用示例见[开发指南](../../../components/turbo-shape/doc/solid/guide.md)。

## 算法和边界

- [N_CrvRemoveKnotMaxErr](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/NL_CrvTool.cpp#L2174) 和 [N_CrvRemoveKnot](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/NL_CrvTool.cpp#L1752) 从两端做逆插入。单节点模式保留多次移除的轮次偏移、左右合并权重、基函数最大值和最后一次压缩。原接口要求提供内节点下标和重数，残差查询的两端驱动对端点和不存在的节点都输出负一，跳过无效下标调用。
- [N_CrvRemoveKnots](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/NL_CrvTool.cpp#L2295) 每轮选择最靠左的最小残差，逐个非空区间累计误差，再检查重建权重。保留被阻止的候选和局部更新范围。全局移除和单节点移除使用各自的合并系数与公差判断。
- [N_CrvRemoveKnotsParams](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/NL_CrvTool.cpp#L2767) 使用开区间判断约束的支撑范围。仅对照程序在编译原版 NL_CrvTool.cpp 时启用 `NLIB_UNUSED=1`。生产库不链接 SMLib。
- [有理公差](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/NL_CrvNurb.cpp#L1480) 按原版返回时清零的最大半径计算，等效为公差乘最小权重。[基函数极值](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/NL_BasisBasic.cpp#L1751)沿用[降阶](smlib-reduction.md)的搜索、失败回退与停止条件。临时控制点放在栈上，低次基函数使用固定行长，避免分配完整的导数表。
- `RemoveSmoothJoints` 是组合调用。对原始满重数内节点按顺序逐个尝试移除一份，每次使用完整公差，直至不再移除。参考程序在复制的曲线上反复调用原版 `N_CrvRemoveKnot`。SMLib 没有对应的同名高层入口。

## 逐项结果

测试范围为一至十六次、连续、两端夹紧、正权的曲线，包含单位权重、重复内节点、零公差、常量控制网、非单位参数域和极短区间。多项式的无权标记还原为 1。两端按二进制比较残差、返回状态、指定节点移除次数、次数、全部节点和齐次控制点。空值代表失败，不比较库内部的错误码或分配行为。

| 输入 | 原始记录 | 逐位差异 | 非预期无结果 | 采样位移超限 | 受约束导数变化的调用 |
| --- | ---: | ---: | ---: | ---: | ---: |
| [常用次数](results/release/smlib-knots-modeling.json) | 16,384 | 0 | 0 | 1 | 98 |
| [混合次数](results/release/smlib-knots-general.json) | 16,384 | 0 | 0 | 2 | 41 |
| [独立种子](results/release/smlib-knots-holdout.json) | 16,384 | 0 | 2 | 2 | 30 |
| [短区间](results/release/smlib-knots-stress.json) | 16,384 | 0 | 635 | 1 | 23 |
| [公差临界](results/release/smlib-knots-edges.json) | 36,864 | 0 | 0 | 0 | 0 |
| [常规接头](results/release/smlib-knots-regular.json) | 8,192 | 0 | 0 | 34 | 0 |
| [非均匀接头](results/release/smlib-knots-irregular.json) | 8,192 | 0 | 0 | 30 | 0 |
| 合计 | 118,784 | 0 | 637 | 70 | 192 |

16,384 条为残差查询。指定节点、全局和约束移除各 28,672 条，接头组合 16,384 条。指定端点的 1,064 次预期拒绝单列。全局移除和约束移除分别有 396 次和 241 次非预期无结果。多次移除可以累积误差，例如常规接头 7636 号的每次公差为 0.01，最终采样偏差约 0.02461。

[独立检查](smlib-knots.py)在每个原区间的起点、四分点、中点、四分之三点、末端及指定参数重新求值，合计 600,765 个样点。对发生变化的候选，13,008 个位置约束没有超出相对尺度 1e-10，5,195 个导数约束有 233 个超出 1e-8，其中 165 个在端点。尺度取原值的模与 1 中较大者。独立导数由齐次差分样条和商法则计算。有限采样可能漏掉区间内的峰值。

`IsKnotRemovalWithin` 要求次数和域不变、节点为原节点的子集、权重为正，并按约束逐点比较位置和两侧一阶导数。位移按原区间估计上界。100,699 个返回曲线的候选通过 73,486 个，其中 16,430 个实际移除了节点。未放行已发现的超限或导数变化。临界集用一次折线的已知高度及相邻浮点数作为公差，原始算法在相等和略大时均移除，较小时保留。额外检查无法证明全部 24,576 个临界移除合格，均返回假。它不修改原始计算，也不验证实体闭合或自交。

### 直接核对基函数

[常用次数](results/release/smlib-extrema-modeling.json)、[混合次数](results/release/smlib-extrema-general.json)、[独立种子](results/release/smlib-extrema-holdout.json)和[短区间](results/release/smlib-extrema-stress.json)另对每个基函数调用 [N_BasisFindGlobalMax](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/NL_BasisBasic.cpp#L1751) 和 [N_BasisFindAllSpanMaxima](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/NL_BasisBasic.cpp#L1936)，包括移除时未被选中的支撑区间。16,384 个节点向量、413,276 个基函数、4,538,624 对区间上下界逐位相同。分段求值有 11,896 次原版失败，按移除算法使用零到一的回退区间，同时比较失败标记。全局峰值只比较回退后的值，两个入口均不输出峰值位置。浮点步长小到扫描无法前进时本地结束搜索，原版可能停滞，该情形不在本批内。

### 旧接口的差异

[WithoutSmoothJoints](../../../components/turbo-shape/solid/curve/joints.cc) 与原始移除共用逆插入计算，仍对整条曲线限制累计位移并返回上界。与逐次调用对比，[改动前常规集](results/release/smlib-knots-old-regular.json)有 78 次差异，[改动前非均匀集](results/release/smlib-knots-old-irregular.json)有 80 次差异。改动后两批差异数仍为 78 和 80。把保护路径的 16,384 条曲线按旧驱动格式重新编码，两个 SHA-256 均与改动前完全一致，见两份接头报告的 `guarded_joints`。保护路径未发现采样超限。它和组合入口分开统计。

## 性能与回归

macOS arm64，Apple Clang 21，串行 Release。两端交替运行，去掉首轮后取整批调用时间的中位数。包含结果构造，排除输入准备、输出序列化、析构和额外验收。每轮核对输出摘要。

| 输入 | 计时轮数 | 本地 ms | SMLib ms | 耗时比 |
| --- | ---: | ---: | ---: | ---: |
| 一至五次混合，含残差查询 | 11 | 12.754 | 127.898 | 10.03× |
| 一至十六次混合，含残差查询 | 5 | 194.421 | 733.889 | 3.77× |
| 常规接头组合 | 5 | 17.071 | 134.261 | 7.86× |

串行、oneTBB、ASan 与 UBSan 构建重放七批移除和八批降阶，原始与附加检查记录均一致。macOS leaks 在常规接头、短区间和常用次数三次运行均报告零泄漏，受限进程的内存内容可见性有限。两批 [SolidCore 回归](joints.md)合计 98,304 条，报告与此前相同，包括非均匀集已有的两处升阶采样误差。

## 复现

按[构建说明](README.md)生成两个程序。以下命令各自运行，脚本保留严格判据并在写完报告后对位型、几何、约束或非预期状态异常返回 1。七组移除中只有临界集满足全部判据。另四组基函数直接对照均通过。

```sh
run_knots() {
    local name="$1"
    shift
    python3 -B "$SUITE/smlib-knots.py" "$OUT/knot-serial" "$OUT/smlib-knots" "$OUT/smlib-knots-$name.json" "$@"
}
run_knots modeling --modeling --seed 21313 --runs 12
run_knots general --runs 6
run_knots regular --joints regular --seed 549133 --runs 6
run_knots irregular --joints irregular --seed 928714
run_knots stress --stress --seed 82919
run_knots holdout --seed 38111
run_knots edges
```
