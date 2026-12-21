# 点集拟合、折线与变宽带

[生产代码](../../../components/turbo-shape/solid/datum)独立构建。[测试程序](../solid-point-set-compare.cc)分别编译本地与 NVIDIA 两份，另用 [Rust 对照程序](point-set-reference.rs)读取同一批输入。NVIDIA 版本见 [SMLib 核对清单](smlib.md)。

## 算法与边界

- `FitPointSet` 依次执行 SmGeomUtility.cpp 的点、线、面拟合，使用 SmMatrix.cpp 的对称 Jacobi 求解顺序。三维矩阵使用固定大小的栈空间。比较分类、中心三分量、方向三分量、间隙和半径共 9 个字段。
- `BestFitPlane` 保留平面和散点分类。NVIDIA 和 Rust 在线拟合的特征向量选择及平面间隙上有差别。生产端沿用 NVIDIA 的计算顺序和单侧最大间隙。
- `SimplifyPolyline` 沿折线顺序处理 Douglas–Peucker 分段与合并，保留原始点、端点及并列分割规则。`SegmentBandContact` 在端帽和变宽段上分别最小化距离平方与半径平方的差。两项对照 SolidCore，未计入 NVIDIA 验收。

## 实测

[基础集](results/release/point-sets-base.json)有 4,096 组。[压力集](results/release/point-sets-stress.json)有 100,000 组，覆盖 18 类输入，包括空集、单点、共线、重复点、闭环、近退化、螺旋和大坐标偏移。每组至多 43 点。下表仅统计压力集。

| 核对内容 | 结果 |
| --- | --- |
| NVIDIA 原版拟合 | 100,000 组全部字段逐位一致 |
| SolidCore 折线简化 | 1,904,825 个输入点，保留 1,144,212 个，顺序与坐标逐位一致 |
| SolidCore 变宽带接触 | 命中 47,872 组，命中状态与返回数据逐位一致 |
| SolidCore 拟合 | 33,918 组诊断数据不同，按分类筛选后有 13,996 组的平面存在性、中心或法向不同 |

串行和 oneTBB 的 xmake Release 构建复跑了压力集，两份报告按字节相同。ASan 和 UBSan 构建复跑基础集，报告与串行版相同。

独立几何检查发现，共线构造中有 9,986 组返回平面。在 44,332 组平面分类中，有 201 组点到平面的最大绝对距离超过容差加 1e-10。拟合结果不能单独证明点集具有二维秩或满足双侧距离要求。

[拟合计时](results/release/point-sets-timing.json)取基础集后 2,048 组，共 11 轮，逐次计时累加后取中位数。串行 Release 用时 0.790 ms，NVIDIA 用时 1.224 ms，约 1.55 倍。计时排除输入转换、折线与接触测试。短调用受时钟分辨率和机器负载影响。

## 复现

按[构建说明](README.md)和 [NVIDIA 对照环境](smlib.md)准备可执行文件，使用 Python 3.10 或以上版本。

```sh
python3 -B "$SUITE/point-sets.py" "$OUT/point-set-serial" "$OUT/smlib-point-set" "$OUT/point-set-reference" "$OUT/point-sets-base.json" --timing "$OUT/point-sets-timing.json"
python3 -B "$SUITE/point-sets.py" "$OUT/point-set-serial" "$OUT/smlib-point-set" "$OUT/point-set-reference" "$OUT/point-sets-stress.json" --seed 619108 --count 100000
```
