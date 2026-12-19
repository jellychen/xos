# 连续拖动和独立诊断

[算子目录](README.md) · [Doctor](../doctor/README.md) · [限量快照和回滚](../example-history.md)

在一次拖动中保留起点快照，验证顶点重合时半边连接不变，由调用者决定何时检查几何、恢复起点或保留结果。

```cpp
#include <surface/doctor/doctor.h>
#include <surface/embedded/shapes.h>
#include <surface/operator/face/op.h>
#include <surface/operator/face/op-extrude-context.h>
#include <surface/operator/vertex/op.h>
#include <surface/operator/vertex/op-expand-and-shrink-context.h>

#include <memory>

using namespace XOS::TS;

/**
 * @brief Verifies a collapsed frame, a recovered frame and caller-controlled undo.
 * @return True when the mesh preserves its connectivity and the saved state remains intact.
 */
bool ExampleDragDiagnosis() {
    using namespace Surface;

    auto       mesh  = Shapes::Hexahedron();
    const auto start = mesh->MakeSnapshot();
    const auto point = ToGLM(start->GetPosition(Vertex(0)));
    auto       drag  = std::make_shared<VertexOps::OPExpandAndShrinkContext>(mesh);
    if (!VertexOps::OP(mesh).ExpandAndShrink(glm::vec3(0), drag, false)) {
        return false;
    }

    /*
     * Offset -1 brings every vertex to the pivot. The frame is still
     * editable because none of the handles or incidence records changed.
     */
    drag->SetOffset(-1.f);
    if (drag->Offset() != -1.f || !mesh->IsManifoldTopology(true) ||
        Doctor::Inspect(*mesh).degenerate_edges_.size() != mesh->EdgesCount()) {
        return false;
    }

    drag->SetOffset(.25f);
    if (drag->Offset() != .25f || !Doctor::Inspect(*mesh).IsClean() ||
        ToGLM(start->GetPosition(Vertex(0))) != point) {
        return false;
    }
    *mesh = *start;
    if (!mesh->SharesStateWith(*start) || ToGLM(mesh->GetPosition(Vertex(0))) != point) {
        return false;
    }
    drag.reset();

    /*
     * Build the walls once, drag twice, then cancel by restoring the caller's version.
     */
    const Face face(0);
    auto       tool = std::make_shared<FaceOps::OPExtrudeContext>(mesh);
    if (!FaceOps::OP(mesh).Extrude(&face, 1, tool) ||
        mesh->FacesCount() != start->FacesCount() + 4 || !mesh->IsManifoldTopology(true) ||
        !tool->SetOffset(.125f) || !tool->SetOffset(.25f)) {
        return false;
    }
    tool.reset();
    *mesh = *start;
    return mesh->SharesStateWith(*start);
}
```

`SetOffset` 的参数表示相对起点的绝对偏移。连续传入同一个值不会累积位移。示例调用两次 Doctor，用来展示两帧的几何差异。交互应用可以只在结束拖动或准备打印时调用 Doctor。

`IsManifoldTopology(true)` 检查闭合的半边连接关系。它允许不同顶点处在同一位置。需要检查接触、退化或壳方向时，使用 `Doctor::Inspect`。可通过 `intersections_` 查看分组的自交面，`degenerate_edges_` 和 `degenerate_faces_` 分别记录退化边和退化面。

使用 `WeightedSubdivision` 时，默认关闭几何诊断和防翻折。需要独立的几何验收时可以显式设置 `inspect_geometry_`。已有的 `Mesh::TryCommit` 保留严格验收语义。

局部编辑接收流形输入。点、边、面的连接变化由当前选区及相邻半边决定。环切沿条带分边和连弦，挤出与内插根据选区边界建立侧壁。单边折叠根据两个端点的邻接关系、边界和保留面环决定能否合并。成功返回只表示操作完成，自交、翻面和退化可在需要时交由 Doctor 独立诊断。

[逐入口测试](../../../../../benchmark/turbo-shape/surface-operator-report/direct-edits/README.md)分开记录调用耗时和诊断。全网平滑、细分、参数化和法线缓存更新仍会访问求值所需的数据。桥接时显式要求整个结果闭合也会查看其他边界。

## 挤出、内插和拉边

`Extrude(faces, count, context)` 和 `Inset(faces, count, false, context)` 按共边连通分区，保留选区内部边。外轮廓和孔边每条边各生成一面四边形侧壁。共用单个顶点的面分别处理，重复面只计一次。整片开口组件挤出时保留反向底面。内插以相邻轮廓边在各自面内的向内方向计算厚度，共线边中间点不沿斜向内部边滑动。

挤出调用 `SetOffset(height, true)` 时每个区域沿自己的公共法线移动，传入 `false` 时使用局部顶点法线。逐面编辑可显式选择 `ExtrudeSeparately` 和 `Inset(faces, count, true, context)`。开启镜像的控制网格使用 `MirrorEditor` 的区域接口，让对称缝保留共用点。

`Extrude`、`Inset` 和 `PullOut` 在创建工具时就连接侧壁。第一次移动前，侧壁两端的顶点可能重合，半边已连接。连续拖动只需保存同一个上下文并更新位移。传入零位移会被拒绝，取消时由调用者恢复开始前的版本。

坐标更新不会覆盖期间独立修改的属性。替换网格、撤销或改变拓扑后应丢弃旧上下文，即使新旧顶点槽位数量相同也要重新选取。拖动只检查槽位数量等局部条件，无法识别所有等长的版本替换。

[选区与 Blender 逐面对照](../../../../../benchmark/turbo-shape/interactive-report/README.md)和[首次操作与连续拖动实测](../../../../../benchmark/turbo-shape/interactive-report/offsets.md)分开记录建壁到首次位移和复用同一个工具更新位置的耗时。
