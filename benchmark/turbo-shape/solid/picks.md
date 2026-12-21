# 保存选点与拉伸终点

`BodyQuery` 持有实体快照。保存的面号、边号只在指定快照上验证。相邻面上的点即使更近，也不会替换传入的编号。第三个参数为记录容差，缺省按 [SolidCore 记录转换](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/solidcore/crates/solidcore-convert/src/brep/record.rs#L589)取默认模型容差的两倍，即 0.00002，显式传零仍会采用零。首次查询缓存实体包围盒对角线，后续读取复用结果。

## 参考行为

- [SolidCore 拾取](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/solidcore/crates/solidcore-ops/src/pick.rs)的保存位置允许误差为模型对角线的千分之一、0.001 个模型单位和记录容差三者中的最大值。按编号检查裁剪面或有界边。当前面域支持多边形、完整旋转壁及其端面。
- 拉伸终点排除周期缝，取最小距离，按记录容差与对角线合并近邻。相距不足最近距离四倍且引入其他面的竞争边会使结果退回原面。用[扫掠方向规则](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/solidcore/crates/solidcore-kernel/src/eval/sweep_along.rs)排除平行面。多个候选面检查覆盖情况和半度相切条件。
- [NVIDIA 相切判断](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/SmEdgeuse.cpp#L554)依次在参数区间的 0.34、0.78、0.55、0.12、0.93 处检查副法向量方向和双侧法向投影。内核通过当前边的空间曲线和相邻面求导。一般曲边的参数修剪、奇点、容差和误差证明仍需核对。批量接口保存输入顺序，单项无法求值时保留空值。
- `Body::FaceEdgeIndices` 按 [brep_values.rs](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/crates/kernel-api/src/brep_values.rs#L55)返回升序去重的边号。越界时返回空表。`Body::FaceEdges` 保留原来的有向环序。

## 跨内核重放

相同的长方体在两个内核中的边编号不同。原版按记录顺序合并临近边，遇到属于其他面的竞争边可提前退出。因此相同边集的不同排列可能改变终点。`PickEdgeEnd` 第五个参数可以传入按源记录顺序排列的本地边号。非空时必须是全排列，重复、越界或缺项均返回空值。省略时按本地边号遍历。

```cpp
const auto pick = query.PickEdgeEnd(point, direction, radius, recordTolerance, edgeOrder);
```

[最初的对照](results/release/picks-initial.json)中，记录容差使用零且两侧采用各自的边序，拉伸终点有 257 处差异。改用原版默认记录容差后有 61 处。使用原记录的边序后为零。脚本从原版独立读取边的端点掩码，再由本地程序映射为本地边号，不传递参考判断结果。

## 测试结果

[完整报告](results/release/picks.json)使用种子 5283，记录了输入及三个程序的结果摘要。长方体长宽高固定为 1 比 2 比 3，改变尺寸和采样位置。10 万次拾取来自 1,000 个长方体，每个 100 次。逐项比较离散结果，未比较投影坐标或曲线参数的原始浮点位。

| 项目 | 样本数 | 对照 | 不同结果 |
| --- | ---: | --- | ---: |
| 指定面的命中 | 600,000 | NVIDIA、SolidCore、解析距离 | 0 |
| 指定边的命中 | 1,200,000 | NVIDIA、SolidCore、解析距离 | 0 |
| 拉伸终点，按原记录顺序 | 100,000 | SolidCore | 0 |
| 拉伸终点，双方各自的边序 | 100,000 | SolidCore | 61 |
| 长方体棱边相切 | 12,000 | NVIDIA | 0 |
| 4,096 个圆台的上下边缘 | 8,192 | NVIDIA、解析角度 | 0 |

原记录顺序下，78,069 个点沿用原面，15,336 个点选中一个终止面，6,595 个点保留点击高度。圆台中 2,050 个上缘通过相切测试。圆台的分片边逐片检查，同一圈只有全部一致才能计入结果。

## 测试范围

[三方驱动](pick-check.py)使用各自原生实体，通过八个角点的位掩码识别每一条边和每一个面。先核对编号映射，再比较六个面的命中位、十二条边的命中位与拉伸终点。原版 [SmFace::Point3DClassify](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/SmFace.cpp#L12897) 和 [SmEdge::ClosestPoint](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/SmEdge.cpp#L432)只用于外部对照。原版没有对应的拉伸终点策略，该项直接对照 [Rust 调用](pick-reference.rs)。

独立检查直接按长方体边、面的坐标区间计算距离。圆台的下半径为 2，上半径为 1，侧壁与顶面的法向夹角为高度的反正切，底面为钝角。测试分别取顶面夹角的 0.999 倍和 1.001 倍作为阈值。

[本地回归](../solid-body-test.cc)另查通孔内外、内环边、空心圆柱的分片缝、相切批次的重复编号、记录容差、编辑撤销、重做和非法输入。这些用例没有计入跨内核比对。

## 构建与诊断

串行 Release、TBB Release 和串行 ASan 加 UBSan 分别重放相同长方体输入，包含原记录顺序和本地顺序两种结果，原始输出的 SHA-256 均为 `57760e71837f1e56b16b6bb9d61d378b2eca5b1fb702fa8bced28dc049ab944c`。未报告内存或未定义行为错误。macOS `leaks` 对串行实体回归进程报告 0 字节泄漏，同时提示受系统安全限制，只能显示或保存只读内存的内容。以上结果只覆盖这些测试路径。

## 复现

按[构建说明](README.md)生成原版 Rust 程序和本地串行或 TBB 程序。用相同的 USD BRep 构建目录设置 `SMLIB` 和 `SMLIB_ARCHIVE`。以下命令在仓库根目录执行，Python 需要 3.10 以上版本。

```sh
SUITE=benchmark/turbo-shape/solid
clang++ -std=c++20 -O3 -DNDEBUG -ffp-contract=off -DTS_REFERENCE_SMLIB \
    -I "$SMLIB/inc" "$SUITE/../solid-pick-compare.cc" "$SMLIB_ARCHIVE" -o "$OUT/nv-pick"
python3 "$SUITE/pick-check.py" "$OUT/pick-serial" "$OUT/nv-pick" \
    "$OUT/pick-reference" "$OUT/picks.json"
```
