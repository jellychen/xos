# 空间曲线投影与拾取切分

[公开接口](../../../components/turbo-shape/solid/curve/planar-projection.h)对应 [SolidCore 投影接口](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/crates/kernel-api/src/projection.rs)中的 8 项。按 [样条投影](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/solidcore/crates/solidcore-ops/src/spline_projection.rs)及[投影分类](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/solidcore/crates/solidcore-ops/src/conic_projection.rs)对照。底层沿用 SMLib 的曲线导数求值顺序与节点删除实现。当前对照程序直接运行 SolidCore，未将这些结果计入 [NVIDIA 原生函数逐位对照](smlib.md)。

| 本地入口 | 检查重点 |
| --- | --- |
| `ClassifyPieces`、`ClassifyPiecesWithin` | 显式节点和权重、隐式三次曲线、节点合并、控制点上限、投影退化成点或直线、相邻线段合并 |
| `ProjectCurve`、`ProjectCurveWithin` | 原生参数裁剪、反向遍历、端点见证、直线和圆弧判定、样条回退、局部工作量和共享控制点预算 |
| `ProjectedPart` | 递增区间的投影和分类，区分无法求得投影与拒绝分类 |
| `ProjectedEdge`、`ProjectedEdgeWithin` | 实体边方向、边自身容差、正投影和斜投影、超出范围的边号 |
| `SplitSplineAt` | 先匹配已有节点，再在每跨采样和迭代。忽略端点与重复拾取，按参数升序切分 |

## 验证

[生成器](drawings.py)固定种子 752347。12,500 轮各执行 8 次查询，另测 24 次大控制网边界，共 100,024 次。覆盖 1 至 6 次样条、重复节点、显式单位权重、非单位正权重、错误长度和负权重、反向区间、偏移的端点、预算不足及刚好足够。大网使用 4,096、4,097、9,500、9,501 个控制点。几何输入会在不同调用间复用。

[本地程序](../solid-drawing-compare.cc)构造盒体、圆柱和圆台，验证闭合流形后导出查询边的有向端点、容差、节点和齐次极点。[Rust 程序](drawing-reference.rs)按这些数据构建单边记录，以免两个内核的边编号差异干扰查询。此项未验证跨内核实体拓扑或编号对应。投影不改写实体，盒体另测操作前后体积和有效性。

[对照结果](results/release/drawings.json)逐行比较返回状态、剩余工作量、图元类型、顺序、次数、坐标、节点和权重。共 2,891,867 个数值字段，按 binary64 包括零的符号逐位比较，无差异。原版和本地共同拒绝或返回空集的次数单列在记录中。首次 2,104 次探索有 182 次结果不同，随后核对了节点插入顺序、导数求值和坐标变换。斜圆弧的末位差异来自角度归约。另取 −4π 到 4π 的 100,001 个角及其左右相邻浮点值，与 Rust libm 0.2.16 比较，修复了 ±9π/4 附近的两个差异。驱动保留两例回归。

独立检查使用 de Boor 算法在源样条和返回样条上求值，核对每段起点、中点和终点及区间连续性。原始投影返回直线或圆弧时，每条取 9 点检查有向端点和到有限图元的距离。

| 检查对象 | 位置数 | 最大绝对误差（模型单位） |
| --- | ---: | ---: |
| 切分样条 | 116,232 | 1.14e-12 |
| 投影样条 | 51,021 | 9.26e-13 |
| 直线 | 17,442 | 3.98e-15 |
| 圆弧 | 17,316 | 2.28e-13 |

串行、TBB 结果一致。Clang 21 的 ASan 和 UBSan 覆盖投影相关实现、角度求值和比较驱动，链接的其余内核使用普通静态库。串行程序回放全部查询后，macOS `leaks` 在退出时报告 0 字节泄漏。这些接口不会自动开启额外线程。

## 性能

[计时记录](results/release/drawings-time.json)来自同机 macOS arm64 Release。混合测试取前 256 轮共 2,048 次调用，各入口单测取相同的 256 个输入。两程序交替执行五次，报告耗时中位数。计时包括调用和返回结果构造，排除进程启动、解析、构建实体和输出。每轮复核结果。单项耗时很短，计时器开销和系统负载会影响比值。

| 调用 | SolidCore（ms） | C++ 串行（ms） | 原版耗时 / 本地耗时 |
| --- | ---: | ---: | ---: |
| 混合 | 14.9001 | 3.8553 | 3.86× |
| classify_pieces | 1.8507 | 0.2875 | 6.44× |
| classify_pieces_within | 1.1141 | 0.2432 | 4.58× |
| project_curve | 1.0065 | 0.1654 | 6.08× |
| project_curve_within | 1.0030 | 0.1730 | 5.80× |
| projected_edge | 0.7385 | 0.2215 | 3.33× |
| projected_edge_within | 0.7725 | 0.2080 | 3.71× |
| projected_part | 2.9734 | 0.5446 | 5.46× |
| split_spline_at | 6.4265 | 2.1543 | 2.98× |

## 范围与复现

三维样条受本地 `Basis` 最高 16 次的限制。显式样条分类最高 9 次。保留实体目前由直线和样条边进入该路径，未覆盖任意外部曲线标签、通用消隐或全部高次与极端权重。样本通过不能保证全部输入等价。

按[构建说明](README.md#复现)准备参考和本地程序。可重复指定 `--replay` 检查带消毒器的构建。

```sh
python3 "$SUITE/drawings.py" --native "$OUT/drawing-serial" --rust "$OUT/drawing-reference" \
    --replay "$OUT/drawing-tbb" --out "$OUT/drawings.json" --timings "$OUT/drawings-time.json"
```
