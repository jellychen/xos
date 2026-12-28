# 单面球体及其放置

[Ball](../../../components/turbo-shape/solid/construct/ball.cc)对应 SolidCraft `Profiles.ball`。调用方法见[建模指南](../../../components/turbo-shape/doc/solid/guide.md)。本次核对 NVIDIA USD BRep `3fd5b954` 和 SolidCraft `2e34587e`。接口状态为部分对齐。

## 构造和拓扑

1. 沿用 `SmPrimitiveCreation::CreateSphere` 的整球分支。经线按 `N_CreateQuadraticArcTol` 从 270° 开始，逐段求端点切线的交点，组成两个有理二次圆弧。
2. 按 `SmBSplineSurface::CreateSurfOfRevolution` 的次序逐行旋转母线，极点行保留母线点。母线从齐次坐标恢复时乘权重的倒数，纬线控制点直接除以权重。完整控制网为 9 × 5，U、V 的参数域均为 [0, 1]。
3. 放置时，`SmAxis2Placement::TransformPoint` 先加位移，`N_TransformCPt` 在投影后最后加位移，再乘回权重。对极点与曲面分别执行这两条路径。非等比缩放后的曲面保留样条，去掉球面标签。
4. 唯一的边从南极指向北极。正向放置沿 U 最小侧逆行，再沿 U 最大侧正行。镜像时交换这两个参数侧，两个极点没有零长边。普通壳的最小面数限制仍有效。校验球体时重算全部控制点，检查方向、相邻关系、参数、极点、边及容差。
5. [渲染网格](../../../components/turbo-shape/solid/tessellation/ball-mesh.cc)用线性部分 A 的 AᵀA 最大绝对行和的平方根估计弦高上界。将均匀角度逆映射到有理二次样条的参数坐标。接缝和极点保留不同的 UV，位置按焊接索引共享。法线使用逆转置并归一化。镜像时按相反的 U 方向采样。椭球积分复用两个二次段共享的中间控制点和同一列的外层导数。

## 对照结果

[对照程序](balls.py)向[本地与 SMLib 驱动](../solid-ball-compare.cc)和 [Rust 驱动](balls-reference.rs)提供相同的正半径、中心、放置矩阵。输入包括原点、远离原点的球心、平移、绕单轴及复合旋转、正的等比和非等比缩放。每条有效记录比较 242 个数值，含构造状态、拓扑数量与方向、解析标签、两极坐标、完整节点向量、45 个曲面齐次点、5 个经线齐次点和边容差。双精度比较区分正负零，顺序不重排。

| 样本 | 球体 | 椭球 | SMLib 全字段逐位一致 | SolidCore 除边容差外逐位一致 |
| --- | ---: | ---: | ---: | ---: |
| [主集](results/release/balls.json) | 3,278 | 818 | 4,096 | 4,096 |
| [独立压力集](results/release/balls-stress.json) | 8,000 | 2,000 | 10,000 | 10,000 |

两批中每条记录的边容差都与 Rust 不同，最大绝对差为 0.00019。原生 SMLib 未变换时使用 0.00001，原版 Rust 初始值为 0.00002。放置后 SMLib 按两个顶点的包围盒尺寸选择容差带。本地按 SMLib 返回，核对程序保留两份结果。

- 独立检查共 1,141,776 个曲面参数位置和 253,728 次接缝对应关系。将曲面点逆变换回球面，检查半径、包围盒、质心、体积、中心二阶矩和球面面积。椭球面积仅检查有限、为正且与唯一面的面积一致。
- 14,096 个实体逐一三角化，检查 UV 回代、法线长度、三角形朝外、焊接后每条边的两个相反方向、欧拉示性数为 2。另查规范拓扑，分别破坏孪生关系、极点和面内部的控制点，要求拒绝且原实体不变。
- 本地另测奇异矩阵、透视矩阵、非有限输入、非正半径、极小半径、渲染精度、三角形数量限制、128 次撤销与重做。以上拒绝分支没有用两套原版做逐位核对。
- 串行与 TBB 构建的两批输出逐字节相同。主集还通过 ASan 和 UBSan 复测。macOS `leaks --atExit` 在另一次串行 1,200 例运行中报告 0 字节泄漏。

## 构造耗时

历史基线使用 macOS arm64 串行 Release，未计入新增的镜像重建路径。在计时前对相同输入另外构造并核对记录及本地渲染网格。预热一轮后轮换三个程序的执行顺序，逐个累加计时区间，报告每批中位数。下表单位为毫秒。

| 批次 | 实体 | 本地 | NVIDIA SMLib | SolidCore |
| --- | --- | ---: | ---: | ---: |
| [7 轮](results/release/balls-timing.json) | 512 个球体 | 0.506 | 202.796 | 1,604.617 |
| 同批 | 128 个椭球 | 141.398 | 153.639 | 1,298.724 |
| [独立种子 9 轮](results/release/balls-timing-holdout.json) | 512 个球体 | 0.749 | 281.455 | 4,103.529 |
| 同批 | 128 个椭球 | 111.673 | 109.973 | 568.546 |

本地计时从调用 `Ball` 到返回，包括一张有理样条面的专用构造、边界连接和质量属性。球体有解析质量属性，椭球计算曲面积分。SMLib 计入新建 B-rep、创建球体和应用矩阵，排除上下文初始化。SolidCore 计入 `make_sphere` 和 `transform`。参考程序保留其通用拓扑和对象管理，未额外请求质量属性。三端均排除记录导出、三角化、独立检查和对象销毁。此数据只比较各自的构造入口，不能外推到通用曲面算法。两批耗时波动较大，椭球在第二批比 SMLib 慢约 1.5%，没有达到十倍目标。

## 范围

上表限定在右手正交矩阵、正缩放和平移。另见[实体放置对照](placements.md)，其中独立测试镜像和剪切。模型距离原点过远而无法在浮点精度内区分极点和纬线时也会拒绝。解析球面按 SolidCore 规则用 `ExactFace` 访问附属样条，直接 `FaceNet` 返回 `NOT_SPLINE`。任意控制点重建、与其他实体做布尔运算和 STEP 往返不在这组验证中。

## 复现

按[构建说明](README.md)准备 `OUT` 与 `SUITE`。主集第二个 `--repeat` 指向同时启用 ASan 与 UBSan 的串行程序，未构建时可移除，该次运行的复测数量会少一项。

```sh
python3 -B "$SUITE/balls.py" --native "$OUT/balls-serial" --smlib "$OUT/smlib-balls" --rust "$OUT/balls-reference" --repeat "$OUT/balls-tbb" --repeat "$OUT/balls-san" --mesh --out "$OUT/balls.json"
python3 -B "$SUITE/balls.py" --native "$OUT/balls-serial" --smlib "$OUT/smlib-balls" --rust "$OUT/balls-reference" --repeat "$OUT/balls-tbb" --mesh --count 10000 --seed 1234502 --out "$OUT/balls-stress.json"
python3 -B "$SUITE/balls.py" --native "$OUT/balls-serial" --smlib "$OUT/smlib-balls" --rust "$OUT/balls-reference" --rounds 7 --out "$OUT/balls-timing.json"
python3 -B "$SUITE/balls.py" --native "$OUT/balls-serial" --smlib "$OUT/smlib-balls" --rust "$OUT/balls-reference" --rounds 9 --seed 791231 --out "$OUT/balls-timing-holdout.json"
```
