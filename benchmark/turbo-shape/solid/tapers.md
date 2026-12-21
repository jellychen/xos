# 圆台、周期面拆分和阶梯锥孔

[复现步骤](README.md) · [原始阶梯孔对照](results/release/tapers.json) · [C++ 生成件](results/release/frustums.json) · [SolidCore 生成件](results/release/round-exchange.json) · [建模接口](../../../components/turbo-shape/doc/solid/guide.md)

## 一个零件的替代条件

[原始阶梯锥孔](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/solidcore/crates/solidcore-step/tests/fixtures/stepped_tapered_hole.step)是一块 9 × 24 × 18 mm 的板，带两级锥形盲孔。孔底保留材料，深度为 5 和 3.5 mm，两级交界处有一个环形台阶。测试按原件直接加载全部根对象，没有剪掉孔壁或手工替换圆边。

| 结构 | 原始 STEP 经 SolidCore 读取 | C++ 构造及写出后由 SolidCore 复读 |
| --- | ---: | ---: |
| 顶点 | 12 | 16 |
| 边 | 18 | 24 |
| 平面 | 8 | 8 |
| 圆锥面 | 2 | 4 |
| 面总数 | 10 | 12 |
| 壳 | 1 | 1 |

原文件的每个锥面有两条整圆和一条重复使用的母线。整圆的两端指向同一顶点，相邻平面也使用这条圆边。[读取器](../../../components/turbo-shape/solid/io/step-shell-reader.cc)将每个整圆只拆一次，平面和锥面共享新增顶点与两段弧。在原母线对面增加一条母线，把一张整周壁分成两个半周面。每条边都由两个不同的面以相反方向使用，孔底和台阶的定向保持不变。读写后不能用原文件的面号直接恢复选择。对照程序按这两套拓扑逐项断言，合并对应的半周面积后再比较原始单面。

[空间曲线解析](../../../components/turbo-shape/solid/io/step-space.cc)依照 [SolidCore 的空间载体选择](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/solidcore/crates/solidcore-step/src/topology.rs#L1096)，即使首选表示为 `PCURVE_S1`，也从同一条三维曲线重新建立两侧裁剪对应。按[角度单位](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/solidcore/crates/solidcore-step/src/units.rs)、[半角限制](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/solidcore/crates/solidcore-step/src/read.rs#L742)与[半径变化](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/solidcore/crates/solidcore-step/src/eval.rs#L191)恢复支撑面。角度转换为弧度，半径按 `r(v) = r₀ + v tan(α)` 计算。两端分别构造同参数有理二次圆弧，再沿高度以一次基函数连接。[输出](../../../components/turbo-shape/solid/io/step-shell-writer.cc)保留解析 `CONICAL_SURFACE`。

## 原件、旋转与损坏输入

[对照程序](tapers.py)由两个内核读取相同输入。C++ 写出后再由两边分别读取，核对拓扑、每一级的两端半径和深度、总面积、单面面积、体积、质心、惯性与紧包围盒。另按两个圆台的解析体积从长方体体积扣除盲孔材料。C++ 原件体积为 3766.7505400342952 mm³，SolidCore 为 3766.7505400342948 mm³。

| 最大绝对差 | 原始姿态 | 536 个旋转姿态 |
| --- | ---: | ---: |
| 内核间体积 mm³ | 9.09e-13 | 6.37e-12 |
| 相对解析解的体积 mm³ | 9.09e-13 | 5.91e-12 |
| 总面积 mm² | 4.55e-13 | 1.59e-12 |
| 单面面积 mm² | 8.53e-14 | 6.25e-13 |
| 质心距离 mm | 1.99e-15 | 1.45e-14 |
| 惯性张量分量 mm⁵ | 2.91e-10 | 1.16e-9 |
| 半径和深度 mm | 7.55e-15 | 1.73e-14 |
| 三维边与面上裁剪线的采样偏差 mm | 7.58e-12 | 7.58e-12 |

姿态包括 24 个保向坐标轴排列、种子为 192011 的 512 个随机四元数，全部来自同一零件，二维参数曲线坐标不随空间旋转改变。惯性绝对差阈值 1e-7，其余表内数值阈值 1e-8。每条定向边取 129 个点检查上抬后偏差，每档网格检查焊接位置、互反半边、欧拉示性数、面号覆盖及体积偏差。原件测 6 档，旋转件测前三档。

| 弦高 mm | 三角形数 | 采样偏差 mm |
| ---: | ---: | ---: |
| 0.125 | 140 | 0.065314 |
| 0.01 | 748 | 0.009793 |
| 0.002 | 3,352 | 0.001939 |
| 0.001 | 7,560 | 0.0009994 |
| 0.0005 | 11,268 | 0.0004910 |
| 0.00025 | 29,960 | 0.0002498 |

角度改用度、起始边循环移位共 4 种等价输入均通过。另有 15 种损坏输入，包括非法半角、负半径、错用接缝、反向孔壁、缺失孔底、破损样条和错误单位，均被拒绝且未交付部分几何。

## 双向生成测试

- [C++ 生成](../solid-patch-test.cc)的 1,024 个圆台交替增大和减小半径，改变旋转、平移和高度。独立积分截面半径的二次与四次多项式，验证质心、三条主轴惯性、面积、体积、包围盒和水密网格。逐件测试 STEP 往返、历史快照和无效操作后重做。经 [SolidCore 复读](roofs.py)，最大体积差 1.28e-13 mm³，最大惯性分量差 1.14e-12 mm⁵。
- [SolidCore 原生生成](body-reference.rs)的 1,024 个圆柱与 1,024 个圆台从单张整周侧壁开始。[反向测试](round-exchange.py)使用实际 Rust 导出器，交给 C++ 重建后写回，再由两边分别加载。三种结果连同首轮原件测量都对照独立的面积、体积和包围盒公式。每件从 2 顶点、3 边、3 面变为 4 顶点、6 边、4 面。最大体积绝对差分别为 1.56e-13 和 3.41e-13 mm³。两组共用确定性输入种子 481275。

## 性能与限制

在 macOS arm64 单线程 Release 上按[同一计时方法](patches.md)，每轮预热一次、测 12 次，两边交替先后顺序，取 5 轮单件平均用时的中位数。对原始阶梯锥孔进行内存 STEP 解析、实体构造、流形检查和质量属性计算，SolidCore 为 9.254 ms，C++ 为 0.365 ms，耗时比 25.37×。进程启动、读盘、文件写出和额外显示网格在计时外。两边内部修复、分片和检查范围存在差异。

串行、内置线程池和 Common oneTBB 均通过 4,096 个生成件的常规回归。三者的上游完整语料、24 个轴排列和每类 20 个原生反向样本的报告逐字节一致。完整随机对照使用串行版。Clang 21 的 ASan 与 UBSan 覆盖实体、STEP、曲面和上述代表性原件。三种构建各跑 3 次 macOS `leaks`，未检出泄漏。

本组测试覆盖正半径、直母线、上下端环垂直于轴的圆台。带两条弯曲侧边的锥壁见[独立对照](walls.md)。未覆盖尖端退化为一个点的圆锥实体、任意斜切、曲面布尔或按特征历史重新驱动钻孔。测得的网格偏差是离散采样结果。
