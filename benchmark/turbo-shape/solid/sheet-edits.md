# 曲面拆分、定向与同源缝合

[使用示例](../../../components/turbo-shape/doc/solid/guide.md#拆面翻面和重新缝合) · [公开接口](../../../components/turbo-shape/solid/held/held-kernel.h) · [片体拓扑](../../../components/turbo-shape/solid/held/held-sheet.cc) · [渲染](../../../components/turbo-shape/solid/held/sheet-mesh.cc)

## 参照和适用范围

SolidCraft `2e34587e` 的 `crates/kernel-api/src/held.rs` 与 `crates/kernel-solidcore/src/surfaces.rs` 定义选择、拆分、余片和来源关系。相同几何操作以 NVIDIA USD BRep `3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5` 的 SMLib 实测为准。两个参考仓库均不参与产品构建。

| 接口 | SMLib 对应调用 | 目前保留的分支与限制 |
| --- | --- | --- |
| `CopyFaces`、`CopyFacesByIndex` | `SmBrep::CopyFaces` | 选择面并保留空间曲线、参数曲线与顶点来源。局部号可变化，源号保留。共享已验证的只读几何，未复现一般跨体合并与解析曲面重新识别 |
| `RemoveFaces` | `SmBrep::RemoveFaces` | 删除选择集，保留其余面使用的边和点。遵循 SolidCraft 的空选择与全删除拒绝条件 |
| `ReverseFaces`、`ReverseFacesByIndex` | `SmFace::FlipFaceOrientation` | 交换选中连通片的面使用方向，反转自由边环。保留支撑面参数、局部编号和 UV。不允许翻面后两面同向使用公共边 |
| `Unstitch`、`UnstitchFaces` | `SmBrep::UnStitch` | 按去重后的选择顺序逐张拆出，未选面成为一个可含多个分量的余片。任何一部分出现夹点都会拒绝整个操作 |
| `Stitch` | `SmBrep::StitchAndOrient` | 仅对同一个源快照、无重叠面、完全重合的原始共边恢复邻接和朝外方向。独立来源的直边平面片另见[跨实体缝合](sewing.md) |

曲面由不可变的 `HeldSheet` 表示。通过 `Incidence()` 的三组 `Ids()` 追溯面、边、点。原始快照维持几何寿命，这也意味着即使只保留一张面，整份源几何也会驻留内存。当前只记录相对源实体的身份和方向，尚未提供通用的多操作数历史映射。

按点复制使用显示三角形的角点和中心，按点翻面与拆面先尝试对有界面测距，无法测量时回退到显示样本。原版显示网格与本地的三角索引、点选平局顺序尚未证明一致。下表采用几何位置确定相同面集，点选单独在本地回归中测试。

## 原库同输入对照

[双端驱动](../solid-sheet-compare.cc)与[测试生成器](sheets.py)用种子 537482 生成 64 个尺寸和位置各异的长方体。每个长方体覆盖所有 63 个非空面子集，删面跳过会删光实体的选择。比较顶点数、边数、自由边数、面数、闭合流形标记、每条自由边的两个端点及其重数，以及每个面按方向遍历的全部角点。只统一面次序、环的循环起点和自由边的端点排序，不反转有向面环。坐标按 binary64 位串比较，包括正负零。拆面统计所有拆出片和余片的合计值。缝合输入为本次拆面得到的完整集合。

| 操作 | [所有记录字段逐位相同](results/release/sheet-edits.json) |
| --- | ---: |
| 复制 | 4,032 / 4,032 |
| 删除 | 3,968 / 3,968 |
| 翻面 | 4,032 / 4,032 |
| 拆面 | 4,032 / 4,032 |
| 同源缝合 | 4,032 / 4,032 |
| 合计 | 20,096 / 20,096 |

串行和 TBB 两次结果文件逐字节相同。范围仅为上述字段，不含原始对象地址、内部编号、曲面控制网和完整参数曲线。

## 必须拒绝的夹点

[八面体驱动](sheet-fans.cc)从同一组坐标构造八个有向三角形，参考端使用 `SmBrep::CreateFromTriangleBag`。依次测试 255 个非空保留面集和 254 个非空删除补集。[逐条记录](results/release/sheet-fans.csv)保存操作、保留面掩码、两端状态、原版面集和拓扑计数，以及六个位置分别接到的自由边数量。

269 次合法请求的记录相同。其余 240 次为同一批 120 个夹点选区分别执行复制和删除。原版全部成功，输出中一个位置接到四条自由边。例子为保留掩码 6，两个三角形只在 (0, 2, 0) 相接。本地拒绝，并在 SMLib 核对表列为差异。掩码的第 2i 位是第 i 条赤道边和北极组成的面，第 2i+1 位对应南极。赤道按 +X、+Y、−X、−Y 编号。

[独立回归](../solid-sheet-test.cc)在长方体、圆柱、圆台、空心管、球、八面体和带孔拉伸体上穷举 1,435 种选面。通过每个顶点周围的保留面邻接图独立判定连通性。1,315 种合法选面通过，120 种夹点全部拒绝。另测双孔拉伸体、越界、无穷、NaN、重复覆盖、跨源缺面拒绝、拾取、双次翻面、撤销重做后快照寿命和重新缝合。逐个检查空间边中点、边使用数、无重复顶点的自由环、渲染法线与绕序、焊接索引、UV 及紧凑顶点表。

回归曾发现平面网格从空的面号流读取。现在平面网格回查快照的 `TriangleFaces()`，其他网格使用自己的面号流。球体网格保留压缩步骤，去掉极点处未使用的 UV 角点。独立回归的驱动和链接到的内核源码一起开启 ASan、UBSan 后通过，未关闭容器检查。macOS `leaks --atExit` 对串行回归报告 0 字节泄漏，系统限制了受保护进程内存内容的展示。

## 性能

[串行 Release 计时](results/release/sheet-edit-time.json)来自上述同输入驱动。单位为微秒，每组每个长方体交替两端运行顺序，统计每次公开操作耗时。选择集已解析，构造输入、输出序列化和对照检查在计时外。原版翻面原地修改，本地保留原件并创建独立拓扑副本。原版缝合要搜索候选，本地可用同源编号直接连接。两边工作量不同，不能由表中数字推导一般缝合或整个内核的加速比。

| 操作 | 本地中位数 | 本地 P95 | SMLib 中位数 | SMLib P95 |
| --- | ---: | ---: | ---: | ---: |
| 复制 | 4.083 | 9.125 | 14.625 | 29.458 |
| 删除 | 3.416 | 7.167 | 9.708 | 20.583 |
| 翻面 | 1.167 | 2.583 | 0.666 | 1.250 |
| 拆面 | 8.208 | 16.750 | 45.917 | 114.584 |
| 同源缝合 | 3.250 | 7.750 | 79.750 | 192.792 |

## 复验

按照[本地构建说明](README.md)在隔离目录分别开启和关闭并行，构建 `ts-solid-sheet-test`、`ts-solid-sheet-compare`、`ts-solid-sheet-fans`。将三个可执行文件复制到对应模式的输出目录，保留目标名。在仓库根目录执行以下命令。

```sh
set -e
SUITE=benchmark/turbo-shape/solid
for file in "$SUITE/../solid-sheet-compare.cc" "$SUITE/sheet-fans.cc"
do
    name=$(basename "$file" .cc)
    clang++ -std=c++20 -O3 -DNDEBUG -ffp-contract=off -DTS_REFERENCE_SMLIB \
        -isystem "$SMLIB/inc" "$file" "$SMLIB_ARCHIVE" -o "$OUT/nv-$name"
done
for mode in serial tbb
do
    "$OUT/$mode/ts-solid-sheet-test"
    python3 -B "$SUITE/sheets.py" "$OUT/$mode/ts-solid-sheet-compare" \
        "$OUT/nv-solid-sheet-compare" "$OUT/$mode/sheet-edits.json" \
        --fans "$OUT/$mode/ts-solid-sheet-fans" "$OUT/nv-sheet-fans" \
        "$OUT/$mode/sheet-fans.csv" --timings "$OUT/$mode/sheet-edit-time.json"
done
cmp "$OUT/serial/sheet-edits.json" "$OUT/tbb/sheet-edits.json"
cmp "$OUT/serial/sheet-fans.csv" "$OUT/tbb/sheet-fans.csv"
```
