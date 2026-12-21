# Solid 文件交换逐项验收

[格式清单](formats.csv) 以 [SolidCraft 注册表](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/crates/io/src/formats.rs) 为准。27 个条目中，14 个有部分实现，13 个尚缺。方向、数据子集与限制见[逐项差距](../../../components/turbo-shape/doc/solid/coverage.md)。此处仅记录实际运行过的路径。

## 样本与独立比较

[生成器](io-stress.cc) 每条路径生成 5,000 份数据，先由 C++ 在内存中编码、按内容自动识别、重读并核对，再破坏同一份输入并显式指定格式读取。文本点云追加无效行，OBJ 追加含 0 的面索引，其余截去后半段。10 万份有效输入全部通过，10 万份损坏输入全部失败且无残留几何。同一曲面、点云或四面体可用不同格式表达，不能按 10 万个独立实体理解。真实文件路径另有[文件回归](README.md)。

- 15,000 份 STEP 经 SolidCore 的 Part 21 解析器和曲面读取器求值。15,000 份 IGES 由测试程序解析参数记录，再用 SolidCore 的 128 号实体求值，未运行完整的上游 IGES 文件导入。
- 曲面每份检查 15 个参数点，总计 45 万组位置。C++ 复读核对控制网和参数。[Rust 程序](io-reference.rs) 对照独立 Bernstein 求值，最大坐标差 4.55e-13。[复核程序](verify-io.py) 用相同的原始控制网调用 C++ 和 SMLib，与 Rust 复读结果两两比较，最大坐标差 1.3643e-12，阈值 1e-10。SMLib 只参与几何求值。
- 25,000 份点云和 15,000 份 STL、OBJ 经[固定源码校验及适配](build-io-reference.py)后运行上游读取函数。只比较涉及的属性和有向面，未运行应用层的单位、材料、装配或交互逻辑。
- 其余 30,000 份由独立程序解析 DXF 组码、3MF 的 ZIP 校验和与 XML、glTF 和 GLB 的访问器及二进制载荷。带标签的 3MF 普通重读只取几何，原始面号由独立 XML 读取核对。上游读写方向各异，未作上游导出完全等价的推断。

## 分项结果

每行的有效数和拒绝数均为 5,000。时间为 macOS arm64 单次 Release 串行批次的总毫秒，含创建返回值，不计文件系统、损坏样本和外部验证。小样本耗时受计时器和系统负载影响，不能据此计算对原版的加速倍数。[原始数据及摘要值](results/release/io.csv) 保留实际字节数和纳秒数。

| 路径 | 核对内容 | 外部复核 | 写入 ms | 读取 ms |
| --- | --- | --- | ---: | ---: |
| step-a | 多项式控制网 | SolidCore STEP | 13.094 | 35.604 |
| step-b | 带权控制网 | SolidCore STEP | 16.773 | 47.344 |
| step-c | 不同次数组合的带权网 | SolidCore STEP | 16.560 | 47.270 |
| iges-a | 多项式控制网 | SolidCore entity 128 | 20.053 | 12.311 |
| iges-b | 带权控制网 | SolidCore entity 128 | 21.594 | 12.969 |
| iges-c | 不同次数组合的带权网 | SolidCore entity 128 | 21.753 | 12.955 |
| dxf-a | 多项式曲线 | group codes | 2.266 | 5.371 |
| dxf-b | 有理曲线 | group codes | 2.846 | 6.312 |
| xyz | 位置、颜色 | SolidCraft reader function | 10.565 | 8.276 |
| pts | 计数、位置、颜色 | SolidCraft reader function | 10.550 | 7.988 |
| asc | 位置、颜色 | SolidCraft reader function | 10.393 | 8.069 |
| pcd | 位置、强度、颜色 | SolidCraft reader function | 2.144 | 3.251 |
| ply | 顶点、颜色 | SolidCraft reader function | 1.551 | 4.310 |
| obj | 有向三角形 | SolidCraft reader function | 2.626 | 3.108 |
| stl | 二进制、有向三角形 | SolidCraft reader function | 1.355 | 1.935 |
| stla | 文本、有向三角形 | SolidCraft reader function | 7.565 | 6.837 |
| 3mf | 单位、对象、顶点、三角形 | ZIP XML | 18.250 | 16.136 |
| gltf | 内嵌数据和访问器 | JSON binary | 4.967 | 18.086 |
| glb | 二进制块和访问器 | JSON binary | 3.974 | 13.393 |
| 3mf-tagged | 对象名、面号、双精度顶点 | ZIP XML | 20.568 | 17.780 |

## 缺陷和回归

带面标记的 3MF 第 2499 号样本把零向正方向推进一个双精度浮点间距。直接读成 float 造成下溢并拒绝整份文件。现在以双精度解析和变换，完成量程检查再写入单精度网格。原始标签文件仍以双精度写出。该极小值在单精度网格中会舍入为零。[回归](../solid-mesh-io-test.cc) 保留此例。

串行、内置线程池、Common oneTBB、只链接 oneTBB 调度库，以及串行 AddressSanitizer 与 UndefinedBehaviorSanitizer 的五次运行，按格式对比 SHA-256 一致。IGES 仅归一化全局段的生成日期。各配置复用相同语料。常规四项测试的泄漏检查范围见[测试说明](README.md)。

## 后续验收顺序

1. [STEP 平面壳](step.md)、两份[含空间样条边的闭壳](patches.md)、[闭合样条圆柱](cylinders.md)和[阶梯锥孔](tapers.md)已通过双向对照。后续补 STEP 一般周期接缝、任意裁剪曲面与 IGES 实体复读，比较单位、拓扑、体积和面来源。整份几何无法表示时保留原文件并报告错误。
2. 建立版本化的零件、装配、图纸、原生设计及 JSON 表达。验证引用、资源、变更、回滚和再次保存。
3. 分开核对 SVG 草图、视图 DXF、KiCad、FCStd、3DM 的图元、单位、坐标和可编辑性。网格补外部缓冲区、实例、材质与 OpenUSD，点云补 E57 和大数据分块。
4. 对 URDF、SDF、MJCF 核对装配关节、坐标变换、惯量和资源。对注册表外的 DAT 和图像资产按实际使用入口另列测试。
