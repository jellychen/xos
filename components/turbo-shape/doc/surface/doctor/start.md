# surface/doctor 调用示例

[查阅本模块的函数](README.md)

平面只有一个边界环。检查开口的半边数，并单独验证它没有自交。

```cpp
#include <surface/embedded/shapes.h>
#include <surface/doctor/doctor.h>

#include <vector>

using namespace XOS::TS;

/**
 * @brief 平面只有一个边界环。检查开口的半边数，并单独验证它没有自交。
 * @return 示例中的条件全部满足时返回 true。
 */
bool ExampleDiagnosis() {
    using namespace Surface;
    auto                  plane = Shapes::Plane(1, 2);
    std::vector<Halfedge> openings;
    return !Doctor::IsWatertight(*plane, &openings) && openings.size() == 8 &&
           Doctor::CheckSelfIntersections(*plane) == Doctor::IntersectionStatus::CLEAR &&
           Doctor::Inspect(*plane).IsCleanSurface();
}
```
