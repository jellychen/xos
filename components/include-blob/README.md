# Include Blob

把文件编进程序或库，运行时直接读取只读数据。无需打开文件、分配内存或复制内容。

## 两步使用

**第一步，添加资源。** 在使用资源的 xmake 目标中加一行。

```lua
add_rules("include-blob", {files = "assets/logo.png"})
```

多个文件可传 Lua 列表。外部项目先用 `includes("path/to/pet/components/include-blob")` 加载规则。
如果目标尚未指定 C++ 标准，规则会选择 C++20。

使用 CMake 的项目在 `project()` 后加载模块，再把资源添加到已有目标。

```cmake
include(path/to/pet/components/include-blob/IncludeBlob.cmake)
xos_include_blob(app assets/logo.png)
```

路径相对于构建脚本。构建机需要 Python 3.8 或更高版本。文件更新后会自动重新生成资源。

**第二步，读取资源。** 文件名决定头文件和变量名，`logo.png` 对应 `Logo`，`app-logo.png` 对应 `AppLogo`。

```cpp
#include "include-blob/Logo.h"

const auto bytes = XOS::Assets::Logo.Bytes();
```

| 接口 | 返回内容 |
| --- | --- |
| `Bytes()` | `std::span<const std::byte>`，包含完整文件 |
| `Data()`、`Size()` | 数据指针和原始字节数，可传给指针加长度的接口 |
| `Text()` | `std::string_view`，保留文件内部的零字节 |
| `CStr()` | 以零结尾的字符串，C 字符串函数读到第一个零字节时停止 |
| `IsEmpty()` | 可读字节数是否为零 |
| `Support()` | 当前资源是否可用，可区分空文件与不可用资源 |

所有视图共享同一份存储，在程序或库卸载前有效。构建时追加的零字节不计入文件长度。

## 平台支持

```cpp
#include "include-blob/Logo.h"

constexpr auto systemSupport = XOS::IncludeBlob::IsCurrentSystemSupported();
constexpr auto logoSupport   = XOS::Assets::Logo.Support();
```

只查询模块状态时可单独包含 `<components/include-blob/system-support.h>`。两种查询均可在编译期完成。

- 目标有 8 位字节、C++20 标准视图和指针差值上限时，模块返回 `XOS::SystemSupport::SUPPORTED`。
  合法空文件也返回 `SUPPORTED`，长度为零，数据指针有效。
- 目标缺少这些能力，或整个目标定义了 `XOS_INCLUDE_BLOB_DISABLED` 时，模块和资源都返回
  `XOS::SystemSupport::UNSUPPORTED`。单个资源连同结尾零字节超过 `PTRDIFF_MAX` 时，仅该资源返回 `UNSUPPORTED`。
- 不可用时，`Data()` 返回空指针，`CStr()` 返回空字符串，视图为空，长度为零。
  若目标连标准视图头文件也没有，仍可查询状态。用 `#if XOS_INCLUDE_BLOB_SUPPORTED` 包围读取代码。
- 输入文件丢失、名字冲突或工具链配置错误会让构建报错，便于定位问题。

| 目标 | 自动选择的嵌入方式 |
| --- | --- |
| macOS、iOS、iPadOS、watchOS、tvOS、visionOS | 优先 Mach-O 汇编，iPadOS 使用 iOS SDK |
| Linux、Android、Wear OS、FreeBSD、NetBSD、OpenBSD、DragonFly BSD、BSD | 优先 ELF 汇编，Wear OS 使用 Android NDK |
| Windows、HarmonyOS/OpenHarmony、Solaris、AIX、Haiku、Cygwin | 标准 C++ |
| Emscripten、WASI、Generic、xmake 的 `-p cross` | 标准 C++ |

构建系统会用目标汇编器试编译 `.incbin`。检查失败时自动使用标准 C++，读取接口保持一致。
交叉编译需要对应的编译器和 SDK。只指定 `--target_os` 并不会替换主机工具链。

## 可选设置

同一目标内的资源名忽略大小写后必须唯一。遇到重名或文件名中没有 ASCII 字母和数字时，可手动指定大驼峰名称。
默认对齐为 64 字节，可改成编译器和链接器支持的 2 的幂，最大为 8192。

```lua
add_rules("include-blob")
add_files("assets/logo.png", {rule = "include-blob", blob = "AppLogo", blob_alignment = 16})
```

```cmake
xos_include_blob(app assets/logo.png AS AppLogo ALIGNMENT 16)
```

强制使用标准 C++ 时，在 xmake 的文件选项里加 `blob_portable = true`，或给 CMake 的调用加
`PORTABLE`。CMake 也接受全局选项 `-DXOS_INCLUDE_BLOB_PORTABLE=ON`。

## 其他构建系统

```sh
python3 path/to/pet/components/include-blob/generate.py assets/logo.png --output-dir generated
```

把 `generated` 和 Pet 仓库根目录加入头文件搜索路径，使用目标的 C++20 编译选项编译一次
`generated/include-blob/Logo.cc`。将资源和生成脚本设为生成步骤的依赖。若多个独立目标使用相同资源名并链接到同一程序，
用 `--scope <target-name>` 区分它们。直接调用生成器时，可加 `--target-32bit` 跳过 32 位目标无法容纳的大文件初始化数据。
