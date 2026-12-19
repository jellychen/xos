# sculpter 调用示例

[查阅本模块的函数](README.md)

对球顶施加单次笔触，再回到笔触前的版本。

```cpp
#include <sculpter/sculpter.h>
#include <surface/embedded/shapes.h>

using namespace XOS::TS;

/**
 * @brief 对球顶施加单次笔触，再回到笔触前的版本。
 * @return 示例中的条件全部满足时返回 true。
 */
bool ExampleStroke() {
    auto              mesh = Surface::Shapes::QuadSphere(2);
    Sculpter::Session session(mesh);
    auto              saved = session.TakeSnapshot();
    Sculpter::Brush   brush(Sculpter::Tool::DRAW, .6);
    brush.strength_ = .05;
    return session.Apply(
               brush,
               Sculpter::Sample{
                   {0, 0, 1}
    }) &&
           session.Rollback(saved);
}
```
