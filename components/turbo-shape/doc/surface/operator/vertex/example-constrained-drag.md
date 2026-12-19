# surface/operator/vertex 调用示例

[查阅本模块的函数](README.md)

保留选区并连续拖动到同一点，验证两个顶点仍各自保留连接，已保存的中间帧和撤销后的原网格均不受影响。

```cpp
#include <surface/operator/vertex/op.h>
#include <surface/operator/vertex/op-expand-and-shrink-context.h>
#include <surface/embedded/shapes.h>
#include <array>

using namespace XOS::TS;

/**
 * @brief Moves selected vertices together without merging their handles.
 * @return True when the retained frame and the restored mesh remain independent.
 */
bool ExampleConstrainedDrag() {
    using namespace Surface;
    auto             mesh     = Shapes::Hexahedron();
    const auto       original = mesh->MakeSnapshot();
    auto             drag     = std::make_shared<VertexOps::OPExpandAndShrinkContext>(mesh);
    const std::array vertices{Vertex(0), Vertex(1)};
    if (!VertexOps::OP(mesh).ExpandAndShrink(vertices.data(), vertices.size(), drag)) {
        return false;
    }
    drag->SetOffset(.125f);
    drag->SetOffset(.25f);
    const auto live = mesh->MakeSnapshot();
    drag->SetOffset(1.f);
    if (drag->Offset() != 1.f || mesh->GetPosition(vertices[0]) != mesh->GetPosition(vertices[1]) ||
        live->GetPosition(vertices[0]) == live->GetPosition(vertices[1]) ||
        mesh->VerticesCount() != original->VerticesCount() || !mesh->IsManifoldTopology(true)) {
        return false;
    }
    *mesh = *original;
    drag->SetOffset(.5f);
    return mesh->SharesStateWith(*original) && drag->Offset() == 1.f;
}
```
