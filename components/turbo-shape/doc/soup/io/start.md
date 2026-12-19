# soup/io 调用示例

[查阅本模块的函数](README.md)

将单个三角面从 OBJ 转成二进制 STL，再从包含零字节的缓冲区读回。截断记录应报错。

```cpp
#include <soup/soup.h>
#include <soup/io/io.h>

#include <string>
#include <string_view>

using namespace XOS::TS;

/**
 * @brief 将单个三角面从 OBJ 转成二进制 STL，再从包含零字节的缓冲区读回。截断记录应报错。
 * @return 示例中的条件全部满足时返回 true。
 */
bool ExampleBinaryStl() {
    const auto  part = SoupIO::Load("v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n", SoupFormat::OBJ);
    std::string bytes;
    if (!part || !SoupIO::Save(*part, SoupFormat::STL, bytes) || bytes.size() != 84 + 50) {
        return false;
    }
    const auto copy = SoupIO::Load(bytes, SoupFormat::STL);
    if (!copy || copy->FacesCount() != 1) {
        return false;
    }
    std::string message;
    const auto  truncated = std::string_view(bytes).substr(0, bytes.size() - 1);
    return !SoupIO::Load(truncated, SoupFormat::STL, {}, &message) && !message.empty();
}
```
