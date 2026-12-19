# soup 调用示例

[查阅本模块的函数](README.md)

从内存读取含四个顶点的 OBJ 面，保留多边形及其绕序，再编码到内存。

```cpp
#include <soup/soup.h>
#include <soup/io/io.h>

#include <string>

using namespace XOS::TS;

/**
 * @brief 从内存读取含四个顶点的 OBJ 面，保留多边形及其绕序，再编码到内存。
 * @return 示例中的条件全部满足时返回 true。
 */
bool ExamplePolygon() {
    const char* obj  = "v 0 0 0\nv 1 0 0\nv 1 1 0\nv 0 1 0\nf 1 2 3 4\n";
    auto        mesh = SoupIO::Load(obj, SoupFormat::OBJ);
    std::string bytes;
    return mesh && mesh->FacesCount() == 1 && mesh->VerticesCount() == 4 &&
           SoupIO::Save(*mesh, SoupFormat::OBJ, bytes) && !bytes.empty();
}
```
