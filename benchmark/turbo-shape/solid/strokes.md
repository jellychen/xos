# 投影轮廓整理

[平面轮廓接口](../../../components/turbo-shape/solid/sketch/outline.h)处理已经投影的图元。参考版本固定到 SolidCraft 的 [solidcore-ops](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/solidcore/crates/solidcore-ops/src/outline.rs)、[轮廓计算](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/solidcore/crates/solidcore-kernel/src/eval/outline/pieces.rs)和[方向角计算](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/solidcore/crates/cad-geom/src/det/atan2.rs)。本地 SMLib v1.0.1 中没有找到整组操作对应的直接入口。本批只计入 SolidCore 接口清单。

| 本地函数 | 比较内容 |
| --- | --- |
| `TidyStretch` | 忽略点，展开开放二次有理样条，检查重复节点和无效权重。任意一段无效时保留整条样条 |
| `TidySilhouette` | 保留点和样条，按原序拼接共圆弧。只有累计角超过半周且两端足够接近时才闭合为圆 |
| `Near` | 线段、圆、圆弧、二次曲线的 256 段弦、椭圆的 1,024 段弦。点和样条按参考返回假 |
| `MeetAtSharedEnds` | 对开放端点原地吸附，多个候选取第一个。闭合样条不参与 |
| `DropCoincident` | 合并共线区间，区分短弧和互补弧，允许反向的无显式节点样条，保留原有点 |
| `InteriorLineIndexes` | 两个端点必须落在不同开放图元的内部。返回原下标。数量边界为 3 和 512 |

## 对照结果

[参考程序](stroke-reference.rs)调用独立 Rust 进程中的接口。[C++ 程序](../solid-stroke-compare.cc)另查互补圆弧不能相互抵消、完整圆的半径、内部连线编号与吸附优先级。[测试脚本](strokes.py)以相同顺序传入每条记录，比较图元类型、数量、顺序、命中结果、下标、节点、权重以及所有输出坐标的原始 binary64 位型，包含正负零。

[记录](results/release/strokes.json)包含 12,053 组输入、75,270 个图元，共比较 1,808,383 个字段。每个构建均单独对照同一批输入。首批 10,005 组未发现差异。再把圆弧端点纵坐标向两个方向移动一个可表示的浮点间隔，2,048 组中有 14 组在系统 `atan2` 下给出了不同的邻近判断。按参考程序保留商的余量、分区间计算角度并在象限还原后舍入，重放后差异为零。测试未放宽原有容差。

串行、TBB 及 Clang 21 的 ASan/UBSan 构建通过。macOS `leaks` 在串行回放进程退出时报告 0 字节泄漏。六项操作不主动启动线程。范围限于已投影的二维几何，尚未验证全部极端浮点输入、隐藏线消除、空间边投影或三维实体拓扑。

## 性能

[计时记录](results/release/strokes-time.json)采用同机 macOS arm64 Release，交替启动两个进程，五轮中位数。每轮传入全部 12,053 组数据，逐字节核对结果。

| 范围 | SolidCore Rust | C++ 串行 |
| --- | ---: | ---: |
| 六项计算，含调用所需的输入复制与结果构造 | 97.158 ms | 69.282 ms |
| 完整进程，含启动、文本解析、格式化与管道传输 | 157.765 ms | 230.014 ms |

本批计算耗时减少约 28.7%，速度为参考的 1.40 倍。完整进程耗时增加约 45.8%。两端都使用文本交换，计时区间外还包括收集、格式化和输出百万级字段以及销毁结果。计算计时不能代替完整导出耗时。

## 复现

按[构建说明](README.md#复现)准备程序。如需检查第三个构建，增加一个 `--replay` 参数指向带内存检查的程序。

```sh
python3 "$SUITE/strokes.py" --native "$OUT/stroke-serial" --rust "$OUT/stroke-reference" \
    --replay "$OUT/stroke-tbb" --out "$OUT/strokes.json" --timings "$OUT/strokes-time.json"
```
