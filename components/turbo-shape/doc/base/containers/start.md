# base/containers 调用示例

[查阅本模块的函数](README.md)

用稀疏掩码记录跨分块选区。清空后，新旧索引都应恢复默认值。

```cpp
#include <base/containers/sparse-mask.h>

using namespace XOS::TS;

/**
 * @brief 用稀疏掩码记录跨分块选区。清空后，新旧索引都应恢复默认值。
 * @return 示例中的条件全部满足时返回 true。
 */
bool ExampleSparseSelection() {
    Base::SparseMask selected(false, 64);
    selected.Set(63, true);
    selected.Set(64, true);
    selected.Set(4096, true);
    if (!selected.Get(63) || !selected.Get(64) || selected.Get(4095) || !selected.Get(4096)) {
        return false;
    }
    selected.Reset(false);
    return !selected.Get(63) && !selected.Get(4096) && !selected.Get(8192);
}
```
