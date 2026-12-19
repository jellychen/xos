# Surface 算子与 Layer3D 的逐项实测

[全部 204 项](comparison.md) · [较慢项](slower.md) · [102,400 面实测](large.md) · [逐项签名、P50、P95 和倍率](comparison.csv) · [大网格 CSV](large.csv)

对照目录为 `/Users/gd/Desktop/Layer3D/web/code/kernel/turbo-shape/core/solid/surface/operator`，当前目录为 `components/turbo-shape/surface/operator`。核对两边 10 组 `op.h` 中的公开算子，按重载分别计数。旧目录 132 个声明全部映射到当前的 135 个重载。另测 69 个交互、辅助和扩展入口。构造函数、普通字段和内部实现细节不单独计数。

## 主要结果

小模型的 119 个可比公开重载中，当前串行版 20 个较快、45 个较慢、33 个相近、21 个波动。其中 75 个对齐了输出几何记录，41 个通过专项断言，两个随机噪声重载核对位移和拓扑，一个连通分量入口核对计数。另有 41 个可比的补充入口，4 个较快、19 个较慢、17 个相近、1 个波动。

102,400 面环体的 18 个共同入口中，当前串行版 4 个较快、10 个较慢、2 个相近、2 个波动。三角化的耗时从 57.146 ms 降到 25.891 ms，开启并行后为 19.546 ms。Catmull-Clark 细分从 114.034 ms 降到 94.150 ms，开启并行后为 89.444 ms。

六轮大网格中，以下操作的当前串行耗时每轮都更长。表中列出每次操作的中位数，单位为微秒。最后一列使用当前耗时除以旧版耗时，反映多花的时间。

| 操作 | Layer3D | 当前串行 | 当前并行 | 当前串行耗时为旧版的 |
| --- | ---: | ---: | ---: | ---: |
| 单面挤出并位移 | 22.917 | 2,869.959 | 832.480 | 125.23 倍 |
| 单面内插并位移 | 27.812 | 2,888.583 | 823.062 | 103.86 倍 |
| 环切 | 119.230 | 5,826.355 | 1,706.021 | 48.87 倍 |
| 全网面中心切分 | 30,194.000 | 35,392.626 | 31,842.333 | 1.17 倍 |
| 删除单面 | 3.646 | 6.354 | 6.104 | 1.74 倍 |

小模型中，单面挤出初始化的两版用时分别为 2,958 ns 和 3,125 ns，第一次 `SetOffset` 分别为 20.81 ns 和 2,096.36 ns。要解释差距，应优先分开测首次提交和后续拖动。旧版 `op_extrude_context.cc` 遍历记录直接改点。当前的[挤出](../../../../components/turbo-shape/surface/operator/face/op-extrude-context.cc#L67)和[内插](../../../../components/turbo-shape/surface/operator/face/op-haulout-context.cc#L64)在首次位移时提交候选拓扑。[环切](../../../../components/turbo-shape/surface/operator/edge/op-ringcut.cc#L119)先检查输入拓扑，完成后也会提交。[TryCommitTopology](../../../../components/turbo-shape/surface/mesh.cc#L2499)在拓扑不共享时会遍历候选网格。这些调用是后续性能剖析的重点，本次计时没有单独分解其占比。

## 如何读表

公开重载中，旧版能调用 129 个，119 个可按本组用例比较耗时。其余 10 个保留两边耗时和差异原因。补充入口有 45 个能调用旧版，其中 41 个通过结果核对。名称后缀对应当前头文件的重载顺序，从 1 开始。[签名表](comparison.csv)给出两边的声明位置和参数。

旧版关闭并行。主要结论比较旧版与当前串行版。当前并行列用于评估打开开关后的实际用时，有些算子本身只用一个线程。倍率为旧版中位数除以当前中位数，超过 1 表示当前更快。[此前局部优化的倍率](../local-edits.md)以 Turbo Shape 自身优化前的版本为基线，不能用来估计相对 Layer3D 的提升。

- 耗时之比超过 1.05，且至少 80% 的轮次中位数指向同一方向，才判为较快或较慢。小模型至少 10 轮，大网格至少 5 轮。任一方向差异均在 1.05 倍以内记为相近，其他情况记为波动。[分轮数据](rounds.csv)保留启动顺序和各轮中位数，单位为纳秒。
- 时钟一次跳变约 42 ns。如果任一版本整批时间的中位数低于 82 ns，就只展示用时。结果有差异、计时过短或无旧实现时，表内省略倍率。CSV 另列每版零读数的数量。
- 小模型分开测算子初始化和参数更新。同一个编辑内的连续调用分别计时，几何证据记录该组操作完成后的状态。大网格的内插与挤出包含上下文构造、创建拓扑和第一次非零位移。两张表的计时范围不同。

## 可比性与例外

[小模型驱动](../../surface-operator-audit.cc)使用单位盒、规则多面体、开口网格和专门构造的局部拓扑。各算子有独立的效果断言。共用编辑流程会核对半边互反、单扇区、边界环、欧拉示性数、面环、有限坐标和闭壳体积方向，并复查父分支、撤销及重做。读查询和工具状态通过专项断言验收。两版对照使用相同的拓扑检查，当前内核的常规测试还会对指定用例运行 Doctor。

[几何记录](../../surface-operator-evidence.h)按有效顶点记录索引、可往返的坐标、存在时的顶点 UV，以及按遍历顺序输出的有向面环。对照程序逐次核对输入、结果及断言状态。随机噪声使用时钟种子，两个重载核对选区、面环、未选点不动和选中点的位移长度 0.001，允许绝对误差 0.0000002。随机方向没有逐点对齐。通过所列用例不能推断任意网格上的行为。

| 公开入口 | 旧版行为和计时处理 |
| --- | --- |
| `DeformationOps.SetShrinkTarget`、`ShrinkWrap.2`、`EdgeOps.BridgeLoops` | 当前新增，旧版无对应声明 |
| `EdgeOps.Cut`、`Extrusion.1`、`Extrusion.2` | 旧版只有声明，`op_cut.cc` 为空，`op_extrusion.cc` 仅定义命名空间 |
| `DeformationOps.MirrorX/Y/Z` | 旧版镜像后闭壳有向体积变负，当前版保持外向绕序 |
| `DeformationOps.ConvexHull` | 两版均为单位立方体，八个角、十二个朝外三角形、每侧两个三角形均通过核对，三角剖分不同 |
| `DeformationOps.ShrinkWrap.1` | 旧版直接返回 false |
| `EdgeOps.Duplicate`、`Exhaustion` | 旧版分别产生重复有向边、零长边 |
| `FaceOps.Extract` | 旧版创建面后返回失败，`op_extract.cc` 的 `num` 保持为 0 |
| `FaceOps.PlanarizationCircular` | 旧版对扰动输入未通过共面断言 |
| `MiscOps.DumpCxxCode` | 旧版用 8 位整数写出 256 个角，解码结果为 0 |
| `StatisticsOps.PropagateConnected` | 双方只测两个分离立方体的分量计数。旧版导出分量时进程崩溃。`operator/statistics/op_enumerator.cc` 第 37 行从 1 开始编号，第 100 行直接用该编号访问长度等于分量数的数组。当前常规测试另查两个导出网格的拓扑和体积 |

补充入口中，旧版的 `OPCutPerformer.Calc` 直接返回失败，`RingcutContext.SetPercentOffset` 没有移动顶点，`ContortContext.RotateTo` 拖动结果与直接求值不一致，`NonManifold.Exec` 的边界环数量异常。这四项均保留记录并排除倍率。旧版挤边缺少实现，也无法准备其偏移上下文。

## 环境和样本

2026 年 12 月 19 日在 Apple M4、10 核、macOS arm64 和 Apple Clang 17.0.0 上测量。驱动采用 C++20 和 `-O3 -DNDEBUG`。[构建脚本](../../build-surface-pairs.py)核对两边的声明，独立编译原目录的 159 个实现文件，定义 `LAYER3D_NO_THREADS=1`。旧版基于 `b72b51ce9` 工作区，当前版使用本地工作区两套 xmake Release 静态库。旧版依赖只用于旧程序。适配只涉及测试驱动的接口拼写、可用入口和差异记录，内核互不链接。

1. 小模型让旧版、当前串行和当前并行三种程序按全部 6 种顺序轮流启动两遍。共 12 轮，每轮预热一次，再测 41 次，每个可用入口每版 492 条读数，共 [286,344 条](timings.csv.gz)。短查询按批次折算，微小写操作在 32 份独立准备的工具或网格上各做一次，计时后逐份核对。原始记录的 `ns` 是整批时长，除以 `batch` 得到单次耗时。[模型记录](models.csv.gz)用编号关联编辑输入和输出。
2. [大网格驱动](../../surface-operator-scale.cc)使用 `MakeSample(TORUS, 320, 320, false, 42)`，带顶点、半边、边和面标签。按全部 6 种启动顺序各测一轮，每项每轮预热一次，测三次，共 [1,008 条](large-samples.csv)。18 个共同入口的每次输出都核对顶点、边、面数和状态摘要，包括坐标位模式、连接、删除槽及四列标签。另与[此前存档](../scale.csv)交叉核对。加权细分只测当前版本。
3. 建模、创建父快照、测试端验证及序列化均在计时外。算子自身的首次写入、COW 和内部提交计入耗时。导出算子包含写标准输出。表中 P50 为全体单次读数的中位数，P95 为升序第 `ceil(0.95 × 样本数)` 项。大网格每版每项 18 个读数，P95 即样本最大值。

## 复现

在当前仓库根目录运行，Python 3.10 及以上可直接复核存档，不需要旧版程序。

```sh
bench=benchmark/turbo-shape
python3 -B "$bench/surface-pair-report.py" "$bench/surface-operator-report/layer3d"
```

重新测速时，以下命令适用于本机的 macOS arm64、xmake 和本地包布局。结果放到新建的临时目录。旧目录和内核路径有变化时可相应调整。构建完成后再开始采样，避免其他编译任务争用 CPU。

```sh
set -e
bench=benchmark/turbo-shape
work=$(mktemp -d)
old=/Users/gd/Desktop/Layer3D/web/code/kernel/turbo-shape
for enabled in n y
do
    mkdir "$work/$enabled"
    python3 -B benchmark/run-clean.py -y -m release --turbo_shape_only=y \
        --turbo_shape_threads="$enabled" -- /bin/zsh -ec '
        xmake build -j 8 ts-surface-operator-audit
        bin="$NXR_TEST_RUN_DIR/build/macosx/arm64/release"
        cp "$bin/libturbo-shape.a" "$bin/libts-uv-unfold.a" "$1/"
    ' -- "$work/$enabled"
done
python3 -B "$bench/build-surface-pairs.py" "$work/bin" --layer3d "$old" \
    --serial "$work/n" --parallel "$work/y" -j 8 \
    -I "$HOME"/.xmake/packages/g/glm/1.0.3/*/include \
    -I "$HOME"/.xmake/packages/e/eigen/3.4.0/*/include/eigen3
python3 -B "$bench/surface-pair-capture.py" "$work/bin" "$work/results"
python3 -B "$bench/surface-pair-report.py" "$work/results"
echo "$work/results"
```
