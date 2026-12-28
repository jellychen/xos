# 按点编辑实体支撑面与加厚片体

[公开入口](../../../components/turbo-shape/solid/held/held-kernel.h) · [选面与历史](../../../components/turbo-shape/solid/held/face-edit.cc) · [独立回归](../solid-face-edit-test.cc) · [原库对照](../solid-face-edit-compare.cc) · [固定输入与统计](face-edit.py) · [原始差异与计时](results/release/face-edit.json)

## 用法

```cpp
#include <solid/solid.h>

using namespace XOS::TS::Solid;

const auto block = HeldKernel::Hold(Box({4., 3., 2.}));
if (block) {
    const std::array top{glm::dvec3{2., 1.5, 2.}};
    FaceEditHistory history;
    const auto hollow = HeldKernel::Shell(*block, top, .25, &history);
    const auto raised = HeldKernel::OffsetFaces(*block, top, .5);
    const auto tool = HeldKernel::OffsetTool(*block, std::nullopt, .1);
}
```

按点编辑在原实体的有界面上选取，使用模型包围盒对角线和曲线采样确定拾取尺度。距离上限为 `2 * (size * 1e-3 + 1e-6)`。同一面重复命中仅处理一次，任何点超出范围会使整次操作失败。片体加厚使用 `HeldKernel::CopyFaces` 或 `CopyFacesByIndex` 返回的片体。

| 入口 | 已实现范围 | 边界 |
| --- | --- | --- |
| `OffsetFaces` | 有向距离，平面及部分双图轴向实体 | 平面邻接需保持，不能自动延续相切圆角 |
| `OffsetTool` | 空可选值表示全体，显式选择表示局部 | 仅锐边，显式空选区和要求滚圆时拒绝 |
| `TransformFace` | 单个平面绕轴旋转后平移，法向相反时翻转 U | 一般曲面和需要拓扑重排的结果未接入 |
| `Draft` | 中性截面保持固定的平面和部分轴向支撑 | 未对照任意斜拉方向及样条 |
| `Shell` | 正厚度向内，支持单个及相邻开口 | 底层 `Solid::Shell` 仍为带符号距离。无开口、分离壳、容差区相碰时拒绝 |
| `Thicken` | 连通平面片体、孔环、平面折角、圆盘和圆环，支持翻面及居中 | 仅支持能由平面连接自由边的折角。一般曲面与闭壳加厚未实现 |

平面结果按目标面序记录来源。抽壳在生成壁面时直接登记原支撑或开口面，加厚侧壁引用片体局部边号。没有明确映射的曲面重分图返回空来源表。仅成功时替换传入的历史，不修改输入。尚未提供完整的多步历史和顶点、边的全量映射。

## 原库核对

以 [NVIDIA SMLib 3fd5b954](https://github.com/NVIDIA-Omniverse/usd-brep/tree/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src) 为准。对照程序独立创建相同盒体。平面平移、变换和拔模用 `SmSurface::Transform` 构造指定支撑，再交给 `SmBrep::LocalOperation`，没有单独验证通用拔模器。全体工具偏移调用 `OffsetBrep`，抽壳和单侧加厚调用 `ShellBrep`。折角片体先由 `CopyFaces` 产生。产品未链接原库。

本地仍用既有平面交点求解器，并通过闭壳检查发布结果。尚未复现 SMLib 的完整延伸、裁剪、布尔及误差传播过程。这里的对照只覆盖指定输入和输出字段。

对顶点作一一匹配后，保留面内孔环归属和绕序，仅允许改变面序、环序和起始角点。位置阈值为 1e-9 模型单位，独立有向体积阈值为 `1e-9 * max(1, V)`。原库按无界区域侧读取外向面环，另存参数正向与外向不符的面掩码。1,055 个样本存在这类方向差别。表中逐位只指匹配后的顶点坐标，未比较曲面参数、边曲线、容差字段和全部历史。

| 操作 | 输入 | 外向环与顶点逐位相符 | 外向环相符且顶点仅容差内相近 | 共同拒绝 | 状态不同 |
| --- | ---: | ---: | ---: | ---: | ---: |
| 单面、双面偏移 | 512 | 0 | 512 | 0 | 0 |
| 平移、倾斜、半周旋转 | 763 | 0 | 763 | 0 | 0 |
| 拔模 | 256 | 0 | 256 | 0 | 0 |
| 整体工具偏移 | 256 | 0 | 256 | 0 | 0 |
| 抽壳与薄壁 | 602 | 0 | 536 | 48 | 18 |
| 单面及折角加厚 | 521 | 200 | 319 | 2 | 0 |
| 合计 | 2,910 | 200 | 2,642 | 50 | 18 |

双方共同返回的 2,842 个结果中，最大顶点距离为 3.555e-13，最大体积绝对差为 1.747e-10。三次重放的本地串行和 oneTBB 输出逐项一致。18 个差异均在薄壁抽壳，本地全部拒绝。原库 17 个未通过 `IsManifoldSolid`，另一个 13.2 × 7 × 5 的单开口盒在厚度 0.00002 时只剩 4 顶点、6 边、4 面。重复运行时有些开壳的顶点次序会变化，报告保留了每次变化的原始记录。对于已持有的实体，壁厚不超过最大顶点容差与支撑面容差之和即拒绝，此保护有可能拒绝原本可构造的局部薄壁。

## 回归与计时

固定种子随机生成 100,000 个长方体，两种构建各跑一次。按八种场景检查外向体积、闭合、半边互反和原对象不变。独立固定用例另查带孔片体、圆环、翻转、居中、拾取范围、失败历史和重放。测试对象为参数化模型族，尚未覆盖任意自由曲面。

在 Apple Clang 17、C++20 Release 下对串行程序重复三次，取各轮成功样本中位数的中位数，单位为微秒。排除初始盒体、片体构造与结果序列化。原库计时包括创建替换支撑，本地计时包括选面与发布检查。算法范围及校验工作量不同，不以此计算通用加速倍数。

| 操作 | 本地 | SMLib |
| --- | ---: | ---: |
| 单面偏移 | 12.9 | 1597.3 |
| 两面偏移 | 12.6 | 1755.0 |
| 倾斜并平移 | 12.9 | 1595.1 |
| 单面拔模 | 12.9 | 1587.4 |
| 工具偏移 | 16.4 | 2440.9 |
| 单开口抽壳 | 44.2 | 2535.8 |
| 相邻双开口抽壳 | 41.3 | 2732.9 |
| 单面加厚 | 11.4 | 897.4 |
| 折角加厚 | 17.0 | 3762.3 |

## 复测

按[独立构建说明](README.md)在两种线程配置下构建 `ts-solid-face-edit-test` 与 `ts-solid-face-edit-compare`。以下命令在本目录执行，`NV` 为固定版 SMLib 根目录，`SMLIB` 为独立静态库路径，`SERIAL` 和 `TBB` 为两个构建的可执行文件目录。

```sh
xcrun clang++ -std=c++20 -DNDEBUG -O3 -ffp-contract=off -DTS_REFERENCE_SMLIB \
    -isystem "$NV/inc" ../solid-face-edit-compare.cc "$SMLIB" -o "$TMPDIR/reference-face"
"$SERIAL/ts-solid-face-edit-test" 100000
"$TBB/ts-solid-face-edit-test" 100000
python3 -B face-edit.py "$SERIAL/ts-solid-face-edit-compare" "$TMPDIR/reference-face" \
    "$TMPDIR/face-edit.json" --other-native "$TBB/ts-solid-face-edit-compare" \
    --timings "$TMPDIR/face-edit-timing.json"
```
