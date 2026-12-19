# base/graph 调用示例

[查阅本模块的函数](README.md)

给两条路径分别设置容量。检查最大流及每条路径上实际分配的流量。

```cpp
#include <base/graph/maximum-flow.h>

using namespace XOS::TS;

/**
 * @brief 给两条路径分别设置容量。检查最大流及每条路径上实际分配的流量。
 * @return 示例中的条件全部满足时返回 true。
 */
bool ExampleRoute() {
    Base::MaximumFlow graph;
    graph.Reset(4);
    graph.AddArc(0, 1, 5, 0);
    graph.AddArc(1, 3, 2, 0);
    graph.AddArc(0, 2, 4, 0);
    graph.AddArc(2, 3, 6, 0);
    return graph.Compute() == 6 && graph.Flow(0) == 2 && graph.Flow(1) == 2 && graph.Flow(2) == 4 &&
           graph.Flow(3) == 4;
}
```
