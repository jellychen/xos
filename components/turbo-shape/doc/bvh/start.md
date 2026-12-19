# bvh 调用示例

[查阅本模块的函数](README.md)

用四个不共面的点构造凸包。结果包含四个外表面三角形。

```cpp
#include <bvh/convex-hull.h>

using namespace XOS::TS;

/**
 * @brief 用四个不共面的点构造凸包。结果包含四个外表面三角形。
 * @return 示例中的条件全部满足时返回 true。
 */
bool ExampleHull() {
    ConvexHull hull;
    hull.AddPoint(0, 0, 0);
    hull.AddPoint(1, 0, 0);
    hull.AddPoint(0, 1, 0);
    hull.AddPoint(0, 0, 1);
    hull.AddPoint(.1f, .1f, .1f);
    return hull.Calc() && hull.Vertices().size() == 4 && hull.Faces().size() == 4;
}
```
