# surface/embedded 调用示例

[查阅本模块的函数](README.md)

构造正二十面体，检查顶点数、边数、面数及封闭实体的几何质量。

```cpp
#include <surface/embedded/shapes.h>
#include <surface/doctor/doctor.h>

using namespace XOS::TS;

/**
 * @brief 构造正二十面体，检查顶点数、边数、面数及封闭实体的几何质量。
 * @return 示例中的条件全部满足时返回 true。
 */
bool ExampleSolid() {
    using namespace Surface;
    const auto mesh = Shapes::Icosahedron();
    return mesh && mesh->VerticesCount() == 12 && mesh->EdgesCount() == 30 &&
           mesh->FacesCount() == 20 && Doctor::Inspect(*mesh).IsClean();
}
```
