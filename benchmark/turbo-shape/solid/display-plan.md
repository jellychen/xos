# HeldBody 的视口三角化计划

[`HeldBody::DisplayPlan(chord, angle)`](../../../components/turbo-shape/solid/held/display-plan.cc) 返回共享只读 [`TessPlan`](../../../components/turbo-shape/solid/tessellation/tess-plan.h)。每张面保留自己的曲面和真实双精度参数。三角形使用面内索引，`fixed_` 定义边界前缀的共享世界坐标。着色器可读取平面坐标架或按 U 方向连续保存的齐次控制点、节点向量和次数。法向按 `flip_` 翻转，三角形已朝外。CPU 可用 `Node(face, node)` 单点求值，或用 `Evaluate()` 取得连续位置、单位法向、全局三角形及原面号。原实体释放后计划仍保有曲面。

```cpp
const auto plan = body.DisplayPlan(0.02, 0.25);
if (plan) {
    const auto mesh = plan->Evaluate();
    // Read mesh->positions_, mesh->normals_, mesh->triangles_ and mesh->triangle_faces_.
}
```

## 对照边界

- 固定版本 [SolidCraft 2e34587e 的 held.rs](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/crates/kernel-api/src/held.rs#L580) 允许内核不提供计划。实际对照使用 [solidcore-tess::plan](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/solidcore/crates/solidcore-tess/src/mesher/mod.rs#L268) 和 [cad-mesh 的 DisplayPlan](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/solidcore/crates/cad-mesh/src/plan.rs)。按原版测试，传入体尺寸 0，保留调用方弦差，不额外按设计包围盒夹限。
- 遍历 NVIDIA SMLib 固定提交 `3fd5b954` 的 `SmTess.cpp` 和 `NL_Tessellate.cpp`，未找到等价的可延迟求值数据接口。对重合的张量点和偏导功能，[独立程序](display-smlib.cc) 直接调用 `N_SrfEvalPt` 和 `N_SrfDerivs`，两方向均选 `NL_LEFT`。位置和一阶偏导在原库中有不同的运算顺序，本地按这两个路径分别计算。
- [边采样](../../../components/turbo-shape/solid/tessellation/display-edges.cc) 按 9×9 曲率探点估计面尺寸，取邻面中较小值。直线等分，曲线在四分点、中点和四分之三处检查弦差，超过四分之一圈、转角或边长限制时二分。角度下限为一度，偏差不超过弦差千分之一时放宽角度。无效弦差按原版使用 0.05，无效角度关闭角度限制。
- [面网格](../../../components/turbo-shape/solid/tessellation/display-grid.cc) 使用 `TrimPoint` 读取有向边在各面上的 UV。从原始参数矩形的四边向内部网格逐条连接，球与仿射球保留同一条子午线两侧的参数及两个极点。[弦差修正](../../../components/turbo-shape/solid/tessellation/display-sag.cc) 检查内边中点、三角形重心，按最长边传播进行共边二分并限制对角线翻转。平面直接调用现有的 `TriangulatePlanar`。
- 当前覆盖平面和带孔平面、矩形参数张量及双极点球面。未覆盖任意裁剪曲面、带孔曲面、独立解析旋转面、复杂高阶极点与原版所有补片策略。超过预算、缺面、法向不确定、接缝不符、三角形退化、焊接后顶点扇区不闭合或存在几何接触时不发布计划。调用方可选择已有的 CPU 三角化路径。未将归一化显示纹理坐标当作曲面参数。

## 验证方法

[生成器和校验器](display-plan.py) 为长方体、圆柱、截锥、球、空心管、倾斜圆柱、反射椭球及带孔凹棱柱生成四批数据。每批每类 8 个平移、弦差及角度组合，包含 NaN、无穷、负值和零角度。空输入必须无输出。

1. [本地入口](../solid-display-compare.cc) 逐点检查原始曲面抬升、边界前缀、边的面号、快照身份、闭合流形和索引边界，并在销毁原实体后读取计划。
2. 同一份边、面、UV、固定点和控制网交给 [原版 Rust 驱动](display-reference.rs) 的 `TessPlan::evaluate_data`。逐项比较坐标、法向、面号、三角形和边。另将每个张量节点交给 NVIDIA 原库，用相同的输入位模式比较点和两个一阶偏导，并回查实际输出顶点。
3. 两边独立构造长方体、圆柱、截锥和球，同尺寸、同原点、同容差分别规划。检查每条焊接边恰好有两个反向使用，每段原始折线接入网格，三角形法向朝外、体积为正。体积误差上限沿用原版 `1.5 × 表面积 × 弦差 + 1e-9`。对圆柱、截锥、球和椭球，另在每个三角形的边中点和重心计算到解析曲面的距离。椭球采用正交投影，抽样结果不能证明连续面上所有位置均满足上限。

## 四批实测

共 256 个计划，86,734 个面内节点，含 26,796 个共享边界位置和 59,938 个内部位置。生成 144,496 个三角形，2,368 条原始边折线。所有计划均通过闭合性、方向、顶点与面号以及体积检查。

| 检查 | 结果 |
|---|---|
| NVIDIA 原始张量点和两组一阶偏导 | 74,502 个节点的 670,518 个 binary64 分量逐位相同 |
| 内核实际 CPU 内部顶点与 NVIDIA 原始取点 | 59,938 / 59,938 逐位相同，最大位置差 0 |
| 同计划经 Rust 求值后的三角形、面号、边折线和边面对应 | 256 份逐字节相同 |
| 同计划经 Rust 求值后的位置和法向 | 8,059 个节点六分量逐位相同，其余在阈值内。最大位置差 7.32411e-15，最大法向差 7.16966e-15 |
| 边中点及重心的最大曲面距离除以弦差 | 圆柱 0.939936，截锥 0.912944，球 0.964934，空心管 0.939936，斜轴圆柱 0.939936，反射椭球 0.999486 |

先前的内部点直接取自导数求值结果，其中 7,102 个与 SMLib 专用取点过程逐位一致，最大差 7.17449e-15。改为使用单独的曲面取点调用后，全部内部点通过逐位比较。边界位置继续沿用共享边，不按面重新取点。

独立造型的 128 个原版计划也通过闭合、方向、体积和曲面采样检查。32 份长方体的计数相同。其余 96 份的顶点数或拓扑计数有差别。128 份独立造型的完整输出都未达到逐字节相同。示例使用原点、尺寸参数 `(2, 3, 4)`、弦差 `0.05`、无角度限制。每格按原版 / 本地排列。

| 形体 | 面数 | 顶点数 | 三角形数 | 原始边数 | 近似体积 |
|---|---:|---:|---:|---:|---:|
| 长方体 | 6 / 6 | 24 / 24 | 12 / 12 | 12 / 12 | 24 / 24 |
| 圆柱 | 3 / 4 | 119 / 122 | 160 / 156 | 3 / 6 | 48.977412 / 48.977412 |
| 截锥 | 3 / 4 | 174 / 168 | 240 / 220 | 3 / 6 | 78.966410 / 78.966410 |
| 球 | 1 / 1 | 219 / 217 | 416 / 416 | 1 / 1 | 32.489057 / 32.489057 |

本地圆柱和截锥的侧面为两张半圆参数片，原版为整圈。球的经线和极点处节点重复方式也有区别。不能从同计划求值的比较推出两边的规划结果完全一样。

串行优化版和 ASan / UBSan 全插桩内核都完成四批，结果流 SHA-256 均为 `f6c97f8f7640a88f2cac64179743798fb5ea121bbbc2ec4f92b0998a4c3bc129`。初次混合插桩时，未插桩的 `PrepareLoops` 写入已由插桩版 `vector::reserve` 标记的区间，ASan 在读取第一个 UV 时报告容器越界。统一改用插桩内核复测后没有诊断，未关闭容器检查。本轮没有单独测量泄漏或速度。

## 复测

在本目录执行。令 `D` 指向同一版本的 `solidcore` 工作区执行 `cargo build -p solidcore-ops -p solidcore-tess` 后的 `target/debug`，`NV` 指向固定 SMLib 的 `source/SMLib`，`LIB` 指向相应的静态库。将 [比较入口](../solid-display-compare.cc) 按内核相同编译配置链接到内核，令 `LOCAL` 指向生成文件，`OUT` 指向临时目录。需要原版与本地逐份计数时使用 `--details`。

```sh
rustc --edition=2024 -L dependency="$D/deps" \
  --extern solidcore_ops="$D/libsolidcore_ops.rlib" \
  --extern solidcore_record="$D/libsolidcore_record.rlib" \
  --extern solidcore_tess="$D/libsolidcore_tess.rlib" \
  --extern cad_mesh="$D/libcad_mesh.rlib" \
  --extern solidcore="$(echo "$D"/deps/libsolidcore-*.rlib)" \
  display-reference.rs -o "$OUT/display-ref"
clang++ -std=c++20 -O3 -DNDEBUG -ffp-contract=off -I "$NV/inc" -w \
  display-smlib.cc "$LIB" -o "$OUT/display-smlib"
python3 -B display-plan.py "$LOCAL" "$OUT/display-ref" "$OUT/display-smlib" --batches 4
```
