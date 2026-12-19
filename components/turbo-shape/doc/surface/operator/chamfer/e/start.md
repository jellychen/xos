# surface/operator/chamfer/e 调用示例

[查阅本模块的函数](README.md)

只给直边的前半段做八段倒圆。另一半在原中点收口，原网格保持不变。

```cpp
#include <surface/embedded/shapes.h>
#include <surface/operator/edge/op.h>
#include <surface/operator/chamfer/e/op.h>
#include <surface/doctor/doctor.h>

#include <array>

using namespace XOS::TS;

/**
 * @brief 只给直边的前半段做八段倒圆。另一半在原中点收口，原网格保持不变。
 * @return 示例中的条件全部满足时返回 true。
 */
bool ExampleStoppedBevel() {
    using namespace Surface;
    auto       mesh = Shapes::Hexahedron();
    const auto end  = mesh->GetVertex(Edge(0), 0);
    auto       mid  = EdgeOps::OP(mesh).CenterSplit(Edge(0));
    if (!mid.IsValid()) {
        return false;
    }
    const std::array         edges{mesh->FindEdge(end, mid)};
    Chamfer::E::BevelOptions settings;
    settings.width_          = .15f;
    settings.segments_count_ = 8;
    auto result              = Chamfer::E::BevelEdges(mesh.get(), edges, &settings);
    return result && mesh->FacesCount() == 6 && result->FacesCount() == 15 &&
           Doctor::Inspect(*result).IsClean();
}
```
