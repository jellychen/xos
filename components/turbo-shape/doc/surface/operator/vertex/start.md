# surface/operator/vertex 调用示例

[查阅本模块的函数](README.md)

在六面体的一个四角面上添加对角线，拒绝把同一个顶点连接到自身。

```cpp
#include <surface/embedded/shapes.h>
#include <surface/operator/vertex/op.h>
#include <surface/doctor/doctor.h>

using namespace XOS::TS;

/**
 * @brief 在六面体的一个四角面上添加对角线，拒绝把同一个顶点连接到自身。
 * @return 示例中的条件全部满足时返回 true。
 */
bool ExampleConnect() {
    using namespace Surface;
    auto          mesh = Shapes::Hexahedron();
    VertexOps::OP edit(mesh);
    const auto    original = mesh->MakeSnapshot();
    if (edit.Connect(Vertex(0), Vertex(0)).IsValid() || !mesh->SharesStateWith(*original)) {
        return false;
    }
    return edit.Connect(Vertex(0), Vertex(2)).IsValid() && mesh->FacesCount() == 7 &&
           Doctor::Inspect(*mesh).IsClean();
}
```
