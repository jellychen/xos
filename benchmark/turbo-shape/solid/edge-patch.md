# 选边补面

[HeldKernel](../../../components/turbo-shape/solid/held/held-kernel.h) 提供两种单环平面补面方式。两者都保留原始空间边，返回独立的 `PlanarSheet`。原实体和片体保持不变。需要闭合实体时还要缝合并验证外壳。

| 调用 | 选边来源 | 支撑与历史 |
| --- | --- | --- |
| `PatchEdges(body, at, &history)` | 实体、选面片体或无端盖拉伸片体 | 拟合平面，新面标记为 `PlanarHistory::generated_` |
| `PatchEdgesOnFace(body, at, support, face, tolerance, &history)` | 选面片体或无端盖拉伸片体的自由边 | 沿用指定正交平面，记录支撑面的局部编号 |

每个拾取点是世界坐标，允许乱序和重复。边的历史编号属于当前输入，选面片体使用局部编号。支持单一简单闭环。开链、分叉、多环、非平面填充和曲面支撑均返回空值。失败和取消保留调用前的历史。

## 用法

下面取下长方体顶面，再沿原支撑面生成补片。需要重新拟合平面时，最后一句可换成 `return HeldKernel::PatchEdges(*open, rim, &history);`。

```cpp
#include <solid/solid.h>

#include <array>

using namespace XOS::TS::Solid;

std::optional<PlanarSheet> TopCap(PlanarHistory& history) {
    using Point = glm::dvec3;
    const auto box = HeldKernel::Hold(Box({4., 3., 2.}));
    if (!box) {
        return {};
    }
    const auto selection = SheetView(*box).Pick(std::array{Point(2., 1.5, 2.)}, false);
    if (!selection || selection->size() != 1) {
        return {};
    }
    const auto face = selection->front();
    const auto open = HeldKernel::RemoveFaces(*box, std::array{face});
    if (!open) {
        return {};
    }
    const std::array rim{
        Point(2., 0., 2.), Point(4., 1.5, 2.), Point(2., 3., 2.), Point(0., 1.5, 2.)};
    return HeldKernel::PatchEdgesOnFace(*open, rim, *box, face, 1.e-8, &history);
}
```

## 计算和边界

- [选择与成环](../../../components/turbo-shape/solid/held/edge-patch.cc)依据 [SolidCraft 2e34587e 的 surfaces.rs](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/crates/kernel-solidcore/src/surfaces.rs) 与 [fill.rs](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/crates/kernel-solidcore/src/fill.rs)。普通拾取沿边采样 33 点，距离上限取可见顶点包围盒对角线的 5% 加 1e-6。指定支撑时只取自由边，在 65 点采样后用 80 次黄金分割细化，并比较两端点。指定容差范围为 1e-9 至 1 个模型单位。
- 同一条边的采样由所有拾取点共用。普通拾取用样本包围盒排除超出可达距离的边，精细拾取只对有界直线做此排除。保持同距时的选择顺序和闭环起点。每个顶点存两条邻边，走完闭环后核对不同边的总数。
- 建面和裁剪以 [NVIDIA SMLib 3fd5b954 的 SmBrep.cpp](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/SmBrep.cpp) 为准。拟合走 `CreatePlanarFaceWith3DCurves` 的单面分支，已有支撑对照 `MakeFaceWithCurves`。[平面投影](../../../components/turbo-shape/solid/construct/plane-drop.cc)按空间曲线分区建立三次 Hermite 段，每段核对三个内部采样点。已有样条直接使用原控制点，避免从起点加位移重建终点引入舍入。
- 指定支撑时，边的控制点应在平面容差内。首边中点的切向须能匹配支撑面的外环。最终检查片体、单面、单环、边数和遍历方向，再一次性写入可选历史。一般曲面投影、非平面填充、多个环及全部拒绝分支还未对齐。

## 正确性

[原始计数、误差峰值和摘要](results/release/edge-patch.json)按输出记录计数。相同长方体有多种操作，记录数不等于独立模型数。串行和 TBB 构建的全部输入及输出字节相同。

| SMLib 对照分组 | 输出记录 | 所有对照字段逐位一致 | 面积最大绝对差 | 重心分量最大绝对差 | UV 控制点最大分量差 |
| --- | ---: | ---: | ---: | ---: | ---: |
| 坐标平面拉伸边环 | 100,000 | 56,817 | 2.843e-13 | 2.843e-14 | 8.882e-16 |
| 倾斜平面拉伸边环 | 10,000 | 5,323 | 2.274e-13 | 2.487e-14 | 1.555e-15 |
| 长方体删面前后，拟合支撑 | 20,000 | 17,256 | 0 | 1.111e-15 | 0 |
| 删面片体与对应拉伸片体，指定支撑 | 20,000 | 17,608 | 0 | 4.441e-16 | 0 |
| 合计 | 150,000 | 97,004 | 2.843e-13 | 2.843e-14 | 1.555e-15 |

误差上界向上取整。面积和重心的绝对阈值均为 1e-9，UV 控制点为 1e-11。所有记录的支撑面四点、有向边环、UV 次数、控制点数量与全部节点逐位一致。拟合面比较四个控制点，指定面比较四个参数角点。环序列保留起点和方向。积分类数值取自原库的 `ComputePreciseProperties`。其余 52,996 条存在末位差异，按容差内记录。

边环包括矩形、凹多边形、带权二次边、三次边和三角形。支撑面从坐标轴正反向和一组旋转方向中选择。对照程序在选边之后将空间曲线交给原库。此项核对不含 SMLib 的拾取行为。

[SolidCraft 独立程序](edge-patch-reference.rs)另对照 4,096 个长方体。每个模型核对实体拟合、删面后拟合、沿原平面补面三种输出。12,288 份结果的面边点数和按世界坐标排序的无向边端点相同，面积最大绝对差为 2.843e-14。缺边、扰动、容差上下界共 24,576 次判断一致。该对照未核对 Rust 的有向边顺序、UV 或非平面填充。

[独立回归](../solid-edge-patch-test.cc)检查曲线保留、局部来源、翻面支撑、圆盘、UV 回代、三角化方向与非法输入。四个重载逐个取消轮询点重放，确认历史未被覆盖。已有平面编辑的 3,840 条对照和原平面建面的 4,096 组回归摘要保持一致。

串行及 TBB 版本各运行 19 项回归，包括 STEP、中断、读写、实体、片体、编辑、缝合和线框。回归程序正常退出，既有测试仍记录以下独立误差。张量面切分导数 1,632 项中 13 项超限，短区间 48 项中 34 项超出 1e-10。257 组圆形测试中，距离和标架分别有 231 项和 205 项超出解析阈值。1,024 组原始屋脊控制网重放有 126 次解析漏解。上述情况另见 [SMLib 核对清单](smlib.md)，均未计入本次补面的 150,000 条记录。

## 耗时

[整批重放](results/release/edge-patch-run.json)在 macOS arm64 上按 512 个长方体一批，每轮 8 批，重复 3 轮。轮换进程顺序，先各预热 32 组，按 24 个批次的耗时中位数折算。每轮核对输入和两端各自的完整输出摘要。

| 每个长方体的完整流程 | 每组微秒 | SolidCraft 耗时除以本地耗时 |
| --- | ---: | ---: |
| 本地 Release 串行 | 112.56 | 17.11 |
| 本地 Release 开启 TBB | 117.12 | 16.44 |
| SolidCraft Release | 1,926.11 | 1.00 |

计时包含进程启动、输入解析、建盒、选面、删面、三次补面及结果读取、六次容差或拒绝判断和输出。两端提供的通用能力不同，这个比值只描述该流程，不适用于单个补面算子、一般自由曲面或整个内核。

[单次补面计时](results/release/edge-patch-timing.json)用同一正棱柱，拾取点取每条边参数 0.63 处。每项先核对解析面积，再计 9 批，每批重复 `max(1, 1024 / 边数)` 次取平均，取中位数。交错运行 5 轮，再取中位数。单位为微秒，包含选边、建面和边数检查，未计建模夹具、三角化与历史输出。

| 边数 | 自由补面优化前 | 自由补面优化后 | 本地加速比 | 指定支撑优化前 | 指定支撑优化后 |
| ---: | ---: | ---: | ---: | ---: | ---: |
| 4 | 3.86 | 3.41 | 1.13 | 13.34 | 13.20 |
| 32 | 34.39 | 25.45 | 1.35 | 98.86 | 99.80 |
| 128 | 291.13 | 167.08 | 1.74 | 406.59 | 408.70 |
| 512 | 3,637.69 | 1,793.04 | 2.03 | 1,903.56 | 1,910.98 |

两份串行程序链接同一内核，唯一差别是初始最近距离从无穷改到可达上限的下一个浮点数。五组输入各取 512 例，优化前后序列化输出一致。指定支撑原先已按用户容差排除候选，耗时基本不变。单环内部保持串行。

## 复验

- 用项目的 `benchmark/run-clean.py` 以 Release 分别构建 `ts-solid-edge-patch-test`。打开 `turbo_shape_solid` 和 `turbo_shape_tests`，同步开关 `turbo_shape_threads` 和 `common_onetbb`。无参数运行冒烟，`--time` 运行单次计时。
- [原库对照程序](../solid-planar-compare.cc)用 C++20、`-O3 -DNDEBUG -ffp-contract=off -DTS_REFERENCE_SMLIB`，包含固定版本的 `source/SMLib/inc`，独立链接其 Release 静态库。用 `--single`、`--spline` 和 `--fixed` 读取不同路径的输入。
- 对应 SolidCraft 源码使用完整提交 `2e34587e1c246dbce92b509ae07a7022344798c8`。单独新建 Rust 2024 程序，以 [edge-patch-reference.rs](edge-patch-reference.rs) 为入口，两个路径依赖分别指向该提交下的 `crates/kernel-solidcore` 和 `solidcore/crates/solidcore-record`。用 Cargo 1.99.1 构建 Release。产品不链接这两个对照程序。
- 在本目录运行以下命令。`SERIAL` 和 `TBB` 指向两份本地程序，`SMLIB` 和 `RUST` 指向两个独立程序。对照脚本按批读写。计时脚本要求本次输出与已核对的摘要分别一致。

```sh
python3 -B edge-patch.py "$SERIAL" "$TBB" "$SMLIB" "$RUST" /tmp/edge-patch.json
python3 -B edge-patch-time.py "$SERIAL" "$TBB" "$RUST" /tmp/edge-patch-run.json
```

Apple Clang 21 对 355 个内核源文件、6 个网格读写源文件及测试入口统一使用 ASan 和 UBSan。1,000 个长方体、1,000 个拉伸体、五个对照模式各 1,000 组、四种计时规模和全部 4,096 组长方体重放均通过。早期混合编译曾在 `vector::resize` 报容器越界，独立的两文件例子在检测版预留 10 项、普通版扩到 8 项时复现同一报告。统一插桩后最小例子和内核均通过，容器检查保持开启。macOS `leaks` 分别检查串行和启用 TBB 的 Release 程序，各运行 1,000 组冒烟，两者均报告泄漏 0 字节。这些检测仅覆盖上述运行路径。
