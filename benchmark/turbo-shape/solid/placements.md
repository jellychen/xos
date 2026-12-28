# 实体移动与仿射变换

[接口](../../../components/turbo-shape/solid/held/held-body.h) · [实现](../../../components/turbo-shape/solid/held/placement.cc) · [逐项结果](results/release/placements.json) · [计时原始值](results/release/placement-time.json)

以 NVIDIA USD BRep `3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5` 的 SMLib 为计算基准。产品库不链接原库。SolidCraft 的 `HeldBody.moved` 和 `HeldBody.transformed` 仍标记为部分对应。

## 计算顺序和发布条件

1. [三轴分解](../../../components/turbo-shape/solid/affine/principal-scales.cc)保留 `SmMatrix::SVDecompose` 的 Householder 约化、带符号范数、隐式 QR 和原始顺序。固定大小的中间矩阵都在栈上。禁用相关编译单元的 Clang 浮点融合，避免改变中间结果。
2. [放置](../../../components/turbo-shape/solid/held/body-motion.cc)按 `SmBrep::Transform(matrix, true)` 的正交分支或双框架路径处理。顶点先缩放再旋转，位移参与第一个加法。需要镜像时按 `SmAxis2Placement::MirrorPoint` 使用当前局部 XY 平面。按各缩放阶段镜像前的顶点包围盒重算模型容差。单位变换共享原件和原有容差。
3. 平面壳保持面号。反射时反向遍历外环和每条孔环，保留原起点，重配半边并验证原有边方向。采用本地平面表示和组壳检查。SMLib 在非均匀缩放下会把解析对象转换为 NURBS，两边内部表示和裁剪参数没有证明相同。
4. 只有完整候选通过 `Body::Check` 才能取得新对象。测试覆盖带孔拉伸、圆柱、圆台、空心管和球，检查旋转、缩放、单位变换、记录再导入、撤销及重做，并拒绝奇异、无穷、NaN、透视行、无效齐次分量和超大平移导致的精度丢失。非法矩阵只在本地做防护测试。
5. `Moved` 只接受正交且行列式接近 +1 的线性块。每个箱体同时调用两个入口，只有刚体组允许 `Moved` 成功。刚体分支核对顶点索引和成对半边数组。变换后统一的顶点容差由快照保存，导出时再展开。历史提交和撤销重做比对壳对象身份。

## 同输入结果

[驱动](../solid-placement-compare.cc)与[输入和比较脚本](placements.py)按原始角点位置确定长方体的八个顶点，逐个比较坐标的 binary64 位串，包括正负零。比较成功、流形标志、顶点边面数量、八个顶点和十二条边的容差，再用 `SmBrep::ComputePreciseProperties` 对照面积和体积。另查本地顶点相对输入矩阵的偏差、体积行列式关系和质心。串行和 TBB 报告逐字节一致。表中计数不包含下面单列的曲面探针。

| 组别 | 坐标、计数和容差逐位相同 | 面积逐位相同 | 体积逐位相同 | 面积最大相对误差 | 体积最大相对误差 |
| --- | ---: | ---: | ---: | ---: | ---: |
| 刚体移动 | 2,048 | 408 | 274 | 9.16e-16 | 1.98e-15 |
| 定向缩放 | 2,048 | 522 | 303 | 1.02e-15 | 2.17e-15 |
| 镜像 | 2,048 | 363 | 191 | 1.24e-15 | 4.94e-15 |
| 剪切 | 2,048 | 323 | 125 | 1.57e-15 | 4.02e-15 |
| 镜像与剪切组合 | 2,048 | 371 | 192 | 1.46e-15 | 3.10e-15 |

另有 100,000 组 3×3 矩阵的 21 个分解输出全部逐位相同。在 [球体驱动](../solid-ball-compare.cc) 的 `--held` 路径中，先生成实体再调用变换。4,096 组正交放置的球体和椭球，每组 242 个字段全部逐位相同，包含极点、节点、曲面和经线齐次点、边容差。两组统计都只代表测试范围。

## 曲面变换

八个固定探针使用原点处半径 2 的球或半径 2、高 4 的圆柱，分别旋转、沿 X 镜像、沿 X 放大两倍和剪切 x′ = x + 0.5y，最后统一平移 (2, 3, 6)。两端均成功并返回流形。[结果](results/release/placements.json)中的 `round` 依次保存成功、流形、积分成功和面积体积位串。原版四个球探针的积分调用都未成功，不能把占位零当成体积。

[球体放置](../../../components/turbo-shape/solid/construct/ball.cc)将顶点、独立经线和曲面分开处理。反射发生在分解的中间阶段时，先按 `SmSphere::IsNurbSurfaceSphere` 取经线及第一条非退化纬线的圆框架，再用 `CreateSurfOfRevolution` 的计算顺序旋转母线。经线角度大于 180° 加 1e-12 度时，改用 `SmSurfOfRevolution` 的纬线圆心。只在已知整球构造的对应分支采用该识别过程，不推广到任意样条。镜像保持经线边的原始方向，交换两侧参数。局部帧计算集中在关闭浮点融合的编译单元，避免不同链接顺序选择不同的内联实现。

另取两个独立随机种子，在旋转的局部坐标系中加入镜像、剪切或二者的组合。每个球体的 `--held-mesh` 路径验证 242 项记录，还独立核对面积或体积、二阶矩、边界框、UV 回代、法线与隐式曲面梯度、三角形外向性、焊接边配对及欧拉示性数。圆柱对比成功状态、流形和积分，并检查本地质心、体积、记录导入及撤销重做。

| 变换 | 球体全字段逐位一致 | 其中解析球标签 | 两端均通过流形检查的圆柱 | 圆柱面积最大相对差 | 圆柱体积最大相对差 |
| --- | ---: | ---: | ---: | ---: | ---: |
| 镜像 | 342 / 342 | 312 | 342 / 342 | 4.42e-9 | 8.10e-9 |
| 剪切 | 341 / 341 | 0 | 341 / 341 | 2.28e-7 | 6.80e-7 |
| 镜像和剪切 | 341 / 341 | 0 | 341 / 341 | 2.37e-7 | 6.67e-7 |

再用种子 428151 生成 10,000 个旋转后各轴独立缩放的球体，依次将第一轴叠加到第二、第三轴，再将新的第二轴叠加到第三轴。三次剪切系数分别从 [−0.55, 0.55] 取值，奇数号样本另作镜像。每组 242 个字段在串行、TBB 和 SMLib 间逐位一致。合并前述 4,096 和 1,024 组后，共 15,120 组。结果文件中的 `mixed_scales` 保存了该批输入与原版输出的 SHA-256。

1,024 个圆柱的面积、体积均未逐位相同。相对差以 SMLib 为分母，每组保留最大差异的输入及两端位串。另作独立校验，这批变换在精确算术下保持体积 16π。本地体积最大相对偏差 5.33e-15，原版积分为 6.80e-7。该公式只用来排查几何失真，验收仍以 SMLib 实际输出为准。

[椭圆截面检查](../../../components/turbo-shape/solid/topo/affine-audit.cc)核对成对的有理二次半壁、端面方向、内外壁比例和两端净空。破坏端面或内壁方向、改权重、移动控制点或令内外壁重合的五种样本均不能通过此项检查。此项用于本地流形验证，不能证明圆柱参数和控制网也与原版相同。带独立倒角裁剪的周期壳仍被拒绝，多次叠加变换和任意修剪曲面尚未逐一验证。

## 内存检查

Apple Clang 21 对本次比较程序和链接到它的实体代码统一启用 AddressSanitizer 与 UndefinedBehaviorSanitizer，保留容器越界检查。本次覆盖 10 万组分解、10,240 个箱体、4 个球体、1,024 个圆柱和启动自检，未报错。用 macOS `leaks --atExit` 单独运行串行程序的 4 个球体、1,024 个圆柱和启动自检，报告 0 个泄漏、0 字节。系统限制了受保护进程部分内存内容的显示。这些数据只覆盖本轮输入。

混合插桩对象和未插桩发布静态库时，曾在 `Detail::AddLoop` 的 `std::vector<Loop>` 扩容中出现容器报警。该构建混用了不同的标准库容器标注，完整插桩时未复现。Clang 17 的 ASan 在本机连空程序都无法完成初始化，复验使用 `DEVELOPER_DIR=/Library/Developer/CommandLineTools`。

## 性能

### 球体构造

[串行 Release 原始计时](results/release/ball-placement-time.json)使用上表同一批 1,024 组输入。计时前另跑 `--mesh`，确认直接 `Ball(center, radius, matrix)` 也与原版 242 个字段逐位一致，并检查渲染结果。时间包括本地直接构造带放置的实体或原版 `SmBrep` 分配、`CreateSphere` 和 `Transform`。读写、三角化、验证和结果销毁不计时。预热后交替执行七轮，取各批总耗时中位数再除以样本量。

| 每个球体 | 本地 µs | SMLib µs | SMLib 耗时 / 本地耗时 |
| --- | ---: | ---: | ---: |
| 镜像 | 58.26 | 1,143.42 | 19.63 |
| 剪切 | 728.78 | 2,612.79 | 3.59 |
| 镜像与剪切组合 | 686.24 | 1,580.14 | 2.30 |

这组数据只衡量直接构造。`HeldBody::Transformed` 还要保留原快照并复核新壳。剪切后的椭球走通用曲面积分路径，两个含剪切的组均未达到十倍目标。

### 长方体变换

[计时驱动](placement-time.cc)只计已建好长方体的一次 `Transformed` 或 `SmBrep::Transform`。两边交替先后执行，预热一轮，五轮各取每组 2,048 次的均值，再取中位数。计时后核对流形和坐标校验和。建模、输入输出、额外校验和结果销毁在计时外。原版原地修改，本地生成独立快照并检查。下表为此前的平面长方体基线，只衡量该批样本，不推算曲面、装配或整个内核的性能。

| 每个长方体 | 本地串行 µs | SMLib µs | SMLib 耗时 / 本地耗时 |
| --- | ---: | ---: | ---: |
| 刚体移动 | 10.066 | 11.293 | 1.12 |
| 定向缩放 | 10.069 | 328.544 | 32.63 |
| 镜像 | 10.405 | 81.020 | 7.79 |
| 剪切 | 10.291 | 663.779 | 64.50 |
| 镜像与剪切组合 | 10.651 | 373.822 | 35.10 |

## 复验

在仓库根目录按[构建说明](README.md)生成本地串行和 TBB 驱动，指定同一 SMLib 源码和静态库。用 Python 3.10 以上版本运行，不开启 Python 的优化模式。

```sh
SUITE=benchmark/turbo-shape/solid
for item in placement-compare ball-compare placement-time
do
    input="$SUITE/../solid-$item.cc"
    if [ "$item" = placement-time ]; then input="$SUITE/placement-time.cc"; fi
    clang++ -std=c++20 -O3 -DNDEBUG -ffp-contract=off -DTS_REFERENCE_SMLIB \
        -isystem "$SMLIB/inc" "$input" "$SMLIB_ARCHIVE" -o "$OUT/nv-$item"
done
for mode in serial tbb
do
    set --
    if [ "$mode" = serial ]; then set -- --timings "$OUT/ball-placement-time.json"; fi
    python3 -B "$SUITE/placements.py" "$OUT/placement-$mode" "$OUT/nv-placement-compare" \
        "$OUT/balls-$mode" "$OUT/nv-ball-compare" "$OUT/placements-$mode.json" "$@"
done
cmp "$OUT/placements-serial.json" "$OUT/placements-tbb.json"
python3 -B "$SUITE/placement-time.py" "$OUT/placement-time-serial" "$OUT/nv-placement-time" \
    "$OUT/placement-time.json"
```
