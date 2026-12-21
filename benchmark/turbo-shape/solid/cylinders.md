# 圆柱、同心通孔和跨接缝 STEP

[复现步骤](README.md) · [原件和旋转数据](results/release/cylinder.json) · [实心圆柱](results/release/generated-cylinders.json) · [空心轴](results/release/generated-tubes.json) · [使用示例](../../../components/turbo-shape/doc/solid/guide.md)

## 参照与差异

使用固定版本的 SolidCore，Rust 代码只参与对照。C++ 实现由 `solid` 独立编译。以下三种比较回答不同的问题。

| 检查 | SolidCore 参照 | C++ 实现 |
| --- | --- | --- |
| 跨缝曲边 | [STEP 顶点投影](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/solidcore/crates/solidcore-step/src/topology.rs#L2724)和[闭曲线换缝](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/solidcore/crates/solidcore-kernel/src/eval/pcurve.rs#L2254) | [边界投影](../../../components/turbo-shape/solid/io/step-trim.cc)按正节点区间取样并细化局部极小值。[换缝](../../../components/turbo-shape/solid/curve/curve.cc)分割闭曲线、调整齐次权重和节点后拼合，保留原生参数长度 |
| 圆柱体构造 | [解析圆柱和端盖](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/solidcore/crates/solidcore-kernel/src/primitive/primitive_creation/p1/primitives.rs#L890) | [工厂](../../../components/turbo-shape/solid/construct/cylinder.cc)用两个有理半圆柱面覆盖整圈，避免在同一面使用两次接缝。原版原语构造使用整周侧面。这里用解析公式和原版复读 C++ 输出验证，未要求两个工厂给出相同的面编号或分片 |
| 轴向极值与材料侧 | [求值器](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/solidcore/crates/solidcore-kernel/src/eval/query.rs#L980)和[查询入口](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/solidcore/crates/solidcore-ops/src/query.rs#L287) | [圆柱查询](../../../components/turbo-shape/solid/topo/cylinder-query.cc)从曲面偏导识别角向，必要时检查母线的 UV 走向。投影有理边界的控制点，只有控制包络超出容差时才细分 Bézier 段。以定向法线和径向的位置关系区分内外壁 |

`CylinderAxialExtent` 将估计范围和容差达成标记分开。细分受深度和次数限制，超限时 `ExactCylinderFace` 不发布未经确认的范围。以下测试覆盖轴向直母线、垂直于轴的端环、U 环向、正反向壁和非圆柱面。任意斜切、V 环向、一般曲面间交线、非标准自接缝和极端容差下的全部细分分支仍需独立验证。

## 独立调用原生构造器

[原语对照](cylinders.py)直接调用 [SolidCore make_cylinder](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/solidcore/crates/solidcore-ops/src/body.rs#L1750) 和 C++ `Cylinder`，不经过 STEP。两边分别使用相同的 1,024 组底面中心、半径和高度，轴向为正 Z，随机种子为 481275。另有 4 组零或负尺寸均被拒绝。每次测得的面积、体积、质心和惯性张量共 14 个分量，分别对照解析解并交叉核对，绝对差上限为 1e-8。

| 检查项 | SolidCore | C++ |
| --- | ---: | ---: |
| 顶点 / 边 / 面 | 2 / 3 / 3 | 4 / 6 / 4 |
| 相对解析体积的最大绝对差 mm³ | 1.42e-13 | 8.53e-14 |
| 相对解析惯性矩的最大分量差 mm⁵ | 1.36e-12 | 2.05e-12 |
| 单件耗时中位数 ms | 4.482 | 0.175 |

两个内核给出的体积最大差为 1.14e-13 mm³。SolidCore 使用带自接缝的周期面，C++ 使用两个半圆柱面。各自检查闭壳，保留各自的拓扑计数。[五轮记录](results/release/cylinder-trial.json)包括每次构造、流形判断和质量属性计算。每轮一次预热，交替先后顺序，取单件平均用时的中位数，耗时比为 25.68×。解析输入和打印结果位于计时外。两边内部验证流程与几何表示有差别，这项结果不能推及通用建模性能。

## 上游完整文件

[原始文件](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/solidcore/crates/solidcore-step/tests/fixtures/closed-spline-cylinder.step)的半径为 1 mm，高度为 2 mm。体积为 2π mm³，表面积为 6π mm²。两个平面和两个半圆柱面共享 4 个顶点与 6 条边。每个端盖有两个端点相同、路径不同的半圆，靠边身份区分。圆周样条的原生范围为 [0, 4]，两段分别取 [1, 3] 和 [3, 5]，后一段跨越接缝。

[对照程序](patches.py)将同一文件交给两个内核，再读取 C++ 导出的文件。SolidCore 在导出前后得到的原始记录和修复后记录分别完全相同。原件有 8 条圆柱面用边、16 个 UV 节点。每条定向边再采样 129 个位置，核对曲面与空间边的一致性。另测 24 个保向轴排列和 512 个随机四元数旋转，随机种子 192011。这 536 个姿态源自同一个模型。

| 绝对差 | 原件 | 全部旋转中的最大值 |
| --- | ---: | ---: |
| 总面积 mm² | 3.55e-15 | 2.13e-14 |
| 单面面积 mm² | 8.88e-16 | 8.88e-15 |
| 体积 mm³ | 8.88e-16 | 1.15e-14 |
| 质心距离 mm | 1.38e-16 | 1.01e-15 |
| 惯性张量分量 mm⁵ | 1.33e-15 | 1.20e-14 |
| 轴上点、半径及轴向范围分量 mm | 0 | 1.55e-15 |
| 轴方向分量 | 0 | 3.33e-16 |
| 内外壁或参数方向不符次数 | 0 | 0 |

原件弦高 0.125、0.01 和 0.002 mm 时分别生成 28、124 和 252 个三角形，最大采样偏差分别为 0.07761、0.005327 和 0.001339 mm。采样偏差不能证明连续曲面的全局最大误差。

另有 6 种等价编码通过，包括圆弧载体、反向边与用边、反向端盖与边界、侧壁和端盖的环起点变化、母线参数缩放。15 种损坏输入均被 C++ 拒绝且未交付部分对象，覆盖重合弧、错误边引用、断环、翻面、偏离支撑面、缺面、负权重和退化区间等。完整名称见[记录](results/release/cylinder.json)。

## 独立生成的零件

[构造测试](../solid-patch-test.cc)改变尺寸、任意方向和位置。实心圆柱有 4 个顶点、6 条边和 4 个面。空心轴内半径为外半径的 20% 到 80%，有 8 个顶点、12 条边和 6 个面。上下端盖各有独立孔环，两个内壁的定向法线朝向孔轴。内外壁的控制凸包可能相交。[分离检查](../../../components/turbo-shape/solid/topo/patch-audit.cc)用内轴两个端点到外轴的距离上界、内半径及误差余量证明径向间隔。仍需通过闭壳与显示网格的接触检查。

在单位密度下，外半径 R、内半径 r、高度 h 的体积为 `V = π(R-r)(R+r)h`。绕中心轴的惯性矩为 `V(R²+r²)/2`，另两项主惯性矩为 `V(3(R²+r²)+h²)/12`。测试独立检查三条主轴、每个面面积、包围盒和质心。对焊接网格再检查每条边互反、每个顶点单扇区、正体积、三角形法线、面号及欧拉示性数。实心为 2，带通孔为 0。另有外半径 2 mm、壁厚 0.0001 mm、高 4 mm 的薄壁回归，显示网格相对体积差要求小于 1%。

[逐件复读](roofs.py)检查 C++ 内存往返、撤销、失败提交和重做。Rust 对每份 STEP 在准备前后核对单壳、面类型、环数与每环的不同边数，再对照数值。共 6,144 个圆柱面，逐面核对轴上点、单位轴、半径、轴向范围、材料侧和环向参数。各分量的绝对差阈值为 1e-8，布尔量必须相同。

| 最大绝对差 | 1,024 个实心圆柱 | 1,024 个空心轴 |
| --- | ---: | ---: |
| 总面积 mm² | 8.53e-14 | 1.42e-13 |
| 体积 mm³ | 1.42e-13 | 1.28e-13 |
| 质心分量 mm | 5.77e-15 | 5.33e-15 |
| 惯性分量 mm⁵ | 1.59e-12 | 2.05e-12 |
| 包围盒分量 mm | 9.94e-10 | 9.94e-10 |
| 轴向范围 mm | 6.22e-15 | 6.22e-15 |
| 轴方向分量 | 3.33e-16 | 3.33e-16 |
| 轴上点和半径 mm | 0 | 0 |
| 内外壁或参数方向不符次数 | 0 | 0 |

## 性能与运行检查

单线程 Release，macOS arm64。使用和[两个曲面样件](patches.md)相同的计时程序。对原始闭合样条圆柱，从内存解析 STEP、构造实体、检查闭壳并取得面积、体积、质心及惯性张量。进程启动、读盘、写出与额外生成显示网格在计时外。每轮先预热 1 次，重复 12 次，交替执行顺序，取 5 轮均值的中位数并核对输出摘要。SolidCore 6.925 ms，C++ 0.220 ms，耗时比 31.50×。C++ 可处理的类型和修复范围较窄，此比值仅适用于这个文件和这组工作。

串行、内置线程池和 Common oneTBB 均通过生成件回归。圆柱原件与 24 个轴排列的结果文件在三种模式下逐字节一致。实心圆柱、空心轴、[张量积曲面零件](patches.md)及[圆台](tapers.md)各 1,024 件的外部复读使用串行版。串行 Clang 21 另跑 AddressSanitizer 和 UndefinedBehaviorSanitizer，三种模式的实体、STEP 与曲面测试共 9 次 macOS `leaks` 检查，未检出泄漏。
