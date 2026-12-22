# 空间线链、有限工具与切割历史

[可复现结果](results/release/wires.json)对应 [SolidCraft 2e34587](https://github.com/tangency-labs/solidcraft/tree/2e34587e1c246dbce92b509ae07a7022344798c8)。[参考程序](wire-reference.rs)直接链接该版本的 Rust 库。[本地程序](../solid-wire-test.cc)只链接当前内核。比较脚本逐字节检查整个输出流并记录摘要。

| 项目 | 规模 | 核对方法 |
| --- | ---: | --- |
| 空间闭环绕向 | 100,000 次 | 与 [loop_turn](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/solidcore/crates/solidcore-kernel/src/geom/curve_sweep.rs#L367) 对照，正向 25,000，反向 18,750，无法判定 56,250 |
| 有理 Bézier 空间路径 | 2,048 条 | 与 [SpaceBezier](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/solidcore/crates/cad-geom/src/bezier.rs#L156) 对照 1 至 9 次曲线长度、弦段数、196,474 个弦终点，长度与坐标按双精度位型逐一比较 |
| 有界片体 | 512 次，1,024 个结果实体 | 本地从两张相邻工具面还原一个矩形，Rust 用同一外框的原始矩形直接调用 [split_body_by_sheet](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/solidcore/crates/solidcore-ops/src/split.rs#L507)。按背侧和正侧分别检查流形、面边点数量、体积、面积与质心 |
| 选面与来源 | 1,024 组双工具 | [双平面对照](piece-sides.md)同时运行两条延伸直线的扫掠压印。核对输出顶点、选择顺序、每张源面的子面范围、分裂标记及漏切数量 |

绕向输入包含八类点列、四种投影方向和 33 档尺度，改变平移量，覆盖反向、重复点、交叉、触碰、近零面积与凹环。这里的 10 万次只统计绕向查询。片体的尺寸和切割高度落在二进制格点上。将质量属性乘 16 后，两端都先验证与整数的差小于 1e-7，再比较整数。拓扑计数单独比较。串行、启用 TBB 及 ASan 与 UBSan 构建均与原始输出一致。两种 Release 配置均执行既有实体和曲面回归。系统 leaks 对串行专项报告 0 字节泄漏，进程内容读取受 macOS 调试权限限制。

## 判侧与切割的边界

- [空间条带](../../../components/turbo-shape/solid/split/wire-fields.cc)保留每条线链的扫掠方向。开放端沿切向延伸。平行于扫掠轴的圆弧构造圆柱，倾斜圆弧转为有理二次片段，按全部控制点与包围盒八个角的投影范围构造张量面。方向平行线段、零方向或退化条带会拒绝构造。
- [方向估计](../../../components/turbo-shape/solid/query/sweep-direction.cc)选择各采样点最近的有效目标法向，按原版步长采样并再次计入终点。没有指定方向时归一化合成法向。若全程都在面切线方向一度以内则拒绝。未知绕向保留为空值，不给出确定的内外侧。
- [判侧查询](../../../components/turbo-shape/solid/query/piece-sides.cc)要求工具已经切开目标面。当前支持空间直线、圆弧和单段有理 Bézier，分段样条可先拆成 Bézier 段。方向估计、圆弧倾斜 1e-12、正反向扫掠、非平面闭环的空间投影与有理条带侧别包含本地几何测试。高层判侧尚未逐项对照原版全部曲面投影。
- [记录式压印](../../../components/turbo-shape/solid/split/split-record.cc)只接受直边平面实体与完整平面工具。每条开放直线可单独扫成一张完整平面。弯折线、圆弧和任意样条扫成的有限条带还不能直接压印。[有限片体切割](../../../components/turbo-shape/solid/split/face-sheet.cc)只接受组成单个连续区域的同向共面直边工具面。未覆盖截面时失败。没有将有限面当作无限面使用。
- [历史](../../../components/turbo-shape/solid/historical/body-history.h)跟随每次提交。工具两侧属于同张原面的新增切缝没有原边标号。测试检查继承边的端点落在原边上、长度总和、原面编号、重复切缝、漏切顺序、1,024 轮失败重试与撤销重做、分支替换、容量淘汰和清空后外部记录的生命期。普通提交没有这类来源记录。通用多操作数历史以及实体分割新截面的来源尚未接入。

## 双平面切割复测

沿用[上一轮的计时脚本](piece-check.py)，每批轮换运行顺序九次，表中记录每轮 1,024 个长方体的双平面切割累计耗时中位数。三批几何摘要都与上一轮相同，新的来源检查在计时区间之外。

| 运行批次 | SolidCore | 本地串行 | 本地启用 TBB |
| --- | ---: | ---: | ---: |
| [第一批](results/release/wire-split-1.json) | 750.11 ms | 28.07 ms | 27.86 ms |
| [第二批](results/release/wire-split-2.json) | 886.08 ms | 35.43 ms | 34.13 ms |
| [第三批](results/release/wire-split-3.json) | 351.03 ms | 24.78 ms | 24.87 ms |

第一批与文档索引任务重叠，第二批在索引任务结束后仍有明显波动，无法确认原因。第三批参考耗时范围为 346.98 至 377.76 ms，本地串行范围为 24.41 至 25.99 ms。这批的中位数比值为串行 14.16 倍、启用 TBB 14.12 倍。两种构建对单个实体都顺序执行这两个平面。计时只覆盖原有直边平面专用切割，不能推算历史追踪、曲线判侧或整套内核的速度。

## 复现

按照[构建说明](README.md)生成两个本地配置和独立参考程序后运行。

```sh
python3 -B "$SUITE/wire-check.py" "$OUT/wire-reference" "$OUT/wire-serial" \
    "$OUT/wire-tbb" "$OUT/wires.json"
```

[使用示例](../../../components/turbo-shape/doc/solid/guide.md)包含提交、读取来源及查询子面所属侧的完整调用。
