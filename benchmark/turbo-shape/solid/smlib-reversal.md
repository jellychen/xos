# NURBS 曲面反转

[本地实现](../../../components/turbo-shape/solid/surface/reversal.cc)对照 NVIDIA USD BRep v1.0.1 的 [N_SrfReverse](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/NL_SrfNurb.cpp#L3231) 和 [NI_ReverseKnots](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/inc/NLI_Math.h#L87)。生产目标独立编译。[适配器](../solid-compare.cc)分别调用原版新建、原版原地、本地原始数组、普通句柄和建模检查五条路径。原版原地分支在独立副本上操作，两个方向都从同一原始控制网开始。

反转 U 时，倒序复制每行齐次控制点。反转 V 时，按相反行序复制完整行。节点的换算与[曲线反转](smlib-orientation.md)共用同一实现，另一方向的节点逐项保留。原始次数、节点长度、节点值和四个齐次分量均纳入比较。原始数组允许保留非有限的运算结果，不能直接用于建模。

## 验收

| 批次 | 曲面数 | 反转次数 | 原始数据差异 | 建模通过 | 通过后的采样数 |
| --- | ---: | ---: | ---: | ---: | ---: |
| [常规](results/release/smlib-reversal-base.json) | 2,048 | 4,096 | 0 | 4,096 | 12,288 |
| [独立种子](results/release/smlib-reversal-holdout.json) | 8,192 | 16,384 | 0 | 16,384 | 49,152 |
| [极端数值](results/release/smlib-reversal-stress.json) | 4,096 | 8,192 | 0 | 2,560 | 7,680 |
| [大控制网](results/release/smlib-reversal-large.json) | 4 | 8 | 0 | 8 | 24 |
| 合计 | 14,340 | 28,680 | 0 | 23,048 | 69,144 |

[生成器](smlib-reversal.py)覆盖 1 至 16 次的组合、夹持与非夹持、满重数断开、闭合接缝、等权与正有理权重、极短区间、大偏移和首尾和溢出。共检查 9,036,658 个输出控制点。极端批次中，2,048 次反转后基函数无效，`Reversed` 返回空句柄。`ReversedChecked` 进一步拦下 512 次区间合并和 3,072 次端部支撑不一致，包含未反转方向的端部问题。检查程序为该批保留失败退出码。

每次通过建模检查后，分别在两个方向的首、中、末非空区间选三个对应位置。用平移到区间起点的节点独立执行 Cox–de Boor 递推，比较投影后的位置。距离除以原位置长度与 1 的较大值，最大值为 3.26e-15 以内。三个位置的抽样无法证明整个参数域的误差界。建模检查只验证节点与支撑，仍需另行检查有理分母、退化、自交和实体拓扑。

[公开接口回归](../solid-test.cc)将球面、环面与圆柱侧面转换为 NURBS，检查周期、参数域、原控制网不变、两次反转的控制点顺序、192 处点和一二阶偏导的符号、法向翻转。六张反向曲面的三角网格检查焊接索引、边方向、顶点单扇、欧拉示性数和边界环。反向操作只产生新的支撑曲面，原面的裁剪线和实体方向没有随之改变。

常规、极端和大控制网在串行、内置线程池、oneTBB 和串行 ASan/UBSan 构建下逐批得到相同的输入及输出摘要、状态计数和最大误差。macOS `leaks --atExit` 对优化后的串行版用 256 张极端曲面检查三个反转入口，每个进程报告 0 字节泄漏。工具提示仅能读取受限进程的只读内存，结论限于本次可见范围。

## 性能

[六组计时](results/release/smlib-reversal-timing.json)使用 macOS arm64 Release。每个后端三批，每张曲面每个方向调用 61 次。第一轮写出并比较结果，再舍弃五次预热，每批取 55 次中位数，再取三批中位数。下表的时间单位是微秒。原版用单独输出的 `N_SrfReverse`，本地使用含端部及区间检查的 `ReversedChecked`。两边均计入本次结果的分配和释放，不含输入解析与写文件。倍率用各自批次的原版中位数除以本地中位数。

| 控制网及方向 | 原版串行对照 | 本地串行 | 倍率 | 原版 oneTBB 对照 | 本地 oneTBB 构建 | 倍率 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 256 × 257 U | 77.50 | 32.79 | 2.36 | 78.67 | 33.29 | 2.36 |
| 256 × 257 V | 53.46 | 32.83 | 1.63 | 54.25 | 33.08 | 1.64 |
| 513 × 192 U | 406.21 | 49.42 | 8.22 | 420.83 | 51.50 | 8.17 |
| 513 × 192 V | 81.21 | 57.25 | 1.42 | 87.00 | 47.88 | 1.82 |
| 512 × 512 U | 2691.71 | 135.79 | 19.82 | 2875.67 | 130.79 | 21.99 |
| 512 × 512 V | 222.71 | 137.08 | 1.62 | 207.71 | 134.88 | 1.54 |
| 1024 × 513 U | 964.12 | 322.04 | 2.99 | 929.21 | 530.54 | 1.75 |
| 1024 × 513 V | 542.08 | 317.58 | 1.71 | 587.75 | 406.00 | 1.45 |

八个方向等权计算的几何平均倍率为串行 3.04、oneTBB 构建 2.90。原版两列调用相同的串行函数。U 方向原版跨行访问，耗时对尺寸敏感。512 × 512 的 U 向结果不能当作总体速度。

串行路径预留整个缓冲区后按行构造。并行构建仅在控制点数达到 524,288 时分派完整行，本表只有最后两项实际分派了任务。该尺寸下并行版慢于本地串行版，当前实测建议用串行。此处没有测量完整建模工作流。

## 复现

按[构建步骤](README.md#复现)生成本地和原版可执行文件。独立种子只测串行。最后一项因原始输出含无效基函数返回 1，报告中保留全部失败计数。

```sh
run_reversal() {
    local name="$1"
    shift
    python3 -B "$SUITE/smlib-reversal.py" "$OUT/serial" "$OUT/smlib" "$OUT/smlib-reversal-$name.json" "$@"
}
run_reversal base
run_reversal holdout --count 8192 --seed 61981
run_reversal large --large
for mode in serial tbb tbb serial serial tbb; do
    i=$((${i:-0} + 1))
    python3 -B "$SUITE/smlib-reversal.py" "$OUT/$mode" "$OUT/smlib" "$OUT/timing-$mode-$i.json" --large --rounds 61
done
run_reversal stress --stress --count 4096 --seed 5717
```
