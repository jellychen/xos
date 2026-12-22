# ROF 只读文件系统

ROF 把目录打包为一个包含路径索引的归档。可以直接打开归档，也可以把归档和本地目录挂到同一棵只读虚拟目录树。C++ 接口使用 C++20。压缩和解压复用仓库的 [zlib 模块](../zlib/zlib.h)。

## 平台与支持查询

ROF 使用 [Common 的目标平台规则](../../common/platform.lua) 选择实现。下表说明构建时选择的后端。原生实现需要目标 SDK 提供完整的 Common 文件接口、线程和共享 zlib，具体路径还受应用沙箱、文件权限和地址空间限制。

| 目标系统 | 默认实现 |
| --- | --- |
| Windows，含 MinGW | Windows 原生文件接口，命令行接收宽字符路径 |
| macOS、iOS、iPadOS、watchOS、tvOS、visionOS | Apple 原生实现，iPadOS 使用 iOS 工具链 |
| Linux、Android、Wear OS、HarmonyOS/OpenHarmony | POSIX 原生实现，Wear OS 使用 Android 工具链 |
| FreeBSD、NetBSD、OpenBSD、DragonFly BSD、BSD、Solaris、AIX、Haiku、Cygwin | POSIX 原生实现，Cygwin 使用 POSIX 路径 |
| Emscripten、WASI、Generic 和未识别的交叉目标 | `UNSUPPORTED`，当前精简版 Common 缺少文件映射和目录枚举 |

可以在打开归档前检查支持状态。该查询不访问文件系统。也可以直接检查操作的错误码。

```cpp
#include "rof.h"

bool CanReadRof() {
    return XOS::Rof::IsCurrentSystemSupported() != XOS::SystemSupport::UNSUPPORTED;
}
```

如果目标 SDK 能映射文件、但缺少 Common 遍历本地目录所需的 POSIX 接口，查询返回 `PARTIALLY_SUPPORTED`。已有归档仍可读取和遍历。打包或枚举本地挂载目录时，Common 会返回 `operation_not_supported`。

在不支持的构建中，`FileSystem::Instance()` 仍可调用。打包、导出、打开归档、挂载、解除挂载、查询、读取、枚举和遍历均返回失败，`result.GetError() == std::errc::operation_not_supported`。这些调用不会创建文件、修改读取缓冲区或执行回调。工具仍可显示 `--help`，执行打包、列举或导出时向标准错误输出 `rof-pack: unsupported`，退出码为 `1`。

使用 `-p cross` 时通过 `--target_os=<系统名>` 指定目标，名称支持上表的大小写和空格，例如 `--target_os="Wear OS"`。不支持的构建仍需具备 `std::filesystem::path` 的 C++20 标准库。WASI 使用 `-fno-exceptions`，xmake 会向依赖 ROF 的目标传递这个选项。Emscripten 和 WASI 的命令行入口分别是 `rof-pack.js` 和 `rof-pack.wasm`。

## 构建与安装

在仓库根目录执行下面的命令。原生实现需要 C++20、xmake 3.0 或更新版本、Common 所需的 Abseil 20260817 和共享 zlib 模块。交叉编译时用 `--abseil_root=/path/to/target/abseil` 指定目标平台的安装前缀。

```sh
xmake f --rof_only=y -m release
xmake build rof-pack
xmake install -o ./build/rof-install common zlib rof rof-pack
```

Windows 离线构建可在配置时指定 `--abseil_root=<Abseil 安装目录> --zlib_deps_root=<zlib 安装目录>`。MSVC 的 zlib 安装目录应包含 `include/zlib.h`、`include/zconf.h` 和 `lib/zlib.lib`。如果没有检测到可用的 zlib，构建会选择 `UNSUPPORTED` 实现。

Windows 下打包和解包均会拒绝以点号或空格结尾的目标名称、保留设备名及非法字符，避免 Win32 自动改名后写入其他路径。

原生安装目录包含 `bin/rof-pack`、`rof`、`zlib` 和 `common` 静态库，以及 `include/components/rof/rof.h` 等公开头文件。Windows 的工具名为 `rof-pack.exe`。当上游 zlib 使用 `zlib.lib` 时，组件库名为 `zlib_.lib`。使用说明随安装产物放在 `share/nxr/rof/README.md`。

仓库内的 xmake 目标可以使用 `add_deps("rof")` 并包含 `"rof.h"`。使用安装目录的外部程序可以包含 `<components/rof/rof.h>`，然后链接 ROF、XOS zlib、Common 以及 XOS zlib 选用的 zlib、Brotli 和 Zstandard。macOS 示例假定依赖库已在链接器的搜索路径内。如使用预先安装的依赖，可以配置 `--zlib_deps_root=/path/to/prefix`，并在外部程序的链接命令中添加该前缀的库目录。

```sh
c++ -std=c++20 app.cc -I./build/rof-install/include \
    -L./build/rof-install/lib -lrof -lzlib -lcommon \
    -lz -lbrotlienc -lbrotlidec -lbrotlicommon -lzstd -framework CoreFoundation -o app
```

关闭共享 zlib 模块（`--zlib=n` 或在 `xmake.config.lua` 中关闭 zlib）也会选择 `UNSUPPORTED` 实现。此时使用 `xmake install -o ./build/rof-install common rof rof-pack` 安装。需要生成未压缩归档时请保留共享模块并使用 `--no-compress`。

## 命令行

下面的命令通过 xmake 运行已构建的目标。安装后可以直接运行 `rof-pack`，参数保持一致。

```sh
xmake run rof-pack pack ./assets --compress
xmake run rof-pack pack ./assets ./assets-raw.rof --no-compress
xmake run rof-pack list ./assets.rof
xmake run rof-pack list ./assets.rof textures
xmake run rof-pack dump ./assets.rof ./restored-assets
```

- `pack <directory> [<output.rof>] [--compress|--no-compress]` 打包源目录中的普通文件和目录，包含空文件与空目录。源目录本身就是归档根。例如输入 `/a/b/` 时，`/a/b/textures/logo.png` 在归档内的路径是 `textures/logo.png`。默认启用 zlib，默认输出是源目录旁的同名 `.rof` 文件。原来的 `rof-pack <directory>` 写法仍可使用。源目录在打包期间必须保持稳定，输出必须位于源目录之外。源目录内出现符号链接或特殊文件时打包会失败。成功时替换同名归档。
- `list <archive.rof> [<archive-directory>]` 递归列出整个归档或指定内部目录的后代。每行依次是类型、逻辑字节数、存储方式和归档内路径，以制表符分隔。目录的大小和存储方式显示为 `-`。路径中的控制字符用 `\xHH` 表示。
- `dump <archive.rof> [<new-directory>]` 恢复全部文件和目录。省略输出时，`assets.rof` 导出至同级的 `assets`。其他扩展名使用 `.dump` 后缀。目标父目录必须已存在，目标目录必须为新路径。导出会先暂存完整内容，失败时保留已有目标。导出的文件采用宿主文件系统的权限与时间属性。
- `--help` 显示用法。退出码 `0` 表示成功，`1` 表示操作失败，`2` 表示命令格式有误。

## C++ 打包与导出

`PackDirectory` 和 `DumpArchive` 接受原生的 `std::filesystem::path`。成功时返回空的 `Result<void>`。

```cpp
#include "rof.h"

using namespace XOS::Rof;

Result<void> PackAndDump() {
    auto packed = PackDirectory("assets", "assets.rof", Compression::ZLIB);
    if (!packed) {
        return packed;
    }
    return DumpArchive("assets.rof", "restored-assets");
}
```

`Compression::NONE` 连续存储原始字节。`Compression::ZLIB` 按 256 KiB 分块，能缩小的块使用独立 zlib 流，其余块保留原始字节。文件的所有块均为原始数据时，整个文件以连续原始字节存储。

## 直接打开归档

`Archive::Open` 读取归档索引并持有只读映射。`GetInfo`、`OpenFile`、`List` 和 `Walk` 从归档根解析路径。`textures/logo.png` 和 `/textures/logo.png` 指向同一条目，空路径和 `/` 都表示归档根。路径按 UTF-8 字节区分大小写，以 `/` 分隔。目录路径省略末尾斜杠，路径组件须为实际名称。

```cpp
#include "rof.h"

#include <array>
#include <iostream>

using namespace XOS::Rof;

Result<void> InspectArchive(const std::filesystem::path& archivePath) {
    auto opened = Archive::Open(archivePath);
    if (!opened) {
        return Result<void>::Failure(opened.GetError());
    }
    const auto& archive = opened.GetValue();

    auto children = archive.List("textures");
    if (!children) {
        return Result<void>::Failure(children.GetError());
    }
    for (const auto& entry : children.GetValue()) {
        std::cout << entry.path_ << ' ' << entry.info_.size_ << '\n';
    }

    auto openedFile = archive.OpenFile("textures/logo.png");
    if (!openedFile) {
        return Result<void>::Failure(openedFile.GetError());
    }
    std::array<std::uint8_t, 32> header{};
    const auto read = openedFile.GetValue().ReadAt(0, header);
    if (!read) {
        return Result<void>::Failure(read.GetError());
    }
    std::cout << read.GetValue() << " bytes read\n";

    return archive.Walk({}, [](const DirectoryEntry& entry) {
        std::cout << entry.path_ << '\n';
        return true;
    });
}
```

- `GetInfo(path)` 返回 UTF-8 名称 `name_`、逻辑字节数 `size_`、可选修改时间 `modified_`、目录标记 `is_directory_` 和压缩标记 `is_compressed_`。目录的逻辑大小为零。
- `OpenFile(path)` 返回可反复读取的 `File`。`File::GetInfo()` 借用打开时的属性。`ReadAt(offset, output)` 返回实际读取字节数，读到末尾时可能短于缓冲区长度，起点到达或超过末尾时返回零。
- `File::ReadAll(maxBytes)` 返回持有完整字节的向量。上限按未压缩大小计算，超限返回 `file_too_large`。`File::BorrowBytes()` 可零拷贝借用连续原始归档数据，视图的有效期与打开的 `File` 绑定。
- `List(directory)` 返回直接子项，按 UTF-8 名称排序。`Walk(directory, visitor)` 按 UTF-8 路径顺序访问所有后代，每个父目录都先于其后代访问。从回调返回 `false` 会成功结束遍历。回调中的条目引用仅在当次调用有效，需长期保存时可复制。

## 挂载归档和本地目录

`FileSystem::Instance()` 是进程内入口。挂载点和查找路径都从虚拟根解析。例如 `assets/textures/logo.png` 和 `/assets/textures/logo.png` 等价。虚拟根使用 `/`。同一挂载点只能注册一次，重叠路径由最长匹配的挂载点处理。嵌套挂载会让其上级路径作为目录出现在枚举中。

```cpp
#include "rof.h"

#include <iostream>

using namespace XOS::Rof;

Result<void> InspectMountedFiles() {
    auto& files = FileSystem::Instance();
    auto packed = files.MountArchive("/assets", "assets.rof");
    if (!packed) {
        return packed;
    }
    auto local = files.MountDirectory("/config", "config");
    if (!local) {
        static_cast<void>(files.Unmount("/assets"));
        return local;
    }

    auto tree = files.Walk("/", [](const DirectoryEntry& entry) {
        std::cout << entry.path_ << '\n';
        return true;
    });
    auto config = files.ReadFile("/config/app.json", 1024 * 1024);
    auto unmountedConfig = files.Unmount("/config");
    auto unmountedAssets = files.Unmount("/assets");
    if (!tree) {
        return tree;
    }
    if (!config) {
        return Result<void>::Failure(config.GetError());
    }
    return unmountedConfig ? unmountedAssets : unmountedConfig;
}
```

`FileSystem::GetInfo`、`OpenFile`、`ReadAt`、`ReadFile`、`List` 和 `Walk` 同时支持归档和本地挂载。枚举返回绝对虚拟路径，可直接交给读取接口。`List()` 默认枚举虚拟根的直接子项，`Walk` 深度优先遍历，每层按 UTF-8 名称排序。遍历使用开始时的挂载快照，本地目录内容仍由宿主文件系统实时提供。`Unmount` 影响后续查找，已经打开的文件句柄仍能继续读取。

本地枚举包含可用 ROF 路径表示的普通文件和目录，并跳过符号链接及特殊文件。直接按路径读取可以跟随指向挂载根内部的链接。使用受信任的本地目录，读取期间应保持挂载根及其上级路径的指向稳定。归档被映射时，保留归档文件内容，直至所有归档和文件句柄释放。

## 错误与发布验证

接口通过 `Result<T>` 返回结果或 `std::error_code`。先用 `if (result)` 判断，再调用 `GetValue()` 或 `GetError()`。损坏的归档格式返回 `illegal_byte_sequence`，重复挂载和已存在的导出目标返回 `file_exists`。

当前写入的格式版本为 ROF v1，使用小端整数、UTF-8 路径、独立 zlib 流和版本化文件头。读者先验证索引与数据边界，压缩内容在读取到对应分块时解码和校验。交付二进制或静态库时随发布产物提供实际链接的压缩依赖及其许可证。

```sh
# 原生读写和 CLI 回归
python3 benchmark/run-clean.py --rof_only=y -m release -- xmake test -g rof
# 在原生主机上检查不支持时的错误码、回调、输出缓冲区和 CLI
python3 benchmark/run-clean.py --rof_only=y --zlib=n -m release -- xmake test -g rof
```
