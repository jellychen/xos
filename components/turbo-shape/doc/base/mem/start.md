# base/mem 调用示例

[查阅本模块的函数](README.md)

读写两个共享版本。第一次写入只分离当前副本，旧值仍可读取。

```cpp
#include <base/mem/cow-shared-ptr.h>

using namespace XOS::TS;

/**
 * @brief 读写两个共享版本。第一次写入只分离当前副本，旧值仍可读取。
 * @return 示例中的条件全部满足时返回 true。
 */
bool ExampleCopyOnWrite() {
    auto value = Base::Storage::CowSharedPtr<int>::MakeDefault();
    value.Set(7);
    const auto parent = value;
    value.Set(13);
    return value.Ref() == 13 && parent.Ref() == 7 && value.Independent();
}
```
