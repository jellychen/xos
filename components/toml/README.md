# TOML 配置

在 xmake 目标中添加 `add_deps("toml")`，然后包含 `components/toml/toml.h`。

在 `app.toml` 写入配置。

```toml
[server]
name = "api"
port = "9000"
tls = "on"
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
        const auto tls = config.Get("server.tls", false);
        std::cout << name << " listens on " << (tls ? "https://" : "http://")
                  << host << ':' << port << '\n';
    } catch (const XOS::TomlError& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
```

- `Get("key", 默认值)` 从默认值推导类型。示例中端口读成整数 `9000`，TLS 读成布尔值 `true`。已有的 `0`、`false` 和空字符串会保留。
- `Get<T>("key")` 返回 `std::optional<T>`。用 `Require<T>("key")` 读取必填项。两者省略类型时读取 `std::string_view`。
- 开启异常时，只有缺失项才使用默认值。文件、语法和取值错误统一用 `catch (const XOS::TomlError&)` 处理。用 `Code()` 判断错误类别。将端口写成 `"9000ms"` 会显示 `app.toml:3:8: key 'server.port': expected integer, found string`。
- 路径支持点号和数组下标，例如 `workers[0].port`。用 `Find("workers").as_array()` 读取整个数组，或用 `Root()["key.with.dots"]` 访问包含点号的字面键。
- 用 `Toml::Parse(text)` 从字符串创建配置。对已有配置调用 `LoadFile(path)` 或 `Load(text)` 可以重载，加载失败会保留上一份配置。
- 字符串视图和节点视图借用配置内存。需要在重载后保留字符串时，用 `Get<std::string>("key")` 或 `Require<std::string>("key")` 读取副本。

## 类型转换

`Get<T>` 和 `Require<T>` 在读取时转换，保留原始 TOML 值。文档只在加载时解析。

- 字符串转数字时，整个字符串必须是十进制数字，可带正负号。浮点数支持科学计数法。空串、额外空格、单位和越界数字会报错。
- 字符串转布尔值接受 `true/false`、`yes/no`、`on/off` 和 `1/0`，忽略英文大小写。数字转布尔值只接受 0 和 1。布尔值可以转成 0 或 1。
- 整数和浮点数可以在可表示的范围内转换。浮点数转整数要求没有小数部分。
- `Get<std::string>("server.port")` 可以把数字、布尔值和日期时间格式化为独立字符串。`Get("key")` 和带字符串字面量默认值的查询返回借用视图，只读取原始字符串。

## 平台和文件能力

构建使用项目的 `common/platform.lua` 选择目标。Windows、macOS、Linux、Android、Wear OS、iOS、iPadOS、watchOS、tvOS、visionOS、HarmonyOS/OpenHarmony、FreeBSD、NetBSD、OpenBSD、DragonFly BSD、BSD、Solaris、AIX、Haiku 和 Cygwin 默认开启文件读取。Emscripten 读取虚拟文件系统，WASI 读取宿主预先开放的目录。

Generic 默认仅解析内存文本，可用 `--toml_file_io=y` 开启文件读取。任意目标可用 `--toml_file_io=n` 关闭文件读取。`Toml::IsCurrentSystemSupported()` 在文件和文本均可用时返回 `SUPPORTED`，仅支持文本时返回 `PARTIALLY_SUPPORTED`。

```cpp
XOS::Toml config;
if (config.LoadFile("app.toml") == XOS::Toml::LoadStatus::UNSUPPORTED) {
    config.Load("server.port = 8080");
}
```

文件操作不可用时，`LoadFile` 返回 `UNSUPPORTED`。开启异常时，`FromFile` 抛出类别为 `TomlError::Kind::UNSUPPORTED` 的错误。文件缺失、访问被拒绝等属于普通文件错误。

WASI 等关闭 C++ 异常的构建中，用 `Load`、`LoadFile` 的返回值或工厂对象的 `Status()` 检查 `LOADED`、`UNSUPPORTED`、`INVALID_INPUT`、`IO_ERROR`。用 `Get<T>` 检查必填项，缺失或转换失败时得到空值，带默认值的查询会返回默认值。`Require<T>` 仅在启用异常时提供。

## 构建与测试

依赖 [toml++ 3.5.1](https://github.com/marzer/tomlplusplus/releases/tag/v3.5.1)，按仓库说明放在 `vendor/toml.hpp`。WASI、Generic 和关闭文件读取的构建会在临时构建目录生成省去 `std::ifstream` 依赖的实现副本。

```sh
python3 benchmark/run-clean.py --toml_only=y -m release
python3 benchmark/run-clean.py --toml_only=y --toml_file_io=n
```
