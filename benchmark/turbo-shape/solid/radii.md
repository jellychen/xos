# 逐边半径倒圆

[公开接口](../../../components/turbo-shape/solid/held/held-kernel.h) · [对照程序](radii.py) · [首轮记录](results/release/radii.json) · [超时单例重测](results/release/radii-retry.json)

`HeldKernel::FilletRadii` 接受一组拾取点和半径。与 `FilletEach` 共用选边、倒圆及闭壳检查，不需要预先拆出两组新数组。每个点应靠近一条不同的边。下例适用于原点开始、边长为 20 的长方体。

```cpp
#include <solid/held/held-kernel.h>
#include <array>

using namespace XOS::TS::Solid;

auto RoundEdges(const HeldBody& body) {
    using Pick = std::pair<glm::dvec3, double>;
    const std::array edges{Pick{{20., 10., 20.}, 1.}, Pick{{20., 10., 0.}, 2.}};
    return HeldKernel::FilletRadii(body, edges);
}
```

按 [SolidCraft 的参数检查](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/crates/kernel-solidcore/src/checks.rs) 接受 1 至 1,000 个有限点，半径严格在 `(1e-6, 1e6)` 内。[原始调用](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/crates/kernel-solidcore/src/blend_corner.rs) 将配对拆分后进入逐边倒圆。重复、过远、非法、取消和无法构造的端点组合返回空值，保留原实体。两条不同半径的相邻直边在凸直角处可以交会，要求两条边的远端均未选中其他边。见[最新对照记录](mitres.md)。

## 首轮原版对照

以下记录保留新增双边交会前的结果。复跑当前代码时，`two_distinct` 组的结果会改变。

[参考进程](smlib-operations.cc)对每个长方体独立选边，调用 [SMLib 3fd5b954](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/SmFilletExecutive.cpp) 的 `SmFilletExecutive::DoFillet`，使用圆截面和固定半径。先检查 `IsManifoldSolid`，再用 `ComputePreciseProperties` 计算质量属性。本地检查 `Body::Check`、闭壳和正体积。两端都核对欧拉数、顶点数、边数及面数。这里未逐面比较修剪曲线、曲面控制网和有向面环。

种子为 711309，长宽高分别在 15 至 40 之间，半径在 0.5 至 3.875 之间。随机选角、轴向、边的顺序和半径。每类 2,000 组。面积与体积比较相对误差，重心比较各坐标绝对差，五个数都不超过 1e-9 才计入容差内。首轮按 32 个模型一组调用，遇到超时保留已完成的记录，对未完成的首个模型启动独立进程，超过 2 秒单列。对 62 个超时模型再各用 5 秒独立复测，5 个得到可测实体，57 个仍未完成。下表包含重测结果。

| 输入 | 五项在容差内 | 至少一项超差 | 原版有质量属性，本地拒绝 | 原版质量属性失败 | 原版超时 |
| --- | ---: | ---: | ---: | ---: | ---: |
| 单边 | 2,000 | 0 | 0 | 0 | 0 |
| 2 至 4 条平行边，各自半径 | 2,000 | 0 | 0 | 0 | 0 |
| 两条相接边，等半径 | 380 | 1,620 | 0 | 0 | 0 |
| 三条相接边，等半径 | 1,999 | 1 | 0 | 0 | 0 |
| 两条相接边，不同半径 | 0 | 0 | 2,000 | 0 | 0 |
| 三条相接边，不同半径 | 0 | 0 | 1,926 | 17 | 57 |
| 合计 | 6,379 | 1,621 | 3,926 | 17 | 57 |

双方都有测量结果的 8,000 组中，顶点、边和面数量相同。没有一组质量属性五项都逐位相同。等半径双边交会是误差最大的分组，面积和体积相对差上限分别为 6.82e-9 和 4.07e-8，重心单分量最大绝对差为 3.56e-7。与[独立截面积分](blends.py)相比，本地面积及体积相对差均小于 9e-16，重心最大分量误差小于 2.14e-14。独立公式只用于诊断，所有原版超差仍计入差异。原版超时和质量属性失败均不记作本地通过。

## 只检查建模与流形

[独立拓扑复测](results/release/radii-topology.json)使用同一批 12,000 个输入。原版在建模和 `IsManifoldSolid` 之后立即返回计数，跳过质量积分。本地的输入与输出摘要和首轮一致。这里按每次独立重试 2 秒统计，不能用这个结果补记质量属性通过。

- 8,000 组双方都完成的倒圆，顶点、边和面数量全部吻合。
- 2,000 组不等半径双边交会，原版均返回 12 点、18 边、8 面的流形实体。
- 2,000 组不等半径三边交会，原版有 1,551 个实体为 14 点、22 边、10 面，393 个实体为 13 点、21 边、10 面。两种拓扑都需要覆盖。另有 56 组超时。
- 这 56 个输入都属于 5 秒重测仍未获得质量属性的集合。因此仅优化质量积分无法处理所有超时。两次运行的时限和进程调度不同，不能仅据此判断内部哪个求解分支耗时。

## 回归与内存

串行和 TBB 构建分别调用点半径配对接口及旧的双数组接口，完整输出四份摘要相同。两种构建在 1,024 组配对上由 macOS `leaks` 检查，均报告零泄漏。

[全内核插桩记录](results/release/radii-sanitizers.json)覆盖 373 个实体内核和 6 个网格 I/O 编译单元。最初只对入口和测试程序插桩，与未插桩库混合链接时，在 `UnionAll` 的向量析构处出现容器越界报警。全部单元开启 ASan 和 UBSan 后，原始前置测试及 12,000 组倒圆均未复现，未禁用容器检查。统一关闭浮点乘加合并时，7,351 条记录的数值与发布版不同。只将 `solid/topo/patch-mass.cc` 的 `-ffp-contract` 改为 `on` 后再次执行，8,000 组输出和 4,000 组拒绝与发布版全部一致。这是诊断构建设置，产品编译选项未改变。

[混合编辑](results/release/corner-regression-mixed.json)和[选边遍历](results/release/corner-regression-subsets.json)使用 [operations.py](operations.py) 的 2,200 组组合输入及 4,095 种非空选边集合。本地两种构建的输出摘要均与[原有回归记录](results/release/operations.json)一致。重新直接运行 SMLib 的 1,600 组混合编辑中有 4 组定半径和 2 组定弦长倒圆超出原测试的 1e-7。部分布尔质量属性的末位与历史参考记录不同，未出现新的状态或拓扑计数差异。4,095 种倒角的 SMLib 摘要和连接关系复现成功。

## 复现

在本目录运行。`SM` 指向固定版本的 SMLib 源目录，`SMLIB` 指向其静态库，`OUT` 指向[本地构建输出](README.md)。

```sh
xcrun clang++ -std=c++20 -O3 -DNDEBUG -ffp-contract=off -DTS_REFERENCE_SMLIB \
    -isystem "$SM/inc" smlib-operations.cc "$SMLIB" -o "$TMPDIR/op-ref"
python3 -B radii.py "$TMPDIR/op-ref" "$OUT/operation-serial" "$OUT/operation-tbb" \
    "$TMPDIR/radii.json" --samples 12000
python3 -B radii.py "$TMPDIR/op-ref" "$OUT/operation-serial" "$OUT/operation-tbb" \
    "$TMPDIR/radii-retry.json" --retry-from "$TMPDIR/radii.json"
python3 -B radii.py "$TMPDIR/op-ref" "$OUT/operation-serial" "$OUT/operation-tbb" \
    "$TMPDIR/radii-topology.json" --samples 12000 --topology
```
