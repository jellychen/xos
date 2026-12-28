# 无端盖拉伸片体

[入口](../../../components/turbo-shape/solid/held/held-kernel.h) · [片体](../../../components/turbo-shape/solid/held/swept-sheet.h) · [构造](../../../components/turbo-shape/solid/held/swept-sheet.cc) · [渲染](../../../components/turbo-shape/solid/held/swept-mesh.cc) · [独立回归](../solid-swept-sheet-test.cc) · [对照程序](../solid-swept-sheet-compare.cc) · [对照脚本](swept-sheet.py)

## 调用

```cpp
#include <solid/solid.h>

using namespace XOS::TS::Solid;

std::optional<SweptSheet> Example() {
    const std::array chains{SketchChain{
        PlanarLine{glm::dvec2(0, 0), glm::dvec2(4, 0)},
        PlanarLine{glm::dvec2(4, 0), glm::dvec2(4, 2)}
    }};
    return HeldKernel::ExtrudeSheet({}, chains, -1., 3.);
}
```

`ExtrudeSheet` 将高度从小到大排列，沿草图法向构造侧壁。可混用线段、圆弧、有理二次曲线、三次曲线和借入 2 至 10 个控制点的 Bézier 段。返回值拥有全部曲面数据。用 `Faces()` 取有理张量面，用 `Sources()[i]` 回查第 i 面来自哪条链、哪个段。单段闭环分成两面，来源相同。

`Incidence()` 保留共边、环与方向，`VertexPoint`、`EdgeCurve` 按该表查询。开链生成一条自由边界环，闭链生成两条。多条分离的链产生多个壳，使用 `OpenFaceShells()` 逐壳查询。原库的 `IsSheet` 只接受单个片壳。拉伸不构造端盖，结果不能直接作为封闭实体。

`Triangulate(.01)` 在上下边界共用参数采样，以局部原点存放位置，保留逐面 UV、法线、三角形所属面和接缝焊接索引。误差预算包括端点合并、弦差与坐标打包。无法满足预算时返回失败，调用者可检查渲染结果再发布。

## 适用范围

- 每次 1 至 10,000 条链，每链 1 至 4,096 段。草图坐标系按 `SegCurve` 检查正交性，连接间隙至多 10⁻⁶。高度绝对值小于 10⁷，跨度至少 10⁻⁶。
- 在平面内按控制凸包、投影单调性与段间距检查相邻和非相邻曲线。先按范围的 1/1024 追踪，间隙不明确时以 1/65536 重试。未能排除重叠、折返、接触或自交时放弃整个候选。曲线拆分和追踪受 262,144 上限约束，渲染最多取 2²⁰ 对上下采样点。
- 按 [SMLib 固定版](smlib.md) 的 `SmPrimitiveCreation::CreateLinearSweep` 单次、无端盖、关闭连续性拆分的分支计算。直线走 `SmPlane` 的方向单位化、长度恢复及等参线端点计算。曲线按 `SmSurfOfExtrusion::MakeNurb` 的乘倒数、平移、乘回权重顺序生成两排控制点，V 跨度为行程，直线的 V 范围为 [0, 1]。
- 同一条链的相邻壁已知。等价位的端点按 `SmStitch` 对单位对角线的投影顺序选择，等于当前最大值时追加，其他相同投影插在原值前。这里只复核已知相邻关系的条带，通用缝合和沿轨迹扫掠另行验收。

## 直接对照

[常规集](results/release/swept-sheet.json)是[压力集](results/release/swept-sheet-stress.json)的前 4,608 组。固定种子 447092，六种带符号轴向坐标系，两类坐标分布。原库和串行、oneTBB 两种本地构建读取相同 binary64 记录，按原顺序比较成功状态、片体判定、面边点数量、控制网尺寸与加权四分量、有向环长度、边的首次编号、每次用边的起点。不对环做循环移位，不舍入，不对齐面序。计时不进入摘要。

| 轮廓 | 组数 | 侧壁 | 所测字段逐位相同的组数 |
| --- | ---: | ---: | ---: |
| 正交开链 | 16,667 | 58,358 | 16,667 |
| 闭合矩形 | 16,667 | 66,668 | 16,667 |
| 斜线 | 16,667 | 58,493 | 16,667 |
| 有理二次 | 16,667 | 58,045 | 16,667 |
| 三次 | 16,666 | 58,333 | 16,666 |
| 混合 | 16,666 | 58,445 | 16,666 |
| 合计 | 100,000 | 358,342 | 100,000 |

[额外反例](results/release/swept-sheet-contacts.json)保存输入和双方完整输出。这些差异使接口整体归入「存在差异」。

1. 相交、原路折返、端点落在另一条边上、链内穿插共 4 例。原库均成功且报告片体，本地检查出几何接触并拒绝。
2. 圆心 (1, 2)、半径 3、高度 4 的整圆。原库为 1 面 3 边 2 点，环内两次使用同一条缝。本地拆成 2 面 6 边 4 点，两个面共享两条不同的母线。两块 5×2 控制网与原 9×2 控制网对应列的最大加权分量差为 8.88×10⁻¹⁶。

此对照未逐项比对节点、UV 裁剪曲线、容差、所有拒绝分支或任意倾斜坐标系。独立测试在两种构建各跑 10 万组倾斜草图，检查几何、面积、共边端点、边界环、三角形绕序、法线与焊接。固定用例还检查整圆、多壳、输入释放与非法轮廓。串行 ASan/UBSan 复验 2,048 组并重放常规集，macOS leaks 在 2,048 组测试进程中报告 0 字节泄漏。

## 耗时

[常规集逐次耗时中位数](results/release/swept-sheet-timing.json)，单位为微秒。原始文件每组依次为本地串行和原库的纳秒数。本地包含草图放置与安全检查，原库在计时前准备母线并使用通用缝合。两边工作范围不同，不能据此推算整体提速倍数。

| 轮廓 | 本地串行 | SMLib |
| --- | ---: | ---: |
| 正交开链 | 2.459 | 54.813 |
| 闭合矩形 | 2.541 | 62.625 |
| 斜线 | 2.458 | 55.251 |
| 有理二次 | 8.104 | 585.625 |
| 三次 | 15.875 | 569.334 |
| 混合 | 8.542 | 417.416 |

## 复验

按[独立构建说明](README.md)准备两个构建及原库。在本目录执行，`SERIAL` 和 `TBB` 指向可执行文件目录，`NV` 指向固定版 SMLib 目录，`SMLIB` 指向参考静态库。

```sh
xcrun clang++ -std=c++20 -O3 -DNDEBUG -ffp-contract=off -DTS_REFERENCE_SMLIB \
    -isystem "$NV/inc" ../solid-swept-sheet-compare.cc "$SMLIB" -o "$TMPDIR/reference-swept"
"$SERIAL/ts-solid-swept-sheet-test" 100000
"$TBB/ts-solid-swept-sheet-test" 100000
python3 -B swept-sheet.py "$SERIAL/ts-solid-swept-sheet-compare" "$TMPDIR/reference-swept" \
    "$TMPDIR/swept-sheet.json" --other-native "$TBB/ts-solid-swept-sheet-compare" \
    --contacts "$TMPDIR/swept-sheet-contacts.json" --timing "$TMPDIR/swept-sheet-timing.json"
python3 -B swept-sheet.py "$SERIAL/ts-solid-swept-sheet-compare" "$TMPDIR/reference-swept" \
    "$TMPDIR/swept-sheet-stress.json" --other-native "$TBB/ts-solid-swept-sheet-compare" \
    --count 100000
```
