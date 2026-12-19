# Surface 算子逐项验收

本轮从 `components/turbo-shape/surface/operator` 的 10 组 `op.h` 提取 99 个方法名、135 个公开重载。每个重载都有独立计时和针对结果的断言。LLVM 的单程序记录也确认 [surface-operator-audit.cc](../surface-operator-audit.cc) 执行过全部 135 个入口。另测 66 项独立功能及交互更新，以及 3 项内部厚度辅助函数。构造函数、普通字段和内部实现细节不按公开算子计数。

- [可筛选总表](direct-edits/all.html)和[中文 CSV](direct-edits/all.csv)合并小模型 204 个入口与大网格 19 项。另见[去掉整网检查后的第一次实测](local-topology/README.md)。
- [全部 223 行 P50 与 P95](direct-edits/all.md) · [位置更新的专项对照](direct-edits/context.md) · [挤出和内插](direct-edits/offsets.md)
- [逐项对比 Layer3D](direct-edits/comparison.md)列出旧版、当前串行及并行的计时、倍率与验收结论。另有[较慢项](direct-edits/slower.md)、[大网格对照](direct-edits/large.md)和[测量方法与限制](direct-edits/README.md)。
- [局部连接和扫描次数](direct-edits/README.md)记录两种构建的 62 项回归及逐入口检查。[修复前的对照](layer3d/README.md)保留原始数据。以下性能和覆盖率表属于此前阶段。
- [此前逐入口耗时和 P95](timings.md)列出全部 204 项。名称末尾的数字表示该方法在头文件中的重载顺序，从 1 开始。[完整签名和计时汇总](summary.csv)列出声明位置、批次数、未分辨的零读数。
- [五项局部操作前后对照](local-edits.md)保留三种网格规模的[570 条原始计时](local-edits.csv)和[分组验收数据](removal-cases.csv)。
- [十万面网格实测](scale.md)覆盖 19 种编辑，附[逐次计时、输出数量和摘要](scale.csv)。
- [执行证据](operator-signatures.csv)列出每个签名对应的源代码、调用次数、触达的测试程序和未覆盖行。[逐文件覆盖率](operator-lines.csv)只统计本目录。
- [小模型原始计时](timings.csv.gz)保留全部 63,240 条记录。[逐项历史对照](../operator-results.csv)由两种构建重新生成，两份都与存档逐字节一致。

## 验收结果

两种 Release 构建各通过 61/61 项常规回归。扩展测试共 38 个程序、118 份执行记录。下表仅汇总本目录的 165 个有 LLVM 计数的源文件。

| 范围 | 命中数 | 总数 | 比例 |
| --- | ---: | ---: | ---: |
| 公开 OP 重载 | 135 | 135 | 100% |
| LLVM 函数 | 650 | 650 | 100% |
| 可执行行 | 11,286 | 12,817 | 88.05% |
| 代码区域 | 7,621 | 8,469 | 89.99% |
| 分支方向 | 4,954 | 6,698 | 73.96% |

分支覆盖仍有缺口，尤其不能据此推断任意拓扑、任意参数都会成功。每个签名后的测试名可用于查阅具体验收条件。计时在普通 Release 程序中完成，覆盖统计来自单独的插桩构建。

| 分组 | 重载数 | 正确性依据 |
| --- | ---: | --- |
| 顶点 VertexOps | 23 | 位置与选区、方向、角切和扇形挤出的不同面数、合并中点、焊接映射、夹点分离 |
| 边 EdgeOps | 29 | 端点和法线、环闭合、中点、桥接锚点与体积、开口数量、返回句柄、抽出条带 |
| 面 FaceOps | 28 | 面环、面积方向、共面性、挤出体积、独立选区、细分数量、三角网格类型 |
| 变形 DeformationOps | 21 | 逐点坐标、外向绕序、包围体、半径、投影目标、补洞后闭合、壳厚与体积 |
| 边倒角 Chamfer::E | 5 | 选择与清空、三段倒角、新网格与直接会话的状态一致 |
| 点倒角 Chamfer::V | 7 | 选择与清空、插入面、控制上下文与重复绝对偏移 |
| 参数化 ParameterizationOps | 3 | 三种投影均写出有限且有变化的 UV，模型坐标不变 |
| UV UVOps | 7 | 两个三角形沿对角线拆为两个 UV 岛、边界、展开面积、错误选择不写入 |
| 统计 StatisticsOps | 8 | 单位盒解析值、最远点、连通分量数量和独立体积 |
| 存储 MiscOps | 4 | 有效槽比例、压缩结果、实际解析 C++ 导出的坐标、索引和角点数 |

编辑使用带标签的独立输入。共用的 `Edit` 流程在计时外检查半边互反、单扇区、边界环、欧拉示性数、有限坐标、面环和闭壳有向体积，并比对原始分支、回滚与重做的状态。单独的读操作、返回新网格的操作以及交互入口有各自的检查。特定测试会调用 Doctor。覆盖的所有流形输入用例均未出现非流形输出。夹点分离的输入特意包含非流形顶点，拆扇允许保留同位置的点。几何穿插和流形连接分开判断。

## 局部编辑的正确性

[独立回归](../surface-removal-test.cc)分别链接优化前、优化后的并行库和优化后的串行库。先从原始角点求出需要删除的所有面，再统计保留面组成的边界图。对输入流形，保留面在某顶点形成多个不相连的扇区时，该点的边界度数至少是 4。这个判据与内核按半边顺序旋转的实现相互独立。

| 试验 | 接受 | 拒绝 | 核对内容 |
| --- | ---: | ---: | --- |
| 六组网格的全部非空选择 | 337,488 | 318,890 | 四边形与三角形开口网格、闭合环面，选面、边或点时的边界度数，保留下来的有向面环和槽位 |
| 溶解边和两侧半边 | 612 | 132 | 有洞的曲面、混合多边形棱柱、已有删除槽的输入，共用多条边时拒绝合并 |
| 切分端盖及删除扇区 | 155 | 136 | 3、4、5、17、257 边形的中心坐标、三角面绕序、连续和分离扇区 |
| 合计 | 338,255 | 319,158 | [分项结果](removal-cases.csv) |

657,413 个用例均按预期接受或拒绝。成功时检查半边互反、单扇区、边界环、非零面面积、坐标和标签，再完整撤销和重做。拒绝时检查输入仍共享原有 COW 存储且序列化内容相同。另测临时夹点消失、重复句柄、失效槽、损坏面环、错误类型的属性列。额外断言没有计入上表。

在两份并行程序上另做逐字节对照。临时测试驱动在每次进入 `CheckHistory` 时按顺序输出接受标记、64 位字数和 `SurfaceState` 的全部 32 位字。两个输出流共同比较了 1,746,745,761 字节，无差异。内容含坐标位模式、连接、删除标记和四个自定义属性列。两份优化后程序的分组计数和状态摘要也都与基准一致。修改过的算子、`mesh.cc` 与专项驱动经 UBSan 插桩复测无报告，其余对象使用普通 Release 库。

局部操作约定输入是流形。删除前只检查会新露出的边界，若整组选区留下两个分离的扇区就拒绝。操作允许产生开口，保留原有顶点身份。溶解边时，两面只能共享所选边的两个端点。单面中心切分沿有向环连接新中心，并保留可见性、纹理和颜色插值逻辑。上述操作不扫描远处已损坏的组件，自交由调用方按需交给 Doctor。

## 发现和修复

1. 空网格的多级共面细分原来忽略单级失败，Catmull-Clark 也报告成功。现在两者均返回失败并保持原状态。
2. `DumpCxxCode` 曾把 256 个角点导出为 0。现在普通面保留字节计数，大多边形使用足够宽的类型。脚本同时重读 4 边形和 256 边形。
3. UV 接缝选择夹带无效边时曾写入有效前缀并返回成功。现在先验证选区中所有边句柄。对已删除、无效或孤立的接缝顶点返回失败。
4. `Chamfer::V::NonManifold::Exec` 曾把夹点直接交给只接受流形顶点的倒角。现在先在独立分支拆开边界扇区，以原始边界半边定位各自的角点，再统一倒角。测试检查两片独立边界以及原接触已消失。

拉普拉斯平滑的交互滑块沿用 Layer3D 语义。首次求值按顶点顺序更新，后续拖动在保存的起点与目标之间插值。以 5% 初始化再拖到 15% 时，目标点与一次性从原网格计算 15% 可能不同。专项使用双精度独立重算按边长平方倒数加权的顺序迭代和滑块插值。

## 原版对照与限制

135 个重载中有 132 个能映射到原仓库声明。声明对应、执行覆盖与数值等价分别记录。两种构建各自通过 [97 组核对](../check-reference.py)，其中包括 100,000 组解析盒体与截面，以及 17,075 个原版倒角结果。1,000 个模型上有 19,626 条适用历史。19,329 条首次执行匹配原版，84 条涉及旧版边界夹点，68 条涉及退化目标，另 145 条更换为双方合法的边。这 297 条单独记录，未计入首次完全相同的结果。

[全量对照](layer3d/README.md)独立编译了 Layer3D 的 159 个原始实现文件。132 个原始声明中有 129 个能实际调用，119 个通过本组用例的可比性核对。[变形与拖动专项](../operator-retest/README.md)另保留上阶段测量。下面的常规表比较 Turbo Shape 的串行和并行构建，五项局部操作的倍率专指本次优化前后的 Turbo Shape，两版均开启并行编译开关。

上一轮 macOS `leaks` 对专项程序一次启动、一次预热和两次测量报告 0 字节泄漏，系统限制了受保护进程内存内容的展示。UBSan 对专项驱动、修改过的算子实现和两个厚度辅助文件跑过预热与五次测量，未报告错误。其余对象链接普通 Release 库。ASan 在运行库初始化阶段停滞，未进入用例。

## 计时方法

在 Apple M4、macOS arm64 上用 Apple Clang、C++20、Release 库和 `-O3 -DNDEBUG` 驱动测量。每个进程单独运行，轮换串行与并行的启动顺序。全程不包含渲染和上传。

小模型以单位盒、规则多面体、带边界网格和专门构造的局部拓扑为主。每版 5 轮，每轮预热 1 次，再测 31 次。先取每轮中位数，再对 5 轮取中位数。P95 采用 155 个样本的第 148 个顺序统计量。短查询在一个区间内批量执行，表中为每次调用的折算值。时钟刻度约 42 ns，低于刻度的读数保留在原始记录里。导出包含标准输出写入。交互操作分别测初始化和参数更新，构造测试模型及事后复核不计时。

大模型是 `MakeSample(TORUS, 320, 320, false, 42)`，带四种属性列。每次保留起点快照，计时包含构建算子及所需上下文、实际编辑、非零位移和内部提交。每个结果独立核对项数、拓扑、原分支不变，以及闭合结果的有向体积在原值 1% 以内。两版及各轮的坐标、连接、删除槽、属性列名和四种标签的状态摘要均一致。另一次独立运行也得到相同摘要。性能表使用最后一次完整运行的 342 条记录。

[局部对照](local-edits.md)使用同一份 [C++ 驱动](../surface-operator-scale.cc)，分别链接本次修改前、后的 Release 库。环面分辨率为 32、320、1024，保留四列测试标签，未预建法线缓存。每一档交替启动两版程序共 3 轮，每轮每项预热 1 次，再分别采样 11、5、3 次。统计各档全部读数的中位数。计时包括首次写入时的 COW 开销，建模、建立父快照、独立复查和序列化在计时范围外。5 项操作的每轮结果一致，102,400 面档还与两种构建的 19 项常规测量交叉核对。

优化前，删除和溶解会随整网规模增加而重复遍历拓扑。优化后，单元素请求只处理相关的面环和扇区。大网格上的倍率只适用于这种选择和属性配置。密集选区、已有法线列需要更新的中心切分、整网算法及完整交互帧有各自的成本。

## 复现

在仓库根目录运行以下命令，使用已保存的数据重新计算耗时并核验清单。

```sh
python3 -B benchmark/turbo-shape/surface-operator-audit.py benchmark/turbo-shape/surface-operator-report
python3 -B benchmark/turbo-shape/surface-local-edits.py benchmark/turbo-shape/surface-operator-report
```

使用 [run-clean.py](../../run-clean.py) 构建时将内核开关 `--turbo_shape_threads` 分别设为 `n` 和 `y`。构建目标为 `ts-surface-operator-audit` 和 `ts-surface-operator-scale`。配置时保留默认测试及基准选项。下面在两套程序目录已分别保存为 `SER` 和 `PAR` 时重新测量。覆盖率来自[插桩脚本](../operator-profile.py)的 `--extended --legacy` 运行，`PROFILE` 指向其输出目录。只做计时可以省略 `--profile`。

```sh
bench=benchmark/turbo-shape
python3 -B "$bench/surface-operator-audit.py" "$OUT" \
    --serial "$SER/ts-surface-operator-audit" --parallel "$PAR/ts-surface-operator-audit" \
    --scale "$SER/ts-surface-operator-scale" "$PAR/ts-surface-operator-scale" \
    --profile "$PROFILE"
python3 -B "$bench/check-reference.py" "$SER" operators --report "$OUT/history-serial.csv"
python3 -B "$bench/check-reference.py" "$PAR" operators --report "$OUT/history-parallel.csv"
```

最后两条命令需要常规回归目录中的历史、倒角、解析几何和算子专项程序。对照两个内核版本时，用相同驱动分别链接两版库，`BEFORE` 和 `PAR` 指向各自的并行 Release 程序目录。

```sh
"$SER/ts-surface-removal-test" --stress > "$OUT/removal-serial.csv"
"$PAR/ts-surface-removal-test" --stress > "$OUT/removal-parallel.csv"
"$BEFORE/ts-surface-removal-test" --stress > "$OUT/removal-before.csv"
cmp "$OUT/removal-before.csv" "$OUT/removal-parallel.csv"
cmp "$OUT/removal-serial.csv" "$OUT/removal-parallel.csv"
python3 -B "$bench/surface-local-edits.py" "$OUT" --measure \
    "$BEFORE/ts-surface-operator-scale" "$PAR/ts-surface-operator-scale"
```
