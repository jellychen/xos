# XOS::Env

在 xmake 目标中添加 `add_deps("env")`。模块独立使用 C++20 和系统 API，无需链接其他项目组件。

```cpp
#include "components/env/env.h"

namespace Env = XOS::Env;

auto path = Env::Get("PATH");
auto mode = Env::GetOr("APP_MODE", "development");

Env::Status status{};
if (!Env::Add("APP_MODE", "debug", &status)) {
    if (status == Env::Status::ALREADY_EXISTS) {
        // Keep the existing setting.
    }
}
```

| 接口 | 行为 |
| --- | --- |
| `Get(name)` | 返回独立的字符串副本，失败时返回 `std::nullopt` |
| `GetOr(name, fallback)` | 查询失败时返回默认值，保留已有空字符串 |
| `Has(name)` | 检查变量是否可读取 |
| `All()` | 返回独立快照，键按原始拼写精确匹配 |
| `Set(name, value)` | 新增或覆盖，传入空字符串可清空值并保留名称 |
| `Add(name, value)` | 仅新增，同名时返回 false |
| `Remove(name)` | 删除单项，已经不存在也算成功 |
| `Clear()` | 删除所有普通变量，包括 PATH 等继承项，失败时不回滚 |

所有函数的最后一个参数均可传入 `Status*`，每次正常返回时都会更新。写入函数以 `bool` 表示成功与否。
`GetOr` 返回默认值时保留原始失败状态。状态定义见 [env.h](env.h)。内存分配异常按 C++ 标准库约定传播。

## 平台与范围

修改影响当前进程以及之后继承其环境的子进程。父进程、其他现有进程和系统持久设置均不受影响。
模块内部串行访问环境。调用方需要自行协调其他直接读写环境的代码，尤其是并发写入。

- 每个目标系统在 [platform](platform) 下有独立构建入口。Windows 使用 Win32 宽字符接口，传入 UTF-8，查询忽略大小写。保留系统内部的驱动器条目。独立缓存环境的 C 运行库可能与 Win32 环境不同步。
- Apple 系统经 Darwin 运行库取得环境数组。其他 POSIX 平台、Emscripten 和 WASI 使用目标运行库的环境接口，保留原始字节。沙箱只可访问运行时提供的环境。
- 未识别的 generic 目标通过标准库读取单项，枚举和修改返回 `UNSUPPORTED`。
- `Clear` 在首次删除失败时停止。此前已有删除成功时返回 `PARTIAL_CLEAR`，可重新调用 `All` 检查剩余项。

在仓库根目录执行 `python3 benchmark/run-clean.py --env_only=y` 运行隔离测试。
