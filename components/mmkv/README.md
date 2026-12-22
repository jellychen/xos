# MMKV 应用设置

C++20 组件，使用 [Tencent MMKV 2.4.3](https://github.com/Tencent/MMKV/tree/v2.4.3) 持久化应用设置。业务目标添加 `add_deps("mmkv")`，包含 `<components/mmkv/mmkv.h>` 即可。首次构建由 xmake 下载并校验上游源码，静态库中已合入 MMKV Core。

## 三个日常操作

```cpp
#include <components/mmkv/mmkv.h>

namespace Settings = XOS::MMKV;

void SavePreferences() {
    Settings::Set("theme", "dark");
    Settings::Set("volume", 80);
    Settings::Set("notifications", false);

    auto theme = Settings::Get("theme", "system");
    auto volume = Settings::Get("volume", 50);
    auto enabled = Settings::Get("notifications", true);

    Settings::Remove("theme");
}
```

`XOS::Settings` 和 `XOS::MMKV` 指向同一套接口，使用相同的存储目录。

- `Set(key, value)` 插入或覆盖一个键，允许更换值类型。写入被拒绝时抛出 `std::runtime_error`。
- `Get(key, fallback)` 从默认值推断请求类型。缺少键或类型不匹配时返回默认值，读取不会把默认值写回。
- `Get<T>(key)` 返回 `std::optional<T>`。省略 `T` 时读取字符串。零、`false`、空字符串和空数组都是有效值。
- `Remove(key)` 按键移除任意类型。成功删除返回 `true`，键不存在或底层拒绝删除时返回 `false`。重复删除不会创建键。
- 键不能为空。空键、传给 `Set` 的空指针和传给 `Get` 的空指针默认值会触发 `std::invalid_argument`。空字符串 `""` 是有效值。所有返回值均拥有自己的数据。

## 初始化和文件位置

桌面和 Apple 应用可直接调用以上操作。首次调用会创建目录并打开文件。需要在启动时检查错误，或想查看实际路径时，调用无参的 `Initialize()`。

```cpp
const auto directory = XOS::MMKV::Initialize();
```

需要固定应用标识、使用独立用户配置或接入移动宿主时，在第一次读写前传入绝对路径。显式传入的路径就是最终存储目录。

```cpp
void OpenPreferences(const std::filesystem::path& profile) {
    const auto directory = XOS::MMKV::Initialize(profile / "mmkv");
}
```

| 平台 | 自动目录或接入方式 |
| --- | --- |
| Windows | 系统 Local AppData 下的 `<程序名去掉扩展名>\mmkv` |
| macOS、iOS、iPadOS、watchOS、tvOS、visionOS | 应用容器的 `Library/Application Support/<Bundle ID>/mmkv`，缺少 Bundle ID 时取可执行文件名。存储可用性与保留期限受目标系统的沙盒和清理策略限制 |
| Linux、BSD | `$XDG_DATA_HOME/<可执行文件名>/mmkv`。环境变量缺失或为相对路径时使用 `$HOME/.local/share/<可执行文件名>/mmkv` |
| Android、Wear OS | C++ 宿主从 `Context.getFilesDir()` 取得绝对路径，传入 `Initialize(filesDir / "mmkv")`。原生层无法自行取得应用 Context |
| HarmonyOS、OpenHarmony | 通过 Ability Kit 查询应用的 `filesDir/mmkv`。旧运行时可由宿主显式传入 |
| WebAssembly、WASI、未配置原生后端的其他目标 | 仅提供 `IsCurrentSystemSupported()`，返回 `XOS::SystemSupport::UNSUPPORTED` |

同名可执行文件会选到同一目录，改名后默认路径也会变化。需要跨版本保持稳定时，建议显式传入应用专用路径。

首次成功打开后，路径在进程内固定。无参初始化返回当前目录，再次传入等价路径也会复用它。传入另一个目录会抛出 `std::logic_error`。相对路径、空路径或含空字符的路径会抛出 `std::invalid_argument`。创建目录或打开文件失败会抛出 `std::runtime_error` 或其子类，修复路径后可以重试。获取不到默认目录时，调用方可改用显式初始化。

## 值类型

```cpp
using namespace XOS::MMKV;

Set("uid", std::uint64_t{9007199254740993ULL});
Set("zoom", 1.25f);
Set("scale", 2.0);
Set("recent", std::vector<std::string>{"a", "b", "a"});
Set("flags", std::vector<bool>{true, false});
Set("packet", std::vector<std::uint8_t>{0, 255, 42});

auto uid = Get<std::uint64_t>("uid");
auto zoom = Get("zoom", 1.0f);
auto scale = Get("scale", 1.0);
auto recent = Get<std::vector<std::string>>("recent");
auto flags = Get<std::vector<bool>>("flags");
auto packet = Get<std::vector<std::byte>>("packet");
```

支持 `bool`、8/16/32/64 位有符号和无符号整数、`float`、`double`、`std::byte`、字符串及上述类型的 `std::vector`。写入时可直接传入字符串字面量、`std::string_view` 和连续数组的 `std::span`。二进制数据可以使用 `std::vector<std::uint8_t>` 或 `std::vector<std::byte>`，这两种表示可以互读。包含空字符的文本请使用带长度的字符串或视图。

整数按位宽和符号匹配，浮点数区分单精度和双精度。例如写入 `1.0f` 后使用 `Get<float>("zoom")` 或 `Get("zoom", 1.0f)` 读取。跨平台保存整数时优先使用固定宽度类型。需要保存自定义对象时，可先序列化成字符串或字节数组。

## 持久化约定

- 组件以多进程模式打开专用实例 `settings`。同一进程内可从多个线程读写。每次操作独立，跨多次调用的读改写需要调用方协调。进程结束前应停止所有调用，组件会自动关闭实例。
- 文件为 `settings` 和 `settings.crc`。离线迁移时应在所有使用者退出后一起复制，缺少其中一个时组件会拒绝打开。请为组件预留专用目录，避免其他代码单独关闭该实例或调用全局 `MMKV::onExit()`。
- Windows 在目录中保留空文件 `settings.init.lock`，仅在检查和打开文件对时持有锁，避免多个进程同时首次打开时误判文件缺失。该文件不存储设置，迁移时无需复制。
- 每个值使用一条 MMKV 长度编码记录。记录头包含 `X1`、标量或数组标识及元素类型。数值使用小端存储，字符串数组逐项记录 32 位字节长度。类型和值一次写入，覆盖和删除都只操作一个键。直接使用原生 MMKV 数值接口无法解析该格式。组件不自动迁移既有 LevelDB 或原生 MMKV 数据。
- 写入沿用 MMKV 的内存映射机制，无需手工保存。写入成功代表 MMKV 接受了修改，突然断电时最后的写入仍可能丢失。当前构建关闭了加密，适合普通应用偏好设置。

## 构建和验证

在 Windows PowerShell 中从仓库根目录独立构建和安装。

```powershell
xmake f -P components/mmkv -m release --mmkv_stub=n -y
xmake test -P components/mmkv
xmake install -P components/mmkv -o build/mmkv-sdk mmkv
```

MSVC 项目使用 C++20 和与库一致的运行库设置，将安装目录的 `include` 加入头文件搜索路径，并链接 `lib/mmkv.lib`、`shell32.lib`、`ole32.lib` 和 `advapi32.lib`。Windows 测试还会让两个进程同时打开临时目录，检查扩容写入与删除是否对另一进程可见。自动路径测试只查询 Local AppData 下的目标位置，不写入用户配置。

从仓库根目录运行。测试使用临时目录，在独立进程间验证写入、重新打开和删除，也覆盖并发初始化、类型不匹配、损坏记录和目录冲突。

```sh
python3 benchmark/run-clean.py -y --mmkv_only=y -- xmake test mmkv_tests/settings
python3 benchmark/run-clean.py -y --mmkv_only=y --mmkv_stub=y -- xmake test mmkv_tests/unsupported
python3 benchmark/run-clean.py -y -P components/mmkv -- xmake test -P components/mmkv mmkv_tests/settings
```

可通过 `--mmkv=n` 或根目录 `xmake.config.lua` 中的 `mmkv` 开关跳过该组件。用 `--mmkv_stub=y` 可以只编译能力查询。原生构建依赖支持 C++20 和异常的工具链。需要同时编译两种配置的调用方，可使用 `#ifndef XOS_MMKV_STUB` 包住读写代码。
