# 持有实体与原生记录交换

[HeldKernel](../../../components/turbo-shape/solid/held/held-kernel.h) 接收建模参数或已有实体，[HeldBody](../../../components/turbo-shape/solid/held/held-body.h) 保留经过完整检查的不可变快照。复制句柄共享几何。访问底层数据用 `Native()`，通过 `AsAny()` 可传递有类型的句柄。

参考 [SolidCraft held 接口](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/crates/kernel-api/src/held.rs)、[原生适配器](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/crates/kernel-solidcore/src/loopback.rs) 和 [拉伸与旋转](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/crates/kernel-solidcore/src/build.rs)。[SmTol.cpp](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/SmTol.cpp) 的默认三维相交容差为区域容差的两倍。另行核对 [SolidCore 记录容差](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/solidcore/crates/solidcore-convert/src/brep/record.rs)。本批属于 SolidCore 部分接口对应，未增加直接对照 NVIDIA 二进制的计数。

## 已接入范围

| 入口 | 处理内容及边界 |
| --- | --- |
| `Backend`、`AsAny` | 内核和句柄共享标识。通过 C++ 类型擦除取回同一个几何快照 |
| `Export`、`Import` | 独立拓扑表及顶点容差，共享只读曲面和曲线。检查拓扑和几何后复用验收流程重建的候选实体，核对每一条有向半边，输出本地面号和边号映射 |
| `GeometryBytes` | 按逻辑载荷计算顶点、平面、参数、支撑曲面、曲线、节点、控制点、映射和拟合轨道。每份记录独立计费，不含拓扑、共享指针控制块、预留容量及渲染缓存 |
| `VertexTolerance`、`Check` | 采用原生默认值 2e-5，或保留逐顶点导入值。相交容差上限 1，半值必须大于 0。指定面号时先检查编号再全体验收 |
| `Extrude`、`Revolve` | 多区域批量构造，结果保持输入顺序，整批成功后才返回。拉伸按两端高度排序，拒绝低于 1e-6 的高度。旋转吸附距离轴小于 1e-4 的多边形顶点，合并轴上连续同向线段，以最远点判定正角方向，拒绝跨轴截面 |
| `ExtrudeMaterial`、`ExtrudeTapered` | 共面多边形并集及多连通体，带直脚的斜壁拉伸 |
| `ExtrudeCurves`、`RevolveCurves`、`Ball` | 闭合空间曲线的封盖扫掠和旋转，带自然接缝的放置球体 |
| `Loft`、`LoftRegions`、`LoftToPoint`、`LoftToPointTangent` | 匹配截面、对应孔环、尖点及相切尖点，未支持全部引导轨道 |
| `Sweep`、`SweepPoints`、`SweepHelix`、`MirrorSymmetric` | 已有曲线路径、采样路径、分离螺圈和镜像查询的持有实体入口 |

原生记录限进程内单个闭合实体，不包括持久化字节流、跨内核文件格式、建模历史或开放片体。构造接口承接已有底层算法和限制，未覆盖一般自由曲线的侧面合并规则、任意放置或所有装配情况。

## 验收结果

[本地驱动](../solid-held-compare.cc) 对每个构造入口单独做解析体积或预期结果检查，覆盖反转轴向、正负角、轴上多点、对称、孔、合并及分离岛。另测失效批次、重排边号、修改独立容差、错配的对边、非有限坐标、重合顶点、缺失支撑面，逐个破坏盒体 24 个有向使用记录的 5 个索引。要求拒绝非法数据，原实体仍可通过检查。

[参考程序](held-reference.rs) 运行原始 SolidCore 的 `to_record`、`from_record(false)` 和再次导出。[测试脚本](held.py) 固定种子 672875，2,048 组参数各构造盒体、圆柱、圆台、球体、矩形拉伸和带孔拉伸。两边按同一批参数分别构造和重建。在本地还核对原记录及重建后的闭合流形、索引双射、顶点、环数、边端点和每条边的三个内部位置。没有把单个构造冒烟视为整个接口域已完成对照。

[12,288 个实体的记录](results/release/held.json)包含原始输入与两侧输出的摘要，以及分类型统计。

- 本地体积、面积相对解析值的最大归一化误差为 8.63e-16，采用 `abs(实际值 - 解析值) / (1 + abs(解析值))`。质心最大单坐标绝对误差为 8.89e-15。原版两项分别不超过 3.31e-15 和 2.05e-14。
- 两端有 8,038 个实体的体积、面积或质心至少一个字段逐位不同，包括零的符号。圆台还有 571 个顶点的相交容差不同，最大绝对差 1.47e-14。当前保留导入值，未在本地生成时重现全部顶点的容差调整。
- 圆柱和圆台合计 4,096 个实体的拓扑计数不同。原版为 3 面、3 边、2 顶点，本地拆为两张半周侧面，共 4 面、6 边、4 顶点。额外顶点单独核验了其端面高度和半径。其余四类 8,192 个实体的面、边、顶点数量一致，不保证两侧编号相同。
- 串行与 TBB 的输出逐字节相同。初次混合插桩在放样时出现 ASan 容器越界报告，不能据此判定根因。用 Clang 21 统一开启 ASan 和 UBSan，重编测试程序和实际链接的所有内核单元，完整回放无报告。额外关闭浮点融合会使 2,813 个圆柱和圆台的质量属性出现差异，最大体积绝对差为 5.46e-12。与 Release 采用相同浮点设置后，插桩构建输出也逐字节相同。macOS `leaks` 在串行回放退出时记录 0 字节泄漏。

## 计时范围

[计时原始数据](results/release/held-time.json)采用 macOS arm64 Release。仅取拓扑计数相同的四类各 256 个，交替执行五轮，排除构造、质量计算、文本读写和二次导出，逐轮复核输出。1,024 次本地 `Export + Import` 合计中位数为 7.986 ms。SolidCore 的 `to_record + from_record(false)` 为 3,932.332 ms。两者交换格式和验证成本不同。C++ 共享不可变支撑数据，Rust 在内核运行时与通用记录间转换，并走非信任记录导入路径。因此仅记录路径耗时，不能据此推断同算法加速倍数或整体建模速度。

## 复现

按[构建说明](README.md#复现)准备两边的程序。可以增加第二个 `--replay` 参数复核统一插桩版本。

```sh
python3 "$SUITE/held.py" --native "$OUT/held-serial" --rust "$OUT/held-reference" \
    --replay "$OUT/held-tbb" --out "$OUT/held.json" --timings "$OUT/held-time.json"
```
