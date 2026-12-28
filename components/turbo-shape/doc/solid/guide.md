# Solid 曲面与实体建模内核

[模块目录](README.md) · [文件范围与差距](coverage.md) · [SolidWorks 建模流程对照](solidworks.md)

`solid` 保留可编辑的参数几何，`surface` 负责多边形网格。两者分别使用 `XOS::TS::Solid` 和 `XOS::TS::Surface`。渲染三角形是派生数据。保存、投影、求交和后续的曲面编辑都应使用精确曲面。

## 从带孔草图生成实体

```cpp
#include "solid/solid.h"

namespace Solid = XOS::TS::Solid;

Solid::Region plate;
plate.outer_ = {{0, 0}, {40, 0}, {40, 30}, {0, 30}};
plate.holes_ = {{{2, 2}, {6, 2}, {6, 8}, {2, 8}}};

Solid::BodyHistory history;
if (history.Commit(Solid::Extrude(plate, 3.))) {
    const auto body = history.Current();
    const auto mesh = body.Triangulate();
    if (history.Commit(body.WithHeight(6.))) {
        const bool restored = history.Undo();
    }
}
```

这个零件的体积为 3528，表面积为 2832。它保留 16 个顶点、24 条边和 10 个面，上下端面各有一个外环和一个内环。渲染时有 32 个三角形。实体只需要长方体时直接调用 `Solid::Box({40., 30., 3.})`。

- [Region](../../solid/construct/region.h) 接受简单直线多边形，外环和孔环可用任意绕序并可重复一次闭合点。用 `frame_` 指定草图原点与两条正交单位轴。正高度沿两轴叉积拉伸，负高度沿反向拉伸。当前限制为 4096 个轮廓顶点和 64 个互不嵌套的通孔。输入交叉、接触、精度不足或无法可靠剖分时，检查 [BodyStatus](../../solid/topo/body.h)。
- [Boundary](../../solid/topo/boundary.h) 存放双精度位置、共享边、带 UV 的定向边、环、支撑曲面与裁剪线。`body.Shell().IsClosedManifold()` 检查连接关系。它不负责通用几何自交诊断。构造时另行检查草图与拉伸的空间分辨率。
- `body.Profile()` 返回可独立修改的草图。修改轮廓后再次调用 `Extrude`。`WithHeight` 共享原轮廓和端盖三角化。由 `Extrude(region, height)` 直接生成的面号 0 和 1 表示沿法线方向位置较低和较高的端盖，其余面按规范化轮廓的直线段排列。改变轮廓连接关系后应重新建立对应关系。
- [BodyHistory](../../solid/historical/body-history.h) 默认保留 64 个快照。失败编辑保留原对象与重做分支。`Undo`、`Redo` 直接恢复同一份不可变数据。当前历史属于单个实体，尚未覆盖整份装配或约束图。
- 平面实体预存三角形，`body.TriangleFaces()[i]` 给出第 i 个三角形的实体面号。给 [TaggedBody](../../solid/io/tagged-body.h) 传递 `body.Shell().vertices_`、`body.Triangles()` 和 `body.TriangleFaces()` 时要保留快照。含曲面的实体随精度重新划分网格，使用下面的显示接口。

[实体逐项测试](../../../../benchmark/turbo-shape/solid/prisms.md) · [可运行示例](start.md)

## 在草图上画剖面线

`Hatching::ClipLineFamily` 按输入顺序处理多组平行线。角度单位为弧度，长度单位为毫米。正数表示画线，负数表示留空，零表示一个点，空序列表示实线。线段和点都使用草图坐标。

```cpp
#include "solid/solid.h"

using namespace XOS::TS::Solid;

auto SectionMarks() {
    const auto disk = Hatching::DotRegion({0., 0.}, 13.);
    const std::array<HatchFamily, 1> pattern{{
        {.angle_ = .75, .delta_y_ = 2., .dashes_ = {3., -1., 0., -1.}}
    }};
    return Hatching::ClipLineFamily(pattern, ProfileRegion{disk.value()});
}
```

`DotRegion` 的第二个参数是直径。圆盘由两个有向半圆组成，须在调用期间保留其存储。多边形边必须精确首尾相连，孔必须严格位于内部且互不相交。圆形外环只支持一个同心圆孔。成功时可返回空数组，拒绝时返回空的 `optional`，可通过第三个参数取得原因。见[原版对照](../../../../benchmark/turbo-shape/solid/hatch.md)。

## 移动、镜像和缩放实体

`HeldBody::Moved` 接受右手刚体变换，保留面、边和顶点编号。`Transformed` 还接受缩放、剪切和镜像，保持面序。矩阵按列存放，最后一列是位移。单位变换共享原快照。

```cpp
#include "solid/solid.h"

std::optional<XOS::TS::Solid::HeldBody> MovePart() {
    using namespace XOS::TS::Solid;
    const auto source = HeldKernel::Hold(Box({40., 30., 4.}));
    if (!source) {
        return {};
    }
    glm::dmat4 map(1.);
    map[3] = {12., 0., 5., 1.};
    return source->Moved(map);
}
```

返回空值时原件不变。对成功结果调用 `history.Commit(result->Native())` 可保存新版本。模型容差按 SMLib 的变换阶段重算，导出记录包含这项数据。球、圆柱、圆台和空心管支持非等比缩放、剪切和镜像。带独立倒角裁剪的周期壳仍有限制，详见[直接对照与适用范围](../../../../benchmark/turbo-shape/solid/placements.md)。

## 拆面、翻面和重新缝合

`HeldSheet` 保留原始曲面、裁剪和容差，通过独立的拓扑表记录面、边、点在原实体中的编号。查看开口时用 `Rims()`，每一项是一个有方向的自由边环。每对值给出局部边号和是否沿边的原方向。通过 `Incidence().Edges().Ids()[edge]` 可取得原边号。由 `Incidence().Faces().Ids()` 和 `Vertices().Ids()` 查原面和原顶点。

```cpp
using namespace XOS::TS::Solid;

const auto box = HeldKernel::Hold(Box({4., 5., 6.}));
if (box) {
    const std::array<std::size_t, 1> faces{0};
    const auto parts = HeldKernel::UnstitchFaces(*box, faces);
    if (parts && parts->rest_) {
        const auto preview = parts->rest_->Triangulate(.01);
        const auto joined = HeldKernel::Stitch(*parts);
        const auto solid = joined ? joined->ClosedBody() : std::nullopt;
    }
}
```

- `CopyFaces` 接受拾取点。已知编号时用 `CopyFacesByIndex`，可以避免为拾取生成显示网格。`RemoveFaces` 接受当前对象的局部面号，删除后保留开口。
- `Unstitch` 按点拾取，`UnstitchFaces` 按编号选择。省略选区会拆出每一个面。`pieces_` 保存各个面，`rest_` 保存余下的片体。
- `ReverseFaces` 只接收曲面，默认翻转全部。按编号使用 `ReverseFacesByIndex`。翻面保持 UV 和局部编号，改变显示法线和绕序。若只翻转连通片的一部分会破坏相邻面的定向，操作返回空值。
- `Stitch(*parts)` 重新连接同一快照的原始共边，拒绝重复覆盖和夹点。此路径的共边间隙为零。完整覆盖且朝外时才能通过 `ClosedBody()` 取得实体。
- 跨实体使用 `HeldKernel::Stitch(sheets, tolerance)`，其中 `sheets` 可以是 `std::vector<HeldSheet>`。目前只接受直边平面片组成的单个闭壳。若一个长边对应多个短边，内核会先分边。未闭合、非流形或无法维持平面精度时返回空值，不修改输入。
- 跨实体时，正容差指定第一轮缝合距离，仍有开边时第二轮使用其 10 倍。非正值使用默认的 `2e-5` 和 `4e-4`。顶点比较还考虑默认局部容差。传入距离不能代替几何精度检查。
- 合点时保留原支撑平面、各面的裁剪端点和配对后选定的空间直线。拓扑顶点与曲线端点可能有微小偏差。用 `ClosedBody()->Native().Check().largest_gap_` 读取最大间隙。`Check(CheckLevel::ALL, 0., tolerance)` 和 `Triangulate(tolerance)` 会拒绝超出指定精度的结果。变换后若新的局部容差容纳不了原间隙，变换失败，原快照不变。
- 分边后用 `Shell().EdgePoint(edge, fraction)` 或 `EdgeCurve(edge)->Point(fraction)` 采样。两者沿保留下来的直线参数区间求值。直接对焊接顶点插值会混入合点偏差，即使无间隙也可能产生末位差异。
- 缝合后 `Source()` 指向新实体，其原生面号按输入片体及片内局部面号排列。详见[原库差异](../../../../benchmark/turbo-shape/solid/sewing.md)。
- 片体持有原始实体的只读引用计数句柄。源实体被撤销或替换后，已有片体仍然有效。保留一个面也会保留整份几何数据。详见[对照、夹点和性能记录](../../../../benchmark/turbo-shape/solid/sheet-edits.md)。

## 消除共面分界边

从当前 `HeldBody` 的边编号中选出要消除的分界边。只需要实体时，调用 `input.MergeFaces(edges)`。需要把已有选择迁移到结果上时，传入 `MergeHistory`。

```cpp
#include "solid/solid.h"

using namespace XOS::TS::Solid;

std::optional<HeldBody> JoinDivisions(const HeldBody& input,
                                      std::span<const std::size_t> edges,
                                      MergeHistory& history) {
    return input.MergeFaces(edges, &history);
}
```

- `history.faces_[f]` 是原面 `f` 的新面号。合并到同一面的原面得到同一个编号。连续直线段合并后，原边也可能得到同一个新编号。
- `edges_` 和 `vertices_` 中的 `MergeHistory::removed_` 表示元素已删除。没有可合并的边、编号越界或验证失败时返回空值，输入和历史表保持原状。
- 当前支持直边平面闭壳。若两个面围住通孔，需要同时选中它们之间的全部分界边。只选一边会留下支持边，操作会拒绝。详见[合面对照](../../../../benchmark/turbo-shape/solid/merge-faces.md)。

## 合并多张草图并检查镜面对称

```cpp
#include "solid/solid.h"

#include <array>

namespace Solid = XOS::TS::Solid;

Solid::Region left;
left.outer_ = {{-3., -1.}, {1., -1.}, {1., 1.}, {-3., 1.}};
auto right = left;
right.frame_.origin_.x = 2.;

const auto parts = Solid::ExtrudeMaterial(std::array{left, right}, -1., 2.);
if (parts) {
    const auto symmetric = Solid::MirrorSymmetric(*parts, {}, {1., 0., 0.});
    if (symmetric == true) {
        const auto mesh = parts->front().Triangulate();
    }
}
```

两个矩形重叠部分只计算一次。合并后面积为 12，沿第一张草图的法向从 −1 拉伸到 2，结果是一块体积为 36 的实体，关于 YZ 平面对称。

- 只需要平面轮廓时用 `RegionUnion`。输入可以有孔，允许不同的共面坐标系。当前只支持直线段。
- `ExtrudeMaterial` 要求起始高度小于结束高度。每个连通分量各返回一个闭合实体。合并后仍有孤立点接触或任一分量构造失败时，整组返回 `std::nullopt`。
- `MirrorSymmetric` 可接收单个实体或一组实体，返回 `std::optional<bool>`。用 `== true` 判断对称，用 `== false` 判断不对称。空值表示输入无效或无法可靠判定。仅用 `if (symmetric)` 会把已有结论的两种情况都当成真。

详见[接口](../../solid/boolean/material.h)和[逐项验算与两组原版差异](../../../../benchmark/turbo-shape/solid/materials.md)。

## 检查和分段三次曲线

`ClassifyCubic` 判断整段能否按弦或三次曲线处理。`CubicPieces` 按 SMLib 的判定拆分。`CubicPiecesChecked` 额外检查末端控制点和局部弯曲半径。两者都保留四个控制点，按起点到终点排列。

```cpp
using namespace XOS::TS::Solid;
const SpatialCubic points{
    glm::dvec3{0., 0., 0.}, glm::dvec3{1., 0., 0.},
    glm::dvec3{0., .0001, 0.}, glm::dvec3{1., .0001, 0.}};
const auto original = CubicPieces(points);
const auto checked = CubicPiecesChecked(points);
```

此例默认保留整段，额外检查后得到八段弦。坐标非有限或绝对值超过 `1e9` 时返回空数组。分段失败时返回一条标为 `REFUSED` 的原曲线，调用方应取消这次建边。整段直接判为 `CHORD` 时仍要检查端点距离，重合端点不能用作直边。组壳还需检查自交、方向和闭合。

`LocalCurveMinimum` 用于有理样条，`LocalCubicMinimum` 用于单位参数域的三次 Bézier 曲线。可选目标为速度平方和曲率半径。读取 `value_` 获取候选参数处的值。`solver_value_` 仅用于复现原版求解记录。单次求解可能停在边界，也可能错过更小值。见[双原版对照和已知误差](../../../../benchmark/turbo-shape/solid/smlib-properties.md)。

## 读取几何记录并截取轮廓

记录可以在构造实体前直接求值。圆弧用弧度，折线的整数参数对应顶点。圆柱和圆锥的轴向参数没有高度限制。投影容差使用模型单位。

```cpp
using namespace XOS::TS::Solid;

auto circle = RecordCurve::Circle(PlaneForm{}, 3.);
auto cylinder = RecordSurface::Read(RecordAxis{RecordKind::CYLINDER, {}, 3.});
if (circle && cylinder) {
    auto pieces = circle->CurvePieces({0., 1.5});
    auto uv = cylinder->Project({3., 0., 25.}, 1.e-8);
    if (uv) {
        auto jet = cylinder->Derivs(*uv);
    }
}
```

`SegmentSpans` 仅展开输入段，不自动补闭合边。`RecordSurface::ReadSpline` 接收按 U、V 排列的齐次控制网，控制点写作 `(x*w, y*w, z*w, w)`。椭圆截取返回有理二次曲线，节点以度计，内部参数与极角并非线性关系。极短椭圆弧可能被原生构造器展开为整圈，详见[边界对照](../../../../benchmark/turbo-shape/solid/records.md)。

## 反转曲线和构造直线

`Curve::Line(a, b)` 以两个端点构造一次样条，`Curve::LineFromVector(a, v)` 以起点和位移构造，终点为 `a + v`。两者按 SMLib 保留重合端点。建模使用 `LineChecked`，遇到重合端点返回空值。

`PathCurves` 对直接传入的曲线检查控制点投影后的位置。一次曲线含零长线段，或整条样条的控制点都投影到同一点时，整条路径返回空数组。正常闭合的圆仍可使用。

```cpp
#include "solid/solid.h"

using XOS::TS::Solid::Curve;
const auto edge = Curve::LineChecked({1., 2., 0.}, {5., 2., 0.});
if (edge) {
    if (const auto reverse = edge->ReversedChecked()) {
        const auto point = reverse->Point(.25);  // (4, 2, 0)
    }
}
```

反转后仍保留最外两个节点。夹持曲线的参数域为 [a, b] 时，原来的参数 t 对应反向的 (a + b) − t，单位域使用 1 − t。旧代码使用 −t，依赖旧参数的调用需同步修改。非夹持样条需取完整节点序列的首尾值。反转两次可能出现舍入偏差。

- `ReversedData()` 给出原始次数、节点和齐次控制点，保留数值溢出和合并的节点。只用于检查计算结果。
- `Reversed()` 保留原来的 `Curve` 返回类型。反转结果不能构成有效基函数时抛出 `std::domain_error`。
- `ReversedChecked()` 用于建模，无法构造、正长度区间消失或求值器跳过端部支撑时返回空值。还需独立检查边界连接和实体流形。
- `UVSpline::MaxDegree()` 和 `Basis::MaxDegree()` 返回当前支持的最高次数 16。

[反转与直线对照](../../../../benchmark/turbo-shape/solid/smlib-orientation.md)记录数值边界和与旧参数约定的差异。

## 从空间曲线生成带孔平面

```cpp
using namespace XOS::TS::Solid;
const auto circle = [](double radius) {
    return SpatialArc{{0., 0., 0.}, {0., 0., 1.}, {1., 0., 0.},
                      radius, 0., 2. * std::numbers::pi};
};
const std::array<PlacedSegment, 2> contours{circle(3.), circle(1.)};
if (const auto sheet = PlanarFaces(contours)) {
    const auto properties = sheet->Properties(0);
    const auto mesh = sheet->Triangulate(.01);
}
```

使用 C++20 的 `<numbers>`。轮廓可以乱序、反向，支持直线、圆弧和两端夹紧的正权样条。每层孔内的岛形成独立面。片体有开放边界，不能当作闭合实体使用。构造、测量和三角化各自返回状态，检查成功后再读取结果。

`Incidence().FaceLoops(i)` 给出第 i 个面的外环和孔环。用 `Incidence().Edges().Ids()[edge]` 将环中的边号转换为 `Edges()` 的输入序号。`Trims(i)` 按该面的遍历顺序提供有向 UV 曲线，参数对应 `Support()` 的单位矩形。详见[平面片体对照](../../../../benchmark/turbo-shape/solid/planar.md)。

## 构造球体和椭球

```cpp
#include "solid/solid.h"

namespace Solid = XOS::TS::Solid;

auto ball = Solid::Ball({1., 2., 3.}, 4.);
glm::dmat4 place(1.);
place[2].z = 2.;
auto ellipsoid = Solid::Ball({}, 4., place);
if (ball && ball.Check() && ellipsoid && ellipsoid.Check()) {
    auto mesh = ball.Triangulate(.01, ball.Centroid());
    auto edge = ball.Shell().EdgePoint(0, .5);
    auto face = ball.ExactFace(0);
    if (face) {
        auto net = Solid::ControlNets::Read(face->Parameters());
    }
}
```

`Sphere` 返回以弧度求值的独立曲面。`Ball` 创建闭合实体，球心和正半径在放置前指定。矩阵用 GLM 列序，支持平移、旋转、非等比缩放、剪切和镜像。变换后无法确认为解析球面时，`ExactFace` 保留有理样条。负行列式会交换经线两侧的参数方向，渲染网格仍朝外。

实体的唯一面用 `[0,1] × [0,1]` 参数域。唯一的空间边从南极指向北极，两次使用的方向相反。面不会把自己列为邻面。渲染时根据 `weld_` 识别两端和接缝处的共点，保留每个角自己的 UV。球体的控制网属于解析面的附属样条，可通过 `ExactFace(0)->Parameters()` 读取。`FaceNet` 按 SolidCore 规则只接受独立样条面。

## 检查曲面控制网

`ControlNets::FaceNet(body, face)` 读取实体中的张量曲面，返回独立的欧氏控制点副本。`Point(u, v)` 用两个索引取点，展开后 V 方向连续。解析平面不自动转为张量面。检查独立曲面可用 `ControlNets::Check(surface, tolerance)`。

```cpp
#include "solid/solid.h"

using namespace XOS::TS::Solid;

std::optional<glm::dvec3> FirstSlip(const Body& body, std::size_t face) {
    const auto check = ControlNets::CheckNet(body, face, 1.e-6);
    if (!check.net_) {
        return {};
    }
    for (const auto& crease : check.creases_) {
        if (!crease.outliers_.empty()) {
            const auto& id = crease.outliers_.front().point_;
            return check.net_.Point(id[0], id[1]);
        }
    }
    return {};
}
```

读取失败原因见 `status_`，面是否满足未裁剪、夹持和非周期要求见 `editable_`。`ties_` 记录完整闭合接缝或退化到极点的边界上应一起移动的控制点。`near_truncated_` 表示近邻结果超过 1,000 对。`knots_.status_` 为 `KnotStatus::REMOVABLE` 时，`bound_` 给出联合删节点的位移上界。检查不会改动实体。替换已有支持面需调用 `Body::WithSurface` 并检查返回值。

## 保存和恢复单个平面实体

已有持有实体时，调用 `auto stored = body.Store()`。先检查可选值，再用 `auto restored = HeldKernel::Restore(*stored)` 恢复。完整的 [StoredBody](../../solid/held/stored-body.h) 保留本地编号映射和放置公差，和原版交换只使用 `version_` 与 `bytes_`。缓存不保存历史、颜色和渲染网格。只接受单个规范直边平面闭壳，可含孔环。曲面和多壳等未覆盖情况返回空值，见[双向读写与错误检查](../../../../benchmark/turbo-shape/solid/stored-checks.md)。

[RunOnColumn](../../solid/held/run-on-column.h) 描述钻孔起点、方向、半径、轴向长度、查询盒、起始截距和安全间距。只有 `body.FacesClearOfRunOn(column)` 为真时，才可判定所有边界面都避开该延伸段。返回假包含几何可能接触、参数非法及未能证明分离。使用范围见[钻孔检查](../../../../benchmark/turbo-shape/solid/proof-run-on.md)。

## 从三角网格恢复实体

[mesh](../../solid/mesh/fit.h) 接受毫米坐标和从零开始的三角形索引。原网格保持不变。已知闭合时可以直接调用 `ReconstructMesh`。需要修复时先保留报告，检查边界，再决定是否提交历史。

```cpp
#include "solid/solid.h"

using namespace XOS::TS::Solid;

bool RestoreTetrahedron(BodyHistory& history) {
    const glm::dvec3 points[] = {{0, 0, 0}, {3, 0, 0}, {0, 4, 0}, {0, 0, 5}};
    const glm::uvec3 faces[] = {{0, 2, 1}, {0, 1, 3}, {0, 3, 2}};
    auto repaired = RepairMesh(points, faces);
    if (!repaired || !repaired->report_.Closed()) {
        return false;
    }
    auto fit = ReconstructMesh(repaired->positions_, repaired->triangles_, .01);
    return fit && fit->Single() && history.Commit(*fit->Single());
}
```

这组输入缺少一面，修复后体积为 10 mm³。`Closed()` 只反映边的计数。重建还会检查顶点扇、几何接触和壳层的包含关系。多壳时应保留 `shells_` 和 `depth_`，用 `Volume()` 扣除空腔并加回其中的岛。`Single()` 在这种情况下返回空指针。参见[实测限制](../../../../benchmark/turbo-shape/solid/mesh-fit-results.md)。

圆柱、同轴通管和混合截面中的整圆孔默认每个圆壁只有一个周期面。需要旧版分片面号时可传第四个参数 `RoundWalls::SPLIT`。切换表示后需重新拾取面。拟合保留直线和局部圆弧，圆弧至少需要五个采样点，整圆至少十二个。还会校验弦高、转向和径向误差。以毫米为单位降低公差会保留更多折线。[圆壁与孔板检查](../../../../benchmark/turbo-shape/solid/mesh-round-results.md)列出了采样误差及适用范围。

## 编辑与验证持有的曲面

- [HeldKernel::BlendBetween](../../solid/held/bridge.h) 默认在两条直轨、平面支撑、等阶 G1 至 G3、零拱度且未指定对齐点时采用 SMLib 横截面求解。需要重放 SolidCore 输入时指定 `BridgeMethod::STATIONS`。返回面片和边界偏差。
- [HeldKernel::Morph](../../solid/held/morph.h) 通过参考面和控制面的对应参数变形。可选局部面，验证失败时保留原实体。
- [HeldBody::Prove](../../solid/held/proof.h) 可重新核对全部或指定面的误差证明。检查时区分已证明、仅采样检查和未核实。
- [FootBlendBody](../../solid/blend/foot-blend.h) 通过凹棱上的选取点、两侧脚长和有符号弓高生成独立焊脚。使用三维直线轮廓拉伸时，两个脚长按缝合时保留的支撑顺序分配。调用方决定是否合并到工件。

## 联合重建与单实体交换

```cpp
#include "solid/solid.h"

using namespace XOS::TS::Solid;

std::optional<std::string> RefitAndExport(const Body& body, std::size_t face) {
    const std::array edits{FaceEdit{face, {3, 3}, {4, 4}}};
    const auto result = ControlNets::EditNets(body, edits, {1.e-5});
    if (!result) {
        return {};
    }
    return StepCrossing::Write(result.body_);
}
```

每项依次指定面编号、U/V 次数与跨度。可以一次选择多个面。相邻面的共边方向可以相反，但沿边的次数与跨度必须相同。仅支持闭合实体中的非有理完整张量面。默认 `NetContinuity::KEEP` 比较编辑前后每条共边的 33 个采样点，显式指定 `NetContinuity::G0` 允许降低连续性。两种模式都检查整面偏差上界、拓扑与流形。失败时检查 `status_`、`face_` 和 `edge_`，原实体不变。成功时 `faces_` 按输入顺序记录每面误差上界，`edges_` 按原边号记录边界处理方式和最大法向夹角。

`StepCrossing::Read(bytes)` 要求恰好一个支持的实体且放置为单位变换。用 `StepCrossing::Marks(body)` 获取原实体各面内部点和边参数中点，跨内核匹配时不要假定导入前后编号相同。`StepString(text)` 将有效 UTF-8 编成带引号的 STEP 字符串，非法字节返回空串。详见[对照结果](../../../../benchmark/turbo-shape/solid/refit.md)。

## 求两张曲面的局部公共法线和距离

`SolveSurfacePair` 接受两张 NURBS 张量面和各自的 UV 初值。默认在两个曲面的自然参数域内求公共法线。指定搜索范围时先给 U 区间，再给 V 区间。初值必须落在范围内。下面的函数返回两组 UV 和距离，求解失败时返回空值，原曲面保持不变。

```cpp
#include "solid/solid.h"

namespace Solid = XOS::TS::Solid;

auto LocalGap(const Solid::Surface& a, const Solid::Surface& b,
              glm::dvec2 uvA, glm::dvec2 uvB) {
    return Solid::SolveSurfacePair({a, uvA}, {b, uvB});
}
```

`MINIMUM` 和 `MAXIMUM` 使用相同的驻点方程，允许返回受约束的边界候选。两者都只做局部搜索。需要多个候选时，从不同初值分别求解并检查边界。`DIRECTED` 还需要有限且非零的方向向量，返回从第一张面指向第二张面时的有符号距离。切换方向应重新求解。输入为解析面时先调用 `ToNurbs()`，再在转换后的参数域内选取初值。

[公共法线对照记录](../../../../benchmark/turbo-shape/solid/surface-pairs.md)列出了普通张量面与保留解析位置的倒圆面的区别。

## 反转曲面方向

对 NURBS 曲面调用 `ReversedChecked(0)` 反转 U，或 `ReversedChecked(1)` 反转 V。解析圆柱、球面和环面先用 `ToNurbs()` 转成张量面，参数取转换后曲面的 `Domain()`。反转一个方向时，规则点的法向也会翻转。

```cpp
#include "solid/solid.h"

const auto patch = XOS::TS::Solid::CylinderSide(2., 4.).ToNurbs();
if (const auto flipped = patch.ReversedChecked(0)) {
    const auto mesh = flipped.Triangulate(.01);
}
```

`ReversedData(axis)` 用于对照原始次数、节点和齐次控制网，可能包含无效节点。`Reversed(axis)` 在无法构造基函数时返回空曲面。`ReversedChecked(axis)` 还会检查两个方向的端部支撑和反转中的区间合并。失败时原曲面仍然有效。以上操作只处理支撑曲面，裁剪线、边的方向和实体拓扑需要单独处理。详见[曲面反转对照](../../../../benchmark/turbo-shape/solid/smlib-reversal.md)。

## 只拉伸侧壁

`HeldKernel::ExtrudeSheet` 接受开链和闭环。下面的折线生成两张共边的平面，底部与顶部均保持开口。

```cpp
#include "solid/solid.h"

using namespace XOS::TS::Solid;

std::optional<SweptSheet> MakeWalls() {
    const std::array chains{SketchChain{
        PlanarLine{glm::dvec2(0, 0), glm::dvec2(4, 0)},
        PlanarLine{glm::dvec2(4, 0), glm::dvec2(4, 2)}
    }};
    return HeldKernel::ExtrudeSheet({}, chains, -1., 3.);
}
```

用 `sheet->Sources()[face]` 读取生成该面的链号和段号。用 `sheet->Triangulate(.01)` 生成渲染数据，保留 `weld_` 供后续连接接缝。整圆生成两面，两个面指向同一条草图段。交叉、折返或无法排除几何接触时返回空值。详见[轮廓限制与参考差异](../../../../benchmark/turbo-shape/solid/swept-sheet.md)。

## 拉伸曲线轮廓与拔模

已有直线草图可直接传位移向量。带圆弧或样条的草图按首尾相接的顺序传入空间曲线。外环先闭合，随后逐个闭合通孔。每个环允许正向或反向输入。下面从一块长 40、宽 20 的板中保留半径为 4 的圆孔，沿 X 移动 2 的同时升高 6。

```cpp
#include "solid/solid.h"
#include <array>
#include <numbers>

namespace Solid = XOS::TS::Solid;

const std::array<glm::dvec3, 4> p{
    {{0, 0, 0}, {40, 0, 0}, {40, 20, 0}, {0, 20, 0}}
};
const auto hole = Solid::Curve::Arc({20, 10, 0}, {4, 0, 0}, {0, 0, 1}, 2. * std::numbers::pi);
const std::array profile{
    Solid::Curve::Line(p[0], p[1]).value(), Solid::Curve::Line(p[1], p[2]).value(),
    Solid::Curve::Line(p[2], p[3]).value(), Solid::Curve::Line(p[3], p[0]).value(),
    hole.value()
};
auto plate = Solid::Extrude(profile, glm::dvec3{2, 0, 6});
if (plate) {
    auto mesh = plate.Triangulate(.01);
}
```

示例使用固定且有效的输入。处理交互输入时先检查每条曲线的构造结果，再组装轮廓。板体体积为 `6 × (800 − 16π)`。斜向拉伸的体积取决于法向高度。

| 入口 | 参数和适用范围 |
| --- | --- |
| `Extrude(region, translation)` | 位移向量可含横向分量。垂直于草图的位移复用已有棱柱构造。 |
| `Extrude(profile, direction, distance, draft)` | 自动归一化方向，距离大于 1e-9 且小于 1e9。省略角度时等截面拉伸。传入的曲线链要共面、闭合，样条须为正权重、两端夹持。 |
| `TaperedExtrude(region, height, draft, foot)` | 沿法向移动有符号高度。可选的直壁底段长度 `foot` 大于等于零，必须小于高度绝对值。多边形角点取两条偏移直线的交点。 |

角度单位为弧度。按 SolidCore 的 `sweep::extrude` 约定，正角使材料向内收，外轮廓缩小、通孔变大。若对接 SolidCraft 上层的 `Taper.angle`，其正角向外，需要取反。拔模要求拉伸方向垂直于轮廓。弧线拔模支持相切的圆弧和直线，任意样条拔模和非相切圆弧转角尚未实现。构造时会拒绝夹点、过度偏移、开环和未通过几何验证的候选体。

`WithHeight` 仅适用于可识别的正棱柱。修改曲线、斜向或拔模参数时，保留输入轮廓，重新调用构造函数，再用 `BodyHistory::Commit` 提交。详见[独立积分和原版对照](../../../../benchmark/turbo-shape/solid/extrusions.md)。

## 沿折线生成管道控制笼

```cpp
#include "solid/solid.h"

using namespace XOS::TS::Solid;
const std::array<glm::dvec3, 3> path{{{0., 0., 0.}, {0., 0., 6.}, {2., 0., 10.}}};
auto tube = PipeGeometry::Sweep(path, 0.5, 2, false, {true, true});
if (tube) {
    const auto& points = tube->cage_.points_;
    const auto& quads  = tube->cage_.faces_;
}
```

本例半径为 0.5，每个八分之一圆划分两段，两端封口。闭合路径应重复起点并将第四个参数置为 `true`。要连接三至六个端口时，保留未封口的端环 `ends_` 和方向 `tangents_`，用 `PipeGeometry::Junction` 构造接头。[控制笼对照](../../../../benchmark/turbo-shape/solid/pipe.md)说明拓扑检查范围。提交实体前还需验证自交、退化及水密性。

## 旋转截面生成车削件

按顺序给出半径和高度，末点自动连回起点。下面的零件有半径为 1 的通孔、半径为 4 的底座、直壁和锥肩。默认绕 Z 轴旋转一周。第二次构造留下四分之一的缺口，两个切面自动封闭。

```cpp
#include "solid/solid.h"
#include <numbers>
#include <vector>

namespace Solid = XOS::TS::Solid;

const std::vector<glm::dvec2> profile{
    {1, 0}, {4, 0}, {4, 1}, {3, 1}, {3, 3}, {2, 4}, {1, 4}
};
auto shaft = Solid::Revolve(profile);
auto cutaway = Solid::Revolve(profile, 1.5 * std::numbers::pi);
if (cutaway) {
    auto mesh = cutaway.Triangulate(.02);
}
```

- 半径非负，高度可以为负。可传第三个参数 `PlaneForm` 指定零高度平面，U 是起始径向，U 与 V 的叉积是正轴。
- 已有平面草图可用 `Solid::Revolve(region, axis, angle)`。轴线位于草图平面，整个草图必须在轴线同一侧。局部旋转允许内环。内环整周旋转会产生独立的内壳，目前拒绝这种构造。要做贯通的轴孔，可像示例一样将孔壁写进外环。
- 空间曲线用 `Solid::Revolve(curves, axis, angle)`。输入为按首尾连接的闭合 `Curve` 序列，支持直线、圆弧和端点夹持的正权重样条。曲线按节点分段，控制多边形也要通过简单环检查。轴向由 `RotationAxis` 的 `origin_` 和 `direction_` 给出。
- 正角按右手规则计算，单位为弧度，最大一周。接近 360° 的最后 0.00001° 按整周处理。整周可沿一段轴线闭合，单点触轴造成的夹点会被拒绝。失败时先检查 `body.Status()`，再决定是否修改截面。提交失败不会覆盖已存快照。

[旋转体验证](../../../../benchmark/turbo-shape/solid/turns.md)分别列出质量属性误差和拓扑分片差别。依赖面编号的操作需要重新选面。

## 读取实体面并选择草图平面

```cpp
const auto body = Cylinder(2., 3.);
const BodyQuery query(body);
const auto sketch = query.SketchPlane(0);
if (const auto face = body.ExactFace(2)) {
    const auto chart = face->Parameters();
    const auto point = chart.Point(.5, 1.);
}
```

[ExactFace](../../solid/topo/face-exact.h) 保留原曲面和参数形式。圆柱、圆锥的解析标签与有理参数分开存放。沿已有裁剪线求值时使用 `Parameters()`，不要把有理曲面的 U 坐标当作弧度。用 `FaceSense` 读取材料方向。`EdgeTolerance` 读取检查器使用的边容差。`PlanarEdgesTolerance` 根据所有边端点包围盒的对角线计算投影容差，不包含圆弧的内部极值。

- `RecognizePlane` 按 SMLib 取样，返回参数原点、单位轴与 UV 尺度。结果只适合做解析候选。
- `SurfacePlanarity` 返回原版有向包围盒的平面性判断和偏差。退化成线或点的曲面也可能通过，`regular_` 单独标志只有法向厚度小于容差的情况。
- `SimplifyPolyline` 返回简化折线，`SegmentBandContact` 检查变宽线段带。用 `FitPointSet` 取分类和误差，或用 `BestFitPlane` 筛选有法向的结果。平面间隙只取正向最大值，共线点也可能给出法向。见[点集测试](../../../../benchmark/turbo-shape/solid/point-sets.md)。
- `IntersectSurfaceLine(surface, query)` 可指定 `SurfaceLineQuery::bounds_` 的 U、V 区间和 `interval_` 的有向距离。方向会单位化，`ray_` 选取参考算法判定的首个射线解。重复调用可传入第三个参数复用输出。短重合区间可能提前截断，用于拓扑裁剪前应独立核验端点和闭合性。见[求交限制](../../../../benchmark/turbo-shape/solid/surface-lines.md)。
- `FaceSurfaceClosest(face, point, guess)` 在面的 UV 框内做局部投影，省略初始参数时从中心开始。`FaceSurfacePoints(face, points)` 按输入顺序返回可空位置。多次使用同一面时先调用 `PrepareProjection(face)`，再调用 `Closest` 或 `Points` 写入已有缓冲区。结果可落入裁剪孔，不能直接当作实体最近点。见[投影测试](../../../../benchmark/turbo-shape/solid/face-projection.md)。
- `FaceFormTurns` 返回参数法线相对于解析标签的反转标记，独立于内壁或外壁的壳方向。无独立标签时返回 false，无法判断时返回空值。
- `FacePlane` 对显式平面和通过全控制网检查的样条返回朝外坐标架。`SketchPlane` 也可检查旋转曲面的有理形式。退化导数、非正权、控制网超差均返回空值。详见[三方对照](../../../../benchmark/turbo-shape/solid/smlib-planes.md)。

## 读取带孔截面和草图区域

```cpp
const Solid::BodyQuery query(Solid::Extrude(plate, 3.));
Solid::PlaneForm frame;
frame.origin_.z = 1.5;
const auto section = query.PlaneSectionRegions(frame, 1.e-6);
const auto parallel = query.ParallelFaces(frame);
const auto bottom = query.PlanarFacesOn({}, 1.e-6);

const std::array<Solid::SketchSegment, 1> circle{
    Solid::CircularArc{{0., 0.}, 5., 0., 2. * std::numbers::pi}
};
const Solid::ProfileRegion disk{circle};
const auto place = Solid::ClassifyRegion(disk, {1., 0.});
const auto reach = Solid::RegionReachLower(disk, {}, {1., 0.});
const auto larger = Solid::OffsetLoop(circle, 1.);
```

示例沿用首节的 `plate`。圆弧示例还需要包含 `<array>` 和 `<numbers>`。截面返回草图平面内的坐标，外环逆时针，孔顺时针。空列表表示未切中，空可选值表示无法确认结果。查询目前要求直边多面体。面号只对当前快照有效。

`ProfileRegion` 借用线段、孔列表和控制点，查询期间应保持原数据有效。重叠查询 `RegionsOverlap(a, b, eps)` 的空值表示无法判定。偏移量向右为正，消失的线段保留空槽位。见[对照结果及限制](../../../../benchmark/turbo-shape/solid/regions.md)。

## 沿方向测量实体与检查脱模方向

```cpp
const BodyQuery query(body);
const glm::dvec3 origin(0.), up(0., 0., 1.);
const PlaneForm sketch{origin, {1., 0., 0.}, {0., 1., 0.}};
const auto levels = query.LevelsAlong(sketch);
const auto along = query.LevelsAlongDirection(origin, up);
const auto box = query.BoxLevels(sketch);
const auto past = query.ReachesPastPlane(sketch, 1.e-7);
const auto extra = query.ReachPast(origin, up);
const auto on = query.FacesOnPullPlane(origin, up, 1.e-7);
const auto facts = query.PullSideFacts(origin, up, 1.e-7);
const bool extends = past && *past;
```

- 七个入口共用只读快照，当前要求全部面均为直边平面。空值表示参数无效、实体类型不支持或计算失败。`ReachesPastPlane` 返回的 `optional<bool>` 要同时检查有值和内部布尔值。
- `levels` 和 `along` 给出实体相对指定原点的最低和最高位置。`box` 对世界包围盒的八个角求高度，可能比实体范围大。`BoxLevels` 和 `ReachesPastPlane` 使用正交单位草图轴。越界判定采用严格大于。`extra` 是端点外伸距离，最小为零。
- `on` 按朝向统计分型面上的面。`facts` 按快照面编号排列，`plane_` 指向共面组的首面，`normal_angles_` 是外法线与脱模方向的夹角范围，单位为弧度。`overhang_` 表示反向射线在起始面和分型面之间遇到朝上的材料面。此项检查无法替代完整的模具干涉分析。

详见[方向测量和拉伸选面对照](../../../../benchmark/turbo-shape/solid/levels.md)。

## 保留实体边曲线

```cpp
const auto body = Cylinder(2., 3.);
if (const auto edge = body.EdgeCurve(0)) {
    const auto interval = edge->Interval();
    const auto point = edge->Point(interval.x);
    const auto tangent = edge->Tangent(interval.x);
    const auto exact = edge->Exact();
}
```

[HeldCurve](../../solid/topo/held-curve.h) 可在原实体销毁后继续使用。隐式直线保留端点，参数范围为 [0, 1]。样条通过共享指针保留整份裁剪几何。只需点与切向时，直接用原参数求值。超出区间返回空值，零导数处没有单位切向。内部折点取沿参数增加方向的切向。

`body.DatumOfEdge(i)` 返回直线和圆的可选基准。圆形标签来自[原版容差识别](../../../../benchmark/turbo-shape/solid/smlib-edges.md)。需要无损保留节点、权重或参数速度时使用 `exact.Parameters()`，隐式直线可从 `exact.curve_` 读取端点。椭圆仍按样条保留。

## 查询相邻面和规范编号

直接在当前实体上选相邻面时使用 `body.FaceNeighbours(face)`。结果包含孔壁，按原生面号排序并去重。跨内核交换引用时，先提取[拓扑记录](../../solid/topo/held-topology.h)，再建立[规范编号](../../solid/topo/topology.h)。

```cpp
#include "solid/solid.h"

namespace Solid = XOS::TS::Solid;

std::optional<Solid::Topology> ReadTopology(const Solid::Body& body) {
    const auto held = Solid::HeldTopology::FromBody(body);
    if (!held) {
        return {};
    }
    return Solid::Topology::Canonical(*held);
}
```

- `topology.Edges().Index(id)` 从原生边号取得规范边号。`topology.Edges().Ids()[index]` 执行反向查询，索引须在表内。面和顶点同理。
- `EdgeUses(edge)` 保留接缝的两次使用，三个分量分别是规范面号、面内环号和原环中的位置。`EdgeFacePair` 要求刚好两次使用，接缝可返回同一个面两次。`EdgeFaces` 只保留不同面。
- `Body::EdgeFaces` 先给出沿空间曲线方向的面，`Topology::EdgeFaces` 按首次遍历顺序返回。取边上点和方向时请通过原生边号访问几何。
- `Canonical` 支持独立线框、顶点环、孔洞、多区域和内壳。重复声明、缺失引用和未被使用的面或边会使整次编号失败，可传入 `TopologyError*` 查看原因。借用的表和区间只在对应拓扑快照存活时有效。

编号成功只说明引用能解析。线框、片体和多面共边的记录也能编号。编辑后提交实体仍需完成几何和闭壳检查。详见[原版拓扑对照](../../../../benchmark/turbo-shape/solid/topology.md)。

### 组合独立实体并按组取出

```cpp
const std::array pieces{Box({1., 1., 1.}), Box({2., 1., 1.}, {4., 0., 0.})};
if (const auto joined = BodyCompound::JoinPieces(pieces)) {
    const std::vector<std::vector<std::size_t>> groups{{1}, {0, 1}};
    if (const auto parts = joined->Parts(groups)) {
        const auto& box = parts->front().Pieces().front();
        assert(box.Volume() == 2.);
    }
}
```

[BodyCompound](../../solid/topo/body-compound.h) 用于已确认互不相交、互不接触的实体。组合只保留不可变快照，调用方负责确认间距。分组使用当前 `Pieces()` 的位置，每组内不能重复。跨组可以重复引用同一实体。任何一组无效时整次返回空可选值。连续分组后 `Sources()` 仍能找回初始输入。需要整体拓扑时调用 `Numbered()`，面、边和顶点的原生编号高 32 位是初始输入位置，低 32 位是该输入中的本地编号。

### 从拓扑记录提取区域

- `topology.Parts(groups)` 跳过外部区域和空腔，按材料位置选择。带空腔的实体会保留空腔，只有同时选中的岛才会留在其中。只选岛时，它的外壳改为接邻外部区域。
- `topology.SeparateBodies()` 按外部区域的壳顺序输出，每个外壳保留全部嵌套区域。两种操作返回的 `Faces().Ids()`、`Edges().Ids()` 和 `Vertices().Ids()` 都映射到上一级拓扑的规范编号。
- `topology.CheckStructure()` 检查环连通、区域和壳的引用、面方向及线框归属。结构检查允许多面共边，不能据此宣称几何体是水密流形。两个拓扑入口都不构造新的曲面或裁剪线。详见[拆分对照](../../../../benchmark/turbo-shape/solid/parts.md)。

### 查询材料区域接触

```cpp
const std::array bodies{Box({1., 1., 1.}), Box({1., 1., 1.}, {1., 1., 1.})};
if (const auto contacts = RegionContacts(bodies)) {
    assert(contacts->size() == 1);
    assert(contacts->front().kind_ == ContactKind::VERTEX);
}
```

[RegionContacts](../../solid/topo/region-contact.h) 按区域对升序返回最强接触。无效句柄返回空可选值，查询成功且没有记录时返回空列表。独立实体的面号互不相干。两个盒子的面贴合时，即使两张面完全重合，也只会报告能配对的边或顶点。不要用空结果判断空间分离。

对规范编号的记录，传入 `RegionContacts(topology, points, intervals, sameCurve)`。坐标、参数区间按规范顶点号和边号排列。`sameCurve(a, b)` 负责精确比较原始曲线及可选 NURBS 数据。端点与区间逐位比较，顺序及正负零均保留。返回的序号跳过无限区域和空腔，从零开始。只有两区引用同一面记录才会返回 `ContactKind::FACE`。见[对照测试](../../../../benchmark/turbo-shape/solid/contacts.md)。

## 细分显示网格的平直边

```cpp
#include "solid/solid.h"

using namespace XOS::TS::Solid;

const auto body = Box({2., 3., 4.});
const auto coarse = body.Triangulate();
const auto refined = SubdivideFlatEdges(coarse, body, 1., 4096);
const auto& display = refined ? *refined : coarse;
```

传入同一实体版本生成的网格、目标边长和渲染顶点总预算。平面弦、圆柱轴向边和圆锥母线最多细分五轮。两侧都允许细分且预算足够时才拆开共边。不同面的中点可以具有不同的法向和 UV，位置通过 `weld_` 关联。原始索引和属性保留在数组前部。

目标长度不保证达到。曲边需要调整原始三角化的弦高容差。网格未改变、输入无效或闭壳复核失败时都返回空可选值，调用方可以继续显示此前的有效版本。

## 查询旋转轴、截面和视向轮廓

```cpp
#include "solid/solid.h"

using namespace XOS::TS::Solid;

const auto part = Frustum(2., 3., 4.);
const auto axis = RevolutionAxis(part);
const auto shared = CommonAxis(std::array<AxisFace, 2>{{{part, 0}, {part, 2}}});
const PlaneForm section{{}, {1., 0., 0.}, {0., 0., 1.}};
const auto wall = AxialFaceSection(part, 2, section);
const auto cap = RevolvedFaceSection(part, 0, section);
const auto outline = BodyQuery(part).OutlineStretches({0., 1., 0.}, 9.);
```

圆台的旋转轴原点现取锥顶，方向指向半径增大的一侧。上例锥顶为 `(0, 0, -8)`。需要底面中心时请使用构造平面的原点。多面共轴查询按选择顺序尝试候选轴，只有 `AxisStatus::ABOUT` 才表示命中。平面和球面可参与验证，不能单独确定旋转轴。

`AxialFaceSection` 只处理回转壁，`RevolvedFaceSection` 也接受平面端盖。需要连接多面截线时，收集各面的结果再调用 `WeldSectionEnds` 并传入记录容差。

`OutlineStretches` 接收朝向观察者的单位向量和正的模型尺寸，返回遮挡判断前的边段。每段带有快照边号、原生参数范围、两个端点和整边标记。它只查已有边，曲面内部的剪影线需要另行求解。空容器表示没有命中，空可选值表示输入无效或查询失败。

## 查询实体、射线和孔壁

```cpp
#include "solid/solid.h"

namespace Solid = XOS::TS::Solid;

std::optional<std::vector<Solid::FaceHit>> PickTube() {
    const auto tube = Solid::Tube(4., 2., 5.);
    const Solid::BodyQuery query(tube);
    return query.Ray({-7., 1., 2.}, {1., 0., 0.}, 1.e-8);
}
```

这条射线依次穿过外壁、内壁、内壁、外壁。每个 [FaceHit](../../solid/query/face-hit.h) 含沿射线的实际距离、快照中的面号及三维位置。射线方向可以不归一化。末尾可选参数限制最大距离，返回区间为 `(accept, reach]`。

- 在选中模型时创建一次 [BodyQuery](../../solid/query/body-query.h)。拷贝查询对象可在多线程共享只读索引。编辑、撤销或重做后旧查询继续指向原实体，若需查询当前版本请用新快照构造。用 `auto held = query.Snapshot();` 保持实体，再借用 `held.Shell()` 读取对应记录。
- `Ray` 返回空数组表示没有命中，无值表示输入无效或无法排除漏检。`RayKnown` 返回已确定的交点和第一个可能漏检的面号。沿公共边或分片接缝可能同时命中相邻面，结果按距离和面号排序。需要材料内外关系时使用 `MaterialAt`，落在容差带内或无法确定时返回无值。
- `ClosestInBallKnown` 返回开球内已求得的最近点与尚未排除的面号。只有未排除列表为空时才能判定完整结果。与多个面等距时可以有多个正确解。`Contains` 返回可选布尔值，请用 `== true`、`== false` 区分命中和未命中。
- `FaceUV` 只在支撑面上反求参数。用 `OutwardNormal` 检查裁剪区域并取外法线。用 `UVBounds` 取两个参数区间，`VSpans` 取给定 U 穿过的各段 V 区间，洞口会将区间分开。`Sample` 仅在参数矩形中求点、外法线和面积比例，积分时还要应用裁剪区间。`BoundarySamples` 每条有向边取 2 至 257 个点，包含两端。
- `EdgeAt` 和 `EdgePoints` 使用 `EdgeInterval` 的原生参数，样条参数未必在 0 到 1 之间。自适应采样同时检查中点弦高和端点转角，预算耗尽会返回无值。`SharpConvexEdges` 返回凸锐边区间，夹角阈值用弧度。曲边的锐度变化通过采样估计。
- 射线和最近点支持直边平面多边形及内孔、内置圆柱、圆台和同心空心轴。射线还支持正权重、完整自然参数域的 NURBS 面。遇到重合区间、一般裁剪面或求解不确定时，`RayKnown` 保留未判定面号。距离判据使用模型单位。大幅平移时材料分类保留浮点舍入带，无法分辨的远距离射线会报告未判定。

[实体查询测试与差异](../../../../benchmark/turbo-shape/solid/query.md)

## 测量壁厚和定位钻孔

```cpp
#include "solid/solid.h"

#include <array>

namespace Solid = XOS::TS::Solid;

std::optional<Solid::WallScan> MeasurePlate() {
    const Solid::BodyQuery probe(Solid::Box({80., 50., 6.}));
    const std::array<std::size_t, 1> bottom{0};
    const std::array<glm::dvec2, 2> points{glm::dvec2{10., 20.}, glm::dvec2{90., 20.}};
    const std::array<Solid::WallLine, 1> lines{Solid::WallLine{{-5., 20.}, {85., 20.}}};

    Solid::WallQuery scan;
    scan.faces_  = bottom;
    scan.points_ = points;
    scan.lines_  = lines;
    return probe.ScanWall(scan);
}
```

示例的底面在 XY 平面，厚度为 6。第一个点穿过平壁，第二个点在板外。扫描线依序经过板外、平壁和板外。任意模型请先用 `Ray` 选中目标面，再把它的快照面号和局部坐标系交给 [WallQuery](../../solid/query/wall-query.h)。输入数组在调用期间必须有效。

- 平面原点用模型坐标，单位轴 `x_` 和 `y_` 的叉积指向材料。点和线段用平面二维坐标。用 `section_axis_` 指定管材纵轴，以便在横截面内判断空腔。每次最多 64 个共面选中面、4,096 个点和 256 条线。
- `front_` 为平面前的探测距离，可以为零。`reach_` 为正的向内深度，两者最大值均为 2,000。目标背面超出深度时不能判定平壁。三种编译模式共用相同几何判据。
- `thickness_` 为符合斜率条件的最近背面延伸到原点处的深度，零表示没找到。它不能用作整个零件的最小壁厚。`taper_` 表示该背面倾斜，允许的最大坡度为 14%。`tube_` 表示至少一次采样穿过了封闭截面的第二道壁。
- `points_` 区分平壁、内圆角、外圆角、背面受阻、轮廓外、孔口和前方凸起。`exits_` 只对平壁有值，管件取穿过远壁后的深度。其余位置填零。`lines_` 中每个分段的 `from_` 是由首端到末端的比例，首段从零开始。
- 先用每个面的 12×12 网格寻找背面，再对漏采的候选背面从边内侧或圆环中间补射，只有实际通过选中面的射线才计入测量。扫描线在 64 等分之外为直边裁剪和轴向圆环补采样，边界按 0.01 模型单位或更大的模型容差二分定位。极窄背面、复杂斜切和横向开窗仍可能影响判定。无法解析的必要射线会让整个调用返回无值。

[壁厚和快照查询验证](../../../../benchmark/turbo-shape/solid/selection.md)

## 从快照选取面、边和顶点

- `FireRays` 每条射线返回一个 [RayPick](../../solid/query/ray-pick.h)。检查 `status_` 为 `HIT` 后读取 `hit_` 和 `normal_`。落在顶点附近时优先给出 `vertex_`，否则可能给出 `edge_`。无效方向、未解决的交点和确定未命中分别返回 `INVALID`、`UNRESOLVED`、`MISS`。
- `Classify(p)` 返回内、外或边界及其面号。等距时按原生面号选择。`PointClasses(points)` 一次查询多个点，任何一点无法确定就返回无值。`MaterialSidesAt(p, n)` 按负法线和正法线方向报告材料占用，优先检查相邻面的外法线。
- 用 `query.FlushContactPoints(tool)` 查找法向相反且贴合的平面。按工具实体的面顺序最多返回 8 个工具面质心。质心可能落在孔内或重叠区外，不能用作内部采样点。空数组表示没有命中，空的 `optional` 表示查询失败。见[贴合接触验证](../../../../benchmark/turbo-shape/solid/flush.md)。
- 用 `query.PlanarFaceProperties(face)` 获取平面面积和世界坐标质心。原生长方体和实心圆柱、圆台端面会恢复定向 UV 裁剪并积分，保持原拓扑与面编号。圆管保留内环，按壳的空间边积分。参见[平面端面验证](../../../../benchmark/turbo-shape/solid/flush.md)。已有定向的 UV 样条环时，可直接调用 `PlanarChart::Properties(trims)`。外环逆时针，孔环顺时针，输入需自行保证闭合和有效。
- 用 `query.StoredFace(face, p)` 或 `query.StoredEdge(edge, p)` 核对已保存的命中位置。第三个参数可传原记录容差。返回 `std::optional<bool>`，用 `result == true` 判断命中。空值表示无效或无法处理，`false` 表示未命中。索引属于当前快照，跨拓扑编辑需要先映射编号。
- 用 `query.PickEdgeEnd(p, direction, radius)` 选择拉伸终点。返回 `FACE` 时使用 `face_`，`BOTH` 时沿用点击高度，`NOT_EDGE` 时沿用原面。限定多边形实体和已识别的完整旋转壁。第四个参数是合并同位置命中的记录容差，默认取两倍模型容差。第五个参数可传按原记录排列的本地边号。原版遇到竞争边会提前返回，跨内核重放时要提供这一顺序，否则顶点附近的结果可能不同。
- 用 `body.FaceEdgeIndices(face)` 取得外环和孔环去重、升序的边号。需要环绕方向时用 `body.FaceEdges(face)`。用 `query.EdgesWithin(ids, angle)` 批量检查相切，角度用弧度。五处采样通过不能证明整条曲边都连续。详见[选点测试](../../../../benchmark/turbo-shape/solid/picks.md)。
- 用 `query.EdgeCircle(edge)` 读出圆弧的中心、单位轴、半径、起终点和扫角。轴向按边参数递增时逆时针确定。通用曲线的 25 点拟合仅用于拾取。用 `query.EdgeMiddleOffset(edge, otherQuery)` 测量边参数中点到另一件实体表面的最近距离，目标需要是直边平面实体或完整的原生旋转壁。
- 用 `query.CylinderBetweenRims(face)` 按两端圆边测量轴向范围，或用 `query.MeshCylinder(mesh, face)` 按带面编号和法线的显示网格测量。两者保留原始轴向。`query.CylinderFaceAt(point, &mesh)` 选择最近的圆柱壁，省略网格时会现场三角化。`query.CylinderEndAt(point)` 选端面圆心。这两种点选会统一轴向并相应调整范围。传入的网格必须来自同一快照。
- 用 `query.ConeFace(face)` 取得锥尖、朝较大圆的轴向、最大半径、两端到锥尖的轴向距离、材料侧和半角（弧度）。`query.MaterialInRing(wall, {inner, outer}, {lo, hi})` 判断环形区域是否有材料。请区分 `result == false` 和 `!result.has_value()`，后者表示输入无效或求交尚不支持。详见[圆柱与锥面拾取对照](../../../../benchmark/turbo-shape/solid/round-picks.md)。
- `PointOnFace(face, p, tol)` 适合贴合实际面域。第四个参数传 `true` 时只看外环，可在既有孔口上定位。若需要离指定面最近的实际边界点及距离，使用 `ClosestToPoint(p, faces)` 或 `ClosestToPoint(p, {}, edges)`，两种选择不能混用。`FaceDistances` 在同一个裁剪面上批量测距。
- 批量求交时可在循环外创建 `LineIntersections hits`，反复调用 `IntersectSurfaceLine(surface, origin, direction, hits)`。返回 false 时结果已清空，容器容量保留。每个并发任务使用独立的输出对象。
- `FaceLineHits(face, through, direction)` 按有符号距离返回面上的孤立交点。方向长度不影响距离。重合段单独存放在 [IntersectSurfaceLine](../../solid/query/surface-line.h) 的 `intervals_`，用 `query.FaceSurface(face)` 传入未裁剪支撑面。`points_` 中的点在直线上，`deviation_` 是它与对应 UV 曲面点的距离。默认容差为 1e-5。近切线可在容差内产生单点，相邻交点之间的中点贴近曲面时会合并成区间。详见[三方复测和剩余差异](../../../../benchmark/turbo-shape/solid/surface-lines.md)。
- `FaceLineHit` 搜索直线两个方向，等距时优先正向。`FaceSquareLevel` 仅对与测量方向垂直的受支持平面返回有符号高度和名义容差。`FacePlane` 取向外的正交标架，`FaceSense` 判断原始支撑面参数法线是否向外。`VertexPoint`、`EdgeIsLine` 可直接查快照拓扑。

## 创建圆柱、空心轴和圆台

```cpp
const auto shaft = Solid::Cylinder(5., 20.);
if (shaft && shaft.Check()) {
    std::string bytes;
    if (Solid::SaveGeometry(shaft, Solid::GeometryFormat::STEP, bytes)) {
        const auto copy = Solid::LoadGeometry(bytes);
        if (copy && copy.bodies_.size() == 1) {
            const auto mesh = copy.bodies_.front().Triangulate(.01);
        }
    }
}
```

半径和高度取正数，默认从原点沿正 Z 轴生成。第三个参数可以传入 `Solid::PlaneForm`，用正交单位向量指定底面方向。底面中心为 `origin_`，轴向为 `du_` 与 `dv_` 的叉积。上例体积为 500π，表面积为 250π。

- 每个端盖使用两个端点相同、路径不同的半圆。两个半圆柱面分别使用端盖的一条弧，共享两条直母线。整个实体有 4 个顶点、6 条边、4 个面，全部边都连接两个不同的面。
- 用 `Surface::CylinderPatch(frame, radius, u, v)` 单独创建有界圆柱面。U 使用有理二次圆的原生参数，每个象限占 1 个参数单位。V 是轴向距离。每个面最多覆盖半圈，可用 `{3., 5.}` 表示跨越接缝的半圈。通过 `surface.CylinderSupport()` 查询解析支撑面。只需按弧度求值的整圈侧面可用 `CylinderSide`。
- 通过 `curve.Restart(t)` 把闭合样条曲线的接缝移到内部参数 t。新参数区间从 t 开始，长度保持一个原始周期。单个开曲线或不可证明端点重合的输入返回空值。
- STEP 导入支持由四条边围成的圆柱侧壁，以及端盖的圆弧和闭合样条边。完整圆环加一条往返母线的周期面会自动拆成两个半圈。尚未覆盖任意孔壁、斜切圆柱和参数化圆柱高度编辑。见[闭合样条圆柱对照](../../../../benchmark/turbo-shape/solid/cylinders.md)。

### 识别旋转面与整件轴线

用 `Solid::RecognizeRevolution(surface)` 检查一张有理张量曲面。返回值中的 `turn_` 保存原母线、起始轴点和单位轴向，`swap_` 为真时 U 是圆周方向。`sweep_` 是正向扫过的弧度。原张量的圆周参数一般不等于弧度。构造 `Surface::Revolve` 后应使用角度求值。母线是直线或满足解析条件的圆弧时，还能通过 `analytic_` 得到圆柱、圆台、球或环面的参数。识别不修改原有 UV、边和面号。

```cpp
const auto shaft = Solid::Cylinder(5., 20.);
if (const auto axis = Solid::RevolutionAxis(shaft)) {
    const auto ring = Solid::PointsRoundAxis(*axis, 10., 5., 32);
    // The 32 positions do not repeat the starting point.
}
```

`RevolutionAxis` 检查整个闭壳。它要求存在一条圆柱、圆锥或圆环面的轴，所有平面垂直于该轴，球心位于轴线上。只有球面和端盖时、存在斜切盖面时，或母线尚未归入解析类型时返回空值。`PointsRoundAxis` 按右手方向均匀取点，起始方向为全局 Y 在截面内的投影，退化时改用 Z。零个点返回空数组，无效轴返回空值。详见[双向 STEP 与旋转轴测试](../../../../benchmark/turbo-shape/solid/revolutions.md)。

### 同心空心轴

用 `Solid::Tube(外半径, 内半径, 高度, 底面坐标系)` 创建两端开通的直管。内半径必须大于零且小于外半径。底面坐标系可省略。两端各有一个环形平面，外壁和内壁各分成两片，合计 8 个顶点、12 条边、6 个面。以下空心轴的体积为 320π，表面积为 352π。

```cpp
const auto tube = Solid::Tube(5., 3., 20.);
if (tube && tube.Check()) {
    for (unsigned face = 0; face < tube.Counts().faces_; ++face) {
        const auto wall = tube.ExactCylinderFace(face);
        if (wall && wall->internal_) {
            const double diameter = 2. * wall->radius_;
            const double depth = wall->range_.y - wall->range_.x;
        }
    }
}
```

- `body.ExactCylinderFace(face, tolerance)` 在轴向范围通过容差检查后返回圆柱面信息。用 `axis_point_ + t * axis_` 求轴线上的点，`range_` 给出 t 的下限和上限。内壁的外法线指向孔轴，`internal_` 为真。上例两个内壁面都给出直径 6、深度 20，属于同一个孔。
- 只需要轴向范围时用 `body.CylinderAxialExtent(face, tolerance)`。默认绝对容差为 1e-9。读取结果前检查 `within_tolerance_`，它表示在细分预算内完成了范围验证。面号越界、非圆柱面或无效容差返回空值。
- `body.CylinderAngleInV(face)` 返回可选布尔值。值为假表示 U 是环向，值为真表示 V 是环向。空值表示无法识别。以上查询都直接使用解析支撑面与边界曲线，不要求预先三角化。

### 两端不同半径的圆台

```cpp
const auto taper = Solid::Frustum(5., 2., 12.);
if (taper && taper.Check()) {
    const auto mesh = taper.Triangulate(.01);
    std::string bytes;
    if (Solid::SaveGeometry(taper, Solid::GeometryFormat::STEP, bytes)) {
        const auto restored = Solid::LoadGeometry(bytes);
    }
}
```

- 参数依次为底面半径、顶面半径和高度，均为正数。可传入第四个参数指定底面坐标系。上例体积为 156π。两端半径可以递增或递减，相等时得到圆柱。顶面半径为零的尖锥目前只能用 `ConeSide` 生成独立侧面。
- `Surface::FrustumPatch(frame, r0, r1, height, u)` 单独创建最多半圈的侧面。用 `surface.LinearSupport()` 查询底部中心、轴线、两端半径和高度。`CylinderSupport()` 只返回等半径支撑面。
- 导入 STEP 圆台时按长度和角度单位还原半径变化，支持弧度和带换算系数的度。若文件以一条重复母线和两个整圆定义圆柱或圆台，内核会增加一条真实母线，分割两个端环并与相邻平面共享。导出保留解析支撑面，面号和边数可能改变。详见[阶梯锥孔测试](../../../../benchmark/turbo-shape/solid/tapers.md)。

## 曲边裁剪的圆锥与圆柱

用 `Surface::Axial` 创建 `AxialKind::LINEAR` 支撑面，为它的 `TrimmedFace` 指定两条圆弧和两条侧边。再用下文的 `Body::FromPatches` 把它和相邻面一起构造成闭壳。两端半径必须为正，两条侧边沿轴向单调，角度范围各自小于半圈且互不重叠。两条弧可以跨过半圈。[可执行示例](../../../../benchmark/turbo-shape/solid-patch-test.cc) 中的 `CheckPartialTurn` 还演示了如何区分端点相同的弧和弦。

- `body.Shell().TrimPoint(use, fraction)` 按边的遍历方向计算参数坐标。解析壁的 U 为弧度，V 为从底端量起的高度。读回时周期起点可能改变，比较几何应使用 `FacePoint` 还原空间坐标。张量积壁仍使用原始有理参数。
- `body.Bounds(1e-9, false)` 计算实体的紧包围盒。默认包含解析支撑面的完整端环。显示网格的纹理 UV 按行归一化，不能直接当作解析面的经纬参数。
- 从 STEP 导入曲面实体时，`body.Shell().geometry_->uncertainty_` 保存文件声明的距离不确定度，单位毫米。多体共用一个导出上下文时取最大值。该字段只用于交换，内核独立检查曲线与面的距离。见[曲边验证](../../../../benchmark/turbo-shape/solid/walls.md)。

## 圆柱上的多级台阶

`LoadGeometry` 可以直接读入一端整圆、另一端带多个高低台阶的 STEP 圆柱。若同一张面重复使用一条母线，读取器会在对侧补一条真实的共享边，同时切分经过该位置的圆弧和相邻端面边界。两片侧壁保留解析圆柱，边和面编号会改变。导出再读回时不需要调用者处理接缝。

手工建体时参照 [CheckProfile](../../../../benchmark/turbo-shape/solid-patch-test.cc)，把圆柱分成不超过半圈的侧面，每片底部提供一条完整圆弧，另一侧沿圆周方向顺序排列圆弧与轴向直线。每条边必须由两个不同面反向使用。端点相同的两条底弧要指定不同的 `edge_ids_`。

`body.Triangulate(tolerance)` 会为窄台面的弧边保留内部采样点，避免粗网格把弧边和弦合并。该构造要求底弧与平面相邻，暂未覆盖有折返、开孔或需要沿自由样条拆缝的圆柱壁。见[对照测试和已知限制](../../../../benchmark/turbo-shape/solid/profiles.md)。

## 平面分割与片体裁剪

下面在 X 等于 5 处切开立方体。用同一平面切开选定面时，可以只增加分界线，保持实体连通。

```cpp
#include "solid/solid.h"
#include <array>

namespace Solid = XOS::TS::Solid;

const auto cube = Solid::Box({10., 10., 10.});
const Solid::PlaneForm plane{{5., 0., 0.}, {0., 1., 0.}, {0., 0., 1.}};
const auto parts = Solid::SplitBody(cube, plane);
if (parts) {
    const auto left = parts->back_.front();
    const auto right = parts->front_.front();
}

const std::array<std::size_t, 1> selected{1};
const auto imprint = Solid::SplitFaces(cube, selected, plane);
const Solid::Region tool{
    {{-1., -1.}, {11., -1.}, {11., 11.}, {-1., 11.}}, {}, plane};
const auto bounded = Solid::SplitBodyBySheet(cube, tool);
const auto regions = Solid::TrimKeep(
    tool, Solid::PlaneForm{{0., 0., 5.}}, {5., 0., 7.});
```

- `SplitBody` 用 `du_ × dv_` 定义正向。背侧和正侧可以各有多块，每块都有独立闭壳。支持直边平面实体和沿高度截断的原生圆柱、圆台、圆管。曲壁不会被替换成折线。
- `SplitFaces` 接收当前实体的面序号和一个平面或平面数组。后续平面继续切前面生成的子面。未选中的邻面只同步拆分公共边。全部成功后再把返回的 `body_` 提交到历史记录。按选面顺序，第 i 个原面的子面编号从 `first_[i]` 到 `first_[i] + added_[i]`，包含两端。
- 对已经切开的面，用 `Solid::BodyQuery(imprint->body_).SplitPieceSides(ids, plane)` 查询每个子面位于哪一侧。先检查 `imprint` 和查询结果是否有值。`sides_[i][j]` 对应第 i 个请求面与第 j 个工具场，`true` 表示平面正侧、实体面外侧、闭合轮廓内侧或开放曲线左侧。没有可靠内部点、面号越界或处于容差带时该项为空。查询仅根据一个面内点判侧，不能代替切割或证明整面不穿过工具。支持范围见[切割判侧测试](../../../../benchmark/turbo-shape/solid/piece-sides.md)。
- `SplitBodyBySheet` 对直边平面实体使用有限片体。切口必须在片体材料内部，允许刀面上的孔穿过已有通孔。刀面边界碰到切口或没有完整跨过材料时，操作会拒绝。
- `TrimKeep` 接收一个有界平面区域和一个世界坐标点，返回点所在半空间中的所有区域。结果可继续拉伸，输入保持不变。

以上入口都返回 `std::optional`。未发生切割、超出支持范围或无法证明结果有效时返回空值。当前没有细分失败原因。参见[分割和裁剪的原版对照](../../../../benchmark/turbo-shape/solid/splits.md)。

### 选面切割与历史

对直边平面实体，`SplitAllFaces` 要求全部选面切开，`SplitFacesWhereCrossed` 只要求切开其中至少一张。两个入口都返回 [SplitRecord](../../solid/split/split-record.h)。在已有历史中，可以直接调用 `CommitSplit`。下面的例子把沿 Y 方向的线段沿 Z 扫掠，在方块上压出 x = 3 的分界线。六个面中有四个会被切开。

```cpp
#include "solid/solid.h"
#include <array>

namespace Solid = XOS::TS::Solid;

void ImprintExample() {
    Solid::BodyHistory history;
    if (!history.Commit(Solid::Box({10., 10., 10.}))) {
        return;
    }
    const std::array<std::size_t, 6> faces{0, 1, 2, 3, 4, 5};
    const std::array<Solid::PlacedSegment, 1> segments{
        Solid::SpatialLine{{{3., 2., 0.}, {3., 8., 0.}}}};
    const std::array wires{Solid::SweptCurve{segments, {0., 0., 1.}}};
    const Solid::SplitTool tool = std::span<const Solid::SweptCurve>(wires);
    const auto edit = history.CommitSplit(faces, tool, true);
    if (!edit) {
        return;
    }
    const auto& result = edit->result_;
    const std::array ids{result.first_.front()};
    const auto sides = Solid::BodyQuery(result.body_).SplitPieceSides(ids, tool);
    if (sides && sides->sides_[0][0].has_value()) {
        const bool left = *sides->sides_[0][0];
        (void)left;
    }
}
```

- `missed_` 按原始选面顺序记录未切开的面。`faces_[i]` 说明输出面 i 来自哪张原面，`split_` 表示原面是否分裂。`edges_[j]` 是输出边 j 的原边编号，新切缝的编号为空。撤销和重做同步恢复 `CurrentSplit()`。普通 `Commit` 没有关联的切割记录。
- `SweepDirection(faces, segments)` 可从目标面法向推导扫掠方向。空间线链通过视图决定闭环绕向，自交或近零投影面积返回未知。`SweptCurve` 借用线段数组，使用工具时保留其存储。圆弧和有理 Bézier 段支持判侧，当前实体压印要求每条线链都是单条开放直线。
- `SplitBodyWithTool` 可以延伸单个平面支撑。要严格限制工具范围，使用 `SplitBodyByFaces(target, sheet, face, more)`。必选面决定正向，附加面与它组成一个连续的共面区域。工具面不覆盖截面时拒绝切开。参见[空间线链和有限片体对照](../../../../benchmark/turbo-shape/solid/wires.md)。
- 需要追踪选中的面或边时，调用 `DivideBody(target, plane)`、`DivideBodyByFaces` 或 `DivideBodyBySheet`。先检查返回值，再用 `Separated()` 判断是否切开。对每个 `pieces_` 元素，按局部编号读 `faces_` 和 `edges_`，空值表示新截面或新截线。平面未穿过实体时保留原快照，选面工具要求实际切开。参见[实体切割对照](../../../../benchmark/turbo-shape/solid/division.md)。
- 平面切割时，同一分块内相邻面共享截线顶点。两个独立半体按各自的刀面方向求交，截面坐标的末位可能不同。需要重新拼合时，请按建模容差匹配跨实体顶点。

## 两个实体求并、切除或求交

```cpp
#include "solid/solid.h"

namespace Solid = XOS::TS::Solid;

const auto plate = Solid::Box({40., 30., 3.});
const auto drill = Solid::Cylinder(2., 5., {{20., 15., -1.}});
const auto cut = Solid::Boolean(plate, drill, Solid::BoolOp::CUT);
if (cut && cut->size() == 1) {
    const auto mesh = cut->front().Triangulate();
}
```

这个孔的直径为 4，板厚为 3，体积应减少 `12π`。可将操作改成 `BoolOp::UNION` 或 `BoolOp::INTERSECT`。每个连通的材料块单独返回一个 `Body`，调用者应保留所有分块。`cut->empty()` 表示操作成功且没有剩余材料，`!cut` 表示失败。原来的两个实体均不变。只有单块结果适合直接提交到 `BodyHistory`。

- 平面直边实体可以斜切、连通多个分块、生成穿孔或盲槽。平行且等高的直棱柱、贯穿切除和部分求交可以直接组合底面并保留高度编辑。
- 圆柱和圆台工具可以在平整端面上加工整圆孔或凸台，径向范围需避开周围边界。原生同轴圆柱、管和圆台通过轴截面运算。仅点接触或边接触的并集、要求内外双壳的封闭空腔、斜穿侧壁的圆刀和一般自由曲面求交尚不支持。
- 草图直接调用 `RegionBoolean(a, b, op)`。每侧传入一个共面直边 `Region`，可带孔、可使用不同局部坐标系。结果使用第一张草图的坐标系。环内分离的岛返回独立区域。两张草图仅在一个角接触时并集会被拒绝。

见[实体布尔与平面边界对照](../../../../benchmark/turbo-shape/solid/booleans.md)。回转面分片与上游存在差异，不应依靠边号或面号建立跨内核对应关系。

## 持有实体的布尔和边编辑

```cpp
#include "solid/solid.h"
#include <array>

using namespace XOS::TS::Solid;
auto a = HeldKernel::Hold(Box({10., 10., 10.}));
auto b = HeldKernel::Hold(Box({4., 10., 10.}, {8., 0., 0.}));
if (a && b) {
    auto joined = HeldKernel::UnionAll(std::array{*a, *b});
    auto cut = HeldKernel::Boolean(*a, *b, BoolOp::CUT);
    const std::array picks{glm::dvec3(5., 0., 0.), glm::dvec3(0., 5., 0.),
                           glm::dvec3(0., 0., 5.)};
    auto capped = HeldKernel::Chamfer(*a, picks, 1.);
}
```

布尔返回可选的实体数组。无值表示拒绝，空数组表示运算成功且没有剩余材料。多个分离实体各有一个句柄。仅共边或共点的并集会被拒绝。批量并集先按包围盒分组，再按空间顺序两两合并。独立组和配对使用模块的并行开关。

所有选点均在原始实体上解析。重复命中同一条边、非有限坐标、超出拾取范围或无法形成闭合实体会返回无值。等距三边倒角用三个端点封出平面，按 SMLib 规则保留这个面。可用 `Fillet`、`FilletEach`、`FilletChord`、`ChamferSides` 选择等半径、逐边半径、固定弦长或双侧倒角。完整圆柱和圆管可用 `ChamferEnd`，将端面中心、朝外轴向、半径、径向退距和轴向深度传给 `EndChamfer`，内孔设 `bore_ = true`。任一失败均保留原始句柄。

## 点选边、倒圆与倒角

凹棱上倒角超出支撑面的边界时，可调用 `HeldKernel::ChamferCarryingFace`。要按不同距离或角度指定另一侧，调用 `HeldKernel::ChamferSidesCarryingFace`，用 `flip` 交换首面。两者先试普通倒角，随后仅在[已支持的平面凹棱或浅槽](../../../../benchmark/turbo-shape/solid/carry-results.md)上尝试延伸。返回空值时保留原件。

修改直边平面单壳的面环时，先对 `body.Export()` 调用 `BodyAssembly::FromRecord`，再将修改后的记录交给 `HeldKernel::Assemble`。返回值带新旧面、边和顶点的对应关系。可选传入原实体和面来源，具体见[沿对角线切分一个面](../../../../benchmark/turbo-shape/solid/assemble-checks.md)。

需要分开准备和求值时，可用 `auto plan = body.DisplayPlan(0.02);`。成功后 `plan->Evaluate()` 生成显示网格，`plan->Node(face, node)` 只计算一个面内节点。两次调用均需检查返回值。支持范围、弦差及三角形顺序差异见[显示计划](../../../../benchmark/turbo-shape/solid/display-plan.md)。

直边圆角还支持以下选法。各入口都有失败返回。保留原实体并检查返回值后再替换，失败时不要发布候选壳。详细范围见[倒圆复测](../../../../benchmark/turbo-shape/solid/round-checks.md)。

| 目标 | 入口 | 已验证范围 |
| --- | --- | --- |
| 沿边改变半径 | `RadiusSpline::Through` 或 `Create`，再传入 `HeldKernel::FilletVariable` | 平面间直凸棱，起点由 `start` 指定，允许单端缩到零 |
| 多段共线棱连续过渡 | `HeldKernel::FilletVariableChain` | 共线开链，按长度分配同一条规律 |
| 靠墙处收窄 | `HeldKernel::FilletTapered` | 先尝试等半径，支持一条被内凹墙挡住的直棱。只求半径曲线可用 `FilletTaper::Fit` |
| 接触处保持二阶连续 | `HeldKernel::FilletG2` | 平面之间的独立直凸棱，未实现共享角点的 G2 补面 |
| 设定两侧接触距离 | `HeldKernel::FilletTwoDistances` | 独立直边和垂直端面，可交换两侧 |
| 在平面环边上凸起一圈 | `HeldKernel::RaiseBand(body, at, width, height, outside, &history)` | 拾取有一个孔的平面。沿外环用 `true`，沿内环用 `false`。宽度和高度须大于 1e-6，历史仅在成功后写入 |
| 三棱角点同时收口 | `HeldKernel::FilletG2Corners` | 圆弧或曲率截面，交点按 SMLib 六片补面。相邻截面达到 G2 不表示整个角点满足 G2 |
| 倒圆时查询消失的棱 | `FilletRemoving` 或 `HeldKernel::FilletRemoving` | 适用于部分轴对齐长方体。成功后从 `body_` 取实体，从 `dropped_` 取按输入顺序保留的已消失拾取点 |
| 三条棱在顶点前停止 | `FilletSetback` 或 `HeldKernel::FilletSetback` | 一次指定轴对齐盒体的一个三棱交点。部分方向可能返回失败 |

`Body::FromPatches` 可以把同一条张量自然边依次接到多张相邻曲面。按面环的方向给出每个分段顶点，曲边为每段传入对应的 `CurveEdge`。各段须覆盖完整自然边并保持参数单调。三角化保留所有连接位置，在相邻支撑面间共用边界采样。原生缓存 `HeldBody::Store` 仍限已支持的平面实体，这类张量壳可用 STEP 交换。

两条正交棱的逐边半径可用 `FilletRadii` 传入两对拾取点和半径。原点对齐的长方体按输入顺序建立两条导轨，并在两面间共用一条空间交线。保留选边顺序可重现相同计算路径。拟合过的圆柱面带有原始母线的信息，跨实体复用时会核对有效范围。见[箱体对照](../../../../benchmark/turbo-shape/solid/mitre-support.md)。

```cpp
#include "solid/solid.h"
#include <array>

namespace Solid = XOS::TS::Solid;

const auto block = Solid::Box({40., 30., 12.});
const auto pick = Solid::NearestEdge(block, {20., 0., 12.});
if (pick && pick->distance_ < .1) {
    const auto rounded = Solid::Fillet(block, pick->edge_, 2.);
    const auto bevel = Solid::Chamfer(block, pick->edge_, 1.5);
    const std::array edits{
        Solid::EdgeBlend{pick->edge_, Solid::BlendKind::DISTANCES, 2., 1.}
    };
    const auto asymmetric = Solid::BlendEdges(block, edits);
}
```

三个候选都由同一个长方体生成。要在上一次编辑的结果上继续加工，先检查结果有效，再在新实体上重新选边。失败会返回无效的 `Body`，用 `Status()` 检查。可将有效候选提交给 `BodyHistory`。历史回退会恢复原始快照，包括原来的边编号。

- 已知边号时，`ClosestEdgePoint(body, edge, point)` 给出边上最近位置、距离和归一化参数。将 `fraction_` 传给 `body.Shell().EdgePoint(edge, fraction_)` 可重新取点。`NearestEdge` 遍历整件，过滤原生圆柱、圆管和圆台的分片母线。独立曲线使用 `ClosestPoint(curve, point)`，返回曲线的原生参数。支持直线和连续、正权的有理样条。
- 单边和多边同尺寸分别传边号或边号数组。不同半径可以调用 `FilletEach(body, edges, radii)`。选中原生圆形端口的任一半圆都会加工整圈。两半给出冲突半径会失败。
- 用 `BlendEdges` 一次指定多条边的类型和尺寸。`ROUND` 按半径，`CHORD` 按弦长，`CHAMFER` 按等距，`DISTANCES` 给两侧距离，`ANGLE` 给第一侧距离及与该侧的夹角，单位为弧度。直边按外法向 Z 分量较大的一面为第一侧，平局时用第一条半边的面。最后一个参数传 `true` 可交换两侧。
- 直边的两侧和端部要求平面，支持斜端截断，部分相交边可斜接，三条相互垂直的等半径凸边可用球面连接。多条边在同一顶点的尺寸必须兼容。变半径、任意曲面滚动、指定角部退让及自动跨面延伸仍需补齐。

[原版对照和独立积分](../../../../benchmark/turbo-shape/solid/blends.md)记录了试验范围、拒绝条件和性能。

## 抽壳、加厚与选面编辑

```cpp
#include "solid/solid.h"
#include <array>

namespace Solid = XOS::TS::Solid;

const auto block = Solid::Box({30., 20., 10.});
const std::array<std::size_t, 1> lid{1};
const auto cup = Solid::Shell(block, lid, -2.);
const auto taller = Solid::OffsetFaces(block, lid, 1.);
const auto pipe = Solid::Thicken(Solid::CircularSheet{{}, 5., 3.}, 8., true);
```

原生长方体的第 0、1 面是下、上端面。这里从原始快照分别开顶盖向内抽壳、抬高顶面。抽壳后的体积是 `30 × 20 × 10 − 26 × 16 × 8 = 2672`。圆环沿法线两侧各加厚 4。新快照的面编号可能改变，再次操作前要重新选择。

- `Shell` 的负值向内抽，正值向外扩。支持平面实体、原生圆柱、圆台和圆管。相邻开口间不留隔板。当前仅支持一个连通壳，空开口列表、分离成多件的壁、厚度导致穿透或塌陷时返回无效实体。
- `Thicken` 接受有孔或无孔的平面 `Region`，以及圆盘、圆环 `CircularSheet`。默认从原面沿有符号法向加厚，末参为 `true` 时居中。
- `OffsetFaces` 将选面沿外法线移动，并重新求交周围面。原生回转壁选中任一半片即选择整圈。沿孔壁外法向正移会缩小孔径。
- `TransformFace(body, face, translate, origin, axis, angle)` 先绕通过 `origin` 的轴旋转支撑平面，再平移。支撑面未变时复用原快照。
- `Draft(body, faces, origin, normal, pull, angle)` 的中性平面由原点与法向指定。平面侧壁须与拔模方向平行，圆柱和圆台的轴线须与拔模方向平行。正角沿拔模方向收料，角度用弧度。

检查返回的 `Body` 后再提交给 `BodyHistory`。通用曲面偏置、跨圆角重建和多壳空腔仍待实现。见[逐项验证和限制](../../../../benchmark/turbo-shape/solid/offsets.md)。

## 检查实体与独立填充平面

- `TriangulateUnion(regions)` 接受多个平面区域，每个区域由若干二维点环组成。各区域内绝对面积最大的环是外轮廓，其余环作为洞。结果保留输入点序号，并为用到的交点追加编号。相邻区域只在一点相碰导致边界夹点时会拒绝。先检查返回状态再使用三角形。[联合三角化验证](../../../../benchmark/turbo-shape/solid/planar-union.md)列出参考数据和编号差异。
- `TriangulatePlanar(plate)` 直接返回 `points_` 和 `triangles_`。也可以传入一组二维环，第一个是外环。三角形逆时针，点编号按输入顺序，省略每个环末尾重复的闭合点。实体拉伸和单独填充都使用约束 Delaunay。自交、相切和嵌套孔会返回诊断。
- `Body::FromFaces(vertices, faces)` 可构造非棱柱的平面闭壳。每个 [PlanarFace](../../solid/topo/planar-face.h) 用共享顶点编号表示一个外环和任意允许的内环。从实体外侧看，外环逆时针，内环顺时针。可以指定支撑平面，否则按环推导。每个面都保留独立的裁剪坐标。
- `body.Counts()` 返回面、边和顶点数。按 `body.FaceLoops(face)` 查看外环与孔，`body.FaceEdges(face)` 直接按环顺序遍历该面的每条边。用 `body.EdgeVertices(use.edge_)` 或 `body.EdgeFaces(use.edge_)` 查询端点和相邻面。`body.LoopEdges(loop)` 按指定的环遍历有向边。返回的只读区间借用快照内存，使用期间需要保留实体对象。
- `body.Check()` 重新检查壳体。只检查拓扑时用 `CheckLevel::BASIC`，要检查裁剪线和三维边的偏差时用 `CheckLevel::GEOMETRY`。默认 `ALL` 还会从原始环重建候选，检查平面性、方向、交叉和接触。对自行修改的边界副本也可以调用 `boundary.Check()`。
- `body.Check(CheckLevel::ALL, .05, 1e-7)` 把长度小于 0.05 的边号放入 `short_edges_`，裁剪偏差超过 1e-7 时返回 `CheckStatus::GAP`。短边提示不改变检查结论。通过 `worst_use_` 查找出现最大偏差的定向边，`fraction_` 给出该次使用的起点、中点或终点位置。结果中的编号只在对应快照内有效。

## 从曲面和共享边构建闭壳

已有 STEP 文件可以直接用 `Solid::LoadGeometryFile(path)` 或 `Solid::LoadGeometry(bytes)`。自行建模时，用 `Solid::Body::FromPatches(vertices, faces, curves)` 传入三组数据。

1. `vertices` 用双精度世界坐标表示共享顶点。每个 [TrimmedFace](../../solid/topo/trimmed-face.h) 的 `outer_` 从实体外侧看逆时针。用 `reversed_` 指明支撑面的原始法线是否朝内。
2. 平面可以带顺时针孔环。张量积曲面使用完整的参数矩形。若一条边塌缩为极点，外环只写三条实体边。极点两侧的 UV 可以不同。
3. `curves` 可以省略。直边用两个端点确定，曲边只需在 [CurveEdge](../../solid/topo/curve-edge.h) 中定义一次，端点顺序与曲线参数递增方向相同。两侧面共享同一条空间曲线，各自保存参数对应关系。
4. 多条曲边共用同一对端点时，用 `TrimmedFace::edge_ids_` 依次填写外环和各内环每个角点的出边号。对应的 `CurveEdge::id_` 填相同非零编号，两侧必须反向使用。省略编号或填 0 时按端点配对。

```cpp
#include <iostream>

const auto body = Solid::Body::FromPatches(vertices, faces, curves);
if (body && body.Check()) {
    const auto mesh = body.Triangulate(.01, vertices.front());
    if (mesh && !mesh.triangles_.empty()) {
        const auto face = mesh.triangle_faces_.front();
        for (const auto& loop : body.FaceLoops(face)) {
            std::cout << "face " << face << ", loop edges " << loop.size_ << '\n';
        }
    }
}
```

- 读取 `shell.EdgePoint(edge, t)` 时，`t` 从 0 到 1 沿共享边正向变化。`shell.TrimPoint(use, t)` 沿当前环向变化。若 `shell.edges_[edge].y == use`，应使用 `1 - t` 取得对应的空间点。用 `shell.FacePoint(face, uv)` 把 UV 还原为三维点。
- `body.WithSurface(face, replacement)` 仅替换张量积支撑面，保持空间边和面号。候选经过完整检查后再提交到 `BodyHistory`。失败可继续使用原快照。默认按每条边的几何容差检查裁剪间隙，可以通过 `Check` 的第三个参数指定更严格的阈值。
- `body.FaceArea(face)` 返回扣除内环后的单面面积。`body.Inertia()` 返回单位密度下相对质心、沿世界坐标轴的对称惯性张量，非对角项为惯性积的负值。长度为毫米时单位是毫米⁵。GLM 使用 `tensor[column][row]`。两项都返回 `std::optional`，无有效结果时为空。
- `body.Bounds()` 包含曲面自然边界及内部极值。需要按 SolidCore 的直纹实体边界核对包围盒时，用 `body.Bounds(1e-9, false)`。容差连接时支撑面的边界和共享空间边可能略有差异。
- 含圆角凹口的 STEP 零件可直接读入。当前支持沿 U 转动、母线为外侧四分之一圆、两个圆弧端面和两条三次样条侧边连接到分段圆柱外壁的情况。程序会保留原始张量曲面，拟合两条侧边，核对整段偏差。详见[完整验证](../../../../benchmark/turbo-shape/solid/fillets.md)。
- `body.Triangulate()` 自动选择 0.01 mm 和三倍已验证共边偏差上界中的较大值。`body.Triangulate(.01)` 严格使用 0.01 mm，预算不足会返回 `MeshStatus::PRECISION` 和空网格。对本次圆角件可用 `body.Triangulate(.075)` 或 `TessellateGeometry(body, .075)`。显式检查精度时，`body.Check(CheckLevel::GEOMETRY, 0., .01)` 对此零件会返回 `CheckStatus::GAP`。`largest_gap_` 记录端点和中点的实测最大值，整段误差需要另查 `shell.geometry_->maps_[use].gap_`。
- `body.Triangulate(tolerance, origin)` 输出相对局部原点的单精度坐标。按 `mesh.weld_[i]` 取得规范位置编号，保留按面分开的法线和 UV。导出网格格式可调用 `Solid::TessellateGeometry(body)`。保存为 STEP 可保留精确的支撑面和空间边。
- 曲面闭壳当前要求夹持节点、正且可分离的权重、可验证方向的内部参数网格及可证明分离的面。相邻圆柱或圆台还可以用内外壁的径向间隔证明分离。暂不接受任意裁剪孔、一般周期缝或仅凭离散采样无法排除接触的输入。详见[曲面闭壳测试](../../../../benchmark/turbo-shape/solid/patches.md)和[完整构造示例](../../../../benchmark/turbo-shape/solid-patch-test.cc)。

## 从一行调用开始

```cpp
#include "solid/solid.h"

namespace Solid = XOS::TS::Solid;

auto shape = Solid::Sphere(5.0);
auto mesh = shape.Triangulate(0.01);
if (mesh) {
    // mesh.positions_, mesh.normals_, mesh.uvs_, mesh.triangles_
}
```

参数和坐标采用双精度。角度用弧度，长度、弦高和距离使用同一模型单位。上例的 0.01 是允许的显示偏差。省略时默认 0.01。要限制面数、裁出矩形参数区间或避免大坐标转浮点数时丢失精度，可传 [TessellationOptions](../../solid/tessellation/options.h)。无限平面必须先指定区间。

- [RenderMesh](../../solid/tessellation/render-mesh.h) 的位置、法线和归一化 UV 数组按相同下标读取。`triangles_` 每项是三个 32 位索引。世界位置等于 `origin_` 加局部位置。上传时采用各个 GLM 向量类型的实际字节跨度。
- 渲染时保留 UV 接缝和极点的属性副本。检查几何连接关系时用 `weld_[i]` 取得规范位置索引。它只表示同一曲面内已知的接缝和极点，不能用来随意合并接近的点。
- `mesh.status_` 区分输入错误、奇点、预算不足、浮点精度不足和错误拓扑。失败时所有输出流为空。圆柱侧面、圆锥侧面、挤出曲面和一般曲面片可有边界。显示网格不具备实体合格证明。

## 截面放样与路径扫掠

`Loft` 按各截面的起点建立对应关系。外环放在前面，通孔依次对应。两截面默认直纹连接，三截面最高二次，四截面及以上最高三次。多边形可用 `Region`，空间曲线链可用 `std::vector<Curve>`。同一环的分段数需要匹配。完整圆默认对齐接缝，传入 `Loft(sections, 1, false)` 可以保留绘制起角。

```cpp
#include "solid/solid.h"
#include <array>
#include <numbers>

namespace Solid = XOS::TS::Solid;

Solid::Region base;
base.outer_ = {{-5., -5.}, {5., -5.}, {5., 5.}, {-5., 5.}};
auto neck = base;
neck.frame_.origin_.z = 8.;
for (auto& corner : neck.outer_) {
    corner *= .5;
}

const auto reducer = Solid::Loft(std::array{base, neck});
const auto dome = Solid::LoftToPoint(base, {0., 0., 6.}, true);
if (reducer && dome) {
    const auto mesh = reducer.Triangulate(.02);
}
```

`LoftToPoint` 默认直线收尖。末参为 `true` 时侧壁从底面垂直出发，经过四分之一椭圆，在顶点与平行于底面的平面相切。上例圆顶体积为 400。另一个重载接受多条闭合截面和一组从 0 严格递增至 1 的参数，最后的 1 对应顶点。收尖截面不允许通孔。

`Sweep` 使用已经画在路径起点的截面。跟随模式要求直线与圆弧在接头处位置、切向一致。固定朝向用 `SweepFrame::TRANSLATE`。闭合路径还需截面回到原位。以下弯管的截面在 YZ 平面，半径为 1，中心线弯曲半径为 5。

```cpp
const auto inlet = Solid::Curve::Line({0., 0., 0.}, {4., 0., 0.});
const auto bend = Solid::Curve::Arc({4., 5., 0.}, {0., -5., 0.}, {0., 0., 1.},
                                    std::numbers::pi / 2.);
const auto rim = Solid::Curve::Arc({}, {0., 1., 0.}, {1., 0., 0.}, 2. * std::numbers::pi);
if (inlet && bend && rim) {
    const auto pipe = Solid::Sweep(std::array{*rim}, std::array{*inlet, *bend});
    if (pipe) {
        const auto mesh = pipe.Triangulate(.02);
    }
}
```

`SweepStations` 将同一个源截面依次乘上各站的仿射矩阵，再插值放样。矩阵按列向量约定传入，每一站都从原截面计算。仅需曲面时，`LoftSurface` 插值具有相同节点和次数的曲线，`SweepSurface` 按空间路径平移曲线。两者返回未封口的参数曲面。

[验证记录和限制](../../../../benchmark/turbo-shape/solid/lofts.md) 列出了已验证截面、接缝、闭壳和 STEP 读写范围。

## 基准与测量

```cpp
using namespace XOS::TS::Solid;
const auto plane = PlaneThroughPoints({0., 0., 3.}, {2., 0., 3.}, {0., 2., 3.});
const DatumLine axis{{1., 1., 0.}, {0., 0., 2.}};
if (plane) {
    const auto hit = LineMeetsPlane(axis, *plane);
    const auto tilted = PlaneAtAngle(*plane, axis, .25);
}
```

`LinePlaneCrossing` 返回沿原方向向量的参数。上例的交点在 (1, 1, 3)，对应参数为 1.5。`LinesClosest` 返回两直线最短连线的中点与间距，`LineLineClosest` 则返回两个参数。构造失败返回空的 `std::optional`。详见[逐项验算](../../../../benchmark/turbo-shape/solid/datums.md)。

对于平面、圆柱、圆锥、球面和圆环面，`SurfaceFootAndNormal(surface, point)` 返回垂足及单位法向，`FacingPoint(surface, at, towards, angle)` 按参考方向和转角选点。两者处理完整的解析支撑面，结果可能超出当前面片的裁剪边界。`SurfaceAxis` 对圆锥从锥顶朝半径增大的方向返回轴线。`SurfaceCentre` 只对球面和圆环面给出中心。

## 展开平面、圆柱和圆锥上的边

```cpp
#include "solid/solid.h"

namespace Solid = XOS::TS::Solid;

std::optional<std::vector<Solid::FlatEdge>> DevelopEdge(Solid::DevelopError& error) {
    const auto chart = Solid::SheetChart::Cone(3., -.41, .05, {}, &error);
    const auto uv    = Solid::Curve::Line({0., .5, 0.}, {2., 1.5, 0.});
    if (!chart || !uv) {
        return {};
    }
    return Solid::FlattenCurves(*chart, {&*uv, 1}, 1.e-4, &error);
}
```

圆锥在零高度的半径为 3，半角为 −0.41 弧度，中性面沿自然法线偏移 0.05。曲线的 U 是方位角，V 是轴向高度，控制点的齐次坐标为 `(uw, vw, 0, w)`，权重必须为正。用 [SheetChart](../../solid/dev/chart.h) 的 `Point` 展开单点，用 `Param(flat, nearU)` 选择最靠近指定角度的圈，`Jacobian` 给出展开对 U、V 的两列导数。

- 已有解析平面或直母线轴对称面时用 `SheetChart::From(surface, depth)`。有理圆柱片 `Surface::CylinderPatch` 的参数与弧度不同，直接传入会返回 `UNSUPPORTED`。
- [FlattenCurves](../../solid/dev/flatten.h) 按输入顺序返回直线、圆弧、变换后的样条或一组三次段。示例把每个三次段的绝对误差限制为 0.0001 个模型单位，`FlatSpan::range_` 保留原参数区间，`bound_` 保存误差上界。任意一条边越过锥顶或无法达到精度时整批失败。展开不会自动闭环、检查轮廓自交或生成实体。
- [PointFrames](../../solid/blend/section-frame.h) 沿折线等弧长采样 2 至 257 个截面位置，`OpenSectionTurns` 按端点距离判断相邻开截面是否应反向。
- `Surface::ControlNet()` 借用已存储的张量积控制网。保持所属曲面快照有效，解析面返回空指针。投影使用 `SurfaceProjector::Project`，平面同样检查距离容差。

[展开精度与上游差异](../../../../benchmark/turbo-shape/solid/develop.md)

## 变换、草图检查和带状方程

```cpp
#include <solid/solid.h>
#include <numbers>

using namespace XOS::TS::Solid;

const auto map = Scaling({1., 2., 3.}, 2.);
const auto inverse = map ? Inverse(*map) : std::nullopt;
const std::array<SketchSegment, 1> rim{
    CircularArc{{0., 0.}, 2., 0., 2. * std::numbers::pi}};
const auto area = LoopSignedArea(rim);
const auto inside = LoopHolds(rim, {0., 0.});
const auto crosses = LoopCrossesItself(rim, 1.e-8);

const std::array rows{0., 2., 1., 1., 2., 0.};
if (const auto lu = BandedFactor::Create(2, 1, rows, 1.e-9)) {
    const auto x = lu->Solve(std::array{5., 4.});
    const auto y = lu->Solve(std::array{4., 5.});
}
```

变换采用 GLM 列向量约定。默认用 `Inverse` 检查条件数，`InverseUnchecked` 仍会拒绝无法确认可逆的矩阵。`ExtentAlong` 把世界轴变换到局部坐标并归一化，得到局部长度。`SquarePlaneOffset` 按刚体放置处理平面法向。

`LoopHolds` 在无法判断边界时返回空值。对 `optional<bool>` 请显式比较 `== true` 或 `== false`。`LoopSignedArea` 和 `LoopHolds` 会用直线隐式连接缺口，不能证明水密。`LoopCrossesItself` 只接受直线和圆弧。`SegmentCrossings` 返回延长线与整圆的交点，使用 `SegmentDistance` 核实交点是否落在有限段上。

带状矩阵按行连续排列，每行有 `2 * band + 1` 个数，对角元放在下标 `band`。边界外补零。仅适用于无主元交换且消元主元为正的系统。单次调用用 `SolveBanded`，多组右端项可以共用只读分解。完整对照数据见[仿射与轮廓报告](../../../../benchmark/turbo-shape/solid/affine.md)。

## 按弧长定位和拟合草图

```cpp
using namespace XOS::TS::Solid;

const auto arc = ArcThrough({2., 0., 0.}, {0., 2., 0.}, {-2., 0., 0.});
if (arc) {
    const auto half = LengthAndMidpoint(*arc);
    const auto end = PointAtArcLength(*arc, 0.25, true);
}

const std::array points{glm::dvec2(0., 0.), glm::dvec2(3., 1.), glm::dvec2(4., 3.)};
const auto spans = FitSplines(points);
```

半圆长为 2π，中点为 (0, 2, 0)。`PointAtArcLength` 第三个参数为真时从末端量距，切线指向参数增加的方向。超过全长会停在另一端并标记 `past_end_`。原生参数区间可用第四个参数指定。三点圆弧和 `ArcCurve` 使用 [0, 1] 的有理样条参数，圆心角与样条参数一般不成正比。

`PointAlongEdge(body.Shell(), edge, 0.25)` 按物理长度取四分之一点。`Boundary::EdgePoint` 沿用原生参数比例。`PointAlongCurves` 借用曲线和区间，检查整个路径是否首尾衔接。恰落在接点时取前一段。

`FitSplines(points, true, 64)` 做周期拟合，输入需重复首点且至少有三个不同的点。单条输出最多 64 个控制点。各段在自己的参数区间上求值，使用 `spline.Space().Range()` 查询。周期或自然插值也可用 `FitBeziers` 直接取逐段控制点。详见[对照记录](../../../../benchmark/turbo-shape/solid/curves.md)。

## 拼接和重建曲线

```cpp
using namespace XOS::TS::Solid;

const std::array pieces{
    BezierPolygon{{0., 0.}, {1., 1.}, {2., 1.}, {3., 0.}},
    BezierPolygon{{3., 0.}, {5., -2.}, {6., -1.}, {7., 0.}}
};
const auto joined = JoinBezierPieces(pieces, 1.e-7);
if (joined) {
    const auto fit = RebuildWithin(joined->curve_, 3, .001,
                                   glm::dvec3(1., 1., 0.), glm::dvec3(1., 1., 0.));
    if (fit) {
        const auto midpoint = fit->curve_.Point(.5);
        const double maxDisplacement = joined->bound_ + fit->bound_;
    }
}
```

`JoinBezierPieces` 按输入顺序拼接同次数的平面 Bézier 段，按端部速度分配参数区间。散段用 `JoinBezierChains`，先检查各链的 `pieces_` 索引和反向标记，再检查 `joined_`。空间曲线用 `JoinCurves`，它保持第一条曲线的方向，输出参数范围从 `Space().Range()` 读取。

`RebuildWithin` 适用于两端夹持、权重为 1 的连续曲线，可省略任一端切向。默认最多 4,096 个控制点。在原参数域检查误差，再把结果映射到 [0, 1]。返回空值表示无法满足输入、精度或控制点数要求。示例中的中点按参数取值，误差按模型长度单位累计。

`WithoutSmoothJoints` 也支持正权有理样条。它只尝试减少满重数内节点，返回实际使用的位移上界。升阶可用 `ElevateDegreeChecked` 指定最大位移。平面样条降一次用 `DegreeReduced`，再用 `SplineDistanceBound` 检查误差。空间样条用 `CurveDistance`。这两项距离上界要求两条曲线同域、单位权重，比较相同参数处的距离。详见[对照数据](../../../../benchmark/turbo-shape/solid/joints.md)。

### 移除内节点并保留指定参数处的位置和导数

```cpp
#include "solid/curve/joints.h"

using namespace XOS::TS::Solid;

std::optional<Curve> Simplify(const Curve& curve, double t, double tolerance) {
    const KnotConstraint locked[] = {{t, KnotConstraint::Kind::BOTH}};
    auto result = RemoveKnotsConstrained(curve, locked, tolerance);
    if (!result || !IsKnotRemovalWithin(curve, *result, tolerance, locked)) {
        return {};
    }
    return result;
}
```

`t` 使用曲线自身的参数域。约束类型还可用 `POINT` 或 `DERIVATIVE`。整体移除用 `RemoveKnots(curve, tolerance)`，只尝试原满重数接头用 `RemoveSmoothJoints`。指定节点时可先用 `KnotRemovalError(curve, t)` 读一次移除的齐次残差，再用 `RemoveKnot(curve, t, copies, tolerance, &removed)` 读取实际移除次数。未移除时可返回原曲线。

`RemoveSmoothJoints` 按 SMLib 的单次公差依次处理各接头，适合复现原始计算。多次移除可能使整体位移超过这个数值。需要保留原始结果时，用 `IsKnotRemovalWithin(curve, *candidate, tolerance)` 验收成功返回的候选。若允许少删节点并需要位移上界，用 `WithoutSmoothJoints`。两种方式都需要在编辑实体后检查边界和拓扑。详见[长曲线与混合接头实测](../../../../benchmark/turbo-shape/solid/smlib-knots.md#长曲线与混合接头)。

这些入口保留 SMLib 原始结果。操作前后用 `IsKnotRemovalWithin` 验证模型单位下的位移上界和指定的约束。无法证明合格时返回假，公差临界处也可能发生。该检查只覆盖曲线，编辑实体还需检查壳体、方向与自交。见[节点移除报告](../../../../benchmark/turbo-shape/solid/smlib-knots.md)。

### 简化张量曲面的控制网

```cpp
#include "solid/surface/surface.h"

using namespace XOS::TS::Solid;

Surface SimplifySheet(const Surface& sheet, double tolerance) {
    auto result = sheet.RemoveKnots(tolerance);
    if (!result || !sheet.IsKnotRemovalWithin(result, tolerance)) {
        return {};
    }
    return result;
}
```

`sheet.RemoveKnots(tolerance)` 在 U 和 V 两个方向共同选择移除顺序。只处理一个方向时，第二个参数传 0 或 1。输入要求两端夹紧、连续且权重为正。

指定节点时，`sheet.KnotRemovalError(axis, t)` 给出各条控制线中最大的单次齐次残差。`sheet.RemoveKnot(axis, t, copies, tolerance, &removed)` 返回原始候选。**即使 removed 为零，原版算法也可能改变部分控制点。** 先用原曲面的 `IsKnotRemovalWithin` 验收候选，再处理裁剪、接缝和闭壳验证。失败时保留输入。见[完整对照和已知限制](../../../../benchmark/turbo-shape/solid/smlib-tensor-removal.md)。

### 按目标次数升阶

```cpp
using namespace XOS::TS::Solid;

const auto arc = Curve::Arc({}, {2., 0., 0.}, {0., 0., 1.}, 1.57);
if (arc) {
    const auto raised = ElevateDegreeChecked(*arc, 5, 1.e-8);
    const auto sheet = Extrude(*arc, {0., 0., 5.});
    const auto alongU = sheet.ElevateDegreeChecked(0, 5, 1.e-8);
}
```

次数是升阶后的目标值，最高 16。曲面的第一个参数用 0 指定 U、1 指定 V，输入须为张量积 NURBS。公差为模型单位下的正数。返回空值表示输入不支持、数值异常或无法证明满足公差。旧曲线和曲面保持不变。

`ElevateDegree(curve, degree)` 和 `sheet.ElevateDegree(axis, degree)` 直接返回 SMLib 算法的原始结果。间距悬殊的节点可能产生严重漂移或非正权重。用于建模时优先采用带公差入口。升阶的位移验收不检查自交和壳体闭合。详见[升阶报告](../../../../benchmark/turbo-shape/solid/smlib-elevation.md)。

### 张量曲面降阶

```cpp
#include "solid/surface/surface.h"

using namespace XOS::TS::Solid;

Surface LowerSheet(const Surface& sheet, double tolerance) {
    return sheet.ReduceDegreeChecked(tolerance);
}
```

只降一次用 `sheet.ReduceDegreeOnceChecked(axis, tolerance)`，0 为 U，1 为 V。连续降阶从 U 开始，两个方向共用公差。输入要求两端夹紧、连续、正权重。返回空曲面表示未通过验收或输入不支持。连续降阶也可能返回原曲面。用 `ControlNet()` 查看最终次数，提交实体前仍需检查裁剪、接缝、自交和闭合。

原始计算用 `sheet.ReduceDegreeOnce(axis, tolerance, &error)` 和 `sheet.ReduceDegree(tolerance)`。单次降阶拒绝时也可查询齐次残差。**原始结果可能含非正权重或位移超限。** 带检查的入口只返回能证明位移达标的候选，临界处可能保守拒绝。见[曲面降阶对照](../../../../benchmark/turbo-shape/solid/smlib-tensor-reduction.md)。

极短端区间会让 SMLib 的位置和导数求值使用不同的区间。此时 `sheet.Point(u, v)` 和 `sheet.Jet(u, v)->point_` 可能不同。网格采样和裁剪面组壳会拒绝端点区间不一致的张量面。见[端点对照](../../../../benchmark/turbo-shape/solid/smlib.md)。

### 按位移公差降阶

```cpp
using namespace XOS::TS::Solid;

const auto line = Curve::Line({0., 0., 0.}, {2., 1., 0.});
if (line) {
    const auto cubic = ElevateDegreeChecked(*line, 3, 1.e-8);
    if (cubic) {
        const auto quadratic = ReduceDegreeOnceChecked(*cubic, 1.e-8);
        const auto lowest = ReduceDegreeChecked(*cubic, 1.e-8);
    }
}
```

`ReduceDegreeOnceChecked` 只尝试降低一次。`ReduceDegreeChecked` 在剩余公差内连续降阶，可能保留原曲线。两者均要求正公差，无法证明位移达标时返回空值，临界值附近可能拒绝实际合格的候选。调用后检查是否有值和最终次数。

原版对照入口为 `ReduceDegreeOnce(curve, tolerance, &error)` 和 `ReduceDegree(curve, tolerance)`。前者的第三个参数可省略。有理曲线的 `error` 是齐次残差，不能作为笛卡尔位移上界。平面多项式曲线可调用 `DegreeReduced` 后用 `SplineDistanceBound` 另行验收。详见[降阶报告](../../../../benchmark/turbo-shape/solid/smlib-reduction.md)。

## 从拾取点构造圆弧并判断路径是否穿过材料

```cpp
using namespace XOS::TS::Solid;
using UV = glm::dvec2;

const auto arc = ThreePointCircle({1., 0.}, {0., 1.}, {-1., 0.});
if (arc) {
    const auto placed = SegCurve(*arc);
}

const std::array outer{UV{0., 0.}, UV{8., 0.}, UV{8., 8.}, UV{0., 8.}};
const std::array hole{UV{2., 2.}, UV{6., 2.}, UV{6., 6.}, UV{2., 6.}};
const std::array<SketchLoop, 2> loops{outer, hole};
const std::array<SketchRegion, 1> regions{loops};
const std::array path{UV{3., 4.}, UV{5., 4.}};
const bool crosses = PathRunsInside(path, regions, 1.e-6);
```

圆弧的参数顺序是起点、终点、经过点。示例得到顺时针 270° 的圆弧，`sweep_` 是带符号的弧度。传入 `ArcThirdPoint` 时可以只给半径，或给正扫角让光标决定弦的哪侧。半径与角度同时提供时优先使用角度。切向构圆与垂直判断要求单位切向，先用 `UnitBetween` 检查方向。

示例路径完全落在孔里，`crosses` 为假。每个 `SketchRegion` 的第一个环是外轮廓，其余环是孔。孔内岛作为独立区域传入。路径可沿多个区段穿过薄壁，只有闭合路径才合并首尾的穿越区间。环默认闭合，路径须显式回到起点或落入闭合容差。视图借用调用方的点和环，调用结束后即可释放。结果用于几何查询，不能取代拓扑检查。

`InsideCornerArcs` 标出根部圆角，`IsOpenSection` 按内凹角识别槽钢等开式截面。这里的开式与网格开口无关。`ReachThroughBox` 和 `ReachThroughRounds` 用截面矩形估算延伸到构件远侧的距离，后者接受最大延伸量。详见[压力测试和性能](../../../../benchmark/turbo-shape/solid/sketch.md)。

## 草图段和椭圆最近点

```cpp
using namespace XOS::TS::Solid;

const auto placed = SegCurve(CircularArc{{0., 0.}, 3., 0., -1.});
if (placed) {
    const auto spline = SegmentSpline(*placed);
}

const SpatialEllipse ellipse{{}, {3., 2.}};
const auto pair = EllipseClosest(ellipse, {0., 2. * std::numbers::pi}, glm::dvec3{4., 0., 0.});
if (pair && pair->certified_) {
    const auto closest = pair->on_ellipse_;
}
```

草图默认落在 XY 平面。可传入原点及两个正交单位轴组成的 `PlaneForm`。直线和圆弧保留解析表示，负扫角会反转法向。三次段、有理二次段和 2 至 10 个控制点的 Bézier 段返回自持样条。已有样条可用 `SegmentSpline(std::move(*placed))` 转移所有权，此时 `placed` 需为可变对象。

椭圆参数用弧度，范围递增且最多一周。目标可传点、有限线段、平面、圆弧或完整椭圆。未认证时 `distance_` 只表示已找到的候选距离，`gap_` 记录剩余误差上界。输入非法或搜索被取消时返回空值。调用方应检查认证状态再据此决定修剪。见[最近点差异](../../../../benchmark/turbo-shape/solid/analytic.md)。

## 比较两条有理边界

```cpp
using namespace XOS::TS::Solid;

const auto line = Curve::Line({0., 0., 0.}, {1., 0., 0.});
if (line) {
    const std::array pieces{RimPiece{{0., 1.}, *line}};
    std::size_t work = 100000;
    const auto proof = RationalRimToNativeGap(pieces, *line, {false, false}, 1.e-8, work);
    if (proof) {
        const auto upper = proof.gap_;
    }
}
```

两侧均为拟合边时调用 `RationalRimGap`。每侧分片须无缝覆盖 [0, 1]，每片使用局部单位参数域，内节点满重。原生边允许普通内节点。两个布尔值分别表示是否反向，`work` 按引用扣减。视图借用节点和齐次控制点，调用期间必须保留原曲线。证明只约束对应参数的距离。缝合前仍需检查边方向、完整面环和壳体流形性。详见[边界测试](../../../../benchmark/turbo-shape/solid/rims.md)。

## 持有、检查与交换实体

```cpp
using namespace XOS::TS::Solid;

auto current = HeldKernel::Hold(Box({2., 3., 4.}));
if (current) {
    auto record = current->Export();
    auto copy = HeldKernel::Import(record);
    if (copy) {
        const Body& solid = copy->body_.Native();
        const auto edge = copy->edges_.at(0);
        const auto endpoints = solid.EdgeVertices(edge);
    }
}
```

`HeldKernel` 在返回实体前执行完整检查。批量拉伸和旋转保留输入顺序，任意一项失败会放弃整批结果。正旋转角朝向草图法向，负角反向。拉伸的两个高度可以互换。多区域的并集拉伸使用 `ExtrudeMaterial`，从 `Pieces()` 读取各个连通体。

`HeldBody` 可按值复制，底层共享不可变快照。借用 `Native()` 时保持句柄存活。`Export()` 会复制拓扑和容差，保留不可变精确曲面。导入返回新实体与原面号、边号到新编号的映射。记录仅用于进程内交换，不含建模历史、渲染缓存或持久化格式。几何字节数用于缓存预算，按每个实体的载荷计算，共享曲面在不同实体中会重复计费。

## 接触、穿透与精确交换

两个共面的箱体可以接触，同时内部互不重叠。以下示例要求两个结论都得到明确证实，然后按精确闭壳导出和重新导入。

```cpp
#include "solid/solid.h"

using namespace XOS::TS::Solid;

int main() {
    const auto left = HeldKernel::Hold(Box({2., 2., 2.}));
    const auto right = HeldKernel::Hold(Box({2., 2., 2.}, {2., 0., 0.}));
    if (!left || !right) {
        return 1;
    }
    if (left->Meets(*right, 1.e-5) != ContactVerdict::YES ||
        left->InteriorsDisjoint(*right) != ContactVerdict::YES) {
        return 2;
    }
    const auto shell = Backend::ExportExact(*left);
    if (!shell || !Backend::ImportExact(shell->geometry_)) {
        return 3;
    }
    return 0;
}
```

- `Meets` 的距离容差使用模型单位。`InteriorsDisjoint` 允许边界接触。两者都可能返回 `UNDECIDED`、`UNSUPPORTED` 或 `INVALID`，调用方需保留这些状态。
- `InteriorsDisjoint` 可检查平行于同一坐标轴的完整圆柱、套筒及轴对齐长方体。装配销孔时，只有 `YES` 能确认无材料重叠。`UNDECIDED` 可能包含真实干涉，不能直接放行。
- `Penetration(other, tolerance, remaining)` 从 `std::size_t` 类型的剩余预算扣除工作量。只有 `status_ == DepthStatus::BRACKET` 时才能读取上下界。零深度不能证明两实体内部互不重叠。具体分支见[接触与预算](../../../../benchmark/turbo-shape/solid/contact-body.md)。
- `Backend::Import` 和 `Backend::Export` 交换包含顶点公差的记录。精确闭壳接口保留解析支撑和已有裁剪曲线。可通过 [Backend::Supports](../../../../benchmark/turbo-shape/solid/backend-checks.md) 检查操作族支持程度，再通过 [HeldKernel::ContinuityLevels](../../../../benchmark/turbo-shape/solid/capabilities.md) 确认具体连续性等级。查询失败时不要自动降低要求。
- [ImportCheckRun](../../../../benchmark/turbo-shape/solid/import-checks.md) 对导入快照做独立检查。`Wait()` 返回空指针表示没有完整结果，返回非空且长度为零的列表表示没有发现问题。缓存键需要和载荷格式版本一起管理。

## 切线连续选边

```cpp
using namespace XOS::TS::Solid;

auto held = HeldKernel::Hold(Box({8., 8., 8.}));
if (held) {
    const std::size_t seed = 0;
    const BodyQuery query(held->Native());
    const auto path = query.TangentEdgeString(seed, .5);
    const auto selection = held->EdgeChain(std::array{seed}, {}, {.01, .005, true});
}
```

需要有向路径时用 `TangentEdgeString`，角度单位为度，范围是开区间 (0, 90)。每项依次为边号和是否沿曲线正向行走。起始边按正向放入路径，两端都可以继续延伸，所以起始边可能在中间。长方体直角处停止，已倒圆的轮廓可连续通过多条边。

多选时用 `EdgeChain`。第一组为起始边，第二组为跳过的边。最后三个参数依次控制连接角、平滑角和是否在折痕闭合处停止，两个角都用弧度。两接口都返回可选值，先检查是否成功再使用。[对照范围](../../../../benchmark/turbo-shape/solid/chains.md)列出了仍有顺序差异的情形。

圆柱或圆管加工端口后，完整圆边的两个顶点编号可以相同，接缝的两个面编号也可以相同。应按半边及其对边判定方向。需要圆边上的位置可调用 `Shell().EdgePoint(edge, fraction)`。基础圆柱未加工时仍分片。

## 圆柱端口倒角曲面

已有圆柱时可从外圆边取完整倒角面。若已有尺寸，也可直接指定上端或下端。返回的曲面自带一条周向接缝，可以直接生成带 UV 和法线的预览网格。

```cpp
using namespace XOS::TS::Solid;

const auto stock = Cylinder(5., 7.);
const auto bevel = ChamferRimSurface(stock, 0, 1.);
if (bevel) {
    const auto mesh = bevel.Triangulate(.01);
}

const auto upper = ChamferRimSurface(5., 7., 1., true);
```

选同一外圆的两条半圆边会得到同一张面。圆管的外圆边也可选，倒角距离必须小于壁厚。选择内孔、圆锥台或纵向接缝会返回无效曲面。上端从柱壁走向端盖，下端从端盖走向柱壁。周向参数 U 使用追踪时的实际区间，可读 `Domain().range_[0]`。母线参数 V 为 0 到 1。

已有同步交线数据时，用 `RailContact::On` 在两个原始支撑面上取点和一阶偏导，传入相对于同一追踪参数的 UV 速度。按参数递增组成 `RailStation` 数组，再调用 `LinearBlendSurface`。闭合轨迹需同时传首尾两个参数位置。

需要取得倒角在柱壁和端盖上的裁剪曲线时，调用 `TraceChamferRim`。以下示例在同一追踪参数上分别求柱壁位置和倒角边位置。

```cpp
if (auto trace = TraceChamferRim(5., 7., 1., true)) {
    const auto limits = trace->wall_uv_.Space().Range();
    const double t = .5 * (limits.x + limits.y);
    if (const auto uv = trace->wall_uv_.Point(t)) {
        const auto onWall = trace->wall_.Point(uv->x, uv->y);
        const auto onEdge = trace->sheet_.Point(t, trace->upper_ ? 0. : 1.);
    }
}
```

`wall_uv_` 的横坐标按圆柱周长展开，纵坐标是轴向高度。接缝处的两个横坐标分别为零和一周的长度。端盖使用 `cap_uv_` 与 `cap_`，对应倒角面的另一条边。两条曲线都沿倒角面的 U 递增。柱壁上的点与空间边上的点可能有微小间隙，不能把两个位置分别当成焊接顶点。

这些接口保留原实体。需要按拾取点生成闭合实体时，用 `HeldKernel::Chamfer`。原点在零点、轴向为 +Z、起始半径沿 +X 的实心圆柱采用上述三次接触曲线。按边号调用的 `Solid::Chamfer` 保留解析回转面，两种表示的质量属性会有微小差异。详见[倒角曲面对照](../../../../benchmark/turbo-shape/solid/rails.md)。

## 测量圆柱端口倒角

`RimProperties::Compute` 在局部坐标系下测量完整候选面集。参数依次是原半径、总高度、下端退距和上端退距。退距为零表示该端不加工。以下示例只加工上端。

```cpp
using namespace XOS::TS::Solid;

if (auto result = RimProperties::Compute(5., 7., 0., 1.)) {
    const auto area = result->total_.area_;
    const auto volume = result->total_.volume_;
    const auto centroid = result->Centroid();
}
```

`faces_` 保留每张面的面积、沿 Z 的有向体积贡献和八组三维矩。默认以毛坯包围盒最长边的平方除以 100 作为误差尺度。第五个参数可传入实际包围盒计算的面积尺度。两端都不加工、退距达到半径或两端切口相遇时返回空值。

已有支撑面和定向 UV 样条时，可用 [FaceIntegrals::Compute](query/face-integrals.md) 单独求积。外环按参数平面的逆时针方向行进，内环反向。所有面须采用同一计算原点。单张面的有向体积可以为负，不能对各项取绝对值后再相加。

只计算面积与面积一阶矩时，可把 `FaceProperty::AREA | FaceProperty::AREA_FIRST_MOMENTS` 作为 `FaceIntegrals::ComputeSelected` 的第一个参数。其余参数与 `Compute` 一致。成功后用 `origin + result->moments_[0] / result->area_` 求面心。未请求的字段为零。空选择、未知位或未闭合的裁剪环返回空值。详见[分组验证](../../../../benchmark/turbo-shape/solid/face-properties.md)。

这些测量没有生成或修改 `Body`，也不验证缝合和水密性。详见[与 SMLib 的逐项对照](../../../../benchmark/turbo-shape/solid/rim-integrals.md)。

内核另有[完整倒角实体的对照测试](../../../../benchmark/turbo-shape/solid/rim-shell.md)。它把定向裁剪环缝合后逐边检查间隙，再验证焊接网格。目前只验证了局部坐标系下的实心圆柱。对上述等距倒角，可用 `SaveGeometry` 和 `LoadGeometry` 在内存中交换 STEP，也可用 `SaveGeometryFile` 和 `LoadGeometryFile` 读写文件。专用读取只识别本内核写出的这类曲面和完整双侧参数曲线。见 [STEP 回读范围](../../../../benchmark/turbo-shape/solid/step-contacts.md)。

## 投影实体边和曲线

```cpp
using namespace XOS::TS::Solid;

const auto body = Box({2., 3., 4.});
auto nets = kProjectionNetWork;
auto images = ProjectedEdgeWithin(body, PlaneForm{}, 0, 1.e-6, 64, 1.e9, nets);
```

按当前实体快照的边号查询，目标平面使用正交单位轴。示例给出模型单位下的容差、每段样条控制点上限和坐标绝对值上界。多次调用可以共享剩余的 `nets`。只投影一条边可用 `ProjectedEdge`，省去最后一个参数。返回值缺失表示拒绝，空数组表示找不到该边或无法解析。成功时按遍历顺序返回图元，`SketchProjection` 的访问器也要处理 `CircularArc`。

已有空间样条时，`ProjectCurve` 接收递增的原生参数区间、遍历方向和按遍历顺序排列的两个空间端点。反向遍历会反转控制点并反向取负节点。`ClassifyPieces` 将平面片段整理为草图图元。`ProjectedPart` 合并了正向投影和分类。需要共享工作量时可用相应的 `Within` 接口。

`SplitSplineAt` 接受二维拾取点。忽略端点和重复切点，保留原参数区间。切分只返回新的样条段，不修改源实体或草图。

## 整理投影轮廓

```cpp
using namespace XOS::TS::Solid;
using P = glm::dvec2;

std::vector<Outline::Piece> pieces{
    PlanarLine{P{0., 0.}, P{4., 0.}},
    PlanarLine{P{0., 2.}, P{4., 2.}},
    PlanarLine{P{1., 0.}, P{1., 2.}}
};
Outline::MeetAtSharedEnds(pieces, 1.e-7);
const auto bridges = Outline::InteriorLineIndexes(pieces, 1.e-7);
auto strokes = Outline::DropCoincident(std::move(pieces), 1.e-7);
```

第三条线连接另外两条线的内部，`bridges` 内只有下标 2。该下标对应合并前的数组。需要保留原顺序时，先使用索引，再做去重。`MeetAtSharedEnds` 原地吸附开放端点，优先选用遍历时最先遇到的匹配点。

`TidyStretch` 展开满足节点和权重条件的二次样条，去掉孤立点。`TidySilhouette` 保留原样条和点。两者都尝试把扁平二次曲线简化为线段，并拼接相邻的共圆弧。`Near` 按[原版的采样与容差](../../../../benchmark/turbo-shape/solid/strokes.md)查询邻近关系，对点和样条返回假。上述操作只作用于平面绘图，不能用于证明三维实体水密。

## 平面截交、射线拾取与草图投影

```cpp
using namespace XOS::TS::Solid;

const auto edge = Curve::Line({0., 0., -1.}, {4., 0., 1.});
const auto guide = Curve::Line({1., -1., 2.}, {1., 1., 2.});
if (edge && guide) {
    const auto cut = SectionByPlane(*edge, PlaneForm{});
    const auto pick = ClosestToRay(*edge, {2., 0., 5.}, {0., 0., -1.});
    const auto spatial = Crossings(*edge, *guide);
    const auto view = Crossings(*edge, *guide, glm::dvec3(0., 0., 1.));
}
```

截交和拾取都落在 (2, 0, 0)。这两条线在空间中相离，沿 Z 轴观察有一个投影交点。`view` 中的 `on_a_`、`on_b_` 保留各自的空间坐标。`parameters_` 给出两条曲线上的原生参数。连续重合的直线段只取起点。

- `SectionByPlane` 的 `points_` 为平面坐标，`parameters_` 对应孤立交点。整段共面看 `in_plane_`，部分共面看 `parts_`。可传第三个参数限制原生区间。只需要孤立点时用 `PlaneCrossings`，多段按输入顺序去重用 `PiecePlaneCrossings`。
- `ClosestToRay` 按前向半射线计算，后方点取到射线起点的距离。正容差用作输入检查，求解仍按双精度进行。以上查询返回空可选值表示输入无效或求解失败，成功但未命中时返回空集合。
- `BSplineClosest` 返回平面多项式样条的最近点、带符号距离、法向、控制点索引和基函数值。只在 `analytic_gradient_` 为真时使用解析梯度。支持均匀周期或夹持节点，不支持非等权的有理拟合。
- 用正交单位轴构造两个 `PlaneForm`。按输入选用 `ProjectPoints`、`ProjectControl`、`ProjectFit`、`ProjectBeziers` 或 `ProjectArcs`。接近侧视时，输出可能降为点或线段，按 `SketchProjection` 的实际类型读取。见[验收范围和性能](../../../../benchmark/turbo-shape/solid/sections.md)。

## 实体运动扫掠

```cpp
using namespace XOS::TS::Solid;
const auto tool = Box({10., 6., 4.});
const auto occupied = SweptVolume(tool, SolidMotion::Slide({8., 5., 3.}));
if (occupied) {
    const auto mesh = occupied.Triangulate(.02);
}
```

该例返回体积 812 的闭合实体。源工具保持不变。移动包络与工件之间的并、交、差由调用者另行选择。转动用 `SolidMotion::Turn(axis, radians)`，螺旋用 `SolidMotion::Screw(axis, radians, rise)`，其中 `rise` 为整个过程沿轴的有符号位移。暂时只支持同轴旋转体的螺旋运动。超出[已支持范围](../../../../benchmark/turbo-shape/solid/motions.md)或无法建立合法实体时返回空的 `Body`。

## 点路径扫掠

```cpp
#include "solid/solid.h"

#include <array>

namespace Solid = XOS::TS::Solid;

Solid::Region section;
section.outer_ = {{-1., -1.}, {1., -1.}, {1., 1.}, {-1., 1.}};
const std::array<glm::dvec3, 4> path{{
    {0., 0., 0.}, {0., 0., 10.}, {10., 0., 10.}, {10., 12., 10.}
}};
const auto pipe = Solid::SweepPoints(section, path);
if (pipe) {
    const auto mesh = pipe.Triangulate(.02);
}
```

截面位于路径起点的 XY 平面。先沿 Z 轴走 10，再沿 X 轴走 10，最后沿 Y 轴走 12。每个拐角的两段共享同一圈边。这个例子得到 14 个面、体积为 128 的实心弯管。给 `section.holes_` 添加内环即可留孔。

- 需要光滑路径时，使用 `std::array{Solid::PointPiece{.points_ = fit, .spline_ = true}}`。将数组作为第二个参数传入。使用 `.spans_` 可以传入已有曲线。`.reversed_ = true` 会反向遍历整段。每个片段借用的数组需保持有效。
- 第三个参数 `Solid::SweepOptions` 的 `frame_` 默认为 `SweepFrame::FOLLOW`。平移用 `TRANSLATE`，固定参考方向用 `DIRECTION` 并设置 `direction_`。`twist_` 是总弧度，`scale_` 是终点尺寸与起点尺寸之比。
- `rails_` 可借用一条或两条折线导轨。使用导轨时保持其他运动参数的默认值。`RailFit::SCALE` 同步缩放两个横向尺寸，`RailFit::STRETCH` 只改变导轨间距方向。
- 有尖角的路径暂不支持扭转和导轨。输入断开、方向退化、截面相交或无法确认闭壳时返回失败，检查结果后再提交历史。

详见[路径接口](../../solid/construct/point-sweep.h)与[原版对照和验收范围](../../../../benchmark/turbo-shape/solid/point-sweeps.md)。

## 螺旋扫掠

```cpp
#include "solid/solid.h"

namespace Solid = XOS::TS::Solid;

Solid::Region thread;
thread.frame_.dv_ = {0., 0., 1.};
thread.outer_ = {{5., 0.}, {5., 1.}, {6., 1.}, {6., 0.}};

Solid::Helix helix;
helix.pitch_ = 2.;
helix.turns_ = 2.;
helix.tolerance_ = 1.e-5;

const auto coil = Solid::SweepHelix(thread, helix);
if (coil) {
    const auto mesh = coil.Triangulate(.01);
}
```

截面在 XZ 平面，距 Z 轴 5 到 6 个单位。右手绕 Z 轴转两圈，每圈升高 2，得到一条两端封口、体积为 22π 的方形螺旋。要向相反方向升降，改变螺距符号。也可以把首个参数换成已经放置在轴截面上的闭合曲线链。

- `axis_` 指定轴上的点与非零轴向。截面必须在轴的一侧且与轴共面。
- `law_` 借用一组按圈数递增的 `glm::dvec2`。每个点给出圈数和径向偏移量。相邻点之间线性插值，两端以外保持端值。数组要在调用结束前保持有效。
- `tolerance_` 控制曲面的几何误差，`Triangulate` 的参数单独控制显示误差。
- `continuous_flanks_` 默认为假。开启后会合并半圈接缝，保留径向规律的分段。圆柱壁的分面与原版有差异。
- 相邻圈相碰、穿过轴线、精度不足或无法证明分离时返回失败。构造成功后再提交给 `BodyHistory`。

详见[接口](../../solid/construct/helix.h)与[几何、分面及性能对照](../../../../benchmark/turbo-shape/solid/helices.md)。

## 从采样点插值曲线和曲面

输入一排有序点可生成曲线。多排点按 `v * width + u` 排列，先填满一行 U，再换到下一行 V。

```cpp
#include "solid/solid.h"

#include <array>
#include <span>

namespace Solid = XOS::TS::Solid;

std::array<glm::dvec3, 20> points;
for (unsigned v = 0; v < 4; ++v) {
    for (unsigned u = 0; u < 5; ++u) {
        points[v * 5 + u] = {double(u * u), double(v), double(u * v + u + v * v)};
    }
}

auto curve = Solid::InterpolateCurve(std::span(points).first(5));
auto sheet = Solid::InterpolateSurface(points, 5, 4, 3, 2);
auto uv = Solid::SurfaceParameters(points, 5, 4);
if (sheet && uv) {
    auto sample = sheet.Point((*uv)[0][2], (*uv)[1][1]);
}
```

示例中 `sample` 对应第 2 行第 3 个点，即 `points[7]`。默认使用三次和弦长参数化。每个方向至少需要次数加一个点，次数范围为 1 到 16。最后一个参数也可以传 `Parameterization::UNIFORM` 或 `Parameterization::CENTRIPETAL`。

已知夹持基函数和参数时，调用 `InterpolateCurveAt(points, {basis, t})` 或 `InterpolateSurfaceAt(points, {uBasis, u}, {vBasis, v})`。参数须按非降顺序排列并覆盖端点。带权输入使用 `glm::dvec4(x*w, y*w, z*w, w)`。一次插值直接采用输入控制点，调用方应确保内部参数与节点一致。

曲线失败返回空的 `std::optional`，曲面失败返回空句柄。高次或重复参数可能造成代回误差，进入实体建模前应检查采样点误差和边界。详见[逐位比较与误差记录](../../../../benchmark/turbo-shape/solid/smlib-interpolation.md)。

### 沿曲面提取等参数线

在上例的 `sheet` 和 `uv` 均有效时，`sheet.IsoCurveChecked(1, (*uv)[1][1])` 固定 V，得到沿 U 变化的样条曲线。固定 U 时传 0。内部节点若达到次数加一，左右可能是不同的边界，提取返回空值。此时应按所需一侧的实际曲面片取边。

`IsoCurve` 保留 SMLib 的原始计算，包括在参数域端点直接复制控制行。非夹持端点的控制行可能偏离实际边界。构造实体边时使用 `IsoCurveChecked`，它还会拒绝端点支撑不符或权重无效的结果。完整实体仍需检查缝合、方向和自交。

### 控制曲线两端的方向

沿用上例的前五个点。已知端点导数时，传入对单位参数的导数。只想控制方向时，用 `InterpolateWithTangents`，它会将方向归一化后乘以采样折线总长。

```cpp
const auto row = std::span(points).first(5);
auto t = Solid::CurveParameters(row);
auto fit = Solid::InterpolateWithDerivatives(row, {1., 0., 1.}, {8., 0., 1.});
bool within = fit && t && Solid::IsInterpolationWithin(*fit, *t, row, 1.e-8);
```

两个自动接口都将零向量视为请求估计该端方向，需至少四个采样点。要指定真正的零导数，先用 `EndInterpolationBasis(*t, 3)` 构造空间，确认有值后调用 `InterpolateWithDerivativesAt(row, {*basis, *t}, {}, end)`。只约束起点时，在建空间和求解时都传 `CurveEnds::START`，求解用 `InterpolateWithDerivativeAt(row, {*basis, *t}, CurveEnds::START, start)`。终点对应 `CurveEnds::END`。

`CurveParameters` 和 `SurfaceParameters` 也接受齐次点，弦段长度包含权重分量。指定参数的端点约束使用同一坐标空间的导数。传入四维点时，导数也应为四维。

`IsInterpolationWithin` 的容差使用模型长度单位。它检查权重与指定采样位置，无法保证站点之间的形状、导数或实体的流形性质。只需核对一次曲线的原始节点和控制点时，`InterpolateLinear` 返回 `LinearFit`，可能含倒序或过重节点。构造曲线仍应使用 `InterpolateCurve`。详见[原版对照](../../../../benchmark/turbo-shape/solid/smlib-end-fit.md)。

## 从曲线到曲面

```cpp
#include "solid/solid.h"

#include <numbers>

namespace Solid = XOS::TS::Solid;

auto circle = Solid::Curve::Arc({}, {2., 0., 0.}, {0., 0., 1.}, 2. * std::numbers::pi);
if (circle) {
    auto sheet = Solid::Extrude(*circle, {0., 0., 5.});
    auto sample = sheet.Jet(.25, .5);
    auto mesh = sheet.Triangulate(.02);
}
```

`Curve::Arc` 的参数是分段有理二次曲线的原生参数，通常与转角不成正比。`CylinderSide` 的 U 则直接是转角。`Surface::Jet` 一次返回位置、一阶和二阶偏导，`Partials` 可查总阶数不超过四的混合偏导。单点投影和反复投影都可使用 `SurfaceProjector`。它持有曲面快照，投影到平面时也检查实际残差。

自由曲面支持 `Insert(axis, t)`、`Segment(axis, start, end)` 和 `Split(axis, t)`。0 表示 U，1 表示 V。新对象保留原生参数，旧对象可继续读取。密集采样用 `SampleGrid(u, v)`，可传入结果缓冲区复用内存。

### 把三维边拟合到曲面上

`Surface::ToNurbs()` 将圆柱、圆锥、球面、环面或带仿射变换的旋转面转成精确有理张量积曲面。原来就是张量积的曲面共享存储。无限平面需要先给定范围，直接转换会得到空句柄。经度和环面管角的一整圈变成 0 到 4，球面纬度变成 −1 到 1。每个象限内是有理二次参数，不能按比例换算为弧度。轴向距离和一般旋转面的母线参数保持不变。

下面把一条跨过圆柱周期缝的边转换成 UV 曲线，并检查它与三维原边的距离。验证和求值都使用同一张参数曲面。

```cpp
#include "solid/solid.h"

namespace Solid = XOS::TS::Solid;

auto wall = Solid::Surface::Axial({Solid::AxialKind::LINEAR, 4., 4., 10.}).ToNurbs();
auto edge = Solid::Curve::Arc({0., 0., 3.}, {0., -4., 0.}, {0., 0., 1.}, 2.);
if (wall && edge) {
    const Solid::SurfaceProjector projector(wall);
    const auto trim = projector.Fit(*edge, .01);
    if (trim && Solid::BoundTrimGap(wall, *edge, *trim, .01)) {
        const auto uv = trim->Point(.5);
        const auto spline = trim->ToSpline();
    }
}
```

- `Fit` 沿边的原生参数递增方向拟合，保持跨越周期缝的坐标连续。可通过第三个参数传入按空间边正向排列的两个 UV 端点，它们也会参加误差检查。每条边有 256 段三次曲线。使用 `Range()` 查询参数范围，`Point(t)` 和 `Derivative(t)` 分别返回位置与一阶导数。
- `SampledGap()` 是 1,025 个位置的采样最大值。`RecordTolerance(current)` 按上游 17 个测点估算交换记录所需容差，合并相邻两面时需取较大值。两项均不能代替整段检查。
- `BoundTrimGap` 对正权、夹持、连续的有理张量积曲面及边计算整段误差上界。闭合方向要求两端控制点完全重合。超过容差、无法建立界或超出计算预算时返回空值。即使单边验证通过，发布闭壳前仍需检查各面裁剪、拓扑与自交。
- 已有参数曲线时可用 `UVSpline::Create(knots, points)` 或 `UVSpline::Rational(knots, homogeneous)` 直接求值。有理控制点按 `(u*w, v*w, w)` 排列。`Jet(t, true)` 查询重复节点左侧导数。详见[圆角件参数曲线对照](../../../../benchmark/turbo-shape/solid/trims.md)。

## 检查和转换 DXF 草图

用 `DxfPath::PathShapes` 一次转换整条路径。输入沿用 `SketchSegment`，长度单位为毫米。调用时仍需保留高次贝塞尔控制点的存储。返回的图元拥有自己的控制点。

```cpp
#include <solid/io/dxf-path.h>
#include <numbers>

using namespace XOS::TS::Solid;

std::string DescribePath() {
    const std::array<SketchSegment, 2> path{
        PlanarLine{glm::dvec2(0., 0.), glm::dvec2(2., 0.)},
        CircularArc{{1., 0.}, 1., 0., std::numbers::pi}
    };
    const auto shapes = DxfPath::PathShapes(path, false, {DxfStyle::POLYLINE});
    if (const auto* error = std::get_if<DxfRefusal>(&shapes)) {
        return error->reason_;
    }
    const auto& entities = std::get<std::vector<DxfShape>>(shapes);
    return std::to_string(entities.size());
}
```

默认 `EXACT` 保留解析曲线和样条。`POLYLINE` 尝试将连续的直线和圆弧打包。`ARCS` 接收预先拟合的直线和圆弧。输入首尾相接并允许整圈识别时，将第二个参数设为 `true`。只做识别时可用 `RecognizedPath`，空的可选值表示没有识别成单个图元。若写出器会舍入坐标或角度，请在 `DxfOptions` 中提供确定性的写出再解码函数。

`DxfPath::BulgedBounds` 对每个非零凸度包含整个支撑圆，适合保守裁剪。它返回的范围可以大于实际曲线的紧包围盒。路径转换返回内存图元，现有 `SaveGeometry` 的 DXF 曲线写出仍使用 SPLINE。见[逐项测试](../../../../benchmark/turbo-shape/solid/dxf.md)。

## 停止导入和建模

把 `Stop` 的副本交给工作线程，界面线程可随时调用 `job.Request()`。工作线程在下一个检查点停止，输入保持可用。每个新任务使用独立的 `Stop`。

```cpp
#include "solid/solid.h"

using namespace XOS::TS::Solid;

Geometry ReadStepFile(const std::filesystem::path& path, const Stop& job) {
    const WorkScope task(job);
    return LoadGeometryFile(path, GeometryFormat::STEP);
}
```

读取取消时 `status_` 是 `ReadStatus::CANCELLED`。已接入的布尔和拉伸返回空可选值，拉伸片体的渲染结果标记为 `MeshStatus::CANCELLED`。需要显示 STEP 进度时，在任务内再安装持有 `Watch` 的作用域。可用 `CancelToken::AfterPolls(n)` 复现第 n 次检查时停止的操作。完整示例和当前接入范围见[任务取消与进度](../../../../benchmark/turbo-shape/solid/runtime.md)。

## 文件和内存

```cpp
#include "solid/solid.h"

namespace Solid = XOS::TS::Solid;

auto model = Solid::LoadGeometryFile("sheet.step");
std::string buffer;
if (model && Solid::SaveGeometry(model, Solid::GeometryFormat::IGES, buffer)) {
    auto copy = Solid::LoadGeometry(buffer);
    if (copy) {
        bool saved = Solid::SaveGeometryFile(copy, "copy.igs");
    }
}
```

[读写接口](../../solid/io/geometry.h) 接收单个文件路径或带长度的字节串。输入只在调用期间借用。文件默认按扩展名选格式，未知扩展名再按内容识别。内存可显式指定格式，写入时 `AUTO` 沿用原编码。一次输入或输出上限为 64 MiB。写出前检查数据能否完整表示，失败保留原缓冲区和目标文件。文件通过同目录临时文件完成替换。读取失败时检查 `status_`，不应继续使用空结果。

[格式与能力差距](coverage.md) 列出各类文件的精确范围，包含与 SolidCraft、Plasticity 的逐条对照。曲面文件交换仍以独立几何为主。STEP 还支持带孔的平面闭壳、平面与样条面组合的闭壳、独立圆盘和同心圆环面片。

### 读写可编辑的实体

```cpp
std::string bytes;
if (Solid::SaveGeometry(body, Solid::GeometryFormat::STEP, bytes)) {
    const auto model = Solid::LoadGeometry(bytes);
    if (model && model.bodies_.size() == 1) {
        const auto& part = model.bodies_.front();
        if (part.IsExtrusion()) {
            const auto thicker = part.WithHeight(2. * part.Height());
            if (thicker && thicker.Check()) {
                return Solid::SaveGeometryFile(thicker, "plate.step");
            }
        }
    }
}
return false;
```

`LoadGeometryFile("plate.step")` 使用同一个读取器。每个实体从一个闭壳解析为独立快照，按表示上下文将长度转换成毫米。没有长度上下文时默认毫米。多个实体可放入 `Geometry::bodies_` 一次保存。每个实体单独验收，不对不同实体之间的干涉作结论。读入不支持的壳或错误记录时整份失败，避免输出残缺装配。

### 装配中的零件和实例

`bodies_` 存放零件的局部几何，`Instances()` 按装配树返回每次放置。渲染时每个零件只做一次三角化。同一张显示网格可以对应多次绘制。以下例子生成两根共用定义的轴。

```cpp
Solid::Geometry model;
model.bodies_.push_back(Solid::Cylinder(5., 20.));
model.assembly_.parts_.resize(2);
auto& base = model.assembly_.parts_[0];
base.name_ = "Carrier";
auto& shaft = model.assembly_.parts_[1];
shaft.name_ = "Shaft";
shaft.bodies_ = {0};

glm::dmat4 right(1.);
right[3].x = 40.;
base.children_.push_back({1, glm::dmat4(1.), "Left"});
base.children_.push_back({1, right, "Right"});

std::string bytes;
if (!Solid::SaveGeometry(model, Solid::GeometryFormat::STEP, bytes)) {
    return false;
}
const auto loaded = Solid::LoadGeometry(bytes);
const auto placed = loaded.Instances();
const std::array density{7.8};
const auto mass = loaded.MassProperties(density);
return loaded && loaded.bodies_.size() == 1 && placed.size() == 2 && mass &&
       std::abs(mass->center_mm_.x - 20.) < 1e-9;
```

- `placed[i].body_` 是 `loaded.bodies_` 的下标。位置按 `placed[i].transform_ * glm::dvec4(localPoint, 1.)` 变换。非刚性变换下，法线用线性部分的逆转置变换并归一化。镜像实例绘制时翻转三角形绕向。
- `MassProperties()` 对每个闭合实体定义积分一次，再按实例累计。密度按实体定义顺序传入，单位 g/cm³，省略时取 1。结果给出总体积 mm³、总质量 kg、世界质心 mm 和关于该质心的惯性张量 kg·mm²。相交实例的材料分别计入。独立圆形面片不参与计算。
- 直接修改 `parts_` 后可调用 `model.assembly_.IsValid(model.bodies_.size())` 检查。删除或重排数组时需同步更新下标。循环、越界、不可逆变换、无归属的实体、超过 32 层或超过 10 万次访问都会拒绝。显式装配与独立开口面片暂时不能一起写出。
- [装配往返与原版对照](../../../../benchmark/turbo-shape/solid/assemblies.md) 记录支持的表示方式、拓扑变化和误差。读写不会恢复装配约束或设计历史。

### 一份文件同时保存实体和圆形面片

```cpp
Solid::Geometry part;
part.bodies_.push_back(Solid::Box({10., 20., 3.}));
Solid::CircularSheet washer{{}, 8., 4.};
washer.plane_.origin_ = {25., 10., 0.};
part.circular_sheets_.push_back(washer);

std::string bytes;
if (Solid::SaveGeometry(part, Solid::GeometryFormat::STEP, bytes)) {
    const auto loaded = Solid::LoadGeometry(bytes);
    if (loaded && loaded.circular_sheets_.size() == 1) {
        const auto& face = loaded.circular_sheets_[0];
        auto patch = face.Triangulate(.01, face.plane_.origin_);
    }
}
```

[CircularSheet](../../solid/topo/circular-sheet.h) 的 `plane_` 以圆心为原点，U 指向外环接缝，U 叉乘 V 给出面法线。`radius_` 为外半径，`inner_radius_` 为内半径，省略或设为零时生成圆盘。`inner_angle_` 记录内环接缝的弧度。用 `Rim()` 和 `Rim(true)` 获得精确有理二次边界，`Area()` 求净面积。显示时两环共用角度采样，内环的解析接缝可以位于采样点之间。浮点精度不足以区分两环时返回 `MeshStatus::PRECISION`。

面片是有边界的独立曲面，不能当成闭合实体参与体积计算。STEP 目前每个独立圆形面片模型仅支持一个开壳、一个平面和每环一条完整圆边。暂不支持偏心孔、独立圆盘上的分段圆弧或曲面之间的自动缝合。

### 导入后的编辑

原生 STEP 没有这里的编辑历史。导入后只有通过两端盖、全部孔和侧壁的平移一致性检查，才能调用 `WithHeight`。用 `SketchFace()` 找到固定面。对于长方体这类有多组平行面的实体，外部文件的首组可识别端盖决定编辑方向。本内核写出时把固定面列在前面。详见[交换对照](../../../../benchmark/turbo-shape/solid/step.md)。

### 从精确曲面导出网格

```cpp
auto triangles = Solid::TessellateGeometry(Solid::Sphere(2.), 0.01);
if (triangles) {
    const bool saved = Solid::SaveGeometryFile(triangles, "ball.3mf");
}
```

`TessellateGeometry` 复用曲面的显示三角化，只合并已有对应关系的接缝和极点。第三个参数设为 `true` 时保留角点 UV，适用于 OBJ。要求三角形的格式拒绝非三角面、松散线和不支持的属性。普通离散网格使用 `mesh_`，点云使用 `cloud_`，参数曲线和曲面分别在 `curves_` 与 `surfaces_`。跨类数据混合写入会失败。

为分析工具保存面号时使用 [TaggedBody](../../solid/io/tagged-body.h) 和 `SaveTagged3mf` 或 `SaveTagged3mfFile`。输入双精度毫米坐标、索引、每个三角形的原始面号与面总数。写入前检查闭合、方向、顶点单扇区、重复位置和正的有向体积。调用方仍要验证形体无自交。普通读入按网格处理，不承诺面标记往返。

## 目录和依赖方向

入口 [solid.h](../../solid/solid.h) 汇总公开构造函数。各算法层直接包含所需的下层头文件。目录按职责划分，新增功能就近加入所属层。只有独立的算法组才新建子目录。

| 已建目录 | 数据和职责 | 允许依赖 |
| --- | --- | --- |
| [affine](../../solid/affine) | 放置、方向、矩阵逆和轴向测量 | GLM、datum、nurbs |
| [nurbs](../../solid/nurbs) | 一维节点空间、局部基函数与导数、齐次运算、带状方程 | C++20、GLM |
| [curve](../../solid/curve) | 曲线求值、圆弧、弧长、插节点、拟合、分段与反向 | nurbs、datum/points、sketch/frame |
| [sketch](../../solid/sketch) | 草图坐标系、圆弧构造、轮廓面积、自交、包含、截面外伸和路径穿越 | frame 只依赖 GLM 和 PlaneForm，其余算法复用 curve、nurbs |
| [asm](../../solid/asm) | 装配层级、零件实例、放置变换与质量属性 | topo、GLM |
| [query](../../solid/query) | 快照索引、射线、壁厚、裁剪截面、材料分类、锐边和邻近查询 | topo、surface、curve、nurbs、affine、datum |
| [dev](../../solid/dev) | 中性面、等距展开、分段导数界与三次近似 | surface、curve、nurbs |
| [surface](../../solid/surface) | 平面、轴对称面、旋转面、张量积、参数域、投影、曲率和批量求值 | curve、nurbs、显示结果声明 |
| [datum](../../solid/datum) | 点测量、直线求解、平面构造、路径与共享边定位 | GLM、PlaneForm、curve、Boundary |
| [construct](../../solid/construct) | 解析面、Bezier 面、直纹面、挤出曲面、四边 Coons 补片、草图、约束 Delaunay、直棱柱、放样、点路径与螺旋扫掠 | curve、surface、topo |
| [topo](../../solid/topo) | 不可变实体、平面与样条闭壳、圆形面片、参数边、质量属性、包围盒和流形检查 | 区域定义、曲线、曲面、显示结果声明 |
| [blend](../../solid/blend) | 直边倒角和倒圆、凹棱焊脚、相邻斜接、球面角部、端口回转、倒角接触曲线和直纹面 | construct、topo |
| [offset](../../solid/offset) | 开口抽壳、平面加厚、选面偏移、移动与拔模 | construct、topo |
| [boolean](../../solid/boolean) | 实体与草图并交差、多区域拉伸、镜面对称判定、轴截面运算、平面整圆孔与凸台 | split、construct、topo |
| [split](../../solid/split) | 平面求交、选面分割、有限片体切割、切口封闭和保留侧裁剪 | construct、topo |
| [historical](../../solid/historical) | 提交、回退、重做与分支替换 | topo |
| [mesh](../../solid/mesh) | 三角网格修复、解析面与平面分片重建、壳层包含关系 | GLM、topo、runtime |
| [tessellation](../../solid/tessellation) | 参数矩形布点、弦高细化、绕序、极点、接缝、实体显示属性与原始面映射 | surface、nurbs、topo |
| [io](../../solid/io) | 内存编解码、单文件读写、交换格式与点云 | curve、surface、topo、[Base 网格编解码](../../base/io/mesh)、C++20 |
| [execution.h](../../solid/execution.h) | 同步的独立分区，共用线程开关 | 内核 base 或显式启用的 Common 调度器 |

`Surface` 拷贝共享只读表示。控制网为 U 快变的连续数组，元素为 `(xw, yw, zw, w)`。自由曲面精确表示与显示细分彼此独立。内核不链接 Rust、SMLib、USD、其他建模内核或原仓库。当前数学依赖只有 GLM。需要线性求解时允许使用 Eigen。

## 长期目标和验收

参照 [SolidCraft 固定版本](https://github.com/tangency-labs/solidcraft/tree/2e34587e1c246dbce92b509ae07a7022344798c8/solidcore)，按 [分层定义](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/solidcore/docs/layers.md) 区分计算、数据记录和操作流程。上游采用 [NVIDIA USD BRep 的 SMLib 与 SM_API](https://github.com/NVIDIA-Omniverse/usd-brep/tree/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source)，保留 [来源和修改说明](../../solid/NOTICE) 和 [许可证](../../solid/LICENSE)。

目标为 C++20 一一覆盖几何功能，在同等精度、相同工作量和同等线程数下逐项争取 SolidCraft 的 10 倍速度。对照 [公开接口表](../../../../benchmark/turbo-shape/solid-api.csv) 中的每个方法，并核对 SolidCore 内部算法、未经过该接口的几何功能及历史案例。`partial` 只表示已有相关计算路径。`pending` 表示仍需核对和实现。表中 605 个方法来自 45 个公开 trait，包含接口和运行时能力，不能把这个数字当作所有几何算子的总数。

| 后续模块边界 | 必须具备的能力 | 最低验收 |
| --- | --- | --- |
| nurbs、curve、surface、fit | 精确分割、升降阶、移节点、重建、拟合、等距、延长、导向线、G0 至 G4 连续性分析与匹配 | 核对参数方向、精确边界、角点、权重、残差、极点和曲率 |
| topo、record、historical | 强类型 ID 和连续存储，顶点、边、环、面、壳、区域、定向使用关系、三维边曲线与参数曲线、命名与版本 | 快照隔离，失败不改输入，撤销与重做逐项核对属性和命名 |
| intersect、trim、audit | 曲线曲面相交、重合分类、裁剪、孔和岛、分割、缝合、修补、容差和自交诊断 | 切触、跨缝、短边、多环、微小间距及大尺度坐标都要可复现 |
| construct、sweep、blend、offset、boolean | 实体基元、放样、扫掠、桥接、网络曲面、加厚、抽壳、拔模、倒圆、倒角、布尔与局部编辑 | 边恰有两个互反使用，顶点单扇区，闭合、可定向、无支持边、无自交及非邻接接触 |
| measure、query、dev、forms | 体积、惯量、截面、距离、拾取、可展面展开、自由形变、细分造型和逆向拟合 | 对照解析真值，核查守恒量、极值和奇异区域 |
| tessellation、io | 多面共享边采样、任意裁剪环、约束三角化、面和边来源映射、LOD、STEP 与 IGES 等精确交换 | 参数边与三维边一致，跨面无裂缝，导入导出后保持拓扑和单位 |

全部实体操作应在独立候选上验收成功再发布。参考实现若产生非法实体，保留可复现案例并拒绝发布。批量加速、单点加速、完整造型和渲染三角化分别报告。独立曲面片的渲染耗时不能推算成带裁剪 B-rep 的整体加速比。

## 编译开关

- `--turbo_shape_solid=n` 关闭本模块。
- `--turbo_shape_threads=n` 强制串行，覆盖 Common 的并行选项。
- `--turbo_shape_threads=y --common_onetbb=n` 使用内核自带线程池。
- `--turbo_shape_threads=y --common_onetbb=y` 通过 [Common Threading](../../../../common/threading/parallel.h) 使用 oneTBB，可用 `--tbb_root` 选择安装位置。独立配置只编译 Common 的并行调用文件。完整应用构建共享 Common 库。

[回归测试](../../../../benchmark/turbo-shape/solid-test.cc) · [三方验证和实测](../../../../benchmark/turbo-shape/solid/README.md)

## 选择螺纹、底孔和切削截面

```cpp
#include <solid/threads/drill.h>
#include <solid/threads/fit.h>

namespace Thread = XOS::TS::Solid::Threads;

const auto m8 = Thread::Find("M8");
if (m8) {
    const auto drill = Thread::DefaultTapDrill(*m8);
    const auto groove = Thread::BasicGroove(*m8, Thread::Side::INTERNAL);
    if (drill && groove) {
        const auto [points, width] = groove->Section(groove->crest_);
        // M8 has a 6.8 mm default drill. Points are (radius, axial offset).
    }
}
```

`Thread::Fit(Thread::Item::ISO_METRIC_COARSE, 8., Thread::Side::INTERNAL)` 按公称大径选择规格。孔已经钻好时，可传入第四个参数 `Thread::FitRule::DRILL_ONLY` 按底孔直径匹配。英制系列的 `Designations` 保留表中的英寸，`Find` 和 `Fit` 的几何量使用毫米。圆牙 Knuckle 没有多边形刀具截面，`BasicGroove` 会返回空值。

## 按公差等级生成刀具截面

```cpp
#include <solid/threads/class-limits.h>

namespace Thread = XOS::TS::Solid::Threads;

if (auto t = Thread::Find("M8-6H")) {
    const Thread::Grade bore{t->class_, Thread::Side::INTERNAL};
    const auto sizes = Thread::LimitsFor(*t, bore);
    const auto range = Thread::TapDrillRange(*t, bore);
    const auto cutter = Thread::ModelledGroove(*t, bore);
    if (sizes && range && cutter) {
        const auto diameters = sizes->Published();
        const auto section = cutter->Section(cutter->crest_);
        // The M8-6H bore accepts minor diameters from 6.647 to 6.912 mm.
    }
}
```

`Thread::Grades(*t)` 按目录顺序列出可选等级。等级包含内外侧，`6H` 与 `6h` 不可混用。手动创建的 `Grade` 借用标签字符串，查询期间请保留字符串。`Find` 保存标注里的等级和旋向，`M8xPh2.5P1.25-6H-LH` 对应两头左旋。解析成功后仍需按目标面选择内外侧，并检查公差或刀具查询是否有值。

`native_` 使用标准原生单位。`Millimetres()` 将英寸乘 25.4 后保留精度，供刀具定位。`Published()` 将英制换算值按手册取四位小数，供底孔范围查询。已有极限数据的调用方仍可传入 `Limits`。锥管按量规检验，等级查询可能有底孔范围但无直径极限。上述接口不会切削实体。见[螺纹对照](../../../../benchmark/turbo-shape/solid/threads.md)。
