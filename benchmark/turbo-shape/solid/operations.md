# 持有实体布尔与边编辑

[接口](../../../components/turbo-shape/solid/held/held-kernel.h) · [用法](../../../components/turbo-shape/doc/solid/guide.md) · [对照结果](results/release/operations.json) · [原生参考进程](smlib-operations.cc)

## 对照顺序

同功能以 [NVIDIA USD BRep v1.0.1 的 SMLib](https://github.com/NVIDIA-Omniverse/usd-brep/tree/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib) 为准。参考进程用 SmPrimitiveCreation 单独建模。二元布尔调用 SmMerge::ManifoldBoolean，批量并集按输入顺序重复调用它，核对最终形体。原库没有在此测试中提供相同的批量调度入口。倒角和倒圆使用 SmEdge::ClosestPoint 定位物理边，调用 SmFilletExecutive::DoFillet 并保留默认容差。线性和圆形截面分别配合固定半径，固定弦长使用 SM_FS_CONST_DIST。质量属性来自 ComputePreciseProperties，精度参数为 1e-9。

[本地进程](../solid-operation-compare.cc)从相同尺寸和空间选点独立构造。每个输出检查闭壳、正体积和 Body::Check。固定用例检查拒绝共边、共点、非有限拾取、重复拾取、同体相减、分离体顺序和原句柄复用、双端内外倒角切除、错误方向、三边封口和撤销重做。独立的 [STEP 回归](../solid-patch-test.cc) 检查全边倒角的三角网格、拓扑、面积和体积。

## 三边倒角

[原版角部构造](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/SmFilletCorner.cpp#L3500-L3518)按环序取三个起点，以三点质心为原点，用两边叉乘的单位法向建立平面。修正前，100 组等距直边倒角有 56 组因三个斜面交于尖点而与原版不符。改为平面封口后，这 56 组的计数和边连接均已对上。旧实现为每个顶点分配的尖点索引表也已移除。

边长 10、全部 12 条边倒角 1 的立方体保留 24 点、48 边、26 面。切去 12 个长 8 的三角柱和 8 个体积 5/6 的角块，体积为 945 又 1/3。SMLib 返回 945.33333333333303，本地返回 945.33333333333337。原来的尖点结果是 946。

[选边遍历](operations.py)遍历长方体 4,095 种非空选边组合。每组改变尺寸和倒角距离并打乱选边顺序。在 1e-8 的绝对阈值内要求每个顶点只有一个匹配点，双向一一对应，核对无向边及重复次数。共 65,528 个顶点、110,580 条边，全部连接一致。最大坐标差为 1.244e-14。只有 2 组全部顶点逐位相同。4 组的面积、体积与质心五项逐位相同，另外 4,091 组最大归一化误差为 6.411e-13。这两个逐位统计相互独立。尚未比较每个面的参数域、每条曲线的节点或全部环方向。

## 圆形端口

在原点沿 +Z 建立实心圆柱，起始半径沿 +X。按拾取点调用 `HeldKernel::Chamfer` 时，一端或两端等距倒角使用[三次接触轨迹](rails.md)和[定向闭壳](rim-shell.md)。每条闭合边保留双侧参数曲线，单圈壁面沿接缝反向使用同一条边。[STEP 测试](step-contacts.md)包含回读、历史记录和独立导入。其他位姿、管件和倒圆仍走已有回转路径，STEP 回读可能重新分片。

100 组圆柱端口倒角包含 326 点、552 边、426 面，100 组倒圆包含 337 点、574 边、437 面。按高度匹配点后逐面核对有向环，包括接缝两侧和闭合边。所有环一致，最大坐标差 3.553e-15。相对于 SMLib，倒角质量属性最大归一化差由[原来的](results/release/operations-before-contacts.json) 6.403e-6 降至 6.086e-9，倒圆为 1.567e-9。两类各 100 组在 1e-7 内，没有一组五项同时逐位相同。

[倒角曲面采样](results/release/rim-profiles.json)覆盖 126 张面。原版使用周向三次、母线一次的非有理样条，控制网为 178 至 298 列、2 行。按端口位置配对，在各自原生参数域内按相同方向取 129 × 9 个网格点。146,286 对点中，515 对三坐标逐位相同，最大距离 2.150e-12。双方对理想圆锥的径向偏差均有 126 张面超过 1e-7，本地最大值 3.828e-5。采样不提供全局上界。

[原有解析曲面](results/release/rim-profiles-before-contacts.json)仍可通过按边号调用 `Solid::Chamfer` 获取。测试程序用 `--analytic-rims` 独立执行此路径，五项质量属性与解析公式最大归一化差 5.330e-15，继续要求不超过 1e-8。公开拾取和原版分别与理想公式比较时，各有 100 组超出 1e-8。三组统计分别保留。

## 混合样例

| 范围 | 数量 | 与 SMLib 比较 |
| --- | ---: | --- |
| 长方体并、交、差 | 750 | 包括 125 个空结果，非空结果计数一致 |
| 多件并集 | 250 | 桥接、中心件与支件、16 组分离体、重复体和共面接触。计数一致 |
| 等距直边倒角 | 100 | 计数和 2,679 条边的连接一致 |
| 等半径、逐边半径、等弦长 | 300 | 计数一致，等半径 4 例、等弦长 2 例超过 1e-7 |
| 圆形端口倒角和倒圆 | 200 | 顶点、边、面数量及有向环连接一致，两类各 100 例均在 1e-7 内 |
| 双侧距离、角度及翻转 | 400 | 本轮仅对照 SolidCore 和独立积分 |
| 完整圆柱端部锥形切除 | 200 | 本轮仅对照 SolidCore 和独立积分，未覆盖螺纹端部 |

本次归档的 1,600 组 SMLib 样例中，125 组均为空，259 组计数相同且五个物理量逐位相同，1,210 组计数相同且五项在阈值内，6 组仅数值超限，计数差异为零。归一化误差为每项绝对差除以原版绝对值与 1 的较大值。阈值只用于统计偏差，未把容差内接近计为完全一致。批量并集比较合计属性及拓扑计数，另以相邻单位立方体独立检查连通块数和外露面积。实际并集的内部拆分顺序和 SMLib 并未逐步对照。

[原库重复运行](results/release/operation-replays.json)固定同一批 250 组批量并集和输入顺序，分别启动五次独立进程。本地结果五次相同。SMLib 有 69 组至少一次与首次的数值不同，最大归一化差为 1.949e-14，计数和成功状态稳定。每次与本地五个物理量逐位相同的样例数依次为 100、104、100、100、101。因此逐位统计只代表所列归档，未用多次运行中的最优值替换。验收仍保留原版实测结果。

[SolidCore 控制组](operation-reference.rs)使用同一批 2,200 个输入。三边角部的 56 组差异按 SMLib 保留平面封口。圆形端口和锥切的 400 组拓扑计数均相同。双侧倒角、端部锥切和复杂曲面编辑均不能据此认定与 SMLib 对齐。原版参考代码仅在外部测试进程使用。

串行、TBB 和 ASan/UBSan 构建在两批共 6,295 组上的输出逐行相同，本轮 macOS leaks 检查了 100 例公开倒角、撤销和 STEP 往返，报告 0 字节泄漏。[额外 10 万组边编辑](results/release/operations-stress.json)是低层解析路径的历史结果，覆盖十类操作，每类 10,000 次。通过独立截面积分验收，面积和体积最大相对误差均为 1.777e-15，质心最大绝对误差为 1.688e-14。这 10 万组没有直接调用 SMLib。没有据此推算相对性能。

## 本机耗时

[公开倒角计时](results/release/rim-picks-time.json)使用同一批 100 组圆柱，串行 Release 各预热一次，交替五轮取中位数。拾取、接触曲线、闭壳、积分和验证合计每件 30.989 ms。按端面查边号后走解析回转并持有实体为 0.258 ms。两者的输出和选边方式不同。公开路径的性能成本明显。SMLib 的分段计时口径见[实体对照](rim-shell.md)。

### 接入三次曲面之前的历史计时

macOS arm64 发布构建，串行与 TBB 各预热一次后交替执行五轮，核对每轮完整输出相同。按 `solid-operation-compare` 的 `operation_ns` 统计接口内部累计时间的中位数，排除输入建模、外部复验和输出。2,200 组混合样例串行 297.17 ms，TBB 307.03 ms。4,095 组倒角串行 130.84 ms，TBB 136.58 ms。这批小模型没有显示并行收益。倒角测试逐件串行调用，开关只控制可并行的内部任务。没有与原库进行同口径计时。

另将上一轮和本轮的本地串行 Release 可执行程序交替运行，预热两轮后统计六轮中位数。2,200 组混合样例从 409.80 ms 降至 295.45 ms，耗时减少 27.9%。400 组端口拓扑计数有变化，面积、体积和质心五项输出未变。其余 1,800 组输出相同。4,095 组直边倒角输出相同，耗时从 129.33 ms 变为 128.29 ms，差距很小。该比较仅针对两个本地版本。

## 复测

按[构建说明](README.md)生成参考进程与两种本地配置。以下命令可重复运行对照，额外的 `--replay` 可指定使用 AddressSanitizer 和 UndefinedBehaviorSanitizer 编译的同一测试程序。

```sh
python3 -B "$SUITE/operations.py" "$OUT/operation-serial" "$OUT/smlib-operations" \
    "$OUT/operation-reference" "$OUT/operations.json" --replay "$OUT/operation-tbb"
python3 -B "$SUITE/rim-profiles.py" "$OUT/operation-serial" "$OUT/smlib-operations" \
    "$OUT/rim-profiles.json" --replay "$OUT/operation-tbb"
python3 -B "$SUITE/operation-replays.py" "$OUT/operation-serial" "$OUT/smlib-operations" \
    "$OUT/operation-replays.json"
python3 -B "$SUITE/blends.py" - "$OUT/body-serial" "$OUT/operations-stress.json" --count 100000
```
