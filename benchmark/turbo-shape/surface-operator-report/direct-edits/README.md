# Surface 算子与 Layer3D 的性能差距

[区域内插与挤出复测](../../interactive-report/README.md)包含 Blender 有向面环对照、继承属性后的首次操作与连续拖动。下表保留此前批次的数据。

[全部 223 行 P50 与 P95](all.md) · [可筛选表](all.html) · [全部耗时增加项](regressions.md) · [环长与访问方向](ring.md) · [分配、拖动与镜像](cost.md) · [操作前后快照](history.md) · [保存与回滚分项](history-cost.md) · [逐步验收](history-stress.md) · [镜像效果验收](mirror-effects.md) · [环切与滑边的连续拖动](context.md) · [首次操作和连续拖动](offsets.md) · [中文 CSV](all.csv) · [小模型 204 项](comparison.md) · [大网格 19 项](large.md) · [独立复测](repeat.md) · [较慢项](slower.md) · [按签名查 P50 与 P95](comparison.csv)

横向对照使用相同驱动和输入。旧版从 `/Users/gd/Desktop/Layer3D/web/code/kernel/turbo-shape/core/solid/surface/operator` 独立编译，当前版来自 `components/turbo-shape/surface/operator`。当前版的构建和运行都不需要旧仓库。135 个公开重载来自 10 组算子头文件，另有 69 个交互上下文、辅助工具和专项诊断入口。大网格 19 行是同一批入口的另一种负载。

## 本轮结果

| 范围 | 入口 | 可判速 | 当前串行较快 | 相近 | 较慢 | 波动 | 计时过短 | 结果有差异 | 无基线 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 小模型公开重载 | 135 | 119 | 81 | 23 | 3 | 12 | 0 | 10 | 6 |
| 小模型补充入口 | 69 | 40 | 28 | 5 | 2 | 5 | 1 | 4 | 24 |
| 其中的上下文更新 | 24 | 18 | 13 | 0 | 1 | 4 | 1 | 2 | 3 |
| 102,400 面首轮 | 19 | 18 | 9 | 3 | 3 | 3 | 0 | 0 | 1 |
| 102,400 面独立复测 | 19 | 18 | 10 | 3 | 3 | 2 | 0 | 0 | 1 |

[独立复测](repeat.md)中每版每个入口有 42 个样本。按 Layer3D 和当前串行的中位耗时比较，环切从 121.750 变为 66.291 微秒，内插从 24.105 变为 16.062 微秒，挤出从 21.438 变为 16.416 微秒。环切跨越 320 个四边形，耗时随切线长度和触及的属性页变化。[环切专项](ring.md)将两个访问方向和多种环长分开统计。首次全量测量的前几轮有后台文档任务，小模型已在其他任务结束后重采。大网格保留首轮与独立复测两份数据，不混合取值。

119 个可判速的公开重载中，15 个当前串行 P95 超过旧版 P95 的 1.05 倍。P95 只描述所测批次，不套用 80% 的轮次要求。[全部耗时增加项](regressions.md)还包括相近、波动以及只有 P95 增加的项目。拖动时单次写入的时间见[挤出与内插](offsets.md)和[环切与滑边](context.md)，采样不含绘制、输入事件或界面历史。

## 编辑效果与镜像模式

[逐项几何预期](../../surface-history-effects.h)覆盖历史压力测试的 23 类编辑。再以[独立镜像验收](mirror-effects.md)检查 592 种配置，以及 20 类算子共 100,000 组直接、关闭镜像、开启镜像的对照。四个故意改错坐标、面角 UV、边标签或面标签的闭合流形都被效果检查识别。

对照已有 Blender 5.1.2 样本，每条镜像路径的 1,130 例中有 999 例直接匹配。72 例删除内壁后匹配外壳，56 例固定开裂的接缝，3 例拒绝并回滚。另有 384 个关闭镜像的用例直接匹配。不同处理的 131 例详见[分类统计](mirror-blender.csv)。这组数据没有覆盖任意输入或所有参数。

## 限量快照与回滚

[History 示例](../../../../components/turbo-shape/doc/surface/example-history.md)演示在同一网格上保存、按编号恢复和降低上限。默认不限量，0 表示清空并暂停记录。达到上限会按保存顺序淘汰最早的版本。回滚保留其他快照，重做需预先保存操作后状态。独立保存的网格或外部引用仍可持有数据页。回滚后重新获取属性句柄和拖动工具，重新求值镜像。

- [保存、环切与回滚分项](history-cost.md)在 8 个名额已满时测量，保存耗时包括淘汰旧版本。102,400 面的合计 P50 从 Layer3D 的 164.292 微秒降到当前串行的 85.084 微秒，当前限量 API 为 86.918 微秒。1,024 面的单独回滚从 1.354 微秒变为 1.729 微秒，当前串行合计 P95 也高于原版。
- [逐步压力测试](history-stress.md)每种构建执行 10,000 步，覆盖从 0 到 12 的容量，9,184 次有效保存，12,326 次按编号恢复和 9,182 次淘汰。1,024 个模型共 20,011 条带属性的实际编辑，另有 86 条仅用于复现旧版删除行为。公开删除拒绝这些选区后，核对原数据和属性不变。另有 100 个单体超过 10 万面的模型、657,413 个局部测试和 1,000 组镜像序列。
- [快照、回滚和重做](history.md)还覆盖 33 组编辑。检查有向边、半边配对、顶点扇区和面环，允许穿模或位置重合。回滚后逐字比较保存前的坐标、拓扑、删除槽、属性表和已赋值的测试列，包含点、边、半边和面标签、选择标记、两种 UV、顶点颜色及点面法线。压力测试和采样分别运行，不向运行库注入测试逻辑。
- [限量测试](../../history-limit-test.cc)独立验证跨历史编号、已淘汰编号、空记录以及属性对象在最后一个所有者释放时析构。Apple Clang 21 的 ASan 和 UBSan 跑完 10,000 步未报错。macOS `leaks --atExit` 对另一个独立构建的同一用例报告 0 个泄漏、0 字节。结果只覆盖本次执行路径。
- 自定义属性中的指针遵循原类型的所有权语义，外部对象内容需调用方另存。新拓扑的属性来源由具体算子决定，部分新增面使用属性默认值。镜像参数和 UI 状态由调用方另存。

## 结果差异与适用范围

- 公开重载中有 10 项输出或行为有差异。凸包覆盖同一立方体但对角线不同。三轴镜像、缩裹、复制边、抽边、面提取、圆形平面化和 C++ 导出涉及旧版绕序、占位返回、重复有向边、零长边、返回状态、共面或大面角数溢出。原始记录保留每项用例的现象，均未参与速度排名。
- 6 项公开重载无有效实现可对照。指定缩裹目标、新缩裹重载和边界桥接为新增接口，切边和两个边挤出重载在旧目录里仅有声明。
- 24 项上下文更新未创建快照或复制网格。135 项公开重载中有 26 项调用了 `MakeSnapshot`，29 项触发过网格复制构造或赋值。两类有重叠，不能相加。普通环切初始化仍用一次工作网格避免断条或闭环失败时留下半个结果。连续拖动不会重新走该路径。
- 测试验证本轮覆盖的选区和参数。入口全部执行过，不能由此推出分支覆盖率达到 100%、所有模型没有自交或任意输入的结果都正确。

## 怎样读表

1. 对比原版以 **Layer3D 与当前串行** 为主。两者都关闭并行。开启并行的版本单列，开关不会把每个局部操作自动变成多线程工作。
2. 可筛选表的耗时为微秒，中文 CSV 的耗时为纳秒。相对旧版的耗时变化等于 `(当前耗时 / Layer3D 耗时 − 1) × 100%`。负数代表耗时减少。分表倍率是旧版耗时除以当前耗时。
3. 较慢一方的中位耗时超过另一方的 1.05 倍，且至少 80% 的轮次方向一致，才判定快慢。比值在 `[1/1.05, 1.05]` 内归为相近。其余归为波动。单批任一中位数低于 82 ns，单列为计时过短。P95 取所有观测按升序排列后的第 ⌈0.95n⌉ 项。
4. [修复前](../layer3d/README.md)和[移除整网检查后](../local-topology/README.md)是两次独立测量。它们的串行中位数用于回看优化过程。当前版和旧版的横向差距只使用本轮交替采样的数据。
5. 小模型分开记录 `FaceOps.Extrude.1`、`FaceOps.Inset` 的初始化以及 `ExtrudeContext.SetOffset`、`HauloutContext.SetOffset` 的首次位移。后两项各测 32 个独立分支的第一次写入。大网格同名的两个面算子包含创建上下文和首次位移。环切在两种负载中都使用空上下文。不能用其中一个阶段代替整个编辑过程。

## 代码路径

- 环切按条带连续分边和连弦。折叠边只读取端点连接和相关面环。顶点合并收集选中顶点的面扇区，按局部链接重建。网格填充和三角化按各自的连接要求组面。
- 一次性滑边沿原版的轨道位移写点，单边入口省去整张网格大小的选区数组。顶点倒角先确定共边的可用距离，再按选中顶点依次切角。
- 挤出、内插和拉边与 Layer3D 一样，在初始化时就连接侧壁。第一次位移前存在坐标重合的角点。后续位移直接按起点和方向写坐标，保留新改动的独立属性。取消由调用者恢复 COW 快照，切换历史版本或重建拓扑后需丢弃旧工具。槽位数保护无法识别所有顶点数相同的版本替换。[交互示例](../../../../components/turbo-shape/doc/surface/operator/example-drag.md)包含取消过程。
- 环切在初始化时分边和连弦。传入上下文时，保存新顶点轨道和需要插值的属性端点。后续位移按绝对比例写入，接缝两侧的 UV 分别计算。原网格与上一帧均不由上下文保留。删面在选区确定只剩单一顶点扇区后就地摘除。两面合并与单边溶解共用局部移边逻辑。球化、锥化、扭曲和正行列式变换只分离坐标列。
- 默认编辑不对无关组件做流形、自交、翻面或退化验收。显式启用的细分防翻折和诊断仍由 Doctor 处理。要求桥接后整个网格闭合时需要查看其余边界。平滑、全网细分、焊接重映射、参数化和更新已有法线缓存仍会遍历求值范围。

## 计时与正确性证据

- 机器为 Apple M4、macOS arm64、Apple Clang 17，驱动使用 C++20、`-O3 -DNDEBUG`。三种构建按 6 种启动顺序轮换。小模型重复两遍，共 12 轮，每轮逐项预热一次、记录 41 次。每版每个可执行入口有 492 个读数，共 [286,344 条](timings.csv.gz)。[几何记录](models.csv.gz)与数据表的输入、输出编号对应。
- [大模型](../../surface-operator-scale.cc)使用四列属性标签的 320 × 320 四边形环面。6 轮每轮预热一次、记录 3 次，每版每项 18 个读数，共 [1,008 条](large-samples.csv)。在计时外检查半边、单顶点扇区、边界、数量、体积范围和父分支，再比对坐标位模式、连接、删除槽和标签组成的摘要。[每轮中位数](rounds.csv)保留了进程顺序。
- [小模型驱动](../../surface-operator-audit.cc)对每个入口单独断言。几何记录核对顶点、坐标、有向面环和可用的 UV。读查询、状态操作及无几何输出的方法使用专项断言。两个随机噪声重载检查未选中点、位移幅度和连接。结果不同、旧版无法通过断言、仅有声明或没有实现的入口均不计算倍率。
- [两种 Release 回归](release-tests.csv)各 64 项。局部测试包含 1,596 种非空选区、9,576 次操作，另验收未修改的远处立方体和撤销重做。计时外验证各案例，统计只反映已覆盖输入，不构成任意拓扑或所有参数的证明。
- [逐入口调用次数](inspections.csv)来自独立插桩的串行程序。135 个公开入口在这组用例内均未调用整网拓扑检查、Doctor 全量诊断、自交扫描或折叠空间索引。诊断对照项 `Shell.AcceptShell` 命中一次整网检查，`UVOps.Unfold` 查询一次三角形网格类型。显式诊断和专门查询单列。
- 24 个名称含 `Context.` 的更新入口均未触发 `MakeSnapshot`、网格复制赋值、整体状态交换、分边、连弦或加面。插桩在同一驱动的初始化阶段能记录这些调用。环切专项测试另检查共享坐标页在第一次写入后分离，后续无新快照时复用同一页，半边连接页始终与中间快照共用。壳厚控制通过弱引用识别调用者的撤销和重做，弱引用不持有数据页。
- [拖动对照](context.md)单独给出本仓库变更前后数据，另有 [1,024 个网格的逐帧摘要](ring-controls.csv.gz)。Layer3D 的环切上下文没有在对照用例中移动顶点，表中不为它计算拖动加速比。
- [固定编辑区测试](../../surface-operator-locality.cc)只在首个立方体操作，附加 0、170、17,066 个远处立方体。[串行](locality-serial.csv)和[并行](locality-parallel.csv)各记录 7 个操作、3 档大小、每档 71 个样本，完整验证在计时外。

## 复核与重跑

在仓库根目录运行以下命令，可以从保存的原始计时和输出证据重新验证汇总表。加 `--write` 可在重采样后更新生成文件。

```sh
bench=benchmark/turbo-shape
reports="$bench/surface-operator-report"
python3 -B "$bench/surface-operator-delta.py" "$reports/layer3d" "$reports/direct-edits"
python3 -B "$bench/surface-operator-table.py" "$reports/direct-edits"
python3 -B "$bench/surface-offset-capture.py" "$reports/direct-edits"
python3 -B "$bench/surface-context-report.py" "$reports/direct-edits"
python3 -B "$bench/surface-cost-report.py" "$reports/direct-edits"
python3 -B "$bench/surface-history-report.py" "$reports/direct-edits"
python3 -B "$bench/surface-history-cost.py" "$reports/direct-edits"
python3 -B "$bench/surface-history-stress.py" "$reports/direct-edits"
python3 -B "$bench/surface-mirror-effects.py" "$reports/direct-edits"
python3 -B "$bench/surface-ring-report.py" "$reports/direct-edits"
```

重新测量使用[双仓库编译与采样命令](../layer3d/README.md#复现)。大网格二次复测交换两版运行先后，每版每入口 6 轮，每轮预热后测 7 次，每版每项另测 42 次。独立检查计数时，用同一份串行库和头文件搜索路径。

```sh
python3 -B "$bench/surface-pair-capture.py" "$work/bin" "$work/results" --repeat-only
python3 -B "$bench/surface-operator-inspections.py" "$work/n" "$work/results/inspections.csv" \
    -I "$HOME"/.xmake/packages/g/glm/1.0.3/*/include \
    -I "$HOME"/.xmake/packages/e/eigen/3.4.0/*/include/eigen3
```

编译得到三个 `*-offset` 程序后，用同一输出目录重测拖动。

```sh
python3 -B "$bench/surface-offset-capture.py" "$work/results" --programs "$work/bin"
```


[环切复测程序](../../surface-context-drag.cc)无参数时逐批计时并把初始、左、右三种状态的摘要写入标准错误，传入 `--verify` 后导出 3,072 个选边用例。重跑改动前后的实测需要同一驱动分别链接当时留存的串行库、当前串行库和当前并行库。三份文件分别命名为 `ctx-before-serial`、`ctx-after-serial`、`ctx-after-parallel`，逐帧输出保存到各程序同名追加 `.csv` 的文件。将所在目录传给 `surface-context-report.py` 的 `--programs`。仅复核已保存的汇总无需旧二进制。

使用 `build-surface-pairs.py` 时附加 `--allocations --history --ring`，按需生成分配、回滚和环切程序。给对应的报告脚本传入 `--programs "$work/bin"` 可重新采样。前后版本对照需保留优化前单独编译的 `before-alloc`、`before-drag`、`before-drag-alloc`、`prior-ring` 和 `prior-ring-alloc`。仓库仅保存原始读数和摘要，复核报告不需要这些可执行文件。

[镜像验收脚本](../../surface-mirror-effects.py)使用 `--programs "$serial" "$parallel"` 读取两套 Release 测试程序，分别调用已有的 Blender 样本、解析盒体与镜像模式用例。生成的镜像算子耗时表只统计串行构建。
