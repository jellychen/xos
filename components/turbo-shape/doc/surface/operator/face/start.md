# surface/operator/face 调用示例

[查阅本模块的函数](README.md)

沿过原点的 X 法向平面切割，保留正侧并封口。再次沿原平面切割应报告没有变化。

```cpp
#include <surface/embedded/shapes.h>
#include <surface/operator/face/knife.h>
#include <surface/doctor/doctor.h>

using namespace XOS::TS;

/**
 * @brief 沿过原点的 X 法向平面切割，保留正侧并封口。再次沿原平面切割应报告没有变化。
 * @return 示例中的条件全部满足时返回 true。
 */
bool ExampleSection() {
    using namespace Surface;
    using namespace Surface::FaceOps;
    auto             mesh = Shapes::Hexahedron();
    const glm::dvec3 center(0), normal(1, 0, 0);
    const auto       first  = Knife::CutPlane(*mesh, center, normal, KnifeSide::POSITIVE);
    const auto       second = Knife::CutPlane(*mesh, center, normal, KnifeSide::POSITIVE);
    return first == PlaneCutStatus::CUT && second == PlaneCutStatus::UNCHANGED &&
           Doctor::Inspect(*mesh).IsClean();
}
```
