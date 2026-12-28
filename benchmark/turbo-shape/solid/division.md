# 实体切割的坐标与来源

[测试程序](../solid-division-test.cc)使用同一批输入，分别链接 NVIDIA USD BRep v1.0.1 的 SMLib 与本地 C++ 内核。原版固定在 [3fd5b954](https://github.com/NVIDIA-Omniverse/usd-brep/tree/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib)。[对照结果](results/release/division.json)按负向、正向分别记录面、边及其关联顶点。

| 长方体切割组 | 数量 | 原始坐标或来源不同 |
| --- | ---: | ---: |
| 原始回归，三个轴和正反法向 | 1,024 | 0 |
| 独立尺寸与切割位置，种子 273109 | 2,048 | 0 |
| 斜切四边形，种子 732469 | 2,048 | 0 |
| 对角切割，三到六边形截面 | 2,048 | 0 |
| 平移实体与刀面后再斜切 | 2,048 | 0 |
| 合计 | 9,216 | 0 |

本地 18,432 个半体均通过完整实体检查和闭合流形检查。两端共比较 110,603 个面和 221,217 条边。对角切割组包含 1,096 个三角形、241 个四边形、315 个五边形、396 个六边形截面。

## 核对方法

源面和边按原始长方体顶点的掩码命名。原版用 `SmLongAttribute` 携带该值，以相反的刀面方向各执行一次 `SM_BO_SLICE`。本地用 `DivideBody` 的来源编号回查原实体。测试另外枚举十二条原始边，按平面方程从零构造裁剪后的顶点集合、原始面和边的掩码以及新增的截面和截线。轴向与单向倾斜切割用中线高度复核每侧体积，对角切割用平移四面体的容斥公式。体积绝对误差必须小于 1e-9。

两端把坐标乘 4,096 后检查与整数的偏差小于 1e-6，按这个格点顺序配对。输出时使用原始 double 的全部 64 位。比较程序检查每一个标记和每一个坐标位模式，并要求本地串行和 TBB 两种构建输出完全一致。未比较环起点、拓扑对象分配次序或所有内部参数。

最初 1,024 组中有 63 组末位不同，最大绝对误差为 3.552713678800501e-15。跟踪原版求交后发现，其中 26 组正反两侧截面顶点的末位也有差别。现在保留公共环和拓扑索引，按两个方向独立求值，同一实体内相邻面仍共享顶点。若把两侧输出再次拼接，需按建模容差处理跨实体的点重合。

[面交线求值](../../../components/turbo-shape/solid/split/section-points.cc)按原版平面参数域中点、三阶方程、扩展包围盒球半径、UV 矩形裁剪、线段求交及原边参数求值的顺序计算。矩阵分解与曲面局部求交共用。平面法向采用原版坐标轴的归一化顺序。

## 三元、四元和五元方程组

[共享求解器](../../../components/turbo-shape/solid/nurbs/solve-three.h)按 NVIDIA 的行缩放和主元选择次序求解。替换绝对值小于 1e-12 的主元时保留警告。原版局部牛顿迭代会用警告返回的解继续计算，平面求交分支则要求正常成功。前代过程跳过置换后右端向量的前导零，以免改变零的符号。

[独立矩阵回归](../solid-system-test.cc)包含换行、行缩放、相同行、零行、带符号的零、阈值两侧、接近线性相关的矩阵和相同主元分数。三元、四元和五元各测 10 万组，每组实验中正常求解 63,334 组，返回警告 20,000 组，拒绝 16,666 组。两种本地构建的状态与所有返回分量均和原版逐位一致。[三元摘要](results/release/three-equations.json)、[四元摘要](results/release/four-equations.json)和[五元摘要](results/release/five-equations.json)记录两端的输出摘要和分类数。正常解还按每行右端项与乘积绝对值之和检查相对残差，上限 1e-12。该残差检查不适用于替换主元得到的解。

## 性能范围

[五轮计时](results/release/division-timing.json)在 macOS arm64 Release 构建中各预热一次，交替执行顺序。每轮 9,216 个输入，先对照全部结果，再记录下列切割调用耗时的中位数。计时排除构造源实体、设置刀面、源标记、独立检查、排序和序列化。

| 调用 | 每轮中位数 | 每组平均耗时 | 相对原版 |
| --- | ---: | ---: | ---: |
| SMLib 两次单侧 NonManifoldBoolean | 2,657.24 ms | 288.33 μs | 1.00× |
| 本地一次双侧 DivideBody，串行构建 | 124.43 ms | 13.50 μs | 21.36× |
| 本地一次双侧 DivideBody，TBB 构建 | 125.25 ms | 13.59 μs | 21.22× |

原版执行两次通用布尔切割，本地复用一次平面分区。这个倍率只适用于获取两侧长方体切割结果的上述调用。TBB 构建也在单线程中执行这次平面切割，未测得额外的并行加速。

## 回归检查

共享矩阵和长方体参数域也用于其他查询。重新执行[局部曲面求交](surface-lines.md)的两种初始值各 100,000 组，以及[长方体面检查](flush.md)的 20,000 个实体、120,000 张面的面积、质心与 UV 数据，输出与原有报告一致。使用 Clang 21 对串行构建运行 ASan 和 UBSan，覆盖切割、三阶方程、线链、选面分割、实体、STEP、曲面和基础几何测试。

## 仍需验证的范围

这组结果只证明长方体样本的来源、关联点集合和坐标一致。通用布尔拓扑、任意曲面、近相切、远离原点时的整体验算与坐标变换仍需单独核对。遇到平行、触碰或无法确认孤立交点的分支，本地仍可能保留有符号距离交点。圆柱、圆台和直通圆管的轴向切割、未命中、穿过原边、带孔工具、选面和叉形多分块属于本地回归。

按[构建步骤](README.md)生成三个程序后执行

```sh
python3 -B "$SUITE/division.py" "$OUT/smlib-division" "$OUT/division-serial" \
    "$OUT/division-tbb" "$OUT/division.json" --timing "$OUT/division-timing.json" --runs 5
python3 -B "$SUITE/three-equations.py" "$OUT/smlib-system" "$OUT/system-serial" \
    "$OUT/system-tbb" "$OUT/three-equations.json"
python3 -B "$SUITE/three-equations.py" "$OUT/smlib-system" "$OUT/system-serial" \
    "$OUT/system-tbb" "$OUT/four-equations.json" --order 4
python3 -B "$SUITE/three-equations.py" "$OUT/smlib-system" "$OUT/system-serial" \
    "$OUT/system-tbb" "$OUT/five-equations.json" --order 5
```
