# 双半径倒圆的支撑面与积分复测

[分面原始统计](results/release/mitre-support-charts.json) · [整件统计](results/release/mitre-support.json) · [超差用例表](results/release/mitre-support.csv) · [上次对照](mitre-march.md)

## 为什么闭合实体的分面积分仍会超差

固定版 NVIDIA USD BRep `3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5` 通过 `SmFace::ShrinkGeometry` 裁剪原始滚圆面，保留生成直线的尺度、方向与微小倾斜。此前内核从已验证的拓扑端点重建标准四分之一圆柱。轴向恰好竖直时，沿 Z 的体积通量为零。原版拟合轴稍有偏移，高阶体积矩会放大这一差别。

[倒圆构造](../../../components/turbo-shape/solid/blend/straight.cc)现在只在两条正交边、半径不等、远端自由且箱体与原点及坐标轴对齐时保留两条拟合母线。计算[分面参数图](../../../components/turbo-shape/solid/topo/fillet-chart.cc)时，按本地裁剪范围还原直线区间和两次归一化，再围绕拟合轴回转生成有理面。产品只读本地尺寸、选边和半径，不读取对照程序的曲面或参数。

圆柱可被另一实体复用。相同的半径、轴和可见高度无法证明原始母线也相同。用 12.5 和 14 两种箱体高度、2.5 和 5 两种大半径构造相同小圆柱，误用前者的母线曾使后者体积从 5490.483 变成 5467.055，闭合检查仍通过。现在复核首尾径向、轴向、起点、原始长度和半径。不匹配时按当前拓扑重建。在[常规测试](../solid-mitre-test.cc)中，`ReusedCylinder` 分别覆盖 Y、Z 轴、原件析构、带拟合和不带拟合的曲面重导入，`ReferenceFlux` 固定原来最大误差的第 6118 号输入。

## 结果与边界

两端独立建模，仍使用 1e-9 阈值。每件检查 12 个顶点、18 条边、8 个有向面环、三次交线及其节点与控制点、面积、体积、重心。空间采样包含 65 个等参数位置和 65 个弦向截面。完整[比较代码](mitres.py)保留浮点逐位相同和满足容差两种计数。

| 组别 | 通过次数 / 总次数 | 空间交线逐位相同 |
| --- | ---: | ---: |
| [两组固定输入](results/release/mitre-support.json) | 8,000 / 8,000 | 11 |
| [连续尺寸](results/release/mitre-support-continuous.json) | 480 / 480 | 0 |
| [48 种朝向](results/release/mitre-support-orientations.json) | 1,104 / 1,104 | 1 |
| [两种选边顺序](results/release/mitre-support-orders.json) | 10,016 / 10,016 | 11 |

选边次序仍有影响，保留了 17 对体积差超过 1e-9 的原版样本。上述 19,600 次包含同一箱体的不同顺序，分面检查又复用了其中的 2,000 件。各组不能相加当作不同模型数。固定及连续尺寸组的 `FilletEach` 与 `FilletRadii` 原始输出相同。串行、开启 oneTBB 的构建和 AddressSanitizer、UndefinedBehaviorSanitizer 插桩构建在这 8,480 次的输出也相同。

| 4,000 张面 | 逐位相同 | 通过容差，含逐位相同 | 最大误差 |
| --- | ---: | ---: | ---: |
| 支撑网与参数范围 | 436 | 4,000 | 2.253e-12 |
| 节点 | 440 | 4,000 | 8.225e-13 |
| UV 控制点 | 0 | 4,000 | 3.375e-11 |
| 每面全部 26 个积分量 | 0 | 4,000 | 7.948e-10 |

前三行取分量绝对差。积分量按绝对差除以 max(1, 原版值绝对值) 计算。此前有 408 张面超差，最大误差 3.103e-8。现有剩余误差仍包括参数范围、投影曲线和节点的末位差异。结果只覆盖所列分支，不能推断任意裁剪、自交、曲面间倒圆或三条不同半径棱的交会均已对齐。

[母线单项试验](mitre-trim.cc)单独提供原版两个 V 界限，控制网仍从箱体尺寸、选边和半径独立生成。串行、oneTBB、插桩版的 4,000 张面共 96,000 个齐次控制点分量都与原版逐位相同。这一步只验证给定区间后的转换。表中 436 张逐位相同是从箱体独立建模的结果，不能用单项试验替换。

[压力测试](../solid-mitre-test.cc)在串行和 oneTBB 下分别运行 10,000 组，另以插桩版检查 128 组。原始箱体、旋转平移后的实体、显示焊接、失败隔离、取消、撤销和重做均有覆盖。新增的跨实体复用和内存记账回归已加入最终短测、压力测试及插桩检查。macOS `leaks --atExit` 在两种构建的倒圆短测和带面倒角测试中均报告 0 字节泄漏，检测范围限于这四个进程。

## 验证用时

[计时脚本](mitre-speed.py)先逐位比较前 1,000 件双端两种采样的 780,000 个坐标，再交替运行五次。两端距离均由 Python `math.dist` 计算，每轮检查全部最大距离。[采样与距离比较 CPU 时间](results/release/mitre-support-samples.json)中位数为 1.317 秒和 0.0936 秒，约 14.07 倍。此范围不含建模、输入解析、拓扑核对和报告生成。三组整件报告分别用 Python 与独立 C++ 采样器从头比较，JSON 文件逐字节相同。

[建模计时](results/release/mitre-support-time.json)单独使用 `operation_ns`。同一台 Darwin arm64 主机上用串行 Release 比较改动前后的前 1,000 件，每轮核对各自的原始输出。首次整批五轮的每件中位数从 2.018 毫秒变为 3.666 毫秒，单轮波动约 1.84 至 9.83 毫秒。再按每 100 件交替顺序复测四轮，每件中位数从 1.971 毫秒变为 1.882 毫秒，约 1.05 倍。含进程启动、解析和导出的总 CPU 时间比约 1.03 倍。两种调度测出的方向不同，不能认定建模本身有稳定加速。

更大范围的 `ts-solid-test` 和 `ts-solid-patch-test` 同时保留了既有的解析差异。1,632 次张量面接缝导数比较中 13 次超出形状阈值，48 例短区间中 34 例超过 1e-10，257 例圆距离和标架检查中分别有 231 和 205 次超出解析阈值。1,024 组原版屋脊控制网重放复现 126 次解析漏解。这些记录与双半径倒圆的验收集分开。

## 复测

在本目录先依照[上次的复测命令](mitre-march.md#复测)生成输入与输出。若同时保留上轮基线程序输出，固定组使用 `--before` 和 `--baseline results/release/mitre-march.json`。可选的 C++20 采样器不链接任一内核。未传 `--sampler` 时仍全部使用 Python。

```bash
set -e
c++ -std=c++20 -O3 -ffp-contract=off -fno-builtin-pow -shared -fPIC \
    mitre-samples.cc -o "$OUT/mitre-samples.so"
python3 -B mitre-speed.py "$OUT/mitre-samples.so" "$OUT/smlib-operations.boundary" \
    "$OUT/operation-serial.boundary" "$OUT/samples.json"
python3 -B mitre-boundary.py -j 4 --sampler "$OUT/mitre-samples.so" \
    --reference "$OUT/smlib-operations.boundary" --serial "$OUT/operation-serial.boundary" \
    --tbb "$OUT/operation-tbb.boundary" --each-serial "$OUT/serial.boundary.each" \
    --each-tbb "$OUT/tbb.boundary.each" --output "$OUT/fitted.json" \
    --differences "$OUT/fitted.csv"
cmp "$OUT/boundary.json" "$OUT/fitted.json"
```

将 `mitre-trim.cc` 分别与串行、oneTBB、插桩版内核链接。使用下列命令同时取得独立建模和给定区间的两组证据。报告的 `fixed_intervals` 只保存第二组。

```bash
python3 -B mitre-charts.py "$OUT/smlib-operations" "$OUT/operation-serial" \
    "$OUT/operation-tbb" "$OUT/mitre-support-charts.json" --jobs 4 \
    --fixed-intervals "$OUT/trim-serial" "$OUT/trim-tbb" "$OUT/trim-sanitized"
```
