# 动态库加载

`dll` 是 C++20 静态组件，提供 `XOS::Dll::Library`。xmake 使用 `add_deps("dll")` 接入，公开头文件为 `<components/dll/library.h>`。

只需加载库并按名称查询符号时，调用 `XOS::Dll::SupportsDynamicLoading()`。需要枚举导出时，调用 `XOS::Dll::IsCurrentSystemSupported()` 查询整体支持程度。

| 目标系统 | 加载和按名查询 | 导出枚举 |
| --- | --- | --- |
| Windows | Win32 | PE，支持序号 |
| Linux | POSIX | ELF，需要目标 SDK 提供 `dlinfo`、`RTLD_DI_LINKMAP` 和 `dl_iterate_phdr` |
| macOS、iOS、iPadOS、watchOS、tvOS、visionOS | dyld | Mach-O，需要系统切片检查 API 和可验证的文件 |
| Android、Wear OS、HarmonyOS/OpenHarmony | POSIX | `UNSUPPORTED` |
| FreeBSD、NetBSD、OpenBSD、DragonFly BSD、BSD、Solaris、AIX、Haiku、Cygwin | POSIX | `UNSUPPORTED` |
| Emscripten、WASI、Generic、未知目标 | `UNSUPPORTED` | `UNSUPPORTED` |

xmake 在配置时检查目标 SDK 的 POSIX 加载接口。无法使用加载器时，整体状态为 `UNSUPPORTED`。能加载但缺少枚举能力时，状态为 `PARTIALLY_SUPPORTED`，可继续调用 `GetFunction()`、`PinFunction()` 和 `CreateObject()`。两者均可用时状态为 `SUPPORTED`。具体库仍须符合目标系统的加载限制。

iPadOS 使用 `-p iphoneos`，Wear OS 使用 `-p android`，OpenHarmony 使用 `-p harmony`。使用 `-p cross` 时通过 `--target_os` 指定目标，例如 `freebsd`、`dragonfly`、`aix`、`wasi` 或 `generic`，并配置对应工具链。

```cpp
#include <components/dll/library.h>

#include <iostream>

int main(int argc, char** argv) {
    if (argc != 2) {
        return 1;
    }

    auto loaded = XOS::Dll::Library::Load(argv[1]);
    if (!loaded) {
        std::cerr << loaded.GetError().message_ << '\n';
        return 1;
    }
    auto& library = loaded.GetValue();

    auto exports = library.GetExportSnapshot();
    if (!exports) {
        std::cerr << exports.GetError().message_ << '\n';
        return 1;
    }
    for (const auto& symbol : *exports.GetValue()) {
        if (symbol.kind_ == XOS::Dll::ExportKind::FUNCTION) {
            if (symbol.name_.empty()) {
                std::cout << '#' << *symbol.ordinal_ << '\n';
            } else {
                std::cout << symbol.name_ << '\n';
            }
        }
    }

    auto add = library.GetFunction<int (*)(int, int)>("DllAdd");
    if (add) {
        std::cout << add.GetValue()(20, 22) << '\n';
    }
    library.Unload();
}
```

`Load()` 接受绝对路径或相对当前工作目录的文件路径。用 `GetAddress()` 取得数据地址，或用 `GetFunction<函数指针类型>()` 取得可调用指针。传入已标记为数据的导出记录时，`GetFunction()` 返回 `FAILED`。调用者仍需提供匹配的函数签名和调用约定。移动或卸载库前，先确保借用的地址和函数指针不会再被使用。

需要在 `Unload()` 后继续调用函数时，使用 `PinFunction<函数指针类型>()`。成功结果持有库的共享引用，用 `GetValue().get()` 取得可调用指针。保留至少一份共享引用直到调用结束。卸载和查询并发时，已取得库引用的函数查询、对象创建和导出枚举可以继续执行。对系统支持的操作，卸载后发起的新查询会返回未加载错误。

Windows 后端检查加载后的 PE 标头，以确保返回的是 DLL 句柄。Windows 的原生加载器也能接受 EXE 路径，但不会为该 EXE 解析静态导入。[Microsoft LoadLibraryExW 文档](https://learn.microsoft.com/en-us/windows/win32/api/libloaderapi/nf-libloaderapi-loadlibraryexw)

加载 C++ 对象时，由宿主与插件共享接口头文件，插件以 C 链接导出形如 `Interface* Create()` 和 `void Destroy(Interface*)` 的函数。宿主调用 `library.CreateObject<Interface>("Create", "Destroy")`，再通过返回的 `std::shared_ptr<Interface>` 调用方法。宿主与插件需要兼容的 C++ ABI。调用 `Unload()` 会释放当前实例持有的加载引用。对象仍可使用，直到最后一个对象引用释放，插件的销毁函数执行完毕后才释放对象持有的加载引用。

枚举结果来自目标库自身的导出表。可用 `kind_` 筛选函数，类型无法从导出表判断的转发项标记为 `UNKNOWN`，仍可通过加载器解析。Windows 支持按名称及序号解析，可将枚举记录直接传给 `GetAddress()` 或 `GetFunction()`。Linux 的枚举记录包含 ELF 符号版本，glibc 可按该记录精确解析版本。Mach-O 枚举需使用支持切片检查的系统版本，例如 macOS 13 或 iOS 16。加载时保留用于枚举的文件描述符，因此原路径被原子替换或移除后，旧句柄仍可枚举原库。如果系统只提供缓存映像，或进程启用了可能重定向库路径的 `DYLD_*` 设置，枚举返回 `UNSUPPORTED`。[Apple 动态库查找规则](https://developer.apple.com/library/archive/documentation/DeveloperTools/Conceptual/DynamicLibraries/100-Articles/DynamicLibraryUsageGuidelines.html)

每次加载独立缓存成功解析的导出表。`GetExportSnapshot()` 共享不可修改的导出记录，适合重复读取。调用者可在 `Unload()` 后继续读取已取得的快照，快照只持有元数据。需要修改结果时，`EnumerateExports()` 提供独立的副本。Mach-O 缓存命中时仍检查所持文件的修改时间和大小。

没有原生加载后端时，加载、枚举、查询符号和创建对象均返回 `ErrorCode::UNSUPPORTED`。受支持的操作遇到文件缺失、符号缺失或库未加载时返回 `ErrorCode::FAILED`。调用失败后用 `GetError().code_` 判断状态，用 `GetError().message_` 记录诊断。

```sh
python3 benchmark/run-clean.py --dll_only=y -- xmake test
```

发布验收可以在 macOS 13 及以上版本、Linux 或 Windows 宿主上运行。脚本会执行 Release 集成测试，把静态 SDK 安装并移动到另一个目录，再用独立项目链接安装包并运行动态库测试。

```sh
python3 benchmark/dll/release-check.py
```

可以用以下命令在 Release 构建中测量重复枚举、获取快照和按名称查询的开销。路径与符号名可换成实际库使用的值。

```sh
python3 benchmark/run-clean.py --dll_only=y -m release -- xmake run dll_export_bench /path/to/library DllAdd
```
