# 旋转曲面与无端盖旋转片体

[控制网](../../../components/turbo-shape/solid/surface/rotation-net.cc) · [旋转片体](../../../components/turbo-shape/solid/held/revolved-sheet.h) · [构造](../../../components/turbo-shape/solid/held/revolved-sheet.cc) · [轮廓检查](../../../components/turbo-shape/solid/held/turn-profile.cc) · [渲染](../../../components/turbo-shape/solid/held/revolved-mesh.cc) · [网格验收](../solid-revolved-sheet-test.cc)

## 生成和渲染

```cpp
#include <solid/solid.h>

#include <array>
#include <numbers>

using namespace XOS::TS::Solid;

RenderMesh Example() {
    const std::array chains{SketchChain{
        PlanarLine{glm::dvec2(0., 2.), glm::dvec2(4., 1.)}
    }};
    const auto sheet = HeldKernel::RevolveSheet(
        {}, chains, {0., 0.}, {1., 0.}, 0., 2. * std::numbers::pi);
    return sheet ? sheet->Triangulate(.002) : RenderMesh{};
}
```

这个例子生成两端开口的圆台侧壁。用 `IsClosed()` 判断所有壳是否闭合。渲染前先检查返回的网格状态。顶点位置加上 `origin_` 才是世界坐标。同一条接缝两侧可以有各自的 UV 和法线，用 `weld_` 取得共享位置。

- `HeldKernel::RevolveSheet` 的轴点和方向使用草图坐标，起角和行程用**弧度**。正角把轮廓转向草图法向。整圈允许多段开链。闭环及两端在轴上的链转满一圈可以围成闭壳。开放的单段母线不自动补盖。
- `Faces()` 保存可直接求值的有界曲面，U 为旋转方向，V 沿母线。单线段整圈的圆柱和非起点尖锥按母线的轴向确定 U 的正向。`Reversed()` 给出相对曲面法线的翻转标志。`Support()` 对部分旋转的径向直线返回裁剪前的双线性平面。`Sources()` 按面给出原链号和段号。
- 只需构造控制网时可使用 `Surface::RevolveNurbs(profile, origin, axis, degrees, swap)`。这里依照 SMLib 使用**度**和空间坐标。默认 U 为圆弧，`swap=true` 时 U 沿母线。该入口只生成参数曲面，构造片体的接触检查由高层执行。

## 分支和限制

基准为 [NVIDIA USD BRep 的 SMLib 固定版本](smlib.md) 和 SolidCraft `2e34587e` 的 `surfaces.rs`、`checks.rs`。只在对照程序中链接原库。运行时使用本地所有权、容差检查和拓扑表示。

1. 底层依次计算轴投影、正交基、圆弧切线交点、权重及母线权重的乘积。圆弧从 91°、181°、271° 开始增加一段。各行共享角度、权重和节点。保留高阶有理母线，按 `SmBSplineSurface::CreateSurfOfRevolution` 的计算顺序处理轴上极点及接近 1 的权重。
2. 高层在投影后的母线平面内检查轮廓间距、轴接触和壳的嵌套。对控制多边形跨轴的曲线递归细分，无法确认同侧时拒绝。轴两侧的轮廓若扫过重叠角域，还检查折叠到同一侧后的间距。端点在轴上时只建一个极点。起终点都在轴上的单段母线另分成两段，避免二边面。
3. 非整圈的多段开链会让独立线框边的原始顶点在缝合时重合。`SmSweepStitchCallback::SelectTopologyToKeep` 在双方均属原输入时返回错误。保留这一拒绝条件。整圈使用另一条构造路径。行程达到 359.99999° 时按整圈处理。大于 359.99° 且小于 359.99999° 时，底层末控制点已吸附到起点，高层保守拒绝。
4. 完整环绕在半圈双节点处分割。两片共享真实母线，每个面内没有重复边。原库的整圈圆环平面可以用两条单边环表示，本地使用两张有界半环面。两者的面、边和点数量存在差异。
5. 三角化先确定共享角向步数，再分配母线采样点。接缝复用首个位置，极点采用单侧极限法线。检查弦高、单精度打包误差和每个三角形相对顶点法线的绕序。最多生成 2²¹ 个属性顶点。超出预算、精度不足或取消时返回空缓冲。片体构造失败返回空可选值。

## 原库逐项对照

### 旋转控制网

[对照程序](../solid-revolution-compare.cc)和[输入生成器](revolution.py)按 binary64 位模式传递输入和输出。[原始比对摘要](results/release/revolution.json)记录两种本地构建及 SMLib 的完整输出流摘要，含失败返回。样本覆盖 1 至 9 次曲线、内部节点、正权重、两种 UV 排列、任意轴、角度阈值、轴上点和全轴轮廓。

10 万次调用中，共同成功 98,824 次，共同拒绝 1,176 次。成功样本的双向次数、完整节点向量及 4,188,345 个齐次控制点逐位一致，含负零。全轴轮廓没有可用圆弧。

### 片体

[原库驱动](../solid-swept-sheet-compare.cc)调用 `SmPrimitiveCreation::CreateRotationalSweep`，一次旋转、无端盖、关闭连续性拆分。[对照脚本](revolved-sheet.py)在六个带符号坐标系中使用相同输入，起角为零，轴为局部 X，覆盖正负方向、90°、180°、270°、360° 和随机行程。按原顺序比较片体标志、面边点数、控制网尺寸、齐次控制点、面环及有向起点。共享边以第一次出现的顺序编号，保留原面序和环起点。

常规集的 100,440 个输入中，本地串行和 oneTBB 版本输出逐位一致。原库对照分组如下。

| 处理结果 | 组数 | 比较范围 |
| --- | ---: | --- |
| 部分旋转，逐位一致 | 9,242 | 全部记录字段 |
| 部分旋转，绝对差大于 0 且至多 10⁻¹²，或只有零的符号不同 | 62,075 | 拓扑完全一致，数值按分量比较 |
| 部分旋转，绝对差大于 10⁻¹² 且至多 10⁻⁹ | 107 | 拓扑完全一致，数值按分量比较 |
| 两端均拒绝 | 8,928 | 非整圈的双段开链 |
| 整圈，面和边的组织不同 | 20,088 | 原始拓扑计为不同，单独核对分割后的几何量 |

部分旋转的齐次控制点最大分量差为 1.801 × 10⁻¹¹，顶点最大分量差为 1.775 × 10⁻¹¹。最坏输入为从零计数的第 2,649 号样本，母线末端在轴上。整圈对照覆盖原库 22,320 张带重复缝边的面。对照两个半圈的每个齐次控制点，按原库 U、V 排列读取相同位置，最大分量差为 3.553 × 10⁻¹⁵。另有 6,696 张原库平面环带，仅对照平面位置、内外半径和半环节点上的圆周点，最大差为 2.487 × 10⁻¹⁴。这些局部数值检查不能证明裁剪曲面全域相等。

另测 9 组危险或歧义输入，单独记录，不计入常规集。跨轴、内部切轴、整圈反向重合、整圈局部折返及接近整圈时，SMLib 有 7 次返回成功。本地保守拒绝，另两组双方均拒绝。

[逐类记录与复现输入](results/release/revolved-sheet.json)保留各类差异示例和最坏数值样本。原库的 `CopyAndAddAnalytics` 会重新识别解析面。在圆柱样本中，刚生成的控制点相同，转回解析面之后权重有末位变化。当前保留原有理控制网。尚未完整复现解析面识别、合并同一自由曲线的多个片段及完整的 `HeldBody` 历史。尚未对照 SolidCraft 全后端及旧版朝向开关。

## 独立网格检查与性能

两个 Release 构建分别用相同种子的 100,000 个随机转轴和位置验证起点、中点、终点及侧面积。三角形按焊接索引检查单连通扇区、互反边、简单边界、UV 回代和法线绕向。固定样本另测球、圆环、尖锥、闭合环带、内外嵌套、相反方向、非法输入及逐检查点取消。中断后重新输出的顶点、三角形、面号、UV、法线和焊接关系均与原结果相同。该检查不能替代任意网格的全局三角形求交。

- 串行 ASan 与 UBSan 联合检查 2,048 组，未报告错误。macOS `leaks --atExit` 对两个构建各抽检 1,000 组，均报告 0 字节泄漏。检查范围只含本次用例。
- 复跑[直线拉伸压力集](results/release/swept-sheet-stress.json)的 100,000 次调用、358,342 张侧壁及[接触集](results/release/swept-sheet-contacts.json)，共用轮廓和采样代码后两个摘要文件均与原记录逐字节一致。

以下为 macOS arm64 上同批输入的复测中位数。独立进程按批次轮换顺序，仅计构造调用，排除输入生成、序列化和网格输出。两次回放的非计时结果文件逐字节相同。

| 构造调用 | 样本 | 串行 | 启用 oneTBB | SMLib |
| --- | ---: | ---: | ---: | ---: |
| [旋转控制网](results/release/revolution-time.json) | 98,824 | 666 ns | 625 ns | 5,542 ns |
| [非整圈片体](results/release/revolved-sheet-time.json) | 71,424 | 1,959 ns | 2,000 ns | 44,416 ns |

控制网在相同输出下的中位耗时比分别为 8.32 倍和 8.87 倍，未达到 10 倍。两种构建的单次旋转均在调用线程上执行，差值不能归因于多线程。首轮与其他检查并发时三者的控制网中位数分别为 959 ns、875 ns 和 7,459 ns。片体计时只取拓扑相同且各分量差不超过 10⁻⁹ 的成功样本，排除拒绝和整圈拆面。原库执行通用缝合和解析面识别，工作范围存在差别，不据此宣称等价加速。

## 复验

按[独立构建说明](README.md)准备串行、oneTBB 构建与参考静态库。以下命令在本文所在目录执行。 `SERIAL`、`TBB` 指向可执行文件目录，`NV` 指向 SMLib，`SMLIB` 指向静态库文件。

```sh
xcrun clang++ -std=c++20 -O3 -DNDEBUG -ffp-contract=off -DTS_REFERENCE_SMLIB \
    -isystem "$NV/inc" ../solid-revolution-compare.cc "$SMLIB" -o "$TMPDIR/reference-net"
xcrun clang++ -std=c++20 -O3 -DNDEBUG -ffp-contract=off -DTS_REFERENCE_SMLIB \
    -isystem "$NV/inc" ../solid-swept-sheet-compare.cc "$SMLIB" -o "$TMPDIR/reference-wall"
python3 -B revolution.py "$SERIAL/ts-solid-revolution-compare" "$TBB/ts-solid-revolution-compare" \
    "$TMPDIR/reference-net" "$TMPDIR/revolution.json" --timing "$TMPDIR/revolution-time.json"
python3 -B revolved-sheet.py "$SERIAL/ts-solid-swept-sheet-compare" "$TBB/ts-solid-swept-sheet-compare" \
    "$TMPDIR/reference-wall" "$TMPDIR/revolved-sheet.json" --timing "$TMPDIR/revolved-sheet-time.json"
"$SERIAL/ts-solid-revolved-sheet-test" 100000
"$TBB/ts-solid-revolved-sheet-test" 100000
```
