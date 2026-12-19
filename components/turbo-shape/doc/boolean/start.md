# boolean 调用示例

[查阅本模块的函数](README.md)

将第二个六面体沿三个方向平移，计算交集并转回半边网格检查。

```cpp
#include <boolean/csg.h>
#include <boolean/csg-polygon.h>
#include <convert/surface-mesh.h>
#include <convert/csg-polygon.h>
#include <surface/embedded/shapes.h>
#include <surface/doctor/doctor.h>

using namespace XOS::TS;

/**
 * @brief 将第二个六面体沿三个方向平移，计算交集并转回半边网格检查。
 * @return 示例中的条件全部满足时返回 true。
 */
bool ExampleIntersection() {
    auto      mesh = Surface::Shapes::Hexahedron();
    auto      a    = Convert::SurfaceMesh::ToCsgPolygon(mesh.get());
    auto      b    = Convert::SurfaceMesh::ToCsgPolygon(mesh.get());
    glm::mat4 shift(1.f);
    shift[3] = glm::vec4(.1f, .2f, .3f, 1.f);
    CsgPolygon common;
    if (!a || !b || !b->SetTransform(shift) ||
        !Compute(a.get(), b.get(), &common, Boolean::INTERSECTION) || common.Empty()) {
        return false;
    }
    auto result = Convert::PolygonConversion::ToMesh(&common);
    return result && Surface::Doctor::Inspect(*result).IsClean();
}
```
