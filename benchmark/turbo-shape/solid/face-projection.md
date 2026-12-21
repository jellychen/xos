# 实体面局部投影与参数方向

[接口清单](../solid-api.csv)增加三个部分对应项。两个最近点入口复用[同一求解器](../../../components/turbo-shape/solid/query/face-projection.cc)。查询不改变实体、拓扑或历史状态。

| SolidCore | C++ 用法 | 语义 |
| --- | --- | --- |
| Queries.face_surface_closest | `query.FaceSurfaceClosest(face, point, guess)` | 限制在参数框，返回 UV、位置、距离、步数和状态 |
| HeldBody.face_surface_points | `query.FaceSurfacePoints(face, points)` | 从框中心开始，每个输入保留一个可空结果，无法取得面时整个批次为空 |
| Queries.face_form_turns | `query.FaceFormTurns(face)` | 比较参数法线与解析标签的方向，不受壳的内外朝向影响 |

批量重复调用可用 `query.PrepareProjection(face)` 保留曲面与参数框。每个分块复用一个控制网工作区。中心起步共享初次求值和失败状态，显式起点按输入逐项计算。长度不匹配时保留调用方缓冲区。空批次合法。

## 参照范围

[SolidCore 的 nearest](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/solidcore/crates/solidcore-kernel/src/surface/face_evaluation.rs)明确标注这个接口没有直接对应的上游实现。它在参数框中执行最多 64 次牛顿迭代，距离 Hessian 非正定时使用高斯牛顿步。保留了原来的初值、截断和停止条件。[对照程序](../solid-closest-compare.cc)独立执行这套规则，每步直接调用 NVIDIA [SmBSplineSurface::Evaluate 和 EvaluatePoint](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/SmBSplineSurfaceNLib.cpp)。这项组合测试不包含全局 DropPoint。另由 [Rust 驱动](closest-reference.rs)直接调用原版 nearest、nearest_from_middle 与 form_turns。生产库不链接参照工程。

初测发现直接使用原始导数会漏掉零切向恢复。现在局部求解按 NVIDIA 上层求值顺序依次检查混合导数、同轴二阶导数和邻近参数。完全塌缩时报告求值失败。两条非零切向线性相关且无法求解时报告度量退化。原始导数接口保持原行为。

## 逐项对照

[生成器](face-projection.py)覆盖 17 类参数曲面，每张四次中心起步、四次显式起步。含双线性平面、薄面、鼓包、鞍面、折返、带权曲面、重节点、非均匀节点、平移参数域、双向圆柱、零切向和秩亏。参见[常规记录](results/release/closest-base.json)、[压力记录](results/release/closest-stress.json)和[复测命令](README.md)。

| 压力测试 | 实测 |
| --- | ---: |
| 曲面数与请求数 | 100,000 / 800,000 |
| 成功收敛 | 635,371 |
| 达到 64 步仍未收敛 | 70,517 |
| 求值失败 / 退化 | 47,056 / 47,056 |
| 与 NVIDIA 组合基准有差异的投影 | 0 |
| 与 SolidCore 原版状态不同 | 0 |
| 与 SolidCore 原版逐位不同 | 90,903 |
| 成功位置与 SolidCore 最大距离 | 3.681 × 10⁻¹³ 以内 |
| 独立平面解析检查 | 94,120 次，最大位置误差 3.555 × 10⁻¹⁵ 以内 |
| 正反圆柱方向检查 | 11,764 次，零差异 |

`projection_sha256` 比较投影状态、成功时的步数、UV、三维位置和距离，失败记录的其余字段置零。完整输出哈希另含标签方向，NVIDIA 驱动不输出方向。Rust 差异全部来自两种方向的圆柱面，保留 NVIDIA 结果。输出一致不能证明几何全局最优。

## 性能与回归

[串行计时](results/release/closest-timing.json)取常规记录后 1,024 张曲面的 8,192 个请求，共 11 轮。每面两组各四次请求，分别采用中心和指定初值。排除构造曲面、准备查询、标签判断和文件读写。C++ 中位数 13.275 毫秒，NVIDIA 组合基准 26.981 毫秒，速度比 2.03。原版组合基准按点独立调用，本地批量路径复用初值求值和工作区。该倍率仅适用于这组输入。

串行和 TBB 构建的压力报告逐字节一致。每张曲面的四次请求低于并行阈值，分块执行另由 4,097 点的实体测试验证。ASan 与 UBSan 运行实体回归和常规对照未报错。macOS leaks 对实体回归进程报告 0 字节泄漏，并提示受限进程的内存内容可见性有限。

## 限制

- [实体回归](../solid-patch-test.cc)用 4,097 个点检查批量顺序、独立起点、单点一致性、非有限输入、复用和解析残差。另验证缩放平面、带孔圆盖、内壁方向和查询生命周期。
- 实体入口受 `UVBounds` 限制。支持已有多边形平面、圆盖和完整自然参数域张量面。通用裁剪边界、独立混合面定义和未保留的解析标签仍需对照。平面拒绝超过点积舍入容差的斜轴。
- 投影允许落在裁剪孔内。位于屋顶下方的点从中心起步可停在比角点更远的驻点。不得把局部收敛用于证明全局距离、实体归属或水密性。
