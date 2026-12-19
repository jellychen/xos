# surface/operator/edge 调用示例

[查阅本模块的函数](README.md)

拆开一条边，确认原始版本中只有 8 个顶点，拆分后仍为闭合体。

```cpp
#include <surface/embedded/shapes.h>
#include <surface/operator/edge/op.h>
#include <surface/doctor/doctor.h>

using namespace XOS::TS;

/**
 * @brief 拆开一条边，确认原始版本中只有 8 个顶点，拆分后仍为闭合体。
 * @return 示例中的条件全部满足时返回 true。
 */
bool ExampleMidpoint() {
    using namespace Surface;
    auto mesh   = Shapes::Hexahedron();
    auto before = mesh->MakeSnapshot();
    auto middle = EdgeOps::OP(mesh).CenterSplit(Edge(0));
    return middle.IsValid() && before->VerticesCount() == 8 && mesh->VerticesCount() == 9 &&
           Doctor::Inspect(*mesh).IsClean();
}
```
