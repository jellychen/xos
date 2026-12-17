# 细分、折痕与 UV

[基础细分](subdivision.h)对应原内核的 parallel-subdivide。已有的平滑、线性和共面算子保留原入口。独立的 [WeightedSubdivision](../surface/operator/face/weighted-subdivision.h) 处理点、边和选面边界的半锐折痕。

## 选择输入与缓存方式

| 工作流 | 入口 | 纹理处理 |
| --- | --- | --- |
| 一次性计算 | `Parallel::Subdivision::CheckAndExec(desc, level)` | `desc.uv_` 可选，使用 `uv_.View()` 读取结果 |
| 连续拖动控制点 | `Parallel::SubdivisionConsecutiveness::BuildTopo` 后多次 `Exec` | 传入带 UV 的 Soup 或 `TopoInfo::uv_`。位置变化保留已计算的 UV。仅改纹理用 `SetUV`，传 `{}` 清除两层 |
| 多边形汤 | `SoupSubdivision::Perform`、`SoupSubdivisionSimpleCoplanar::Perform` | 三参调用读取已有两层。第四参显式指定本次的层，传 `{}` 只计算几何。允许原地细分 |
| 细分后渲染 | [SoupSubdivisionArena](../soup/renderable-processor/subdivision-arena.h) | `SetSoup` 后调用 `Subdivide` 和 `Tess`。读取 `Output()`、`TriangleIndices()` 和 `TriangleUV()`。新细分成功会使旧三角形缓存失效，失败保留上次结果 |
| 半边网格 | [SetSubdivisionUV](../surface/algorithms/subdivision-uv.h) 或 `SubdivisionOptions::uv_` | 传入的层覆盖对应列。未传入的已有层继续传播。支持命名 UV 和多层缝线 |

[SubdivisionUV](../base/math/subdivision-uv.h) 的两个 `span` 仅在调用中借用，可独立省略。顶点层每个活动顶点一个值。角点层按面环顺序排列，Surface 遍历 `Faces()` 再遍历 `Halfedges(face)`，对应 `ToVertex(h)`。输入必须有限，允许超出 0 到 1。空输入不会创建 UV 层。

插值在父面的参数域中进行。原角点保留，边中点权重各为 1/2，面中心对 n 个角点各取 1/n。三角面的中心就是重心。共用几何边的两侧按各自角点插值，跨缝不平均。平滑后的空间位置和参数域坐标可以不同。Surface 的 `v:tex`、`h:tex` 使用 `TexCoord`，`v:topo:uv`、`h:topo:uv` 以及命名的 `v:uv:<name>`、`h:uv:<name>` 使用 `glm::vec2`。

## 加权预览

```cpp
#include <surface/operator/face/weighted-subdivision.h>

using namespace XOS::TS;
using namespace XOS::TS::Surface;
using namespace XOS::TS::Surface::FaceOps;

std::shared_ptr<Mesh> PreviewWithUV(const Mesh& cage, std::span<const glm::vec2> corners,
                                    SubdivisionReport& report) {
    SubdivisionOptions options;
    options.levels_ = 2;
    options.boundary_ = SubdivisionBoundary::KEEP_CORNERS;
    options.uv_ = {.corners_ = corners};
    options.uv_layer_ = "light";
    return WeightedSubdivision::Preview(cage, options, &report);
}
```

`SetSharpness` 接受顶点或边选集。`SetRimSharpness` 只处理恰有一个选中邻面的边，含洞口。权重取 0 到 10，0 平滑，10 永久锐利，其余每级减一，小数部分控制过渡。规则参考 [OpenSubdiv 的折痕实现](https://github.com/PixarAnimationStudios/OpenSubdiv/blob/release/opensubdiv/sdc/crease.cpp)。开放边界可选平滑、固定单面角点或固定所有边界点。`require_closed_` 可要求封闭实体，`max_faces_` 限制输出面数。

预览独立于原网格。每级通过拓扑和几何检查才可进入下一级。`prevent_folds_` 默认开启，只在原始结果出现问题时让局部样点向线性细分位置退回，并重新检查。查看 `adjusted_levels_`、`adjusted_vertices_` 和 `max_displacement_` 可了解改动。需要精确保留原始加权坐标时设为 `false`，无法安全提交时返回空预览。`Apply` 一次性提交，失败保留原版本。需要回撤时在修改折痕前用 `MakeSnapshot()` 保存父版本，成功后重新取得属性句柄。

高层网格检查与[直接三角化](../tessellation/README.md)分别使用。后者可以输出自交面和退化面。
