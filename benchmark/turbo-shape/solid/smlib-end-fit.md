# 端点插值、内部节点与齐次参数化

基准固定为 NVIDIA USD BRep v1.0.1 的 SMLib，提交 `3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5`。[端点适配程序](../solid-end-fit-compare.cc)和[全局插值适配程序](../solid-interpolation-compare.cc)分别编译本地与外部版本。外部源码只用于测试。[构建脚本](build-reference.py)单独编译原版可选的切向函数，其余调用链接同一版本的 SMLib，避免启用无关的可选代码。

## 已有代码的区间错误

原来用左极限组装配置矩阵。原版 [N_BasisEval](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/NL_BasisBasic.cpp#L2838) 传给 [N_BasisFindSpan](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/NL_BasisBasic.cpp#L1429) 的 `NL_LEFT` 在内部使用左闭右开区间。节点相等时，选取的支撑列影响带宽检查和求解状态。现在[配置矩阵](../../../components/turbo-shape/solid/nurbs/interpolation-system.h)按该区间选取，精确端点走首末支撑。单端二次约束沿用原版的固定行偏移。矩阵最多 256 个 double 时使用栈，较大的矩阵在两个方向复用缓冲区，带状 LU 和回代的乘加顺序不变。

[定向测试](smlib-fit-knots.py)让第一个或最后一个内部采样参数与唯一内部节点相等，覆盖 2 至 16 次、曲线、曲面 U 和 V、三维和齐次点。每类 1,920 组。[修正前后记录](results/release/smlib-fit-knots.json)显示原先 11,520 组状态全部不同，修正后 5,760 组同时求解成功、5,760 组共同拒绝，整个输出流逐字节相同。这组专为复现错误构造，不能用来估计日常模型的失败率。[旧批次](smlib-interpolation.md)30,240 组本地输出摘要未变。

## 原版计算路径

| 本地接口 | 参考函数和范围 |
| --- | --- |
| InterpolateLinear | [N_FitCrvInterp](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/NL_CrvFit.cpp#L2092) 的一次分支，保留原始节点和控制多边形 |
| EndInterpolationBasis | [双端均值节点](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/NL_CrvFit.cpp#L2458)和[单端均值节点](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/NL_CrvFit.cpp#L2562)，对照成功解中的节点 |
| InterpolateWithDerivatives | [N_FitCrvDerivs](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/NL_CrvFit.cpp#L2716) 的均匀、弦长、向心参数化。零向量用对应端四个点的弦长三次插值估计，归一化后乘折线长度 |
| InterpolateWithTangents | [N_FitCrvTangents](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/NL_CrvFit.cpp#L2956) 对两个方向都做长度缩放 |
| InterpolateWithDerivativesAt | [N_FitCrvKnotsAndDerivs](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/NL_CrvFit.cpp#L3063) 的三维和齐次双端约束，不替换零导数 |
| InterpolateWithDerivativeAt | [N_FitCrvKnotsAndDeriv](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/NL_CrvFit.cpp#L3313) 的起点或终点约束 |
| CurveParameters、SurfaceParameters | [曲线](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/NL_CrvFit.cpp#L1361)和[曲面](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/NL_SrfFit.cpp#L101)的齐次分支。[四维距离](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/NL_Geom.cpp#L3181)顺序累加分量平方，按原版标志省略缺失的 Z 或 W |

[齐次专项](smlib-weighted-spacing.py)的六类各 5,120 组，包括仅改变权重、缺失分量、重复点、极短线和整轴塌缩。[30,720 组](results/release/smlib-weighted-spacing.json)含 713,586 个相同参数，1,920 组共同拒绝。成功结果另查有限性、首末值和非降序。未覆盖原版留下未初始化中间参数的塌缩曲线。

## 端点约束与原始输出

[样本生成和独立检查](smlib-end-fit.py)的每批包含 11 类，累计一次原始分支 10,240 组、端点约束 81,920 组和精确节点 20,480 组。比较返回状态、全部节点和齐次控制点。原版非有理标记统一写为单位权重。每批两端输出的 SHA-256 相同。未覆盖继承参数分支。估计方向需要四个有效点，原版缺少足够输入检查的路径在本地返回空值。

| 数据 | 调用 | 共同拒绝 | 返回值存在几何问题 | 端点导数超限 |
| --- | ---: | ---: | ---: | ---: |
| [低次](results/release/smlib-end-fit-modeling.json) | 11,264 | 1,024 | 317 | 0 |
| [混合次数](results/release/smlib-end-fit-general.json) | 11,264 | 1,024 | 2,637 | 0 |
| [独立种子](results/release/smlib-end-fit-holdout.json) | 11,264 | 1,024 | 2,642 | 0 |
| [重复与极近参数](results/release/smlib-end-fit-stress.json) | 11,264 | 5,454 | 1,910 | 0 |
| [扩大集](results/release/smlib-end-fit-extended.json) | 67,584 | 6,144 | 16,034 | 0 |
| 合计 | 112,640 | 14,670 | 23,540 | 0 |

独立递推基函数后代回 1,580,957 个采样位置，比较四个齐次分量，误差除以输入分量最大绝对值与 1 的较大者。另用端部相邻控制点差分检查 116,955 个导数，估算方向中有 20,456 次独立求取四点拉格朗日导数。导数按期望分量最大绝对值与 1 的较大者归一化。两项阈值都是 1e-9。

97,970 组有原始输出。其中 19,971 组非正权重，1,187 组代回超限，2,647 组一次节点重数超限，310 组节点倒序，去重后共 23,540 组。测试对一次分支另调 InterpolateCurve，构造成功 7,283 组。对其他分支显式调用 IsInterpolationWithin，67,126 组通过。以上问题样本没有通过相应检查。另有 21 组未通过更严格的验收。该验收要求严格递增参数、有效支撑和正权重，用区间求值及实际求值检查模型空间位置，容差取输入尺度的 1e-9。它只覆盖采样位置，不证明整条曲线的偏差、自交或实体流形性质。

## 计时与复现

macOS arm64，串行优化构建，两边交替执行，去掉第一轮取中位数。各 11,264 次，低次集 9 次计时为本地 4.014 ms、原版 7.369 ms，约 1.84 倍。混合集 5 次计时为 22.643 ms 和 26.562 ms，约 1.17 倍。包含失败调用、自动参数和节点求解，不含读写、额外验收与调用后的释放。该数字只适用于这两批计算。串行、oneTBB 和 ASan/UBSan 构建回放结果一致。macOS leaks 对低次、压力、扩大集和齐次参数化的四个本地进程均报告 0 泄漏。

按[构建步骤](README.md#复现)准备可执行文件。五批端点测试在几何检查发现问题时都会写出报告并返回 1。下面保留累计失败状态。定向测试可另传 `--before` 和旧版程序路径。

```bash
python3 -B "$SUITE/smlib-fit-knots.py" "$OUT/interpolation-serial" "$OUT/smlib-interpolation" "$OUT/smlib-fit-knots.json"
python3 -B "$SUITE/smlib-weighted-spacing.py" "$OUT/interpolation-serial" "$OUT/smlib-interpolation" "$OUT/smlib-weighted-spacing.json"
failed=0
run_end_fit() {
    local name="$1"
    shift
    python3 -B "$SUITE/smlib-end-fit.py" "$OUT/end-fit-serial" "$OUT/smlib-end-fit" "$OUT/smlib-end-fit-$name.json" "$@" || failed=1
}
run_end_fit modeling --modeling --count 11264 --seed 12503 --runs 10
run_end_fit general --count 11264 --runs 6
run_end_fit holdout --count 11264 --seed 90133
run_end_fit stress --stress --count 11264 --seed 31033
run_end_fit extended --count 67584 --seed 68941
test "$failed" = 0
```
