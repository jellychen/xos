# SMLib 全局插值对照

[内核接口](../../../components/turbo-shape/solid/nurbs/interpolate.h)与[测试程序](../solid-interpolation-compare.cc)独立编译。对照程序的另一份构建直接链接 NVIDIA USD BRep v1.0.1 的 SMLib。生产库没有引用外部实现。

| 本地入口 | 原版分支 | 计算约定 |
| --- | --- | --- |
| CurveParameters | [N_FitCalcCrvParamValues](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/NL_CrvFit.cpp#L1361) | 均匀、弦长、向心。曲线逐个累加归一化的弦段 |
| SurfaceParameters | [N_FitCalcSrfParamValues](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/NL_SrfFit.cpp#L101) | 每条线先求累计长度再除以总长，忽略总长不超过 1e-7 的线，最后取平均 |
| InterpolateCurve | [N_FitCrvInterp](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/NL_CrvFit.cpp#L2092) | 均值节点，一次直接复制控制点，其余次数使用半带宽 p − 1 |
| InterpolateCurveAt | [N_FitCrvInterpGivenParams](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/NL_CrvFit.cpp#L2273) | 输入点数超过 2p 时半带宽为 p，否则为 p − 1 |
| InterpolateSurface | [N_FitSrfToPts](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/NL_SrfFit.cpp#L341) | 先沿 U 求解，再沿 V 求解 |
| InterpolateSurfaceAt | [N_FitSrfToPtsKnots](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/NL_SrfFit.cpp#L599) | 指定夹持空间，按三维或四维齐次坐标求解 |

[带状 LU](affine.md)在插值中直接用于未缩放的配置矩阵。点回代沿用 `N_RealMatrixForBack` 的倒数及两项乘加顺序。每个方向只分解一次，同一缓冲区容纳中间值和最终控制网。比较前统一 U 快变顺序，将原版非有理点的 `NL_NOW` 标志转换为单位权重。其余参数、节点、坐标、权重和失败状态直接比较二进制值。

[新增定向对照](smlib-end-fit.md)发现下表未覆盖的内部节点左右区间错误，修正后曲线和曲面两方向的 11,520 组与原版一致。下表三批历史输入在修正前后保持原有输出。`InterpolateLinear` 现在也可直接读出一次曲线的原始数据。

## 结果

每批各有六类输入，每类 1,680 组，分别覆盖曲线和曲面的自动、指定参数、指定参数加权三种路径。压力数据覆盖 1 至 16 次、非单位参数域、非均匀采样、重复点、重复参数、折叠网格线、平面和起伏曲面。

| 数据 | 输入 | 本地有解 | 两边均拒绝 | 公开输出差异 | 代回超限 | 高精度确认超限 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| [二、三次常规集](results/release/smlib-interpolation-regular.json) | 10,080 | 10,080 | 0 | 0 | 0 | 0 |
| [压力集](results/release/smlib-interpolation.json) | 10,080 | 9,624 | 452 | 4 | 254 | 142 |
| [独立种子](results/release/smlib-interpolation-holdout.json) | 10,080 | 9,626 | 451 | 3 | 230 | 112 |

**7 组差异均来自一次曲线的起点重复。** 种子 51659 的编号为 3174、3180、8646、8652，种子 92737 为 3174、3180、8646。起始三个节点都为零，超过一次基函数允许的两重节点。原版直接返回一次控制多边形。本地 `Detail::FitLinear` 在 210 组中的原始节点和控制点全部逐位相同，公开入口继续用 `Basis::Adopt` 拒绝超限重数。未删点、扰动参数或切换到另一种拟合方法。

**形状验收仍有失败。** [独立计算](smlib-interpolation.py)用 Cox–de Boor 递推和高精度求和逐站代回，以所有输入分量最大绝对值和 1 中的较大者归一化，阈值 1e-9。加权样本检查四个齐次分量。常规集最大值为 7.88e-16 以内。压力测试有 484 组超限，逐组对双精度误差最大的一个站点分量以 65 位十进制重算，254 组仍超限。其余站点没有全部做高精度复核。超限样本两端控制网相同。重复参数对应不同采样点时无法同时插值，一次分支直接复制控制点。高次曲面上也有超限，例如种子 51659 的 1411 号为 15 × 16 次，复核误差约 9.97e-8。

本表的参数化只覆盖三维输入，指定空间支持三维和齐次输入。对于多于两点且弦长或向心累计值不超过 1e-12 的曲线，原版保留未写入的中间参数，本地返回空值。此类未定义数据不计入逐位样本。非有限输入、尺寸不符、越界带宽和非法节点继续拒绝。本组验证不涉及实体闭合、自交或流形验收。

## 性能与复现

macOS arm64 串行 Release，常规集预热一轮后交替运行五轮。10,080 次插值合计耗时中位数为本地 7.190 毫秒，SMLib 16.754 毫秒，约 2.33 倍。计时只含插值调用，包含自动路径内部的参数化和控制网构造，排除输入整理、外部基函数准备、结果写出及销毁。计时前后均核对输出。该数据不代表高次压力集或其他建模操作。

串行、oneTBB 和 ASan 加 UBSan 在两批压力输入上产生相同的本地输出。对两批插值及四次相关回归运行 macOS leaks，均为零泄漏。压力脚本保留严格判据，遇到差异或几何超限会保存报告并返回 1。

按[构建说明](README.md)设置环境并生成两端程序后分别运行以下命令。

```sh
python3 -B "$SUITE/smlib-bands.py" "$OUT/body-serial" "$OUT/smlib-band" "$OUT/interpolation-serial" "$OUT/smlib-interpolation" "$OUT/smlib-bands.json"
python3 -B "$SUITE/smlib-interpolation.py" "$OUT/interpolation-serial" "$OUT/smlib-interpolation" "$OUT/smlib-interpolation-regular.json" --regular --seed 82507 --runs 6
python3 -B "$SUITE/smlib-interpolation.py" "$OUT/interpolation-serial" "$OUT/smlib-interpolation" "$OUT/smlib-interpolation.json"
python3 -B "$SUITE/smlib-interpolation.py" "$OUT/interpolation-serial" "$OUT/smlib-interpolation" "$OUT/smlib-interpolation-holdout.json" --seed 92737
```
