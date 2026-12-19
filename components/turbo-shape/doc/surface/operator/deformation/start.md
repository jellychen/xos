# surface/operator/deformation 调用示例

[查阅本模块的函数](README.md)

镜像整个网格，然后再次镜像还原位置。每次都要检查朝向和闭合性。

```cpp
#include <surface/embedded/shapes.h>
#include <surface/operator/deformation/op.h>
#include <surface/doctor/doctor.h>

using namespace XOS::TS;

/**
 * @brief 镜像整个网格，然后再次镜像还原位置。每次都要检查朝向和闭合性。
 * @return 示例中的条件全部满足时返回 true。
 */
bool ExampleMirrorWhole() {
    using namespace Surface;
    auto               mesh   = Shapes::Hexahedron();
    auto               before = mesh->MakeSnapshot();
    DeformationOps::OP edit(mesh);
    if (!edit.MirrorX() || !Doctor::Inspect(*mesh).IsClean() || !edit.MirrorX()) {
        return false;
    }
    for (auto v : mesh->Vertices()) {
        if (mesh->GetPosition(v) != before->GetPosition(v)) {
            return false;
        }
    }
    return Doctor::Inspect(*mesh).IsClean();
}
```
