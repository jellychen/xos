# voxels 调用示例

[查阅本模块的函数](README.md)

用闭合网格生成距离场，在深拷贝上偏移，保留原始网格和体素数据。

```cpp
#include <voxels/voxels.h>
#include <convert/surface-mesh.h>
#include <surface/embedded/shapes.h>

using namespace XOS::TS;

/**
 * @brief 用闭合网格生成距离场，在深拷贝上偏移，保留原始网格和体素数据。
 * @return 示例中的条件全部满足时返回 true。
 */
bool ExampleGrid() {
    auto source = Surface::Shapes::Hexahedron();
    auto grid   = Convert::SurfaceMesh::ToVoxel(source.get(), .05f, 3.f);
    if (!grid || grid->Empty()) {
        return false;
    }
    auto work = grid->DeepClone();
    return work.Offset(.02f) && !work.Empty() && !grid->Empty();
}
```
