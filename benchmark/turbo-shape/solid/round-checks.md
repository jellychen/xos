# 倒圆、退让与曲面分段边验收

[接口清单](../solid-api.csv) · [SMLib 逐项记录](smlib.md) · [使用说明](../../../components/turbo-shape/doc/solid/guide.md)

固定 SolidCraft 提交 `2e34587e1c246dbce92b509ae07a7022344798c8`，固定 NVIDIA USD BRep 提交 `3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5`。原版进程单独运行。产品没有链接原仓库。表中方法均只覆盖已核对的输入范围。相同操作以 SMLib 为准。双距离圆角只有 SolidCore 同语义对照。

## 同输入对照

| 工作 | 原版 | 结果与限制 |
| --- | --- | --- |
| [半径规律与截面](variable-results.md) | SMLib | 6,000 个参数位置的值与两阶导数逐位一致，1,200 条截面的 7,962 个控制点逐位一致 |
| [直棱和共线开链](variable-status.csv) | SMLib | 612 个本地实体通过闭壳和接触轨检查。600 个计数和顶点匹配但面积或体积超差，6 个拓扑不同，5 个原版拒绝，1 个原版质量计算失败 |
| [G2 圆角](curvature-fillet.md) | SMLib | 146 个闭壳，2 个共同拒绝。11 个案例控制点差异超过 1e-9，体积最大相对差 1.245e-7 |
| [双距离圆角](curvature-fillet.md) | SolidCore | 293 个闭壳，7 个共同拒绝。体积最大相对差 1.341e-15。未逐位对齐 |
| [单角点退让](setback-round.md) | SMLib | 50 组中共同成功 35 组。原版 6 个失败和 3 个非流形结果全部被拒绝。另有 6 个原版标记流形的输入无法在本地证明有效 |
| [三棱角点](g2-corner-fillet.md) | SMLib | 60 个输入，40 个共同成功，8 个共同拒绝，12 个只完成中间补片。未满足所有曲率连续性要求 |
| [逐站拟合](variable-results.md) | SMLib | 576 个箱体中 565 个通过整件检查，这 565 个各自的 2,193 个面内采样位置均不超过 1e-7。64 个台阶通过 62 个。面积与体积仍有差异 |
| [两段链逐站拟合](variable-chain.csv) | SMLib | 36 个闭壳通过本地检查，原版接受 31 个。共同成功件的导轨均在 1e-7 内，16 个两面采样也在阈值内。31 个质量属性均超差 |
| [溢出消边](removing-results.md) | SMLib 标准倒圆和 SolidCore 扩展分别核对 | 434 组中 SMLib 标准倒圆成功 5 组，385、386、390 超差。SolidCore 与本地共同成功 321 组，390 超差。303 个实际消边样本均通过与扩展的对照 |
| [凸缘](lip.md) | SMLib 组合构造 | 96 个闭壳与独立管体求并结果核对，面积与体积相对差低于 1e-8，拓扑计数均不同 |
| [台阶自动收窄](results/release/taper.csv) | SolidCraft 与 SMLib | 64 组中 704 个半径按方向逐个一致。面积和体积均有差异，最大相对差分别为 0.1421% 和 0.1891% |

半径规律与成品分开判定。对[第 30 组](results/release/taper.csv)宽 4 mm、目标半径 7.25 mm 的台阶，SMLib 体积为 39125.34032441718 mm³，本地为 39199.30854935806 mm³，SolidCore 为 39201.613704587435 mm³。下一项应核对原版轴向逐站求交、带导数拟合、扩域和裁剪。当前用直线的 Greville 位置推进缩放后的截面。直接复现了半径规律，尚未复现成品求解过程。

[台阶独立检查](../solid-taper-compare.cc)以三点高斯积分计算实际拟合截面的有向面积，通过四点高斯积分计算每个三次半径区间的平方积分，两者之积必须和实际移除体积相符。与理想圆弧截面的相对差另按 1e-4 检查。常半径能放下时保留常半径。自动收窄目前仅对单条凸直边且端部确实受内凹墙面阻挡的情形开放。多边混合、斜端和自由曲面仍待处理。

## 共边和实体完整性

[分段边测试](../solid-partition-test.cc)让一张张量面的一条自然边连接一个或两个支撑面。自然边可沿完整有理弧的子区间分段。逐段核对空间曲线、两侧 UV 映射、环绕向、焊接网格、STEP 复读和质量。28 个基础实体、1 个非平面三次接缝实体和 13 个非法输入按预期返回。包括反向支撑、反向曲线、非等距切分、起始点跨越接缝、取消及恢复。平面原生缓存仍不支持这些张量壳。

另用 [SmBrep::MakeVertexSplitEdge](partition-smlib.cc) 对 16 × 8 × 4 的箱体在上前棱取 256 个不同分点。原版实际切边，本地通过显式分段和 `Body::FromPatches` 装配。每组新增顶点坐标、拓扑计数 9/13/6、面积 448、体积 512 一致。此实验不证明任意切边接口等价。

普通双三次支撑的有符号矩量可能在中面附近相消。积分复用局部控制范围给出的各阶舍入误差下界，面积条件保持不变。曲面列求积复用 U 基函数和活动控制块。基函数计算固定 Clang 乘加顺序，防止同一模板在不同编译单元合并后使网格求值和单点求值产生不同舍入。

## 复测成本

[三轮原始计时](results/release/round-timing.txt)使用同一套 Release 串行内核。每一轮均按原次序重组结果，检查[全量输入和输出摘要](results/release/round-replay.json)，仅去掉退让操作返回的用时。扩展套件含 7,812 条原变半径请求、448 条曲率与双距离请求、50 个退让、576 个逐站拟合、60 个三棱角点、96 个凸缘。总共 9,042 项。墙钟时间包含本地进程启动与输出处理。编译、原库生成和独立跨库匹配另测。

| 验证进程数 | 1 | 8 | 10 |
| --- | ---: | ---: | ---: |
| 三轮中位数 | 14.343 s | 3.003 s | 2.664 s |
| 相对单进程 | 1.00× | 4.78× | 5.38× |

10 个进程的三次用时分别为 2.664、2.596、4.889 秒。并行回放的吞吐量受负载影响。单个算子另看[退让倒圆](setback-round.md)的固定输入对照。同一批 34 组正退让优化到约 1.62 倍。比上轮的低密度拟合仍慢。

前述计时属于原回放批次。逐站构造调整短导轨插结后，单独重放变半径部分。7,812 条默认调用摘要不变。576 个逐站箱体中有 96 个的采样末位发生变化，坐标变化最大 2.132e−14，质量属性变化最大 7.276e−12。旧检出版本在本机的逐站摘要已经不同于历史存档。按相同输入分批复测，两种构建均与新的逐站摘要一致。新增 36 件链式逐站对照单独记录，未计入原回放计时。

串行和 TBB 构建均通过基础建模、曲面、网格 IO、96 个双半径组及扩展回放。另有 [434 组消边](removing-status.csv)单独复测，不计入上述计时。两次发布构建与全库 ASan、UBSan 插桩构建在这 9,042 + 434 项上的非计时输出相同，未报告插桩异常。macOS `leaks` 分别抽检两种发布构建的曲率、变半径、收窄、退让、三棱角、凸缘、消边和分段边自测，16 次均报告 0 泄漏。抽检范围限于各自测进程。

基础测试仍报告 1,632 个接缝导数样本中的 13 个超出形状阈值。曲面套件复现原版 1,024 张屋面中 126 次解析预测未命中。

## 包含消边的完整回放

[本次计时](results/release/round-timing-full.txt)包括额外的 434 组消边，每轮共 9,476 项。用同一串行 Release 内核交替执行，每组取三轮中位数。每轮结果与[基线](results/release/round-replay.json)比较，九次的非计时输出摘要均一致。这项测量只反映本地测试回放的吞吐量，不包括编译、参考库计算和人工核对。

| 进程数 | 三轮中位数 | 相对单进程 |
| ---: | ---: | ---: |
| 1 | 16.209 s | 1.00× |
| 8 | 4.031 s | 4.02× |
| 12 | 4.022 s | 4.03× |

单进程三次用时为 16.209、31.966 和 16.049 秒。8 与 12 个进程的中位数相差不到 0.01 秒，不能据此判定增加进程始终更快。

## 重放

在本文档目录运行。令 `BIN` 指向 xmake 构建的目标目录。前缀为 `ts-solid-` 的目标分别见 [xmake.lua](../xmake.lua)。重放只需本地二进制。换机器或编译器导致摘要变化时，应再做原库逐行比较。

```sh
python3 -B round-replay.py "$BIN/ts-solid-curvature-compare" \
  "$BIN/ts-solid-variable-compare" "$BIN/ts-solid-setback-compare" \
  --extended "$BIN/ts-solid-g2-corner-compare" "$BIN/ts-solid-lip-compare" \
  --removing "$BIN/ts-solid-removing-compare" --jobs 10
python3 -B taper-check.py "$BIN/ts-solid-taper-compare"
"$BIN/ts-solid-partition-test"
```

上述命令重放 9,476 项。去掉 `--removing` 和对应程序路径即可重放计时用的 9,042 项。`taper-check.py --strict` 要求与 SMLib 的成品面积和体积完全一致，当前返回非零。[变半径的严格模式](variable-results.md)也会因整件差异失败。重放通过只表示本次输出与锁定结果一致。

如需重新生成原版台阶与切边输入，令 `SC` 为固定版本完整 SolidCraft 源目录，`D` 为对应 SolidCore Cargo 构建产物目录，`NV` 为 NVIDIA `source/SMLib`，`SMLIB` 为其静态库。用 [taper-reference.py](taper-reference.py) 核对三个 Rust 源文件的摘要并选取原版函数。适配层只为指定台阶提供原生记录、拾取边和包围盒对角线。额外运行的 SolidCore 变半径实体对照显式打开该版本全部修正。其 64 行中 57 行有有效体积，7 行因失败或未通过检查记为零。

```sh
work=$(mktemp -d)
python3 -B taper-reference.py "$SC" "$work/law.rs"
rustc --edition=2024 -O -L dependency="$D/deps" \
  --extern solidcore="$D/libsolidcore.rlib" \
  --extern solidcore_ops="$D/libsolidcore_ops.rlib" \
  --extern solidcore_record="$D/libsolidcore_record.rlib" \
  --extern solidcore_nurbs="$D/libsolidcore_nurbs.rlib" \
  --extern cad_geom="$D/libcad_geom.rlib" "$work/law.rs" -o "$work/law"
"$work/law" > "$work/rules.txt"
"$work/law" 0 > "$work/solidcore.txt"
for name in partition taper; do
  xcrun clang++ -std=c++20 -O3 -DNDEBUG -ffp-contract=off -I "$NV/inc" \
    -w "$name-smlib.cc" "$SMLIB" -o "$work/$name"
done
"$work/partition" > "$work/edges.txt"
"$BIN/ts-solid-partition-test" "$work/edges.txt"
"$work/taper" < "$work/rules.txt" > "$work/nvidia.txt"
python3 -B taper-check.py "$BIN/ts-solid-taper-compare" \
  --reference "$work/solidcore.txt" "$work/nvidia.txt" --csv "$work/check.csv"
```
