# lathe 调用示例

[查阅本模块的函数](README.md)

从三个控制点生成带端盖和圆角的软管，输出独立的 Soup。

```cpp
#include <lathe/tube.h>
#include <soup/soup.h>

#include <array>

using namespace XOS::TS;

/**
 * @brief 从三个控制点生成带端盖和圆角的软管，输出独立的 Soup。
 * @return 示例中的条件全部满足时返回 true。
 */
bool ExampleHose() {
    const std::array   path{glm::vec3(0, 0, 0), glm::vec3(0, 0, 1), glm::vec3(.5, 0, 2)};
    Lathe::TubeOptions options;
    options.sides_    = 16;
    options.rounding_ = {.5f, .5f};
    auto tube         = Lathe::Tube::Build(path, .125f, options);
    return tube && tube->FacesCount() > 32;
}
```
