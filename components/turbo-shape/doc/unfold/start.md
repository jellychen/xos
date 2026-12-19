# unfold 调用示例

[查阅本模块的函数](README.md)

把一张四角面展开到一张 UV 图。四个输出数组在写回前一直有效。

```cpp
#include <unfold/uv.h>

#include <cmath>

using namespace XOS::TS;

/**
 * @brief 把一张四角面展开到一张 UV 图。四个输出数组在写回前一直有效。
 * @return 示例中的条件全部满足时返回 true。
 */
bool ExampleChart() {
    UV          solver;
    UV::KEY     vertices[]      = {0, 1, 2, 3};
    const float positions[4][3] = {
        {0, 0, 0},
        {1, 0, 0},
        {1, 1, 0},
        {0, 1, 0}
    };
    const float* xyz[] = {positions[0], positions[1], positions[2], positions[3]};
    float        chart[4][2]{};
    float*       uv[] = {chart[0], chart[1], chart[2], chart[3]};
    solver.GeoBegin();
    solver.GeoAddFace(0, 4, vertices, xyz, uv);
    solver.GeoEnd();
    if (!solver.TrySolve()) {
        return false;
    }
    solver.Flush();
    return solver.ChartCount() == 1 && solver.FailedCount() == 0 &&
           std::hypot(chart[0][0] - chart[1][0], chart[0][1] - chart[1][1]) > 0;
}
```
