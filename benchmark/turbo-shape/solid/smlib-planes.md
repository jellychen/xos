# 实体面、平面识别与草图选面

本轮对照 [NVIDIA USD BRep v1.0.1](https://github.com/NVIDIA-Omniverse/usd-brep/tree/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib) 与 [SolidCore 的 PlanarTensor](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/solidcore/crates/solidcore-kernel/src/eval/planar_tensor.rs)。[构建和复测命令](README.md)仅在测试程序链接外部库。

## 原版直接调用

[样本生成器](smlib-planes.py)向本地和原版[对照程序](../solid-plane-compare.cc)输入相同的二进制控制点、节点、角度倍率和距离容差。16 类张量曲面涵盖双线性、高次、非均匀与重复节点、权重变化、平移、微小尺寸、剪切、扭转、鼓包及折返。按每张 20 个双精度字段逐字节核对。

| 报告 | 张数 | 参数平面匹配 | 控制盒判为平面 | 任一字段有差异 |
| --- | ---: | ---: | ---: | ---: |
| [基础](results/release/smlib-planes-base.json) | 4,096 | 3,206 | 2,959 | 0 |
| [压力](results/release/smlib-planes-stress.json) | 100,000 | 78,478 | 71,700 | 0 |

1. `RecognizePlane` 直接对照 `SmPlane::IsNurbSurfacePlane`。比较匹配标记、参数原点、两个单位轴和 UV 尺度。两端角点与内部法向通过后，在指定的 10 个参数上复核位置。原版通过角度倍率调节角度阈值。空间阈值独立取自右上角。仅核对可用一阶导数的分支。内部法向在缩放导数后仍退化时本地返回空值，尚缺原版继续搜索邻域的分支。
2. `SurfacePlanarity` 直接对照 `SmSurface::IsPlanar`。完整控制网按四角导出的有向包围盒求中心、法向和最小半厚度。比较上述三项与判定标记。样本使用没有拓扑所有者的独立样条。附加的 `regular_` 标志只在法向为唯一薄方向时成立。显式平面、旋转面转换和实体封装另由本地用例检查。

压力组中 6,250 张含微小鼓包的曲面有 4,465 张通过采样识别。折返样本有 5,014 张通过控制盒判断。两种结果都不能证明参数映射单射、可编辑或闭壳流形。

## 草图选面与来源差异

`PlanarTensor` 使用曲面中点的点和一阶导数建立坐标系，以第一个笛卡尔控制点为基准，对全部正权控制点和中点执行 SolidCore 的 64 倍双精度机器精度检查。它不会把采样识别的近似平面写回原实体。

[三方复测](plane-charts.py)从 NVIDIA 原库读取中点导数，用 Python 单独执行控制网检查。另用 [Rust 入口](plane-reference.rs)直接调用 SolidCore 的 `PlanarTensor::of`。两组输入的摘要与上表一一对应。组合路径没有单个对应的 NVIDIA 函数。

| 报告 | C++ 接受 | 与 NVIDIA 导数独立复算逐字节差异 | 与 Rust 接受状态不同 | 状态相同但坐标架数值不同 |
| --- | ---: | ---: | ---: | ---: |
| [基础](results/release/plane-charts-base.json) | 3,328 | 0 | 0 | 517 |
| [压力](results/release/plane-charts-stress.json) | 81,330 | 0 | 14 | 12,399 |

压力组有 13 张重复节点、1 张非均匀节点的曲面落在不同判定侧，10 张由本地接受，4 张由 Rust 接受。报告保留全部 14 个输入序号和输出。判定一致的样本中，坐标架单分量最大绝对差为 2.60 × 10⁻¹³。优先保留 NVIDIA 的求值顺序，未放宽几何阈值。

[实体测试](../solid-patch-test.cc)覆盖平面屋顶、非线性 UV、微小鼓包、退化控制网、旋转圆环、柱壁解析标签和原参数共享、容差及失效索引。当前支持原生张量面和可转为张量面的旋转面，未覆盖过程式混接面。边容差使用原生边界检查值。平面投影容差按 SolidCore 的边端点包围盒计算，在无孤立顶点的闭壳上只扫描顶点一次。

## 双线性求值与性能

[独立测试](bilinear.py)生成 10 万张四控制点曲面，每张查询四角、两组相邻浮点参数和十个随机位置，涵盖不同权重、极短区间、远离原点的参数及坐标。直接调用原版 `N_SrfEvalPt`，与[本地输出](results/release/bilinear.json)比较 160 万个位置。优化前、优化后和 SMLib 三方逐字节一致。原始权重计算和 V、U 求和顺序保持不变。

在 macOS arm64 上使用 Apple Clang C++20 Release。输入准备及序列化在计时区间外。

| 测项 | 本地 | SMLib | 比值 |
| --- | ---: | ---: | ---: |
| [65,536 次双线性位置求值](results/release/bilinear-timing.json)，12 轮中位数 | 0.362 ms | 0.896 ms | 2.48 倍 |
| [4,096 张参数平面识别](results/release/smlib-planes-timing.json)，10 轮中位数 | 1.979 ms | 5.514 ms | 2.79 倍 |

双线性求值的优化前基线为 0.935 ms，使用同一驱动链接修改前的 `tensor-point.cc` 目标文件，脚本可用 `--before` 指定该驱动。平面识别只计调用，原版成功时分配平面对象，本地按值返回，两边均排除析构、控制盒和草图检查。单项数据不代表整件建模速度。
