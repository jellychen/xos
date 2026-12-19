# surface 调用示例

[查阅本模块的函数](README.md) · [限量快照和回滚](example-history.md)

在独立快照上做一次面中心拆分，先检查拓扑和实体，再恢复编辑前的版本。

```cpp
#include <surface/embedded/shapes.h>
#include <surface/doctor/doctor.h>
#include <surface/operator/face/op.h>
#include <surface/operator/face/op-center-split-context.h>

using namespace XOS::TS;

/**
 * @brief 在独立快照上做一次面中心拆分，先检查拓扑和实体，再恢复编辑前的版本。
 * @return 示例中的条件全部满足时返回 true。
 */
bool ExampleEdit() {
    using namespace Surface;
    auto mesh   = Shapes::Hexahedron();
    auto before = mesh->MakeSnapshot();
    auto drag   = std::make_shared<FaceOps::OPCenterSplitContext>(mesh);
    if (!FaceOps::OP(mesh).CenterSplit(Face(0), drag) || !drag->SetOffset(.125f) ||
        mesh->FacesCount() != 9 || !Doctor::Inspect(*mesh).IsClean()) {
        return false;
    }
    *mesh = *before;
    return mesh->FacesCount() == 6 && !drag->SetOffset(.25f);
}
```
