# surface/picker 调用示例

[查阅本模块的函数](README.md)

从一个四角面的任意一条边选中完整的外边界，清空选区后确认网格未改变。

```cpp
#include <surface/embedded/shapes.h>
#include <surface/picker/edge-cyclic-selector.h>

using namespace XOS::TS;

/**
 * @brief 从一个四角面的任意一条边选中完整的外边界，清空选区后确认网格未改变。
 * @return 示例中的条件全部满足时返回 true。
 */
bool ExampleBoundarySelection() {
    using namespace Surface;
    auto               plane    = Shapes::Plane(1, 1);
    auto               snapshot = plane->MakeSnapshot();
    EdgeCyclicSelector picker(plane.get());
    if (!picker.Select(Edge(0)) || picker.Edges().size() != 4) {
        return false;
    }
    for (const auto edge : picker.Edges()) {
        if (!plane->IsBoundary(edge)) {
            return false;
        }
    }
    picker.Clear();
    return picker.Edges().empty() && plane->SharesStateWith(*snapshot);
}
```
