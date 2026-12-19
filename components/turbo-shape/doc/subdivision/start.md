# subdivision 调用示例

[查阅本模块的函数](README.md)

细分单个四角面。可选 UV 留空时，一级细分产生四个子面、九个顶点。

```cpp
#include <subdivision/subdivision.h>

using namespace XOS::TS;

/**
 * @brief 细分单个四角面。可选 UV 留空时，一级细分产生四个子面、九个顶点。
 * @return 示例中的条件全部满足时返回 true。
 */
bool ExampleRefine() {
    float                       xyz[]     = {0, 0, 0, 1, 0, 0, 1, 1, 0, 0, 1, 0};
    unsigned                    counts[]  = {4};
    unsigned                    indices[] = {0, 1, 2, 3};
    Parallel::Subdivision::Desc input;
    input.nverts_          = 4;
    input.nfaces_          = 1;
    input.verts_           = xyz;
    input.vertes_pre_face_ = counts;
    input.vert_indices_    = indices;
    Parallel::Subdivision output;
    return output.CheckAndExec(input, 1) && output.nfaces_ == 4 && output.nverts_ == 9;
}
```
