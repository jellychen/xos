# 放样曲面与无端盖片体

[曲面接口](../../../components/turbo-shape/solid/surface/surface.h) · [片体接口](../../../components/turbo-shape/solid/held/held-kernel.h) · [几何检查](../../../components/turbo-shape/solid/held/loft-walls.cc) · [独立回归](../solid-loft-test.cc)

## 从两条轮廓构造片体

```cpp
#include <solid/solid.h>

#include <array>

using namespace XOS::TS::Solid;

RenderMesh CornerWall() {
    const SketchChain profile{
        PlanarLine{glm::dvec2(0., 0.), glm::dvec2(4., 0.)},
        PlanarLine{glm::dvec2(4., 0.), glm::dvec2(4., 2.)}
    };
    PlaneForm top;
    top.origin_ = {1., 0., 5.};
    const std::array levels{LoftProfile{{}, profile}, LoftProfile{top, profile}};
    const auto sheet = HeldKernel::LoftSheet(levels);
    if (!sheet) {
        return {};
    }
    return sheet->Triangulate(.01);
}
```

`LoftProfile` 在调用期间借用草图。返回的 `SweptSheet` 独立持有曲面、边和顶点。`Faces()` 返回原始参数域中的曲面，`Sources()` 给出首层草图中的来源段。沿 U 经过各层截面，沿 V 经过同一截面上的各段。`IsLoft()` 为真，`PathSpan()` 返回空。开链产生一条边界环，闭合轮廓保留两条端部边界。需要实体时用原有的 `Loft` 或 `LoftRegions`。

## 三个入口的边界

| 入口 | 支持范围 | 失败处理 |
| --- | --- | --- |
| `LoftSurface` | 截面共用次数和完整节点向量，沿 V 插值 | 保留原有同步要求 |
| `Surface::SkinNurbs` | 2 到 4096 条正权夹持曲线，插值次数 1 到 3，可选 U 或 V | 无法同步、插值或超过控制点预算时返回空曲面 |
| `HeldKernel::LoftSheet` | 2 到 50 层平行截面，每层一条方向对应的开链或闭环 | 无法验证规则性、边界或接缝时返回空值 |

`Curve::FromEuclidean` 读取非加权 XYZ 和权重，完全相等的权重不参与乘除。不同权重的曲线在放样前按 SMLib 的阈值判断是否转为多项式。`Curve::Create` 与 `Curve::Adopt` 仍接收齐次控制点。

[节点同步](../../../components/turbo-shape/solid/construct/skin-net.cc)按原库顺序处理参数区间、次数、节点间距、重数和反向插入。节点合并会在邻近节点间取平均值。共享简单节点向量的截面可直接组装控制网。[插值](../../../components/turbo-shape/solid/construct/skin.cc)用齐次弦长计算层参数，对各列复用同一套带状分解。在底层两条相同截面可返回退化支撑面，片体接口会拒绝这种结果。

片体先用完整轮廓做一次插值，再按 SMLib 的等参曲线采样位置和连续性判据分面。缝合时按单位空间对角线上的投影顺序处理重合顶点。渲染沿相邻曲面共享的参数方向同步细分，焊接位置索引，同时保留每张面的法线和 UV。

当前片体要求各层的段数相同。控制网需要通过平面顺序、权重、单段单调投影、相邻和非相邻控制凸包分离检查。条件偏保守，不能通过证明的输入会被拒绝。倾斜的非平行层、导轨、轨道拟合、任意截面自动配对、转为可编辑的历史实体仍待实现。底层插值成功本身不能证明片体安全。

## 复核方法

以 NVIDIA USD BRep v1.0.1 的 `3fd5b954` 为基准。[控制网程序](../solid-skin-compare.cc)与[片体程序](../solid-swept-sheet-compare.cc)分别构建独立参考端和产品端。两端使用同一批按 binary64 位模式编码的输入。原库只参与参考端链接。

[曲面脚本](skin.py)复核次数、两个完整节点向量、每个齐次控制点的四个分量及返回状态。[片体脚本](loft-sheet.py)还复核面数、边数、顶点数、各面环顺序、共享边对应和每条有向边的起点。串行和 TBB Release 对照使用相同种子。下表逐位相同的计数包含双方都拒绝的调用。

| 入口 | 调用次数 | 成功 | 双方拒绝 | 逐位相同 |
| --- | ---: | ---: | ---: | ---: |
| [自动匹配截面](results/release/skin-net.json) | 100,090 | 100,027 | 63 | 100,090 |
| [已有同步入口](results/release/skin-compatible.json) | 20,090 | 20,027 | 63 | 20,090 |
| [常规片体](results/release/loft-sheet.json) | 100,000 | 100,000 | 0 | 100,000 |

两套控制网测试分别包含 90 次边界调用，含重复截面、极短行程和权重突变。两套均使用这些边界输入。常规片体由直线、折角、共线段、两种方向的矩形、有理二次曲线、混合段和三次曲线组成，每类 12,500 组。每组有 2 到 8 层，覆盖六个有向坐标系和三种插值次数。

[片体原始记录](results/release/loft-sheet.json)的 `special` 保留六组额外输入及两端的原始输出。它们全部存在差异，未计入常规样本。

| 输入 | SMLib 输出 | 本内核输出 |
| --- | --- | --- |
| 整圆 | 1 面、3 边、2 顶点，同一面沿接缝自缝合 | 4 面、12 边、8 顶点，四条共享轨线，保留两个端环 |
| 截面交叉、原路回折、端点落在非邻边上 | 三组均有片体返回 | 拒绝发布 |
| 中层反向、层高折返 | 两组均有片体返回 | 拒绝发布 |

独立几何检查在两种构建中各跑 100,000 个相同种子的斜棱柱。逐层检查截面位置、解析面积和来源段，检查有向边、单顶点扇区、焊接索引、边界环、法线及 UV 回算。另测圆管面积、折痕、多种非法输入、逐检查点取消与旧片体的渲染数据不变。这里没有验证可编辑实体的撤销栈。

全部 374 个内核与网格 I/O 编译单元启用 ASan 和 UBSan，2,048 个片体压力样本和两个曲面入口各 1,626 次调用未报错。macOS `leaks --atExit` 在两种放样测试进程各 1,000 个样本中均记录 0 字节泄漏。样本结论不覆盖未运行的路径。

## 构造开销

[独立复测](results/release/loft-repeat.json)在构建和索引结束后进行。每个入口使用相同的 2,048 组成功样本，按每批 256 组轮换进程顺序。下表为五轮单次调用中位数的中位数，单位为微秒。所有计时样本均先核对或同步核对几何输出。

| 入口 | SMLib | 串行 | TBB 构建 | 原库耗时除以串行耗时 |
| --- | ---: | ---: | ---: | ---: |
| 自动匹配截面 | 6.083 | 1.916 | 1.500 | 3.17 倍 |
| 已有同步入口 | 3.833 | 0.750 | 0.625 | 5.11 倍 |
| 常规片体 | 361.104 | 6.646 | 6.833 | 54.34 倍 |

曲面从两端已经构造好的曲线开始计时。片体参考端从已放置的曲线和空 BRep 开始，调用通用的 `CreateSkinPrimitive`。本地从已准备好的二维轮廓和放置平面开始，执行放置、插值、检查和直接组网，适用范围更窄。计时不含记录序列化、渲染与对象销毁。TBB 一列仅表示构建配置。结果不代表其他内核操作的加速比，两条控制网路径仍未达到十倍目标。

完整对照时的 [自动匹配耗时](results/release/skin-net-time.json)、[同步耗时](results/release/skin-compatible-time.json)和[片体耗时](results/release/loft-sheet-time.json)保留各自的中位数和 P95。部分采集与索引和回归程序重叠。

## 复现

在本目录运行。环境变量 `SM` 指向 `source/SMLib`，`SMLIB` 指向已构建的原版静态库，`SERIAL` 和 `TBB` 指向两个 Release 构建中的可执行文件目录。项目测试与基准目标在 [xmake.lua](../xmake.lua) 注册。

```sh
xcrun clang++ -std=c++20 -O3 -DNDEBUG -ffp-contract=off -DTS_REFERENCE_SMLIB \
    -isystem "$SM/inc" ../solid-skin-compare.cc "$SMLIB" -o "$TMPDIR/ref-skin"
xcrun clang++ -std=c++20 -O3 -DNDEBUG -ffp-contract=off -DTS_REFERENCE_SMLIB \
    -isystem "$SM/inc" ../solid-swept-sheet-compare.cc "$SMLIB" -o "$TMPDIR/ref-loft"
python3 -B skin.py "$SERIAL/ts-solid-skin-compare" "$TBB/ts-solid-skin-compare" \
    "$TMPDIR/ref-skin" "$TMPDIR/skin-net.json" --timing "$TMPDIR/skin-net-time.json"
python3 -B skin.py "$SERIAL/ts-solid-skin-compare" "$TBB/ts-solid-skin-compare" \
    "$TMPDIR/ref-skin" "$TMPDIR/skin-compatible.json" --compatible --count 20090 \
    --timing "$TMPDIR/skin-compatible-time.json"
python3 -B loft-sheet.py "$SERIAL/ts-solid-swept-sheet-compare" "$TBB/ts-solid-swept-sheet-compare" \
    "$TMPDIR/ref-loft" "$TMPDIR/loft-sheet.json" --timing "$TMPDIR/loft-sheet-time.json"
python3 -B loft-timing.py "$SERIAL/ts-solid-skin-compare" "$TBB/ts-solid-skin-compare" \
    "$TMPDIR/ref-skin" "$SERIAL/ts-solid-swept-sheet-compare" \
    "$TBB/ts-solid-swept-sheet-compare" "$TMPDIR/ref-loft" "$TMPDIR/loft-repeat.json" \
    --count 2048 --rounds 5
"$SERIAL/ts-solid-loft-test" 100000
"$TBB/ts-solid-loft-test" 100000
```
