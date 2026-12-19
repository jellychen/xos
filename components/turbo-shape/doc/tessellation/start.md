# tessellation 调用示例

[查阅本模块的函数](README.md)

将四角面输出为两组三角索引，输入位置缓冲区在调用期间保持有效。

```cpp
#include <tessellation/tess.h>

using namespace XOS::TS;

/**
 * @brief 将四角面输出为两组三角索引，输入位置缓冲区在调用期间保持有效。
 * @return 示例中的条件全部满足时返回 true。
 */
bool ExampleTriangles() {
    const float    xyz[]  = {0, 0, 0, 1, 0, 0, 1, 1, 0, 0, 1, 0};
    const unsigned face[] = {0, 1, 2, 3};
    Tess           tess(xyz);
    tess.Subdivision(face, 4, TriangulationMode::DIRECT);
    return tess.TrianglesCount() == 2 && tess.Triangles().size() == 2;
}
```
