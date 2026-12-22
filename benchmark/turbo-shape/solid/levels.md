# 实体方向测量与拉伸选面

[测量](../../../components/turbo-shape/solid/query/levels.cc)和[拉伸分析](../../../components/turbo-shape/solid/query/pull-side.cc)为 [BodyQuery](../../../components/turbo-shape/solid/query/body-query.h) 补充 7 个入口。它们复用不可变快照，在构造面索引时保存尚未加入射线遍历余量的世界坐标范围。当前要求闭壳全为直边平面。遇到曲边、曲面或空实体时返回空值。所有 7 项按部分对应记录。

| SolidCraft Measures | C++ | 本轮验证 |
| --- | --- | --- |
| levels_along | LevelsAlong | 给定草图平面，返回实体的最低和最高位置 |
| levels_along_direction | LevelsAlongDirection | 由方向和起点构造草图平面，保留草图的长度阈值 |
| box_levels | BoxLevels | 世界包围盒八个角相对草图平面的高度 |
| reaches_past_plane | ReachesPastPlane | 按包围盒、顶点、实体高度的顺序严格判断是否越界 |
| reach_past | ReachPast | 截面终点沿指定方向的非负伸出距离 |
| pull_side_facts | PullSideFacts | 逐面方向、法线夹角区间、共面分组和反向射线检测倒扣 |
| faces_on_pull_plane | FacesOnPullPlane | 分型面上的总数及朝向两侧的面数 |

## 计算与对照范围

- [SolidCraft 接口层](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/crates/kernel-solidcore/src/measure.rs) 对坐标轴使用直接读取，对斜向先把实体变换到局部坐标系。方向入口按 [cad-geom 的平面构造](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/solidcore/crates/cad-geom/src/plane_geom.rs) 计算，截面伸出距离按 SolidCore 的垂直坐标架计算。
- [SMLib 的变换](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/SmBrep.cpp#L28891) 先分离各行的长度，再构造定位坐标架，按缩放、平移和各轴贡献的顺序求值。[平面分支](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/SmFace.cpp#L959) 只需要边界，直线段的极值都在端点。本地保留变换后的 Z 坐标计算，省去旋转整个拓扑的副本。
- [拉伸判定](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/solidcore/crates/solidcore-kernel/src/query/pull_side.rs) 按平面投影的双向误差判定共面，分组时只和每组首面比较。背向面从平面给定点在面上的最近位置沿反方向发射射线，跳过起点处共边命中。平面之间没有圆角相切记录。圆柱、圆锥、球、圆环、孔、倒圆和自由曲面相关的规则尚未迁移。
- [Rust 对照程序](levels-reference.rs) 直接调用固定版本的 `Body::levels_along`、`section_corners::reach_past`、`Body::pull_side`、`Body::faces_on_plane`、`Plane::from_normal` 和 `Body::bounds`。坐标轴快捷分支、八角投影与越界判定由驱动按适配层组合。没有链接完整应用后端。
- [C++ 对照程序](../solid-level-compare.cc) 的 NVIDIA 构建对每个长方体分别执行两次独立构造、矩阵变换和紧包围盒求值，检查变换后仍是流形。草图轴由 Rust 提供，截面轴由原版 `MakeUnitOrthoVectors` 生成。本地的方向入口仅接收原始方向与起点。

## 结果

[固定种子 297151 的数据](results/release/levels.json)包含 4,096 个长方体，以及各 1,024 个三角形、凹形、斜平行四边形和带槽截面的棱柱。8,192 个本地实体全部通过完整检查与闭合流形检查，查询后再查闭合性。串行、启用 TBB 及 ASan/UBSan 三种构建的本地输出逐位相同。没有单独测量性能。

**SMLib 直接对照**覆盖长方体的三个入口。4,096 个长方体的两个方向区间和非负伸出距离均逐位一致。初测负坐标轴上有 410 个零的符号不同，按原版平移与坐标的相加次序修正后全部一致。

**独立几何复核**使用输入多边形的上下两层顶点和绕序。实体区间和伸出距离最大绝对误差为 8.53e-14。1,872 个实体的世界包围盒投影比实体本身宽。250 次包围盒超过阈值而实体未超过。用有理数比较有向高度和阈值，先分符号再平方，8,192 次本地判定全部符合输入。分型面上共找到 1,503 个面，2,048 个面和其他面共用平面，274 个面检测到倒扣。专门横穿槽口的 205 个样本全部检测到倒扣。

**与 Rust 的差异**仍计入严格测试。实体区间有 1,005 条逐位差异，其中 410 条来自长方体零的符号。包围盒区间有 367 条、非负伸出距离有 132 条逐位差异，三项最大绝对误差均不超过 2.85e-14。716 个实体的 Rust 记录顶点与输入有差异，最近输入顶点的最大距离为 4.15e-14。24 次越界判断不同，全部发生在有顶点差异的临界位置，本地判定通过了原始输入的精确比较。其余数值差异未全部归因。

逐体比较所有面按方向、倒扣、共面组大小和角度排序后的集合，分型面计数、方向、倒扣及组大小一致。54,272 个角度区间中 1,817 个与 Rust 有逐位差异，最大端点差为 1.03e-13 弧度。按排序比较时，独立计算的所有面法线夹角都落在本地区间内。没有对照跨库面编号或每个共面组的成员身份。

[独立种子 918251](results/release/levels-holdout.json) 另测 1,024 个实体，包含 512 个长方体。NVIDIA 三项对照仍逐位相同。6,784 个面中有 212 个角度区间与 Rust 逐位不同。实体区间、盒区间和伸出量分别有 120、34、15 条逐位差异。3 次越界判定与 Rust 不同，均处于临界位置且记录顶点存在差异。本地 1,024 次越界判断均与原始输入的有理数比较一致，26 个定向槽口全部识别到倒扣。

## 复现

按[构建说明](README.md)生成对照程序。下列命令对已知的 Rust 差异保留非零退出状态，报告在退出前写入。复测独立样本时增加 `--count 1024 --seed 918251` 并使用独立的报告路径。缺少检查器构建时可省略最后一个选项，此时不能声称已重放检查器。

```sh
python3 -B "$SUITE/levels.py" "$OUT/levels-serial" "$OUT/smlib-levels" \
    "$OUT/levels-reference" "$OUT/levels.json" --parallel "$OUT/levels-tbb" \
    --sanitized "$OUT/levels-san"
```
