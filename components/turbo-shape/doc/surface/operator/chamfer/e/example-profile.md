# surface/operator/chamfer/e 调用示例

[查阅本模块的函数](README.md)

给立方体的一条边做八段圆弧倒圆，设置材质并保留原始网格。

```cpp
#include <surface/operator/chamfer/e/op.h>
#include <surface/embedded/shapes.h>
#include <surface/doctor/doctor.h>
#include <array>

using namespace XOS::TS;

/**
 * @brief 给立方体的一条边做八段圆弧倒圆，设置材质并保留原始网格。
 * @return 示例中的条件全部满足时返回 true。
 */
bool ExampleRoundEdge() {
    using namespace Surface;
    auto             mesh   = Shapes::Hexahedron();
    const auto       before = mesh->MakeSnapshot();
    const std::array edges{Edge(0)};
    auto             style = Chamfer::E::BevelOptions::Blender(.125f, 8);
    style.measure_         = Chamfer::E::BevelMeasure::OFFSET;
    style.material_        = 3;
    style.mark_sharp_      = true;
    auto out               = Chamfer::E::BevelEdges(mesh.get(), edges, &style);
    return out && mesh->SharesStateWith(*before) && out->FacesCount() == 14 &&
           Doctor::Inspect(*out).IsClean();
}
```
