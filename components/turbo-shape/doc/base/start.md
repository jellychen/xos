# base 调用示例

[查阅本模块的函数](README.md)

把每个输出槽交给一个任务。串行构建复用同一段循环，结果也相同。

```cpp
#include <base/parallel/parallel.h>

#include <array>

using namespace XOS::TS;

/**
 * @brief 把每个输出槽交给一个任务。串行构建复用同一段循环，结果也相同。
 * @return 示例中的条件全部满足时返回 true。
 */
bool ExampleParallel() {
    std::array<unsigned, 128> squared{};
    Base::ParallelFor(squared.size(), 16, [&](size_t i) { squared[i] = unsigned(i * i); });
    return squared[11] == 121;
}
```
