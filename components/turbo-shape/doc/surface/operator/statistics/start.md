# surface/operator/statistics 调用示例

[查阅本模块的函数](README.md)

统计六面体的有效元素与开口，核对欧拉特征数。欧拉特征数不能代替自交检查。

```cpp
#include <surface/embedded/shapes.h>
#include <surface/operator/statistics/op.h>

using namespace XOS::TS;

/**
 * @brief 统计六面体的有效元素与开口，核对欧拉特征数。欧拉特征数不能代替自交检查。
 * @return 示例中的条件全部满足时返回 true。
 */
bool ExampleEuler() {
    using namespace Surface;
    auto              box = Shapes::Hexahedron();
    StatisticsOps::OP stats(box);
    const auto        vertices = stats.CountOfVertices();
    const auto        faces    = stats.CountOfFaces();
    const auto        edges    = stats.CountOfEdges();
    return vertices == 8 && faces == 6 && edges == 12 && vertices + faces == edges + 2 &&
           stats.Holes().empty();
}
```
