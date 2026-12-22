# 圆柱、圆锥与跨实体测距

[公开查询](../../../components/turbo-shape/solid/query/body-query.h)对应 SolidCraft [FacePicks](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/crates/kernel-api/src/picks.rs)。[拾取实现](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/crates/kernel-solidcore/src/topo.rs#L878)按用途区分原始轴和统一方向。查询快照缓存顶点和各边四分点包围盒的对角线长度，供多次拾取复用。

## 核对范围

| 查询 | [串行批次](results/release/round-picks.json) | [TBB 独立种子](results/release/round-picks-hold.json) | 验收 |
| --- | ---: | ---: | --- |
| EdgeMiddleOffset | 98,304 条边 | 24,576 条边 | 本地、SMLib 和 SolidCore 最近距离逐位一致，独立解析值误差为零 |
| CylinderEndAt | 16,384 个端点 | 4,096 个端点 | 本地选到的圆柱与 SolidCore 精确圆柱的轴向 Z、半径、两端高度和内外标记逐位一致 |
| ConeFace、SurfaceAxis、Detail::ConeAxis | 16,384 张面 | 4,096 张面 | SMLib 锥尖、正向轴和半角逐位一致。锥尖与解析值的最大距离为 1.365×10⁻¹² 以内，半角、半径、范围与内外标记合并误差为 2.573×10⁻¹² 以内 |

[生成器](round-pick-check.py)每轮构造一对长方体、一个圆柱和一个倾斜轴圆台。报告的 `bodies` 统计源实体，第二个长方体只作为距离目标。两批合计 30,720 个源实体。圆柱上下端使用同一条参考圆柱记录分别核对，不重复计作两次 Rust 求解。圆台的两个半圈面也共用同一条 SMLib 锥面记录。每个本地源实体检查闭合流形。脚本逐字段比较 IEEE 754 数据并保存摘要。位差异、几何超限和意外缺失都会导致非零退出。

[对照程序](../solid-round-compare.cc)用端点角标匹配两端十二条边。原版在边参数中点求值，逐面按 [SmApiFaceClosestPoint](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SM_API/src/SmApiQueries.cpp#L1242) 的参数调用 ShapePointSolve，取最小距离。[Rust 驱动](round-reference.rs)直接调用 edge_middle_nearest_distance。[修改前](results/release/round-picks-before.json)的第一批与 Rust 相比有 66 次位差异，最大 1.4211×10⁻¹⁴。该批尚未记录 SMLib 长方体距离。复测使用同一输入和 Rust 参考摘要，修复了预计算法向时先取倒数再乘引入的误差。当前本地查询只接受能解析投影到裁剪边界的目标面。遇到未解面会拒绝整次测量。

[锥轴计算](../../../components/turbo-shape/solid/datum/cone-axis.cc)按 [SmCone 构造和 GetApex](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/SmCone.cpp#L189) 经度数存储后再转回弧度。底半径 2、顶半径 1、高 4 的锥台，锥尖 Z 与原版同为 8.0000000000000018。比较程序独立调用 SurfaceAxis，检查其结果与 ConeFace 使用的轴一致。原版参考只覆盖锥尖、轴和角度。锥面裁剪范围及大端半径另按轴向距离解析验证。未标记的自由曲面暂不推断为锥面。

## 拾取语义和限制

- [圆边](../../../components/turbo-shape/solid/query/edge-circle.cc)先做原版有理圆识别，未识别的曲线再按 [circle_through](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/crates/kernel-solidcore/src/surface_kind.rs#L628) 检查 25 个位置、平面和累计扫角。采样回退用于拾取，不能证明整条空间曲线为圆。
- [显示拾取](../../../components/turbo-shape/solid/query/mesh-cylinder.cc)按三角形最近距离筛选，在容差范围内以圆柱径向偏差和轴向越界量重新排序。并列时优先圆柱，再按面号取首项。使用已经三角化的同一快照可以省去重复建网。原版显示网格和本地网格的细分与存储精度不同，尚未逐三角形对照。
- [本地测试](../solid-body-test.cc)另查倒置管孔、同心端点、远处拾取、共享圆边、内外法向、网格偏移、失效索引、缺失法线及同轴环形材料。环形探测调用现有 Boolean，超出其支持范围时返回空值。上述边界情况属于本地检查。
- 前 128 轮在串行、TBB 和 ASan 加 UBSan 下的报告逐字节一致。系统 leaks 对实体测试报告 0 字节泄漏，受 macOS 调试权限限制。上述检查不覆盖整个内核的内存行为。

## 复现

按[构建说明](README.md)准备两个版本的本地程序以及 Rust 参考程序。设置 SMLib 源目录和参考静态库路径后，在仓库根目录运行以下命令。

```sh
SUITE=benchmark/turbo-shape/solid
clang++ -std=c++20 -O3 -DNDEBUG -ffp-contract=off -DTS_REFERENCE_SMLIB \
    -I "$SMLIB/inc" "$SUITE/../solid-round-compare.cc" "$SMLIB_ARCHIVE" -o "$OUT/nv-round"
python3 "$SUITE/round-pick-check.py" "$OUT/round-serial" "$OUT/nv-round" \
    "$OUT/round-reference" "$OUT/round-picks.json" --seed 69353 --count 8192
python3 "$SUITE/round-pick-check.py" "$OUT/round-tbb" "$OUT/nv-round" \
    "$OUT/round-reference" "$OUT/round-picks-hold.json" --seed 29771 --count 2048
```
