# surface/modifier 调用示例

[查阅本模块的函数](README.md)

比较先平移再缩放与先缩放再平移的预览。禁用、删除和清空修改器均保留控制网格。

```cpp
#include <surface/embedded/shapes.h>
#include <surface/modifier/modifier-stack.h>

using namespace XOS::TS;

/**
 * @brief 比较先平移再缩放与先缩放再平移的预览。禁用、删除和清空修改器均保留控制网格。
 * @return 示例中的条件全部满足时返回 true。
 */
bool ExampleReorder() {
    using namespace Surface;
    auto          mesh    = Shapes::Hexahedron();
    auto          initial = mesh->MakeSnapshot();
    const auto    first   = Vertex(0);
    const float   x       = mesh->GetPosition(first)[0];
    ModifierStack stack(true);
    stack.Append([](auto& work) {
        for (auto v : work->Vertices()) {
            work->SetPosition(v, work->GetPosition(v) + Point(1, 0, 0));
        }
        return true;
    });
    stack.Append([](auto& work) {
        for (auto v : work->Vertices()) {
            work->SetPosition(v, 2.0f * work->GetPosition(v));
        }
        return true;
    });
    const auto near = [&](float expected) {
        const auto result = stack.Preview(*mesh);
        return result && result->GetPosition(first)[0] == expected;
    };
    if (!near(2 * (x + 1)) || !stack.Move(1, 0) || !near(2 * x + 1) ||
        !stack.SetEnabled(0, false) || !near(x + 1) || !stack.Remove(0) || stack.Count() != 1) {
        return false;
    }
    stack.Clear();
    return stack.IsEmpty() && mesh->SharesStateWith(*initial);
}
```
