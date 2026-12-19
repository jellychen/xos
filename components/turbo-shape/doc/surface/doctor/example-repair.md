# surface/doctor 调用示例

[查阅本模块的函数](README.md)

从六面体移除一个面，在副本上修复开口。只在副本通过检查后替换原网格。

```cpp
#include <surface/embedded/shapes.h>
#include <surface/doctor/doctor.h>

using namespace XOS::TS;

/**
 * @brief 从六面体移除一个面，在副本上修复开口。只在副本通过检查后替换原网格。
 * @return 示例中的条件全部满足时返回 true。
 */
bool ExampleCloseHole() {
    using namespace Surface;
    auto box = Shapes::Hexahedron();
    box->DeleteFace(Face(0));
    if (Doctor::IsWatertight(*box)) {
        return false;
    }
    auto           candidate = box->MakeSnapshot();
    Doctor::Report remaining;
    if (!Doctor::Repair(*candidate, {}, &remaining) || !remaining.IsClean() ||
        !Doctor::IsWatertight(*candidate) || Doctor::IsWatertight(*box)) {
        return false;
    }
    *box = *candidate;
    return Doctor::Inspect(*box).IsClean();
}
```
