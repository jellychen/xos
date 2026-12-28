# 钻孔延伸段的净空判断

[`HeldBody::FacesClearOfRunOn`](../../../components/turbo-shape/solid/held/run-on.cc) 判断每张边界面能否排除在指定的钻孔延伸段外。调用方提供起点、方向、半径、行程、裁剪盒、起始平面排除高度和安全余量。若要证明延伸段不含材料，还需另行确认上方存在实体外部的见证点。返回 `false` 也可能表示证据不足或输入无效。

## 如何比较

参考 [SolidCraft 2e34587e 的 cylinder_clear.rs](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/crates/kernel-solidcore/src/cylinder_clear.rs)。检索 NVIDIA SMLib 固定提交 `3fd5b954` 未找到直接对应的钻孔净空或逐面证明入口，本项不计入 SMLib 验收。

[构建脚本](proof-reference.py) 提取原版实体记录查询和辅助函数，跳过应用层的其他内核委派。原版驱动使用 Rust 的 `solidcore-ops`、`solidcore-record` 与 `cad_geom::Aabb3`，在进程内开启原库提供的全部修正。[测试输入](proof-body.py) 固定随机种子为 `0x2E34587E`，按 binary64 位模式传输浮点数。

- 同记录比较由 [C++ 驱动](../solid-proof-compare.cc) 导出查询实际读取的曲面、控制网、曲线、环、点和容差。[Rust 驱动](proof-reference.rs) 将它们装入原版 B-rep，再执行原查询。驱动仅用 UV 端点连线填充查询不读取的参数曲线。此模式不验证完整实体的序列化往返。
- 独立造型比较使用相同的尺寸与原点。Rust 先调用 `make_box`、`make_cylinder`、`make_cone`、`make_sphere` 和 `to_record`，C++ 用自己的构造器。此模式同时检验造型与查询。
- C++ 在每批查询前后检查闭合流形与快照地址。查询先尝试平面、圆柱轴线与有限轴向切片、球形包围体，再依据边界环或正权重有理控制网证明分离。查询自身不分配动态容器。未覆盖源库特有的过程曲面误差界及独立的曲面交线记录。

## 同记录实测

每种实体用 8 个尺寸或位置组合。两组共 216,672 个查询，布尔值逐项一致。其中 8,192 项被标记为非法输入，双方全部拒绝。

| 实体 | 原版与 C++ 一致为真 | 一致为假 | 差异 |
|---|---:|---:|---:|
| 长方体 | 18,989 | 7,987 | 0 |
| 圆柱 | 17,032 | 9,944 | 0 |
| 截锥 | 14,274 | 12,702 | 0 |
| 球 | 16,506 | 10,470 | 0 |
| 空心管 | 17,082 | 10,110 | 0 |
| 椭球 | 17,437 | 9,755 | 0 |
| 斜轴圆柱 | 16,434 | 10,758 | 0 |
| 带通孔凹棱柱 | 18,880 | 8,312 | 0 |

两组均测平行、斜交、反向、邻近 `1e-9` 的夹角、邻近 `2e-5` 的平面阈值和 16 个字段各自的 NaN、正负无穷。额外覆盖空批次、全零列、默认参数、反向盒、无限空盒、单点盒、负零、非正规数与最大有限数。空批次要求无输出。完整的串行、oneTBB 和 ASan 加 UBSan 构建均重新执行两组同记录和独立造型对照。三套构建的查询输出一致，同样保留 94 条独立造型差异。未见消毒器诊断，未单独检测泄漏或计时。

| 结果文件 | 行数 | SHA-256 |
|---|---:|---|
| 基础同记录 | 107,904 | `e9eecab2508772110f56186b70d5ac2d5e0f56f9f665662de40cc0ec4df7549e` |
| 扩展同记录 | 108,768 | `18599a297621aee64e4aff1f7cb31cc87c7e5c4bc692731613fc92508fce32fe` |
| 原版独立造型 | 107,904 | `6a89daa8342a9cb5fc895cbcb53eba8d4c4c69626dff4eb9ee1e84ddbba0739e` |

## 独立造型仍有 94 项差异

107,904 项中 107,810 项一致。长方体与球均一致。圆柱有 63 项原版为假而本地为真，另有 4 项相反。截锥对应为 21 项和 6 项。包含 15 项斜交样本，不能将全部差异归为阈值舍入。

半径 2、高 4、底面圆心在原点的圆柱可复现两种方向的差异。原版只有一个侧面，顶盖平面原点为 `(3.1112698372208096, -3.11126983722081, 3.9999999999999996)`，一条切向轴为 `(-1, 0, 2.1410351709324202e-16)`。本地 [圆柱构造器](../../../components/turbo-shape/solid/construct/cylinder.cc) 用两张半圆侧面，顶盖平面原点为 `(0, 0, 4)`，方向为坐标轴。原库沿用 SMLib 的圆盖构造过程，可核查 `SmBrep.cpp` 的 `CreatePlanarFaceWith3DCurves` 和 `SmSurface.cpp` 的 `CreatePlaneWith3DCurves`。同一圆盖的位置、方向、侧面分区和控制网包围盒均可能影响保守判定。查询始终使用实体实际保存的几何。

下表两例的起点均为 `(0, 0, 4)`，半径 0.5，行程 4，安全余量 `1e-5`。行号按生成器原始输入计，包含实体头行。

| 输入行 | 方向 | 排除高度 | 原版 | C++ |
|---:|---|---|---|---|
| 27,128 | `(0, 0, 1)` | `1.9999999999999998e-5` | 真 | 假 |
| 27,134 | `(1e-12, 0, 1)` | `2e-5` | 假 | 真 |

## 复现

在本目录执行。将 `SC` 指向含固定提交的 Git 仓库，将 `D` 指向该版本 `solidcore` 工作区编译 `solidcore-ops` 后的 `target/debug`。使用与原库相同的 rustc。令 `LOCAL` 指向将 [测试入口](../solid-proof-compare.cc) 链接到内核后的程序，`OUT` 指向临时目录。最后一条命令会列出独立造型差异并返回 1。

```sh
python3 -B proof-reference.py "$SC" "$D" "$OUT/ref"
python3 -B proof-body.py --native "$OUT/ref" --exporter "$LOCAL" --results "$OUT/shared.expected" --local "$LOCAL"
python3 -B proof-body.py --native "$OUT/ref" --exporter "$LOCAL" --extended --results "$OUT/extended.expected" --local "$LOCAL"
python3 -B proof-body.py --native "$OUT/ref" --results "$OUT/expected" --local "$LOCAL"
```

## 逐面证明仍待实现

[`rigor.rs`](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/crates/kernel-solidcore/src/rigor.rs#L138) 的 `prove` 先按未认证面筛选并转换面号，然后请求持有实体的内核或回到 [`prove_unchecked`](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/solidcore/crates/solidcore-ops/src/blend_definition.rs#L175)。未认证的过程圆角和偏置面需要依据原始定义重新计算误差界，特定焊缝端部返回未证明。本地实体缺少这些定义和认证状态，因此 `HeldBody::Prove` 仍待实现。当前未以空结果或调用方回调统计为已支持。
