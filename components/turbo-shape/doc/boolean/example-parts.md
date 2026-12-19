# boolean 调用示例

[查阅本模块的函数](README.md)

计算相交立方体的异或。交线两侧的材料分别保留，避免在一条边上拼接四个面。

```cpp
#include <boolean/csg.h>
#include <boolean/csg-polygon.h>
#include <convert/surface-mesh.h>
#include <convert/csg-polygon.h>
#include <surface/embedded/shapes.h>
#include <surface/doctor/doctor.h>
#include <vector>

using namespace XOS::TS;

/**
 * @brief 计算相交立方体的异或。交线两侧的材料分别保留，避免在一条边上拼接四个面。
 * @return 示例中的条件全部满足时返回 true。
 */
bool ExampleBooleanParts() {
    auto      mesh = Surface::Shapes::Hexahedron();
    auto      a    = Convert::SurfaceMesh::ToCsgPolygon(mesh.get());
    auto      b    = Convert::SurfaceMesh::ToCsgPolygon(mesh.get());
    glm::mat4 shift(1);
    shift[3] = glm::vec4(.5f, .5f, .5f, 1);
    std::vector<CsgPolygon> parts;
    if (!a || !b || !b->SetTransform(shift) || !ComputeParts(*a, *b, parts, Boolean::XOR) ||
        parts.size() != 2) {
        return false;
    }
    for (const auto& part : parts) {
        auto shell = Convert::PolygonConversion::ToMesh(&part);
        if (!shell || !Surface::Doctor::Inspect(*shell).IsClean()) {
            return false;
        }
    }
    return true;
}
```
