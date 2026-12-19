# surface/algorithms 调用示例

[查阅本模块的函数](README.md)

给一个四角网格的四个面角设置独立 UV。预览一级细分后验证命名通道。

```cpp
#include <surface/embedded/shapes.h>
#include <surface/algorithms/subdivision-uv.h>
#include <surface/operator/face/weighted-subdivision.h>

#include <array>

using namespace XOS::TS;

/**
 * @brief 给一个四角网格的四个面角设置独立 UV。预览一级细分后验证命名通道。
 * @return 示例中的条件全部满足时返回 true。
 */
bool ExampleUVLayer() {
    using namespace Surface;
    auto                           mesh = Shapes::Plane(1, 1);
    const std::array<glm::vec2, 4> corners{
        {{0, 0}, {1, 0}, {1, 1}, {0, 1}}
    };
    if (!SetSubdivisionUV(*mesh, {.corners_ = corners}, "light")) {
        return false;
    }
    auto child = FaceOps::WeightedSubdivision::Preview(*mesh, {.levels_ = 1});
    if (!child || child->FacesCount() != 4) {
        return false;
    }
    const auto uv = child->GetHalfedgeProperty<glm::vec2>("h:uv:light");
    if (!uv) {
        return false;
    }
    unsigned centers = 0;
    for (auto face : child->Faces()) {
        for (auto h : child->Halfedges(face)) {
            centers += uv[h] == glm::vec2(.5f, .5f);
        }
    }
    return centers == 4;
}
```
