# TOML 配置

在 xmake 目标中添加 `add_deps("toml")`，然后包含 `components/toml/toml.h`。

在 `app.toml` 写入配置。

```toml
[server]
name = "api"
port = 9000
```

在程序启动时读取一次。

```cpp
#include "components/toml/toml.h"

#include <iostream>

int main() {
    try {
        const auto config = XOS::Toml::FromFile("app.toml");
        const auto name = config.Require("server.name");
        const auto port = config.Get("server.port", 8080);
        const auto host = config.Get("server.host", "localhost");
        std::cout << name << " listens on " << host << ':' << port << '\n';
    } catch (const XOS::TomlError& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
```

- `Get("key", 默认值)` 从默认值推导类型。只有缺失时才使用默认值。已有的 `0`、`false` 和空字符串会保留。
- `Get<T>("key")` 返回 `std::optional<T>`。用 `Require<T>("key")` 读取必填项。两者省略类型时读取 `std::string_view`。
- 文件、语法和取值错误都可以用 `catch (const XOS::TomlError&)` 处理。错误文本包含可用的文件位置和配置键，`Code()` 可用于按错误类型处理。例如将端口写成字符串会显示 `app.toml:3:8: key 'server.port': expected integer, found string`。
- 路径支持点号和数组下标，例如 `workers[0].port`。用 `Find("workers").as_array()` 读取整个数组，或用 `Root()["key.with.dots"]` 访问包含点号的字面键。
- 用 `Toml::Parse(text)` 从字符串创建配置。对已有配置调用 `LoadFile(path)` 或 `Load(text)` 可以重载，加载失败会保留上一份配置。
- 字符串视图和节点视图借用配置内存。需要在重载后保留字符串时，用 `Get<std::string>("key")` 或 `Require<std::string>("key")` 读取副本。

模块内置 [toml++ 3.5.1](https://github.com/marzer/tomlplusplus/releases/tag/v3.5.1)，支持 TOML 1.1。文档只在加载时解析，常用的标量和节点查询直接访问内存中的解析结果。

```sh
python3 benchmark/run-clean.py --toml_only=y -m release
```
