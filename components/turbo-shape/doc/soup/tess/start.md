# soup/tess 调用示例

[查阅本模块的函数](README.md)

将一个四角面和一个三角面一次转换成索引，按源面定位输出范围。

```cpp
#include <soup/soup.h>
#include <soup/tess/triangulator.h>

using namespace XOS::TS;

/**
 * @brief 将一个四角面和一个三角面一次转换成索引，按源面定位输出范围。
 * @return 示例中的条件全部满足时返回 true。
 */
bool ExampleBatch() {
    auto mesh = SoupIO::Load(
        "v 0 0 0\nv 1 0 0\nv 1 1 0\nv 0 1 0\nv 0 0 1\nf 1 2 3 4\nf 2 1 5\n", SoupFormat::OBJ);
    SoupTrianglesIndicesContainer triangles;
    return mesh && SoupTriangulator::PerformReadOnly(mesh.get(), &triangles, true) &&
           triangles.FacesCount() == 3 && triangles.FaceIndicesStart()[1] == 6 &&
           triangles.FaceIndicesCount()[1] == 3;
}
```
