# surface/boolean 调用示例

[查阅本模块的函数](README.md)

先计算差集预览，读取接缝选区。确认原网格未改后再应用。

```cpp
#include <surface/embedded/shapes.h>
#include <surface/boolean/boolean-generator.h>
#include <surface/doctor/doctor.h>

using namespace XOS::TS;

/**
 * @brief 先计算差集预览，读取接缝选区。确认原网格未改后再应用。
 * @return 示例中的条件全部满足时返回 true。
 */
bool ExampleBooleanPreview() {
    using namespace Surface;
    auto mesh   = Shapes::Hexahedron();
    auto cutter = Shapes::Hexahedron();
    for (auto v : cutter->Vertices()) {
        cutter->SetPosition(v, cutter->GetPosition(v) + Point(.1f, .2f, .3f));
    }
    auto             original = mesh->MakeSnapshot();
    BooleanGenerator operations;
    operations.Append(cutter, Boolean::A_NOT_B);
    BooleanMap map;
    auto       preview = operations.Preview(*mesh, &map);
    if (!preview || map.seams_.empty() || !mesh->SharesStateWith(*original)) {
        return false;
    }
    return operations.Apply(*mesh, &map) && Doctor::Inspect(*mesh).IsClean();
}
```
