# tris 调用示例

[查阅本模块的函数](README.md)

构建开口三角面。分别检查允许边界和要求闭合时的判断结果。

```cpp
#include <tris/tris-builder.h>
#include <tris/manifold.h>

using namespace XOS::TS;

/**
 * @brief 构建开口三角面。分别检查允许边界和要求闭合时的判断结果。
 * @return 示例中的条件全部满足时返回 true。
 */
bool ExampleTriangle() {
    TrisBuilder builder;
    builder.AddVertex(0, 0, 0);
    builder.AddVertex(1, 0, 0);
    builder.AddVertex(0, 1, 0);
    builder.AddFace(0, 1, 2);
    auto mesh = builder.Commit();
    if (!mesh) {
        return false;
    }
    auto report = TrisManifold::Inspect(*mesh);
    return report.IsManifold() && !report.IsManifold(true) && report.boundary_edges_.size() == 3;
}
```
