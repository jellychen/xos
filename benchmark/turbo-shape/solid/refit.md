# 多面控制网重建与 STEP 单实体交换

[开发接口](../../../components/turbo-shape/doc/solid/guide.md) · [原版构建](README.md) · [拟合数据](results/release/refit.json) · [实体编辑数据](results/release/edit.json) · [STEP 数据](results/release/crossing.json)

## 逐层验证

参考版本为 SolidCraft `2e34587e` 和 NVIDIA USD BRep SMLib `3fd5b954`。外部程序仅用于对照，生产内核不链接这两套库。

| 试验 | 覆盖 | 结果 |
| --- | --- | --- |
| SMLib 采样及逐行、逐列拟合 | 4,096 个多项式张量面，共 199,329 个控制点 | 返回的节点和全部 XYZ 分量逐位一致 |
| SolidCore `refit` 与 `certified_distance` | 3,409 个两轴均超过两个控制点的目标 | 节点、控制点、偏差上界逐位一致 |
| 存在两控制点目标轴 | 687 个目标 | 全部与 SMLib 一致，全部与 SolidCore 不同 |
| SolidCore `edit_faces` | 192 个完整实体，576 个编辑面，22,176 个控制点，1,472 条涉及的边 | 面号、节点、控制点、位移上界及边号、边处理方式与位移上界一致。法向夹角最大绝对差 3.56 × 10⁻¹³ 度以内 |
| STEP 单实体交换 | 256 个尺寸不同的长方体 | C++ 写出，SolidCore 读入并验证流形，回写后 C++ 重新核对闭壳、体积和定位点 |
| STEP 字符串 | 所有 1,112,064 个有效 Unicode 标量按顺序组成一条字符串 | 与 SolidCore `write::string` 输出字节一致，另有 8 种非法输入在本地拒绝 |

[拟合程序](../solid-refit-compare.cc)使用与 SolidCore 相同的轴采样数和节点放置方式。SMLib 端逐点调用 `N_SrfEvalPt`，每条线调用 `N_FitCrvApproxKnots`。SMLib 的两控制点分支采用前两个采样点，SolidCore 采用首尾点。这里按 SMLib 处理，编辑时仍须满足边界、整面偏差和闭壳约束。测试逐面另取 13 × 13 个检查点核对偏差上界。该组合测试没有调用固定三次的 `RebuildSurface`，也没有证明全部输入等价。

[实体测试](../solid-edit-test.cc)包含单面、相邻两面和六面联动。用准确可积的双二次顶面，改变高度、次数、跨度和相邻面的表达。每面独立检查 17 × 17 个位置、体积、边号和回滚数据。原始实体用 STEP 送入[原版回放程序](edit-reference.rs)，执行相同选择和参数，并独立检查返回体的流形性。回放只比较指定字段，未对两套内核的所有裁剪参数逐位比较。

另外验证重复选择、无效面、非法参数、超预算、共边跨度不兼容、误差上界恰等于公差和低一个浮点间隔时的行为。四次顶面与相邻平面原先满足 G2，降阶后只剩 G0。默认策略拒绝整批编辑，显式允许 G0 后闭壳通过。这些拒绝测试只在本地执行。

## 性能

macOS ARM64，Release 串行。表中数值来自上述原始数据，计时不含读写、打印、外部验证或随机样本生成。

| 范围 | 本地 C++ | 参照 | 比值 |
| --- | ---: | ---: | ---: |
| 每面拟合，5 轮均值的中位数 | 12.074 μs | SMLib 组合程序 176.747 μs | 14.64 倍 |
| 每面拟合，含 687 个差异目标 | 12.074 μs | SolidCore 316.022 μs | 26.17 倍，仅供观察 |
| 192 次完整编辑，3 轮总耗时中位数 | 567.20 ms | SolidCore 3,278.63 ms | 5.78 倍 |

拟合阶段复用每轴的基函数和带状矩阵分解，流式处理采样点。SMLib 对照程序按线初始化及释放工作栈，计入组合时间。拟合耗时不含整面偏差证明、曲面缝合和实体检查。完整编辑计时包括这些操作，距离 10 倍目标仍有差距。

串行、oneTBB、ASan 与 UBSan 版本在拟合及 STEP 回放上的输出相同。实体测试在三种构建中均通过。macOS `leaks` 在本次实体编辑测试退出时报告 0 字节泄漏。既有 8,192 组读取、近邻、折痕及删节点回归逐位一致。

## 边界和复现

目前支持闭壳中的非有理、完整夹持张量面。开壳自由边、复杂分割边界及任意裁剪面尚未对齐。连续性按每条边 33 站测量，无法排除站点之间的局部降阶。未测得有效截面时保守拒绝。STEP 入口只接受单一、单位放置的支持实体。标记以当前记录顺序返回，未核对跨内核编号及逐点坐标相等。

通过 [构建说明](README.md) 得到串行、并行及参考程序。下列命令假设参考程序在 `$REF`，本地程序在 `$OUT`，从本目录运行。要复测消毒器版本，可追加一次 `--replay` 指定相应的测试程序。

```sh
python3 refit.py --native "$OUT/refit-serial" --replay "$OUT/refit-tbb" \
    --smlib "$REF/smlib-refit" --rust "$REF/refit-reference" \
    --repeat 5 --out "$OUT/refit.json"
python3 edit.py --native "$OUT/edit-serial" --rust "$REF/edit-reference" \
    --out "$OUT/edit.json"
python3 crossing.py --native "$OUT/crossing-serial" --replay "$OUT/crossing-tbb" \
    --rust "$REF/crossing-reference" --out "$OUT/crossing.json"
```
