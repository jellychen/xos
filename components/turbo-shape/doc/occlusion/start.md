# 用局部三角形查询世界坐标

下面的例子把一个三角形平移到世界坐标 Z = 5。相机在 Z = 7，面上的点可见，面后的点被遮挡。随后移动模型，继续使用原来的树。

```cpp
#include <occlusion/occlusion.h>

#include <array>
#include <cstdint>

bool ExampleOcclusion() {
    using namespace XOS::TS;

    const float xyz[] = {-1, -1, 0, 1, -1, 0, 0, 1, 0};
    const std::uint32_t indices[] = {0, 1, 2};
    Occlusion tree;
    tree.Build(xyz, 3, indices, 1);

    glm::mat4 model(1);
    model[3].z = 5;
    const glm::vec3 eye(0, 0, 7);
    const OcclusionView view(model, eye);
    if (!tree.IsVisible(view, {0, 0, 5}) || tree.IsVisible(view, {0, 0, 4})) {
        return false;
    }

    const float points[] = {0, 0, 6, 0, 0, 5, 0, 0, 4};
    std::array<std::uint8_t, 3> flags{};
    tree.Visibility(view, points, flags);

    OcclusionHit hit;
    if (!tree.Intersect(view, eye, {0, 0, -2}, hit, 3)) {
        return false;
    }

    model[3].x = 10;
    const OcclusionView moved(model, eye);
    return flags == std::array<std::uint8_t, 3>{1, 1, 0} &&
           hit.triangle_ == 0 && hit.distance_ == 2 &&
           hit.position_ == glm::dvec3(0, 0, 5) && hit.normal_ == glm::dvec3(0, 0, 1) &&
           tree.IsVisible(moved, {0, 0, 4});
}
```

已有指针时可调用 `tree.Visibility(view, {points, 3 * pointCount}, {flags, pointCount})`。需要串行执行时，在调用末尾传入 `false`。传入 `OcclusionView(model, projection * viewMatrix)` 可启用视锥和近裁剪面。

[接口与约束](README.md) · [性能与复测](../../../../benchmark/turbo-shape/occlusion/README.md)
