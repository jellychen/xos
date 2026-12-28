# 有限平面片体的切割和互裁

[HeldKernel](../../../components/turbo-shape/solid/held/held-kernel.h) 的三个入口都借用不可变输入。每个操作数限于一个直边平面，允许凹轮廓和多个内环。返回的每个区域都是一个独立的 [PlanarSheet](../../../components/turbo-shape/solid/construct/planar-sheet.h)，保留原支撑面，可继续裁剪或三角化。

```cpp
#include <solid/held/held-kernel.h>

using namespace XOS::TS::Solid;

auto Cut(const PlanarSheet& plate, const PlanarSheet& knife, glm::dvec3 pick) {
    return HeldKernel::TrimKeep(plate, knife, {&pick, 1});
}
```

| 调用 | 结果 | 失败与边界 |
| --- | --- | --- |
| `SplitSheetWhereItCuts(a, b)` | 全部分离区域 | 有效刀具没有分开目标时返回空列表。非法输入或无法安全处理时返回 `std::nullopt` |
| `TrimKeep(a, b, picks)` | 每个拾取点到裁后有界区域的最短距离决定保留项，重复选择同一区域只返回一次 | 允许 1 至 10,000 个点。拒绝无切分、非有限点及两个最近区域距离差不超过模型容差的选择 |
| `MutualTrim(a, b, keepA, keepB)` | 分别用原始的另一片体裁剪，返回两个选定区域 | 两次裁剪都成功才返回。任意一步失败或取消，输入保持原状 |

## 原版对应关系

[NVIDIA SMLib](https://github.com/NVIDIA-Omniverse/usd-brep/tree/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib) 的 `SmMerge::NonManifoldBoolean(SM_BO_IMPRINT)` 是分割参考。区域选择用 `SmTopologySolver::ShapePointSolve` 的 `SM_SO_MINIMIZE` 在每个裁剪面上求最近距离，曲面、边和顶点一起参与。互裁由两次独立的原版操作组成。两个组合对照只比较返回状态和选中面的有向环。没有验证合并输出的公共边编号和历史。

SolidCraft 的 [surface_trim.rs](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/crates/kernel-solidcore/src/surface_trim.rs) 和 [SolidCore 的 trim.rs](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/solidcore/crates/solidcore-ops/src/trim.rs) 定义连通区域和未切开的语义。独立 Rust 程序直接调用 `split_sheet` 和 `trim_sheet`，互裁同样组合两次单向选区。原库只用于测试。

[平面求交](../../../components/turbo-shape/solid/held/sheet-imprint.cc)使用已有的 PlaneCut、Contours 和有界刀面上的材料区间，重新连接未被完整覆盖的相邻区域。贯穿孔、孔内停刀和只切断一侧的凹轮廓分别测试。[结果发布](../../../components/turbo-shape/solid/held/sheet-cut.cc)在返回前检查所有区域的边界、三角化和面积总和。每个拾取点只记录最近、次近两个距离。

目前没有复现 SMLib 的通用曲面求交求解器。一般曲面、多面壳、闭合目标、共面覆盖、自动延伸、相邻保留区共用边及面边历史仍待补齐。未分开的压印可能在原始面环留下折返边。本地保留原输入，返回未切开。原版的这类输出单列，不能算作逐位一致。

## 独立验收

[原始分类、复现输入和两侧有向环](results/release/sheet-cut.json)保存输入与输出校验和，以及每种几何类别每种差异的第一个样本。比较时按面、环、起点、绕序和各顶点的三个 binary64 坐标逐一核对。不调整环起点。有限误差类别按原顺序逐坐标计算，阈值为 1e-10 个模型单位。

每项 10,080 组。切割、按点保留各覆盖 18 类轮廓和相交关系，包含穿孔、含两个孔、三臂凹形、短刀面、刀面带孔、刀面缺口、过顶点、相切、部分贯通和斜交。互裁检验等宽相交、单向够长、单向过短和第二个拾取点落在交线上的情况。串行和 TBB 构建的 30,240 组输出逐位一致。

| 操作 | 与 SMLib 有向环逐位相同 | 按原顺序在容差内，未逐位相同 | 双方拒绝 | 原版仅压印一个面，本地未分开 |
| --- | ---: | ---: | ---: | ---: |
| 分割 | 5,108 | 1,612 | 0 | 3,360 |
| 按点保留 | 4,025 | 1,295 | 4,760 | 0 |
| 双向裁剪 | 7,056 | 0 | 3,024 | 0 |

SMLib 差异样本的最大单坐标绝对误差为 7.10543e-15。与 SolidCore 的调用状态一致，分割、按点保留和互裁的有向环分别有 5,256、4,184 和 7,056 组逐位相同。其余成功样本保持面、环、边及端点顺序，最大单坐标绝对误差 5.32908e-15。分割的 3,360 次未分开均对应 SolidCore 的 `CurveDoesNotCut`。

[计时程序](../solid-sheet-cut-compare.cc)只在四个程序成功且输出逐位相同时汇总耗时。下表是本次运行的单次耗时中位数，单位为微秒。参考侧从已建好的两个 BRep 开始，到压印和选区求解结束，不计拆出独立 BRep 的代价。本地从已经构造好的片体开始，包含验证和生成独立片体。双向裁剪为两次单向调用，范围及工作量与完整建模操作不同。

| 操作 | 计时组数 | SMLib 原版调用 | 本地串行 | 本地 TBB 构建 |
| --- | ---: | ---: | ---: | ---: |
| 分割 | 4,714 | 73.063 | 14.916 | 17.292 |
| 按点保留 | 3,714 | 106.271 | 13.750 | 14.000 |
| 双向裁剪 | 7,056 | 141.208 | 13.458 | 14.584 |

这些小片体内部未调度并行任务。这轮计时没有显示出打开 TBB 的收益。

[独立几何测试](../solid-sheet-cut-test.cc)在串行和 TBB 构建下各运行同一组 100,000 个随机斜平面。检查区域面积、重心、拓扑、顶点唯一性、环方向、边长和拾取。逐个轮询点取消互裁，复核两个源片体重新三角化后的坐标、三角形索引、UV 和焊接表。ASan 与 UBSan 合并构建另跑 10,000 组。两个 Release 进程分别在 1,000 组测试结束时执行 macOS `leaks --atExit`，均报告 0 字节泄漏。

## 复现

在本目录运行，`SM` 指向固定版本的 `source/SMLib`，`SMLIB` 指向编译好的静态库，`SC` 指向上述 SolidCraft 仓库。`SERIAL` 和 `TBB` 分别是关闭和打开线程的独立构建输出目录。`CARGO_TARGET_DIR` 使用单独的 Rust 临时构建目录。

```sh
xcrun clang++ -std=c++20 -O3 -DNDEBUG -ffp-contract=off -DTS_REFERENCE_SMLIB \
    -isystem "$SM/inc" ../solid-sheet-cut-compare.cc "$SMLIB" -o "$TMPDIR/ref-sheet-cut"
(cd "$SC/solidcore" && cargo build --locked --release -p solidcore-ops)
d="$CARGO_TARGET_DIR/release/deps"
rustc --edition 2024 -O -L dependency="$d" \
    --extern solidcore_ops="$CARGO_TARGET_DIR/release/libsolidcore_ops.rlib" \
    --extern solidcore_record="$(ls "$d"/libsolidcore_record-*.rlib | head -1)" \
    --extern solidcore_kernel="$(ls "$d"/libsolidcore_kernel-*.rlib | head -1)" \
    sheet-cut-reference.rs -o "$TMPDIR/ref-sheet-core"
python3 -B sheet-cut.py "$SERIAL/ts-solid-sheet-cut-compare" "$TBB/ts-solid-sheet-cut-compare" \
    "$TMPDIR/ref-sheet-cut" "$TMPDIR/ref-sheet-core" "$TMPDIR/sheet-cut.json" --count 10080
"$SERIAL/ts-solid-sheet-cut-test" 100000
"$TBB/ts-solid-sheet-cut-test" 100000
```
