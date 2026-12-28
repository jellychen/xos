# 无端盖路径扫掠

[接口](../../../components/turbo-shape/solid/held/held-kernel.h) · [路径检查](../../../components/turbo-shape/solid/held/sheet-route.cc) · [局部坐标架](../../../components/turbo-shape/solid/held/sheet-rail.cc) · [片体拓扑](../../../components/turbo-shape/solid/held/path-sheet.cc) · [三角化](../../../components/turbo-shape/solid/held/path-mesh.cc) · [控制网](../../../components/turbo-shape/solid/surface/translation-net.cc)

## 沿折线生成管壁

```cpp
#include <solid/solid.h>

#include <array>
#include <numbers>

using namespace XOS::TS::Solid;

RenderMesh TubeWall() {
    const std::array chains{SketchChain{
        CircularArc{glm::dvec2(0.), .6, 0., 2. * std::numbers::pi}
    }};
    const std::array points{
        glm::dvec3(0.), glm::dvec3(0., 0., 5.),
        glm::dvec3(6., 0., 5.), glm::dvec3(6., 7., 5.)
    };
    const std::array path{PointPiece{points}};
    const auto sheet = HeldKernel::SweepSheet({}, chains, path);
    return sheet ? sheet->Triangulate(.005) : RenderMesh{};
}
```

示例生成两端开口的管壁。沿路径前进时，在两个转角处分别用角平分面衔接相邻直段。渲染前检查网格是否成功，世界坐标等于 `origin_` 加局部位置。接缝两侧有各自的法线和 UV，`weld_` 提供公共顶点编号。

- 默认 `SweepFrame::FOLLOW` 处理直线路径和多段直线斜接。多段时首段须垂直于草图，起点须在草图平面上。路径对应 U，轮廓对应 V。
- `SweepFrame::TRANSLATE` 沿直线或夹持的正权有理曲线平移，保持草图朝向。轮廓对应 U，路径对应 V。路径位移从初始位置算起，轮廓保持原来的起点。各段沿草图法线的投影须能证明严格同向前进。
- 路径可以是 `std::span<const Curve>` 或 `std::span<const PointPiece>`。后者通过 `PathCurves` 生成直线、向心插值曲线或反向遍历已有曲线。对插值路径请显式指定平移模式。
- `PathInU()` 标识路径方向。`PathSpan(f)` 返回第 f 张面的路径段索引。`Sources()[f]` 返回草图链和首个来源段。连续同向且严格共线的直段合成一个带内部节点的面，后续段的参数从上一个端点继续。单段闭环拆为两段以避免同面重复边，两侧都指回原段。用 `Faces()[f].ControlNet()->basis_` 读取实际节点区间，渲染 UV 在各自的面内归一化。
- 底层 `Surface::TranslateNurbs(profile, path)` 的结果是 `P(u) + Q(v)`。`SweepSurface(profile, path)` 则把路径首点作为零位移。底层可返回退化控制网，建模入口 `SweepSheet` 会先检查轮廓和路径，再在独立候选上核对角点、共享边、边界和环。

## 对照范围

参考版本为 [NVIDIA USD BRep 3fd5b954](https://github.com/NVIDIA-Omniverse/usd-brep/tree/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib)。原库只链接到独立对照程序。两端读取相同的二进制双精度位模式。底层记录保留完整节点向量和齐次控制点，片体记录进一步包含拓扑和面环起点顺序。差异保留输入和两套原始记录，全部输入输出流另存 SHA-256 摘要。

[平移控制网](results/release/translation.json)直接调用 `SmBSplineSurface::CreateSweepSurface` 的平移分支。覆盖多项式、单边带权、双边带权、大偏移和静止路径，包含 16 次、33 个控制点的跨分块轮廓。100,000 组全部成功，7,656,433 个齐次控制点及次数、节点和返回状态在两种构建中均与原库逐位一致。

[片体对照](results/release/path-sheet.json)直接调用 `SmPrimitiveCreation::CreateCurveSweep`，开启 `bMoveToProfile`，关闭端盖。选取六个带符号坐标平面、正反路径、折线和闭环轮廓、有理二次与三次轮廓。比较曲面次数、节点重复度、面边点数、环内共边编号和有向起点。两种本地构建和 `PointPiece` 显式曲线入口重放同一批输入。原版状态字段记录调用成败和结果是否为空，未区分原库内部错误码。

| 模式 | 组数 | 完全逐位一致 | 仅在 10⁻¹² 内一致 | 最大控制点分量差 | 最大顶点分量差 |
| --- | ---: | ---: | ---: | ---: | ---: |
| 平移 | 50,400 | 48,905 | 1,495 | 7.11×10⁻¹⁵ | 3.55×10⁻¹⁵ |
| 直线跟随 | 50,400 | 48,353 | 2,047 | 3.55×10⁻¹⁵ | 3.55×10⁻¹⁵ |

常规样本共 181,440 张面，全部次数、节点及有向边环一致。3,542 组未逐位一致的记录中，1,120 组仅有正负零差别，另有 2,422 组有非零数值误差。含权轮廓需要先按原库顺序读取笛卡尔点、还原齐次点，直线跟随仍要按 `N_CreateBVectors` 分别计算两端的坐标架。原库在曲面生成之前先组装复合曲线，在生成之后按连续性拆面。本地对支持的轮廓预先统一次数和节点域，保留直线的共线段。任意混合曲线在原版中的合并、拆分和数值舍入仍需继续对照。

[共线长链](results/release/path-runs.json)另测 20,160 组，每个轮廓含 1 至 3 组同向直线，每组 2 至 7 条边，覆盖反向遍历、斜向和平行法线的两种路径。19,880 组逐位相同，其余 280 组仅有正零和负零的位模式不同，最大坐标差为零。保留中间节点和后续拐点的原始来源编号。

另列 12 个探针，未计入上表。

- 同向共线、两种混合次数轮廓、两种端点带权轨迹共 5 组逐位一致。
- 自交、折返重叠、端点落在非邻接边内部共 3 组，原库产生面，本地拒绝发布。沿轮廓方向扫掠和静止路径共 2 组，原库报告成功但无面，本地返回失败。
- 折返曲线和平滑曲线跟随共 2 组，原库可产生面，本地还不能处理。前者不能用平面单调性证明分离，后者缺少原库的自适应取样、转动坐标架和截面插值。两组均保留原库输出。

折线斜接参考 [SolidCraft 2e34587e](https://github.com/tangency-labs/solidcraft/tree/2e34587e1c246dbce92b509ae07a7022344798c8/crates/kernel-solidcore/src)。这部分仅有独立几何验证。非相邻段包围盒无法分离时保守拒绝，可能拒绝可行形状。尚未覆盖闭合路径、指定方向、扭转、缩放、多导轨和完整持有对象历史。以上数值不能外推到这些情况。

## 独立检查与性能

[测试程序](../solid-path-sheet-test.cc)与[公共拓扑检查](../solid-wall-check.h)同时检查共享边反向使用、角点、焊接位置、单个顶点扇区、简单边界环、UV 回代、三角形绕序和单位法线。固定用例另查三维连续折角、圆管面积、混合开闭链、反向插值路径、65 列控制网和每个取消点的输入稳定性。串行和 oneTBB 构建分别完成相同的 100,000 组随机用例。地址与未定义行为检查覆盖 2,048 组，macOS leaks 分别检查两种构建各 1,000 组，均报告 0 字节泄漏。上方示例实际生成 768 个三角形，报告偏差约 0.000569。

两种构建各运行 21 项回归。此前的 100,000 组拉伸片体、100,000 组旋转控制网和 100,440 组旋转片体对照报告逐字节未变。回归程序仍报告历史问题，包括张量面接缝导数 13/1,632 次超阈值、短区间 34/48 次超阈值，圆的距离与坐标架分别有 231/257 和 205/257 次超阈值，以及 1,024 个屋面控制网中 126 个未通过解析检查。

| 调用 | 计时样本 | 串行构建中位数 | oneTBB 构建中位数 | SMLib 中位数 |
| --- | ---: | ---: | ---: | ---: |
| [平移控制网](results/release/translation-time.json) | 100,000 | 625 ns | 500 ns | 1,583 ns |
| [平移片体](results/release/path-sheet-time.json) | 48,905 | 5,458 ns | 5,542 ns | 177,500 ns |
| [直线跟随片体](results/release/path-sheet-time.json) | 48,353 | 5,584 ns | 5,791 ns | 114,334 ns |

计时排除了输入生成、输出序列化和渲染。片体只统计整个记录逐位一致的成功调用。原库还会执行通用复合曲线、拆面及缝合处理，两个入口的工作量有差别。单次构造均在调用线程完成，不能把两种构建之间的差距归因于多线程。平移控制网的原库耗时中位数分别为本地的 2.53 倍和 3.17 倍，尚未达到 10 倍目标。计时期间还有其他测试运行，保留本次原始读数。

## 复验

按[独立构建说明](README.md)准备串行和 oneTBB 目标，在本文所在目录执行下列命令。`NV` 指向参考源码的 SMLib 目录，`SMLIB` 指向对应的静态库。

```sh
xcrun clang++ -std=c++20 -O3 -DNDEBUG -ffp-contract=off -DTS_REFERENCE_SMLIB \
    -isystem "$NV/inc" ../solid-revolution-compare.cc "$SMLIB" -o "$TMPDIR/reference-net"
xcrun clang++ -std=c++20 -O3 -DNDEBUG -ffp-contract=off -DTS_REFERENCE_SMLIB \
    -isystem "$NV/inc" ../solid-swept-sheet-compare.cc "$SMLIB" -o "$TMPDIR/reference-wall"
python3 -B translation.py "$SERIAL/ts-solid-revolution-compare" "$TBB/ts-solid-revolution-compare" \
    "$TMPDIR/reference-net" "$TMPDIR/translation.json" --timing "$TMPDIR/translation-time.json"
python3 -B path-sheet.py "$SERIAL/ts-solid-swept-sheet-compare" "$TBB/ts-solid-swept-sheet-compare" \
    "$TMPDIR/reference-wall" "$TMPDIR/path-sheet.json" --timing "$TMPDIR/path-sheet-time.json"
python3 -B path-sheet.py "$SERIAL/ts-solid-swept-sheet-compare" "$TBB/ts-solid-swept-sheet-compare" \
    "$TMPDIR/reference-wall" "$TMPDIR/path-runs.json" --runs --count 10080
"$SERIAL/ts-solid-path-sheet-test" 100000
"$TBB/ts-solid-path-sheet-test" 100000
```
