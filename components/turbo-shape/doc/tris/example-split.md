# tris 调用示例

[查阅本模块的函数](README.md)

两个三角形只共用一个顶点。拆分扇区并核对顶点来源，结果仍有边界，重合点还需要几何检查。

```cpp
#include <tris/tris-builder.h>
#include <tris/manifold.h>

#include <algorithm>
#include <cstdint>
#include <vector>

using namespace XOS::TS;

/**
 * @brief 两个三角形只共用一个顶点。拆分扇区并核对顶点来源，结果仍有边界，重合点还需要几何检查。
 * @return 示例中的条件全部满足时返回 true。
 */
bool ExampleSplitFans() {
    TrisBuilder builder;
    builder.AddVertex(0, 0, 0);
    builder.AddVertex(1, 0, 0);
    builder.AddVertex(0, 1, 0);
    builder.AddVertex(-1, 0, 0);
    builder.AddVertex(0, -1, 0);
    builder.AddFace(0, 1, 2);
    builder.AddFace(0, 3, 4);
    const auto input = builder.Commit();
    if (!input || TrisManifold::Inspect(*input).IsManifold()) {
        return false;
    }
    std::vector<uint32_t> sources;
    const auto            split = TrisManifold::Split(*input, &sources);
    return split && split->VerticesCount() == 6 && split->IsManifold() &&
           !split->IsManifold(true) && sources.size() == 6 &&
           std::count(sources.begin(), sources.end(), 0) == 2 && input->VerticesCount() == 5;
}
```
