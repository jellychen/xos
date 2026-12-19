# surface/modifier 调用示例

[查阅本模块的函数](README.md)

用两个镜像轴剖切并重建闭合体。预览不会覆盖六个原始控制面。

```cpp
#include <surface/embedded/shapes.h>
#include <surface/modifier/mirror-editor.h>
#include <surface/doctor/doctor.h>

using namespace XOS::TS;

/**
 * @brief 用两个镜像轴剖切并重建闭合体。预览不会覆盖六个原始控制面。
 * @return 示例中的条件全部满足时返回 true。
 */
bool ExampleReflect() {
    using namespace Surface;
    auto   mesh     = Shapes::Hexahedron();
    auto   original = mesh->MakeSnapshot();
    Mirror options;
    options.axes_           = {true, true, false};
    options.bisect_         = options.axes_;
    options.clipping_       = true;
    options.require_closed_ = true;
    MirrorEditor editor(mesh, options);
    auto         display = editor.Preview();
    return display && Doctor::Inspect(*display).IsClean() && mesh->SharesStateWith(*original);
}
```
