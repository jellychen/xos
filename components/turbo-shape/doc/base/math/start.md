# base/math 调用示例

[查阅本模块的函数](README.md)

用三个控制点求二次贝塞尔曲线的起点、中点和终点。中点一般不经过中间控制点。

```cpp
#include <base/math/curve-bezier-quadratic.h>

using namespace XOS::TS;

/**
 * @brief 用三个控制点求二次贝塞尔曲线的起点、中点和终点。中点一般不经过中间控制点。
 * @return 示例中的条件全部满足时返回 true。
 */
bool ExampleQuadratic() {
    Math::CurveBezierQuadratic curve;
    curve.p0_ = {0, 0};
    curve.p1_ = {1, 2};
    curve.p2_ = {2, 0};
    return curve.Interpolate(0) == curve.p0_ && curve.Interpolate(1) == curve.p2_ &&
           curve.Interpolate(.5f) == glm::vec2(1, 1);
}
```
