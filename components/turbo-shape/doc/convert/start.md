# convert 调用示例

[查阅本模块的函数](README.md)

把六面体转换为 Soup 再导回 Surface，检查面数和闭合性。

```cpp
#include <convert/surface-mesh.h>
#include <convert/soup.h>
#include <soup/soup.h>
#include <surface/embedded/shapes.h>
#include <surface/doctor/doctor.h>

using namespace XOS::TS;

/**
 * @brief 把六面体转换为 Soup 再导回 Surface，检查面数和闭合性。
 * @return 示例中的条件全部满足时返回 true。
 */
bool ExampleRoundTrip() {
    auto mesh = Surface::Shapes::Hexahedron();
    auto soup = Convert::SurfaceMesh::ToSoup(mesh.get());
    if (!soup || soup->FacesCount() != 6) {
        return false;
    }
    auto result = Convert::SoupConversion::ToMesh(soup.get());
    return result && result->FacesCount() == 6 && Surface::Doctor::Inspect(*result).IsClean();
}
```
