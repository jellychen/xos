# 系统操作后端

`platform_backend` 是独立的 C++20 系统操作库。宿主链接这个目标，包含 `<platform/adapter.h>`，再调用 `XOS::Platform::CreateBackend()`。用 `System()` 读取运行时标识，用 `Query(...)` 判断当前设备、权限和会话支持的操作。没有实现的操作返回 `ErrorCode::UNSUPPORTED`，对应能力为 `Availability::UNSUPPORTED`。共享后端的系统可以有不同的设备能力。

```lua
add_deps("platform_backend")
```

原生后端依赖 Common，静态 SDK 会包含所需的 Common 库。Unix 后备、Emscripten、WASI 与 Generic 独立构建只编入路径和 UTF-8 校验代码，无需安装 Abseil。使用 xmake 的 `add_deps("platform_backend")` 或下文的 CMake 导入目标可传递依赖。

从仓库根目录可以单独构建并安装平台模块。

```sh
xmake f -P components/platform -m release
xmake build -P components/platform platform_backend
xmake install -P components/platform -o /path/to/sdk platform_backend
```

独立 CMake 项目可以通过 `find_package(NXRPlatform 0.1 CONFIG REQUIRED)` 导入 SDK，再链接 `NXR::platform_backend`。将安装前缀加入 `CMAKE_PREFIX_PATH`。导入目标会传递 C++20 和该构建所需的系统库及框架。附带 Common 静态库的构建还会加载 Abseil。启用了 Linux 托盘的 SDK 通过 `pkg-config` 查找构建时选用的 GIO 组件。

```cpp
#include <platform/adapter.h>

using namespace XOS::Platform;

auto system = CreateBackend({"com.example.pet", {}});
auto temporary = system->GetDirectory(Directory::TEMPORARY);
if (const auto* path = std::get_if<std::filesystem::path>(&temporary)) {
    auto space = system->GetStorageInfo(*path);
    // 读取 StorageInfo，或从同一个结果中获取 Error。
}
```

系统查询和系统控制从公共接口进入。各平台使用的原生接口、系统命令、权限判断和宿主桥接由本模块封装。应用内 UI、渲染和网络通信使用各自的模块。

各操作系统的实现和 `generic` 后备实现放在 `components/platform/backend/impls/`。`<platform/adapter.h>` 汇总系统操作、状态订阅、文件监控、日历提醒和桌面集成的公共声明。平台后端内部的头文件引用相对于包含它的源文件。

## 功能索引

- **平台与资源** · `CreateBackend()`、`IsCurrentSystemSupported()`、`System()`、`GetSystemInfo()`、`GetMemoryInfo()`、`GetStorageInfo()`、`GetStorageVolumes()`、`GetDirectory()`、`GetEnvironmentValue()`、`ListEnvironmentVariables()`。 [系统与资源](#系统cpu磁盘和内存) · [系统目录](#系统目录和应用存储) · [环境变量](#进程环境变量)
- **系统状态** · `GetStatus()`、`Subscribe()`、`GetTrashStatus()`、`GetPowerStatus()`、`GetClockStatus()`、`GetWifiStatus()`、`GetDisplayStatus()`、`SetBrightness()`。 [状态与变化订阅](#状态与变化订阅)
- **蓝牙** · `HasBluetooth()`、`IsBluetoothEnabled()`、`GetBluetoothStatus()`、`SubscribeBluetoothStatus()`、`SetBluetoothEnabled()`、`RequestBluetoothAccess()`。 [蓝牙](#蓝牙)
- **设备与音频** · `GetAudioStatus()`、`GetOutputVolume()`、`SetOutputVolume()`、`SetOutputMuted()`、`SubscribeAudioStatus()`、`GetAudioDevices()`、`HasConnectedAudioDevice()`、`HasMicrophone()`、`HasSpeaker()`、`SubscribeAudioDevices()`、`GetUsbDevices()`、`SubscribeUsbDevices()`。 [剪贴板、USB 和音频设备](#剪贴板usb-和音频设备)
- **摄像头与输入设备** · `GetCameras()`、`GetCameraCount()`、`HasCamera()`、`SubscribeCameras()`、`GetInputDevices()`、`HasInputDevice()`、`SubscribeInputDevices()`、`GetInputMethod()`、`SubscribeInputMethod()`。 [摄像头和输入设备](#摄像头和输入设备) · [当前输入法](#当前输入法)
- **剪贴板、网络接口与文件** · `GetClipboardText()`、`SetClipboardText()`、`SubscribeClipboard()`、`GetNetworkInterfaces()`、`SubscribeNetworkInterfaces()`、`WatchFiles()`。 [剪贴板](#剪贴板usb-和音频设备) · [网卡与本机 IP](#网卡和本机-ip-地址) · [文件监控](#文件监控)
- **桌面输入与托盘** · `GetPointerPosition()`、`RequestPointerAccess()`、`SubscribePointerPosition()`、`SubscribeGlobalInput()`、`RequestGlobalInputAccess()`、`SubscribeGlobalShortcut()`、`AddTrayItem()`。 [鼠标位置](#全局鼠标位置) · [全局输入](#全局键盘和鼠标事件) · [快捷键与托盘](#全局快捷键和系统托盘)
- **桌面启动、进程与会话** · `CreateDesktopShortcut()`、`HasDesktopShortcut()`、`GetLoginStartup()`、`SetLoginStartup()`、`FindProcess()`、`GetProcesses()`、`GetProcessInfo()`、`AcquireSingleInstance()`、`OpenWebPage()`、`OpenPath()`、`OpenFile()`、`RevealPath()`、`OpenSettings()`、`RequestPowerAction()`。 [桌面快捷方式](#桌面快捷方式) · [登录自启动](#登录自启动) · [进程与单实例](#进程枚举和单实例) · [系统分发与电源操作](#系统分发与电源操作)
- **日历与提醒** · `RequestScheduleAccess()`、`ListCalendars()`、`GetCalendarEvents()`、`AddCalendarEvent()`、`AddSystemReminder()`、`ScheduleLocalReminder()`、`CancelLocalReminder()`。 [日历和提醒](#日历和提醒)

## 回调重入

状态、文件监控、快捷键和托盘回调可重新查询状态、创建订阅或取消当前及其他订阅。每个订阅串行交付事件，不同订阅可并行。同一个句柄的取消调用可并发，移动和销毁句柄时由调用方持有独占访问权。

回调和回调捕获对象析构期间调用取消会请求停止，并把仍在使用的资源留到回调结束后释放。`StatusSubscription::CancelAndWait()` 可在外部线程等待清理完成，在回调中返回当前清理状态。原生接口的线程约束继续适用，例如 macOS 的菜单栏发布和快捷键注册、iOS 和 visionOS 的剪贴板文本读写使用主线程。

权限和提醒完成回调可重入后端。一次请求至多交付一次完成结果。Apple 本地提醒按 ID 串行交付完成回调，回调内提交或取消同 ID 请求后的结果会在当前回调退出后交付。

状态、文件监控、全局输入和全局快捷键句柄可显式调用 `Cancel()`。托盘使用 `TrayItem::Remove()`，状态和文件监控还可以用 `CancelAndWait(timeout)` 等待资源释放。单实例锁使用 `SingleInstanceLock::Active()` 查询句柄是否持锁，`Release()` 提前释放。

## 接口约定

各平台使用同一套入口。操作系统、系统版本、硬件或桌面会话明确缺少某项功能时，操作返回 `ErrorCode::UNSUPPORTED`，查询返回 `Availability::UNSUPPORTED`。已确认不支持的状态订阅会直接返回该错误。权限不足使用 `PERMISSION_DENIED`，系统服务暂时不可访问使用 `UNAVAILABLE`。

- `Query()` 提供 `Capability`、`Directory`、`SettingsPage`、`PowerAction`、`ProcessMatch`、`StatusTopic + StatusOperation`、`SystemControl` 和 `ScheduleCapability` 八种查询。返回值区分可用、需要授权、当前环境不可用和平台不支持。系统权限、会话或设备状态变化时，以实际调用结果为准。
- `Result<T>` 保存结果或 `Error`，无返回值的操作使用 `ActionResult`。无效参数使用 `INVALID_ARGUMENT`，同名或排他资源冲突使用 `CONFLICT`，已取消使用 `CANCELLED`，其他系统调用失败使用 `SYSTEM_ERROR`。
- `Query(Capability)` 的入口包括 `SYSTEM_INFO`、`MEMORY_INFO`、`STORAGE_INFO`、`STORAGE_VOLUMES`、`ENVIRONMENT_VARIABLES`、`OPEN_WEB_PAGE`、`OPEN_PATH`、`OPEN_FILE_WITH_APPLICATION`、`CHOOSE_FILE_APPLICATION`、`REVEAL_PATH`、`LOGIN_STARTUP`、`GLOBAL_SHORTCUT`、`GLOBAL_INPUT`、`SYSTEM_TRAY`、`FILE_WATCH`、`PROCESS_LIST`、`SINGLE_INSTANCE`、`DESKTOP_SHORTCUT` 和 `DESKTOP_SHORTCUT_QUERY`。
- 目录接口返回路径，调用者按需创建目录。Windows 和 Linux 的应用目录和登录项使用 `application_id_`。macOS 的应用目录可从主应用的 bundle ID 取值。磁盘空间通过现有路径定位存储卷，容量以字节计。可用内存是平台提供的值或估计值，缺少同等数据时为空。
- 进程查询采用系统可见范围内的精确匹配。macOS 支持 bundle ID，三个桌面平台支持进程名和绝对可执行文件路径。Linux 的进程名来自内核 `comm`，长文件名可用绝对路径查询。访问受限或无法完成枚举时可能返回 `Unknown`。进程状态只代表查询时的快照。
- Windows 和 Linux 的 `Registered` 表示写入了当前应用自己的登录注册。启动时机和桌面策略由系统决定。macOS 使用 `SMAppService` 读取实际的登录项状态，要求 macOS 13 或更高版本以及有效的应用包。Windows 和 Linux 默认注册当前可执行文件，打包器可以传入稳定的 `startup_executable_`。

## 系统分发与电源操作

- `OpenWebPage()` 把 HTTP 或 HTTPS 地址交给系统默认浏览器。用 `OpenPath()` 打开本地文件或目录，用 `RevealPath()` 在系统文件管理器中定位。Linux 的外部打开入口依赖可用的桌面服务。接口成功表示系统接受了请求。
- `OpenSettings()` 支持查询和打开系统设置入口。可选择首页 `HOME`、关于 `ABOUT`、显示 `DISPLAY`、声音 `SOUND`、存储 `STORAGE`、`WIFI`、`BLUETOOTH`、应用列表 `APPS`、本应用 `THIS_APP`、日期时间 `DATE_TIME`、电池 `BATTERY` 和修改系统设置授权页 `WRITE_SYSTEM_SETTINGS`。用 `Query(SettingsPage)` 检查所选页面。可用页面随系统版本、宿主和桌面环境变化。
- `RequestPowerAction()` 支持查询并提交关机 `SHUTDOWN`、重启 `RESTART`、睡眠 `SLEEP`、锁屏 `LOCK` 和注销 `LOG_OUT`。Windows 使用系统会话和电源接口。macOS 通过登录窗口提交关机、重启和注销，睡眠取决于系统电源管理。Linux 通过 `systemd-logind` 查询和执行电源操作，注销还取决于桌面会话。普通移动应用缺少系统电源控制权限。 [systemd-logind D-Bus 接口](https://www.freedesktop.org/software/systemd/man/latest/org.freedesktop.login1.html)
- Linux 的电源查询区分操作可用、需要认证、当前调用方被拒绝以及硬件或驱动不支持。系统阻止操作或服务无法响应时返回 `UNAVAILABLE`。 [logind 能力查询](https://www.freedesktop.org/software/systemd/man/latest/org.freedesktop.login1.html)

### 为单个文件选择打开方式

`OpenFile(path)` 使用系统关联。`OpenFile(path, {FileOpenMode::SPECIFIC_APPLICATION, id})` 指定应用。`OpenFile(path, {FileOpenMode::CHOOSE_APPLICATION, {}})` 发起系统应用选择。路径必须指向普通文件，方式只作用于这次打开。调用方可先用 `Query(Capability::OPEN_PATH)`、`OPEN_FILE_WITH_APPLICATION` 或 `CHOOSE_FILE_APPLICATION` 查询对应能力。

- **Windows** 使用有 `open` 动作的 ProgID 或注册在 Shell `Applications` 下的 `.exe` 文件名。选择器由 Windows Shell 提供。调用线程已初始化为 MTA 时，后端会把 Shell 请求交给临时 STA 线程。 [Microsoft Shell 注册类型和选择器](https://learn.microsoft.com/en-us/windows/win32/api/shellapi/ns-shellapi-shellexecuteinfow) · [SHOpenWithDialog](https://learn.microsoft.com/en-us/windows/win32/api/shlobj_core/nf-shlobj_core-shopenwithdialog)
- **macOS** 用 bundle ID，例如 `com.apple.TextEdit`。选择器使用 AppKit 的应用选择面板，由已初始化 AppKit 的主线程调用。 [NSWorkspace](https://developer.apple.com/documentation/appkit/nsworkspace)
- **Linux** 使用已安装应用的 `.desktop` ID，例如 `org.gnome.TextEditor.desktop`。这两种显式打开方式需要构建时检测到 `gio-unix-2.0`，与托盘构建选项独立。可连接用户会话总线的后台进程可以直接调用第 3 版或以上的 OpenURI portal，由系统显示选择器。 [XDG Desktop Portal](https://flatpak.github.io/xdg-desktop-portal/docs/doc-org.freedesktop.portal.OpenURI.html)
- **Android** 使用包名，例如 `com.example.viewer`。宿主合并新版 Android manifest，有已启动且未停止的 Activity 时，可将 `filesDir` 或 `cacheDir` 下的文件以临时、只读的内容 URI 交给查看器或选择器。 [Android 文件 URI 权限](https://developer.android.com/training/secure-file-sharing/share-file)
- **iOS 与 visionOS** 在前台 UIKit 主线程提供系统「打开方式」菜单。按应用 ID 指定处理器和按默认关联打开返回 `UNSUPPORTED`。HarmonyOS、watchOS、tvOS、WASI 等其余目标当前返回 `UNSUPPORTED`。 [UIKit 文档交互菜单](https://developer.apple.com/documentation/uikit/uidocumentinteractioncontroller)

系统接受请求后，应用启动和文件读取仍可能由系统异步完成。桌面选择器取消可返回 `CANCELLED`。找不到指定应用或当前无桌面会话时返回 `UNAVAILABLE`。查询能力只检查对应机制的可用性，应用 ID 与具体文件在打开时解析。

## 平台选择和能力边界

下表列出 `components/platform` 独立入口的目标。交叉编译时选用目标系统的编译器、SDK 和 C++20 运行库。`--target_os` 选择参与编译的源文件与系统库，实际身份由目标编译器和运行时决定。

| 系统 | xmake 平台或交叉目标 | `OperatingSystem` 与可用范围 |
| --- | --- | --- |
| Windows | `-p windows` 或 `-p mingw` | `WINDOWS`，Win32 桌面 |
| macOS | `-p macosx` | `MACOS`，原生桌面 |
| Linux | `-p linux` | `LINUX`，桌面能力受会话和可选依赖限制 |
| Android、Wear OS | `-p android` | `ANDROID_OS`、`WEAR_OS`，接入 Android 宿主后可识别手表特性 |
| iOS、iPadOS | `-p iphoneos` | `IOS` 与 `IPADOS` 同值，共享 UIKit 后端 |
| watchOS、tvOS、visionOS | `-p watchos`、`-p appletvos`、`-p applexros` | `WATCHOS`、`TVOS`、`VISIONOS`，各自按目标框架构建 |
| HarmonyOS/OpenHarmony | `-p harmony` | `HARMONYOS` 与 `OPENHARMONY` 同值，支持原生运行时的穿戴设备可返回 `HARMONYOS_WEARABLE` |
| FreeBSD、NetBSD、OpenBSD、DragonFly BSD、其他 BSD | 本机 `-p bsd`，交叉目标 `freebsd`、`netbsd`、`openbsd`、`dragonfly`、`bsd` | `FREEBSD`、`NETBSD`、`OPENBSD`、`DRAGONFLY_BSD`、`BSD_OS`，Unix 基础能力、单实例锁与 XDG 快捷方式 |
| Solaris | `-p solaris` 或交叉目标 `solaris` | `SOLARIS` 与 `SUNOS` 同值，Unix 基础能力与 XDG 快捷方式 |
| AIX | `-p cross --target_os=aix` | `AIX`，Unix 基础能力 |
| Haiku | `-p haiku` 或交叉目标 `haiku` | `HAIKU`，Unix 基础能力与 Tracker 快捷方式 |
| Cygwin | `-p cygwin` 或交叉目标 `cygwin` | `CYGWIN_OS`，使用 POSIX 路径和环境。回调重入保护要求编译器为该目标提供 `thread_local`，本地交叉编译使用 Clang 23 和 `-femulated-tls` |
| Emscripten | `-p wasm -a wasm32 --emsdk=<路径>` | `EMSCRIPTEN_RUNTIME`，虚拟文件系统、环境和时钟 |
| WASI | `-p cross -a wasm32 --toolchain=wasi --target_os=wasi --sdk=<路径>` | `WASI`，宿主授予的目录、环境和时钟 |
| Generic | `-p cross --target_os=generic` | `GENERIC`，C++20 时钟、采样订阅、临时目录和按路径查询存储空间 |

Unix 基础能力按目标 SDK 提供的接口启用，包括系统名称、版本、架构、CPU 数量、物理内存总量、目录、环境变量、存储空间、时钟和本机接口信息。没有桌面目录时，快捷方式可能暂不可用。未知内核仍可通过 `GetSystemInfo()` 返回原始内核名。显式 Generic 不探测构建主机的 POSIX 能力，需要支持线程和文件系统的 C++20 标准库。WASI 和未启用线程的 Emscripten 支持时钟读取，订阅返回 `UNSUPPORTED`。文件监控仅在 Windows、macOS 和 Linux 原生后端启用。

## 系统目录和应用存储

`GetDirectory(Directory)` 返回系统登记或当前应用可见的绝对路径。`Query(Directory)` 可区分可用、暂不可用、需要授权和不支持。目录查询不负责创建业务子目录，写入时以文件操作的结果为准。

- 用户目录包括 `HOME`、`DOWNLOADS`、`DESKTOP`、`DOCUMENTS`、`PICTURES`、`MUSIC`、`VIDEOS`、`PUBLIC_SHARE` 和 `TEMPLATES`，以各系统实际提供的目录为准。
- 写应用数据使用 `DATA`，设置使用 `CONFIGURATION`，可清理内容使用 `CACHE`，短期文件使用 `TEMPORARY`。`LOCAL_APP_DATA` 返回系统的本地应用数据基址或应用沙盒根，Windows 还提供 `ROAMING_APP_DATA` 和 `SHARED_APP_DATA`。Linux 提供 `STATE` 和会话内的 `RUNTIME`。
- Windows 使用 Known Folders，macOS 使用 Foundation。Linux 和通用 Unix 读取 XDG 配置，保留用户重定向的路径。已禁用的目录报告不支持，未配置时仅在常用目录实际存在的情况下返回路径。
- Apple 移动目标的 `HOME` 是应用沙盒，受支持的 `DOCUMENTS` 也是应用内目录。tvOS 的可清理目录适合临时存储。Android 和 Wear OS 提供应用私有目录，共享下载文件通过 Android 存储接口访问。HarmonyOS 优先使用系统的应用上下文路径，下载、桌面和用户文档取决于设备和系统版本。
- WASI 从宿主映射的绝对 `HOME` 和 `XDG_*_HOME` 基址解析家目录及应用存储。未配置 `XDG_*_HOME` 时使用 `HOME` 下的标准 XDG 子路径。应用路径按应用 ID 分隔，调用方可以在已映射的基址下创建子目录。`TEMPORARY` 使用绝对 `TMPDIR`，未设置时使用 `/tmp`。未映射、权限不足和相对路径会返回相应错误。
- Emscripten 从虚拟文件系统解析 `HOME` 和应用目录。默认文件系统中的数据随运行实例结束而清除。浏览器宿主可挂载持久存储并同步数据。 [Emscripten 文件系统](https://emscripten.org/docs/api_reference/Filesystem-API.html)

```cpp
using namespace XOS::Platform;
auto system = CreateBackend({.application_id_ = "com.example.pet"});
auto data = system->GetDirectory(Directory::DATA);
if (const auto* directory = std::get_if<std::filesystem::path>(&data)) {
    auto saveFile = *directory / "settings.json";
}
```

## 进程环境变量

`Query(Capability::ENVIRONMENT_VARIABLES)` 可查询支持情况。`GetEnvironmentValue(name)` 读取一个变量，缺失时返回 `std::nullopt`，已设置为空时返回空字符串。`ListEnvironmentVariables()` 返回当前进程环境的独立快照。应用启动方式和沙盒会决定能读取哪些变量。

```cpp
auto system = XOS::Platform::CreateBackend();
auto path = system->GetEnvironmentValue("PATH");
auto variables = system->ListEnvironmentVariables();
```

Windows 使用 UTF-8 并按系统规则忽略名称大小写。POSIX 保留原始字节并区分大小写。进程内调用 POSIX 接口修改环境时，调用方须与读取同步。快照可能含令牌或凭据，应避免整份写入日志。

## 系统、CPU、磁盘和内存

`System()` 返回后端识别到的系统枚举。`GetSystemInfo()` 读取系统名称、版本、架构、逻辑 CPU 数，以及系统提供的 CPU 型号和运行时间。运行时间以秒计。`IsCurrentSystemSupported()` 返回当前构建的组件支持级别，单项功能以 `Query(Capability)` 为准。

`GetStorageVolumes()` 枚举当前进程可见的卷或挂载记录，包含原生标识、挂载路径、文件系统、来源和系统能报告的卷标签、只读、本地及可移动状态。Linux、Android 和 HarmonyOS 返回当前进程的挂载命名空间，Apple 平台读取系统可见的挂载表，Windows 按卷 GUID 枚举。没有卷枚举提供者的平台返回 `UNSUPPORTED`。

`GetStorageInfo(path)` 按路径读取容量、当前用户可用空间和文件系统报告的空闲空间。能从同一口径计算时也返回已用空间。Windows 的用户配额可能导致容量与整个卷的空闲量口径不同，因此已用字段留空。

`GetMemoryInfo()` 返回物理内存，系统能提供时还返回可用、空闲、估算已用、页大小、缓存和缓冲区、活跃和非活跃页、锁定和压缩页、交换空间及提交量。所有容量按字节报告，缺少的计数器为空。Android 和 HarmonyOS 在 procfs 受限时回退到物理容量与页大小。Apple 移动平台使用可公开获取的物理容量与页大小。

## 全局键盘和鼠标事件

`SubscribeGlobalInput()` 可选择键盘、鼠标或两者，在当前桌面会话中观察键盘按下和松开、鼠标移动和拖动、按键以及滚轮。回调由后台工作线程串行交付，用户可以持有句柄或调用 `Cancel()` 停止监听。键码和修饰键状态来自原生系统，接口不生成输入文本。

回调积压造成应用队列丢事件，或 macOS 输入监听被系统暂时挂起后恢复时，回调会先收到已接受的事件，再收到 `EVENTS_DROPPED`，随后继续正常交付。收到该标记后应清空应用维护的按键、修饰键和鼠标按钮状态，因为按下和松开的配对可能已经中断。原生来源终止时会收到 `SOURCE_LOST`，应用可以释放旧句柄并重新订阅。这两个标记只填充 `kind_`。

全局输入和快捷键支持 `CancelAndWait(timeout)`，托盘支持 `RemoveAndWait(timeout)`。调用会立即请求停止交付。返回 `false` 表示回调或原生清理仍在进行，可保留句柄稍后再检查。传 `0ms` 可查询进度，回调内调用也不会等待。macOS 的快捷键和菜单栏可能需要主线程事件循环处理已经排队的原生移除。

- Windows 使用只读低层钩子。macOS 使用只读事件监听，并通过 `Query(Capability::GLOBAL_INPUT)` 报告输入监控授权。应用可在主线程处理用户操作时调用 `RequestGlobalInputAccess()`。
- Linux 需要本地 X11、XInput 2.1 及对应的 XCB 开发和运行依赖。滚轮以 X11 按钮步进事件提供。原始事件没有绝对坐标，应用可用 `SubscribePointerPosition()` 同时订阅位置。
- Wayland 和其他没有全局输入提供者的平台返回 `UNSUPPORTED`。支持桌面全局组合键的业务可继续使用 `SubscribeGlobalShortcut()`。

安装了 Xvfb 和 XCB XInput、XTEST 依赖的 Linux 可通过 `--nxr_platform_linux_input_tests=y` 启用独立 X 服务器上的输入验收。

## 进程枚举和单实例

`FindProcess()` 支持按应用标识 `APPLICATION_ID`、绝对可执行路径 `EXECUTABLE_PATH` 或进程名 `PROCESS_NAME` 查找。`Query(ProcessMatch)` 可检查匹配方式，查询结果区分 `RUNNING`、`NOT_RUNNING` 和 `UNKNOWN`。

Windows、macOS 和 Linux 可通过 `GetProcesses()` 获取当前会话可见的进程快照，通过 `GetProcessInfo(pid)` 按 PID 查询单个进程。记录按 PID 排序，包含系统能提供的进程名、父 PID、可执行文件路径、用户 ID、启动时间、累计用户及内核 CPU 时间、常驻内存和线程数。受保护字段留空。权限、沙箱和 PID 命名空间会限制能看到的范围，进程退出后 PID 可能被复用。

在应用启动入口获取 `AcquireSingleInstance()`，并持有核验成功的句柄直至应用结束。再次启动时，新实例会收到 `ErrorCode::CONFLICT`，可据此退出。Windows 和 POSIX 目标都使用应用数据目录下的系统文件锁，进程异常退出后系统会释放锁。锁文件可以保留在数据目录中。各入口必须使用同一个应用 ID 和数据目录。未接入默认数据目录的宿主可传入自己的绝对应用数据路径。

```cpp
auto system = XOS::Platform::CreateBackend({.application_id_ = "com.example.app"});
auto instance = system->AcquireSingleInstance();
if (const auto* error = std::get_if<XOS::Platform::Error>(&instance)) {
    return error->code_ == XOS::Platform::ErrorCode::CONFLICT ? 0 : 1;
}
// Keep instance in scope during application startup and the main loop.
```

## 移动端宿主

Android 把后端构建为 `libplatform_backend.so`。安装后的 `share/nxr/platform/android-host` 包含宿主 Gradle 库、manifest 和 R8 规则。该库注册启动组件来加载原生库并保存应用上下文。业务 C++ 通过 `CreateBackend()` 调用共享库公开的适配器接口。

配置发行构建时指定共享 C++ 运行库。将 `arm64-v8a` 替换为宿主需要打包的 ABI。

```sh
xmake f -P components/platform -p android -a arm64-v8a --ndk=/path/to/ndk --runtimes=c++_shared -m release
xmake build -P components/platform platform_backend
xmake install -P components/platform -o /path/to/android-sdk platform_backend
```

在宿主项目的 `settings.gradle.kts` 加入模块路径，并在应用的 `build.gradle.kts` 依赖该模块。使用宿主配置的 Android Gradle 插件版本。

```kotlin
// settings.gradle.kts
include(":nxr-platform-host")
project(":nxr-platform-host").projectDir = file("path/to/pet/components/platform/backend/impls/android/host")

// app/build.gradle.kts
dependencies {
    implementation(project(":nxr-platform-host"))
}
```

宿主应用按 ABI 打包 xmake 构建的 `libplatform_backend.so` 和同一套 NDK 的 `libc++_shared.so`。宿主其他链接该库的 native 目标也使用 `c++_shared`。打开网页和设置时，宿主应用应处于可见状态。Android 的临时目录使用私有缓存目录。

iPhone 和 iPad 共享 iOS 后端和设备 SDK，`System()` 在两者上均返回 `OperatingSystem::IOS`。iOS、iPadOS 和 visionOS 的网页和本应用设置入口在应用活跃时由后端提交给系统。从后台线程调用时，后端会把请求投递到主线程。基础信息和沙盒目录可通过默认工厂查询。

## 穿戴、空间计算和电视设备

- watchOS 返回 `OperatingSystem::WATCHOS`。支持沙盒目录、存储空间、系统信息、内存、时钟、电池电量和充电状态、蓝牙状态、应用音频输出音量及路由、日历读取和本地通知提醒。电量和充电状态通过采样获取，watchOS 9 起接收低电量模式变化的原生通知。系统日历写入、系统提醒事项、托盘、全局输入和文件监听返回 `UNSUPPORTED`。
- Wear OS 使用 Android 宿主。声明 `android.hardware.type.watch` 的 Android 运行时返回 `OperatingSystem::WEAR_OS`。场景所需的硬件、系统 API 和授权由后端检查，应用继续使用相同的状态和操作接口。
- HarmonyOS 原生应用运行时将设备类型报告为 `wearable` 或 `liteWearable` 时，返回 `OperatingSystem::HARMONYOS_WEARABLE`。具体能力由设备上的 NDK 接口决定。只能运行轻量应用且无法载入 C++ 库的设备需要相应宿主适配。
- visionOS 返回 `OperatingSystem::VISIONOS`。接入沙盒目录、系统信息、内存、存储空间、时钟、供电、蓝牙、应用音频、剪贴板、日历和提醒，以及打开网页和本应用设置。头显物理亮度、全局输入、托盘和文件监听返回 `UNSUPPORTED`。
- tvOS 返回 `OperatingSystem::TVOS`。支持临时目录、可清理的缓存目录、存储空间、系统信息、内存和时钟。时钟、蓝牙和应用音频状态支持通知，音频设备限当前会话可见的端口。持久应用目录、文件监听、输出音量写入和系统日历接口返回 `UNSUPPORTED`。[Apple TV 文件存储范围](https://developer.apple.com/videos/play/wwdc2023/10256/)

watchOS、tvOS 和 visionOS 分别使用其 Xcode SDK 构建。以下命令面向设备。模拟器将 `--appledev` 改为 `simulator`，Apple Silicon 模拟器使用 `-a arm64`。

```sh
xmake f -P components/platform -p watchos -a arm64_32 --appledev=watchtv --target_minver=9.0 -m release
xmake build -P components/platform platform_backend
xmake f -P components/platform -p applexros -a arm64 --target_minver=1.0 -m release
xmake build -P components/platform platform_backend
xmake f -P components/platform -p appletvos -a arm64 --appledev=appletv --target_minver=15.0 -m release
xmake build -P components/platform platform_backend
```

Garmin Connect IQ、Fitbit OS 等使用各自应用运行时的设备需要独立宿主。当前的 C++ 静态库无法直接部署到这些运行时。Tizen 穿戴设备尚无专用后端。

## 状态与变化订阅

订阅入口无需调用进程拥有焦点或前台窗口。桌面输入、输入法和托盘等能力仍取决于用户登录会话、系统权限以及目标平台的原生接口。macOS 需要主事件循环来接收部分系统通知，Android 和 Apple 移动设备需要宿主进程仍能被系统调度。

Android 10 及以上系统可以屏蔽无焦点应用的剪贴板元数据。无法确认当前 revision 时，订阅报告 `UNAVAILABLE` 并继续等待可用的事件或采样。iOS 从系统主屏读取亮度，无需活跃窗口。写入亮度仍要求主屏上的活跃场景。

Android 14 起，系统可能延迟或合并缓存进程的动态广播。宿主需要在应用保持可运行的后台生命周期内持有订阅，进程恢复后可主动读取最新快照。 [Android `registerReceiver` 行为](https://developer.android.com/reference/android/content/Context#registerReceiver(android.content.BroadcastReceiver,android.content.IntentFilter))

`GetStatus(topic)` 和 `Subscribe(topic, callback)` 支持统一的状态主题。`Query(StatusTopic, StatusOperation::READ)` 查询读取能力，`StatusOperation::SUBSCRIBE` 查询订阅能力和预计来源。回调的 `StatusEvent::source_` 提供实际来源。快照中的空字段表示数据源无法判断该字段。

- `TRASH` 读取垃圾桶是否为空及观察范围，`POWER` 读取电池、接电和充电状态，`CLOCK` 读取系统 UTC 时间、时区和偏移。可分别调用 `GetTrashStatus()`、`GetPowerStatus()` 和 `GetClockStatus()`。
- `BLUETOOTH` 读取蓝牙开关状态，`AUDIO` 读取默认输出音量和静音，`WIFI` 读取本机 Wi-Fi 链路与信号强度，`DISPLAY` 读取支持的亮度。读取可使用 `GetBluetoothStatus()`、`GetAudioStatus()`、`GetWifiStatus()` 和 `GetDisplayStatus()`。
- `CALENDAR` 读取日历和提醒存储的访问状态，`POINTER` 读取全局鼠标位置，`CLIPBOARD` 读取剪贴板版本。
- `USB`、`AUDIO_DEVICES`、`CAMERAS`、`INPUT_DEVICES`、`NETWORK_INTERFACES` 和 `INPUT_METHOD` 分别提供 USB、音频端点、摄像头、输入设备、网卡地址和当前输入法的快照与变化。

`Query(SystemControl)` 独立查询控制能力。`ENABLE_BLUETOOTH`、`DISABLE_BLUETOOTH` 和 `REQUEST_BLUETOOTH_ACCESS` 对应 `SetBluetoothEnabled()` 和 `RequestBluetoothAccess()`。`OUTPUT_VOLUME`、`OUTPUT_MUTE` 和 `BRIGHTNESS` 对应 `SetOutputVolume()`、`SetOutputMuted()` 和 `SetBrightness()`。音量和亮度使用 0 至 100 的百分比。`REQUEST_POINTER_ACCESS` 和 `CLIPBOARD_TEXT` 对应 `RequestPointerAccess()` 和 `SetClipboardText()`。

### 当前输入法

使用 `GetInputMethod()` 获取系统选中的键盘输入源，使用 `SubscribeInputMethod()` 接收初始值、切换前后的快照和读取错误。可用性通过 `Query(StatusTopic::INPUT_METHOD, StatusOperation::READ)` 和 `StatusOperation::SUBSCRIBE` 查询。`InputMethodStatus::id_` 是平台标识，`mode_id_` 和 `name_` 在来源提供时填充。显示名称变化不会单独触发切换回调。后台事件可能合并，回调报告刷新时实际读到的选中状态。

- macOS 使用 Text Input Sources 的选中输入源和分发通知。宿主需运行主事件循环，以便后台查询和订阅在主线程读取状态。
- Windows 使用本进程可见的 Text Services Framework 键盘配置和激活通知。
- Android 和 Wear OS 使用当前 Android 用户选中的输入法组件及设置变化通知。应用需同时更新原生库和 Android 宿主。
- Linux 支持 IBus 和 Fcitx 5。IBus 有本地事件源时使用原生辅助观测，Fcitx 5 使用周期查询。无法确定当前会话使用哪一个服务时返回 `UNAVAILABLE`。
- 当前其他后端返回 `UNSUPPORTED`。HarmonyOS 的此项系统接口位于 ArkTS 输入法服务，现有 C++ 宿主尚未接入。

`platform_status_recovery_tests/status_accuracy` 使用受控数据验证全部状态主题。macOS 的原生切换测试需要两个已启用的输入源，通过 `platform_macos_input_method_tests/switch` 单独运行并恢复原选择。
Linux 的 `platform_linux_input_method_tests/input_method` 使用隔离的命令环境验证输入源选择及采样回调。macOS 发布组的 `background_shortcut` 验证无窗口进程从后台线程注册、取消并重新注册快捷键。Android 模拟器使用 `sh benchmark/platform/verify-android-input-method.sh <SDK 安装目录> <模拟器序列号>` 验证无焦点服务接收输入法切换和恢复回调。测试结束后移除临时输入法。

```cpp
using namespace XOS::Platform;

auto system = CreateBackend();
auto initial = system->GetPowerStatus();
auto subscription = system->Subscribe(StatusTopic::POWER, [](const StatusEvent& event) {
    if (const auto* snapshot = std::get_if<StatusValue>(&event.current_)) {
        if (const auto* power = std::get_if<PowerStatus>(snapshot)) {
            // 使用电量、接电与充电状态。空字段代表当前数据源无法判断。
        }
    }
});
// 保留返回的 StatusSubscription。调用 Cancel() 或销毁句柄即可取消。
```

订阅先发初始快照，之后在后台线程串行回调。回调抛出 C++ 异常后，订阅仍会接收后续更新。系统时钟报告跳变、时区或 UTC 偏移变化，普通秒数增长不触发回调。日历数据变化通过 `StatusEventReason::INVALIDATED` 通知。收到后可用日历查询接口重新读取所需的时间区间，即使日历访问权限快照和上一条事件相同。

原生通知到达时会立即唤醒订阅并刷新快照。订阅支持以下三种观测来源。

- `NATIVE` 由原生通知触发更新。
- `NATIVE_AND_SAMPLED` 同时接收原生通知并按间隔采样，用于原生通知只覆盖部分字段的状态。
- `SAMPLED` 按间隔读取快照。原生源暂时失效时可进入这一模式，并尝试重新连接。

采样间隔默认 2 秒，可通过 `SubscribeOptions` 调整。使用 `std::chrono::milliseconds::max()` 关闭周期采样。原生源仍会单独尝试连接，连接成功后刷新并报告观测来源变化。一组接近的系统通知可能合并为一次刷新。没有周期读取时，系统读取失败或服务暂时不可用会触发退避重试，恢复后继续按原来的方式观测。权限错误和不支持只按订阅原有的更新条件重新查询。

外部线程调用 `Cancel()` 会等待正在执行的回调结束，并释放回调捕获的对象。后端回调或其捕获对象的析构函数也可以发起取消，正在执行的回调允许先返回再释放资源，以免互相等待。已经启动的系统读取可以在后台结束。宿主退出时可调用 `CancelAndWait(timeout)`，确认该订阅的原生注册和回调对象已经释放。超时返回 `false` 时，取消请求仍然有效，可在之后用同一个句柄再次等待。后端回调中调用该接口会立即返回当前清理状态。

- macOS 接入垃圾桶目录、供电、时钟、CoreBluetooth、CoreAudio、CoreWLAN、显示拓扑和 EventKit 通知。持续亮度变化由采样补足。
- iOS 和 visionOS 接入电池、时钟、蓝牙、输出音量和路由、剪贴板及 EventKit 通知。iOS 另外接入前台屏幕亮度。普通应用的 Wi‑Fi 信号强度不可用。
- watchOS 接入时钟、蓝牙、音频路由及 EventKit 通知。电量和充电状态通过采样补足，支持低电量模式的系统同时接收原生通知。
- Windows 接入 Shell 回收站、供电与时钟消息、WASAPI、原生 WLAN、可用的 WinRT Radio 及 WMI 显示亮度事件。显示器和驱动决定亮度数据来源。
- Linux 使用内核文件、时钟和设备事件，以及系统存在时的桌面垃圾桶、BlueZ、NetworkManager 和 PulseAudio 事件源。
- Android 使用宿主广播、内容观察器和音频设备回调。音量变化也通过周期采样补足。
- HarmonyOS 使用 CommonEvent 订阅系统时间和供电变化，并在支持的版本上使用 AudioKit 订阅媒体音量变化。

- 垃圾桶结果包含实际范围。Windows 查询 Shell 回收站，macOS 查询主卷垃圾桶，Linux 可用 GIO 时使用桌面垃圾桶并在需要时回退到 XDG 主目录，Android 仅查询可见的回收媒体。
- Linux 供电查询忽略内核标记为外设的供电，识别固定和可编程 USB-PD 输入。外接电源无法确定时保留空字段。多个已知输入类型同时在线时，`external_power_` 为真，`source_` 为 `UNKNOWN`。
- Windows 输出音量使用系统端点，Linux 使用 WirePlumber 默认输出，Android 调整媒体流，macOS 查询可写的输出设备属性。iOS 和 HarmonyOS 原生接口提供音量读取。Windows 使用支持亮度控制的主显示器设备，macOS 使用公开 IOKit 参数，Linux 使用可访问的背光设备，Android 使用系统亮度设置值，iOS 使用当前前台窗口场景的亮度。
- Android 蓝牙在允许时可交由系统确认开启，API 33 起本适配器将直接关闭标记为不支持。Android 的系统亮度写入需要「修改系统设置」权限，可以用 `OpenSettings(SettingsPage::WRITE_SYSTEM_SETTINGS)` 打开对应授权页。Apple 宿主在 `Info.plist` 声明 `NSBluetoothAlwaysUsageDescription` 后，可调用 `RequestBluetoothAccess()` 走系统授权。
- Windows 蓝牙使用可用的 C++/WinRT Radio SDK。macOS 使用 CoreWLAN 读取 RSSI，Windows Native Wi‑Fi 和 Linux NetworkManager 回传系统质量值，Android 回传可访问链路的 RSSI。iOS 的普通应用缺少通用 RSSI 入口。Wi‑Fi 接口只读取本机链路状态。

## 蓝牙

`HasBluetooth()` 确认系统可见的适配器是否存在，适配器关闭时仍可返回 `true`。`false` 表示系统明确报告无适配器。`GetBluetoothStatus()` 返回完整状态，包括开、关、切换中、仅低功耗、无适配器和暂时不可用。`IsBluetoothEnabled()` 读取已稳定的主开关，切换期间返回 `UNAVAILABLE`。`SubscribeBluetoothStatus()` 先回调初始快照，再在后台工作线程回调状态变化和读取错误。快速变化可能合并成最新快照。应用窗口无需有焦点，宿主仍须正常运行并具备系统权限。

`SetBluetoothEnabled(bool)` 成功表示请求已提交，最终开关状态以读取和订阅为准。可用 `Query(SystemControl::ENABLE_BLUETOOTH)` 和 `Query(SystemControl::DISABLE_BLUETOOTH)` 分开检查能力。

- Windows 使用 C++/WinRT Radio 查询、切换和订阅，取决于 SDK、系统策略和进程架构。Linux 通过本地 BlueZ 读取和设置 `Powered`，使用 D-Bus 通知并支持采样回退。 [Windows Radio API](https://learn.microsoft.com/en-us/uwp/api/windows.devices.radios.radio)
- macOS、iOS、tvOS、watchOS 和 visionOS 通过 CoreBluetooth 读取和监听状态。宿主声明 `NSBluetoothAlwaysUsageDescription` 并保持主事件循环运行。系统开关控制返回 `UNSUPPORTED`。 [CoreBluetooth 状态](https://developer.apple.com/documentation/corebluetooth/cbmanagerstate)
- Android 和 Wear OS 通过系统特性判断硬件，通过广播跟踪开关。直接关闭仅在系统和授权允许的旧版本可用，Android 13 及以上本适配器返回 `UNSUPPORTED`。开启在可见宿主中提交系统确认，Android 12 及以上读取和控制可能需要 `BLUETOOTH_CONNECT`。 [Android 蓝牙设置](https://developer.android.com/develop/connectivity/bluetooth/setup)
- HarmonyOS 从 API 13 起动态使用 NDK 读取并支持采样订阅。安装包的 `share/nxr/platform/harmonyos-host/bluetooth.ets` 提供 `PlatformBluetoothHost`。应用在自己的 Node-API 模块导出 `BindHarmonyBluetooth` 和 `ReportHarmonyBluetoothState`，将两个函数传入该宿主类。宿主申请 `ohos.permission.ACCESS_BLUETOOTH`，在前后台切换时调用 `SetForeground()`，销毁时调用 `Close()`。后台仍接收状态变化，系统确认开关请求由前台 Ability 提交。 [HarmonyOS NDK](https://developer.huawei.com/consumer/en/doc/harmonyos-references/capi-oh-bluetooth-h/) · [HarmonyOS ConnectivityKit](https://developer.huawei.com/consumer/en/doc/harmonyos-references/js-apis-bluetooth-access/)
- 未提供适配器接口的运行环境返回 `UNSUPPORTED`。读取受权限限制时返回 `PERMISSION_DENIED`，服务暂时不可用时返回 `UNAVAILABLE`。

## 文件监控

Windows、Linux 和 macOS 支持 `WatchFiles()`。其他平台的 `Query(Capability::FILE_WATCH)` 和 `WatchFiles()` 直接返回 `UNSUPPORTED`。

用 `WatchFiles()` 监听单个文件或目录，回调接收 `CREATED`、`MODIFIED`、`DELETED` 和扫描失败时的 `ERROR`。目录默认只观察直接子项。开启 `recursive_` 后会观察子目录，目录符号链接作为单个条目处理。事件路径为绝对路径，指定路径是否可读由 `WatchFiles()` 返回。

```cpp
auto watch = system->WatchFiles(
    "/path/to/observed-directory",
    [](const XOS::Platform::FileEvent& event) {
        if (event.kind_ == XOS::Platform::FileEventKind::CREATED) {
            // Handle the new entry at event.path_.
        }
    },
    {.recursive_ = true});
```

保留返回的订阅句柄即可继续监听。外部线程调用 `Cancel()` 或销毁句柄会等待正在执行的回调结束及原生资源释放。需要限制等待时间时可调用 `CancelAndWait(timeout)`。返回 `true` 表示原生注册和回调捕获对象均已释放，返回 `false` 表示已请求取消，可以保留句柄稍后再次等待。后端回调内发起取消会立即返回当前清理状态。单个文件可以在监听开始时尚未创建，其父目录需要可读。

Windows 使用 `ReadDirectoryChangesW` 和 IOCP，Linux 使用 inotify，macOS 使用 FSEvents。Linux 递归监听会注册真实子目录，目录结构变化或事件队列溢出时会重建监听。适配器会在原生通知后合并扫描，同时按 `interval_` 定期核对，默认间隔为 250 毫秒。原生注册暂不可用时继续通过扫描检测变化，并自动重试注册。

已有条目用作基线。重命名按旧路径删除和新路径创建报告。能获取文件标识时，同路径的文件替换报修改。目录替换会先报告旧目录及监控范围内的子项删除，再报告新目录及其子项创建。监控路径暂时消失时，订阅会绑定到最近存在的上级目录，并独立核对目录身份以便及时恢复。两次扫描之间的变化可能合并，短暂创建后立即删除的条目可能没有回调。扫描失败会报告 `ERROR` 并保留最近一次完整快照供重试使用。

需要限制大型目录的快照大小时，使用 `WatchFilesWithLimit(path, callback, options, maxSnapshotEntries)`。每份快照的条目数包含根路径，传 `0` 沿用现有行为。初次扫描超限直接返回 `RESOURCE_EXHAUSTED`，后续超限通过 `ERROR` 回调报告，回到上限内后与最近一次完整快照比较。Linux 的递归 inotify 注册也遵守这个上限。超过预算会释放部分注册，由采样继续检测并按原有间隔尝试恢复原生监听。

在各桌面系统上可分别运行 `xmake test -P components/platform platform_file_watch_tests/file_changes` 和 `xmake test -P components/platform platform_file_watch_tests/native_notifications`。原生通知测试使用 30 秒的扫描周期，验证递归事件、新建子目录以及同路径替换目录的回调。

## 剪贴板、USB 和音频设备

公共接口由 `platform/adapter.h` 导出。可用 `Query(StatusTopic, StatusOperation)` 检查 `CLIPBOARD`、`USB`、`AUDIO_DEVICES` 和 `AUDIO`，用 `Query(SystemControl::CLIPBOARD_TEXT)` 查询剪贴板写入能力。

- `GetClipboardText()` 和 `SetClipboardText()` 读写最多 64 KiB 的 UTF-8 纯文本。空字符串是有效内容，空 optional 表示系统没有提供纯文本。`SubscribeClipboard()` 回调只返回 revision 或读取错误。Windows 使用系统通知，macOS 检查 AppKit change count。Linux X11 使用 XFixes 监听选区变化，可以在关闭采样时收到重复复制和非文本选区的更新，监听过程只读取选区元数据。构建机需要 XCB 和 XFixes 开发头文件，运行环境需要 `libxcb` 和 `libxcb-xfixes`。缺少 XFixes 时可回退采样。Wayland 通过 `wl-clipboard` 采样文本，同文本和非文本变更可能合并。Linux 显式读写使用本地 `wl-clipboard` 或 `xclip`。Android 读写受系统前台规则约束。iOS 和 visionOS 的文本读写在前台应用的主线程调用，后台查询 revision 会请求主线程刷新并返回最近的快照。
- `GetUsbDevices()` 返回当前可见的 USB 设备。`SubscribeUsbDevices()` 从初次成功扫描建立基线，随后按批报告 `ATTACHED` 和 `DETACHED`。短时间内的通知可能合并。读取失败会报告错误，并在恢复后与最近一次成功读取比较。Android 需支持 USB Host，拔出由系统广播唤醒，插入通过采样发现。iOS 普通应用不提供通用 USB 设备清单。
- `GetAudioDevices()` 和 `SubscribeAudioDevices()` 查询和订阅耳机、麦克风及扬声器。`HasConnectedAudioDevice(kind)` 按类型检查，`HasMicrophone()` 和 `HasSpeaker()` 是常用入口。空 optional 表示驱动或当前应用路由无法判定。可用 `built_in_` 区分内置和外接设备。Linux 需要支持 JSON 输出的 `pactl` 以及 PulseAudio 或 PipeWire PulseAudio 兼容服务。
- `GetOutputVolume()` 读取当前输出音量，`GetAudioStatus()` 同时读取音量、静音和系统提供的输出标识。`SubscribeAudioStatus()` 先回调初始音频状态，再回调变化。音量范围为 0 到 100，系统未报告数值时返回空 optional。Linux 优先使用 `pactl`，也可通过 WirePlumber 的 `wpctl` 读取和采样。
- HarmonyOS 在 SDK 和运行时提供相应接口时使用 AudioKit、Pasteboard 和 UsbManager。音量需要 AudioKit API 20，音频设备需要 AudioKit API 12，通用 USB Host 枚举需要 HarmonyOS 26.0.1 以上版本的 UsbManager C API。

所有订阅在各自工作线程串行回调。订阅句柄销毁或调用 `Cancel()` 后结束监听。

```cpp
auto volume = system->GetOutputVolume();
auto volumeWatch = system->SubscribeAudioStatus([](const XOS::Platform::StatusEvent& event) {
    if (const auto* snapshot = std::get_if<XOS::Platform::StatusValue>(&event.current_)) {
        const auto& audio = std::get<XOS::Platform::AudioStatus>(*snapshot);
        // Use audio.volume_percent_ and audio.muted_.
    }
});
```

## 摄像头和输入设备

- `GetCameras()` 返回系统捕获服务可见的摄像头标识。`GetCameraCount()` 和 `HasCamera()` 使用同一清单。系统可能把多镜头组合成一个逻辑设备。枚举仅请求设备元数据。
- `GetInputDevices()` 返回设备类型、标识和系统可提供的名称。使用 `HasInputDevice(InputDeviceKind::KEYBOARD)` 等接口检查键盘、鼠标、触控板和手柄。`supported_kinds_` 列出适配器能区分的设备类型。同一设备可暴露多个类型。设备标识用于当前提供者的设备比对。
- `SubscribeCameras()` 和 `SubscribeInputDevices()` 先交付初始快照，再交付设备清单变化。`Query(StatusTopic::CAMERAS, operation)` 和 `Query(StatusTopic::INPUT_DEVICES, operation)` 返回能力状态及订阅的观测来源。
- 摄像头支持 Windows、Linux、macOS、Android、HarmonyOS，以及系统版本支持的 iOS、tvOS 和 visionOS。Linux 使用可访问的 V4L2 设备节点。Android 使用 `CameraManager`，HarmonyOS 需要 CameraKit API 11 或更新版本。Apple 使用 AVFoundation，tvOS 需要 17.0 或更新版本，visionOS 需要 2.1 或更新版本。
- 输入设备使用 Windows Raw Input、Linux 内核设备属性、macOS IOKit、Android `InputManager`、HarmonyOS InputKit API 13 和 Apple 移动端的 Game Controller 框架。iOS、tvOS 和 visionOS 通过公开接口获取框架可见的配件，独立的触控板查询返回 `UNSUPPORTED`。

## 网卡和本机 IP 地址

`GetNetworkInterfaces()` 枚举当前进程可见的网络接口，包括物理网卡、VPN、虚拟网卡和回环接口。每项包含接口标识、名称、可见的 MAC 地址、连接状态和已分配的 IPv4/IPv6 地址。IP 地址记录同时提供可读取的前缀长度和 IPv6 作用域 ID。MAC 地址受系统权限和随机化策略影响，系统隐藏时为空。查询读取本机信息，无需建立网络连接或请求公网服务。

`Query(StatusTopic::NETWORK_INTERFACES, StatusOperation::READ)` 查询读取能力。`SubscribeNetworkInterfaces()` 先交付初始清单，再报告网卡或地址变化，系统通知覆盖不足时由采样补充。平台不提供网卡清单时返回 `UNSUPPORTED`。

## 全局鼠标位置

用 `GetPointerPosition()` 读当前位置，用 `SubscribePointerPosition()` 获取初始坐标和后续移动。坐标向右、向下增大。macOS 和 Windows 以主屏左上角为原点，副屏坐标可以为负数。X11 以根窗口左上角为原点。macOS 返回屏幕点，Windows 和 X11 返回屏幕像素。

```cpp
using namespace XOS::Platform;

auto system = CreateBackend();
auto pointer = system->SubscribePointerPosition([](const StatusEvent& event) {
    if (const auto* snapshot = std::get_if<StatusValue>(&event.current_)) {
        if (const auto* point = std::get_if<PointerPosition>(snapshot)) {
            // Use point->x_ and point->y_ in desktop coordinates.
        }
    }
});
```

macOS、Windows 和具备 XInput2 的本地 X11 会话优先使用系统移动通知。macOS 可以用 `Query(SystemControl::REQUEST_POINTER_ACCESS)` 查询监听权限，并从应用主线程显式调用 `RequestPointerAccess()`。没有原生事件时，有效坐标仍可按默认约 33 毫秒的间隔采样。一次回调提供最新观测位置，连续移动可以合并为一次更新。Wayland、Android、iOS 和 HarmonyOS 当前不提供全局坐标。

## 全局快捷键和系统托盘

用 `Query(Capability::GLOBAL_SHORTCUT)` 和 `Query(Capability::SYSTEM_TRAY)` 查询当前会话的能力。两个创建接口都返回可移动的句柄，销毁句柄可以释放注册。回调由后端工作线程串行执行。

```cpp
using namespace XOS::Platform;

auto system = CreateBackend();
auto shortcut = system->SubscribeGlobalShortcut(
    {ShortcutKey::K, ShortcutModifier::CONTROL | ShortcutModifier::ALT},
    [] { /* Handle the shortcut activation. */ });

TrayItemOptions tray;
tray.tooltip_ = "Pet";
tray.menu_ = {{1, "Open"}};
auto item = system->AddTrayItem(tray, [](const TrayEvent& event) {
    if (event.kind_ == TrayEventKind::MENU_ACTION && event.menu_id_ == 1) {
        // Handle the selected system menu action.
    }
});
```

- macOS 支持系统快捷键和菜单栏状态项。创建时需要在应用主线程调用，并运行应用事件循环。从其他线程取消时会停止业务回调，原生资源由主循环释放。字母键使用 macOS 的 ANSI 虚拟键位。
- Windows 支持全局快捷键和通知区域图标。自定义图标使用本地 ICO 文件。Explorer 重启时会恢复已发布的托盘图标。暂时发布失败时会退避重试，移除图标时取消重试。
- Linux 支持本地 X11 会话的快捷键。构建需要 XCB 和 X11 头文件，运行时加载系统 XCB。Wayland 全局快捷键目前不可用。
- Linux 托盘使用本地会话总线上的 StatusNotifierWatcher 和 D-Bus 菜单，支持提供该服务的 X11 或 Wayland 桌面。构建时通过 `pkg-config` 检测 `gio-2.0`。默认图标由桌面主题提供，编译时检测到 `gdk-pixbuf-2.0` 时可以传本地图标文件。启用这些适配器的发行包需要带上对应运行库。桌面 watcher 或会话总线重启后，已发布的托盘项会退避重试，并在当前会话地址重新可用后恢复菜单。移除托盘项会取消连接、重新发布及待执行的重试。
- Linux 自定义图标从同一次打开的普通文件读取并解码。源文件上限为 8 MiB，源图像宽高上限各为 4096 像素。
- Android、iOS、HarmonyOS 的这两项能力目前返回不支持。

同一有效句柄可被多个线程取消。外部取消会等待正在执行的业务回调结束，并释放回调捕获的对象。后端回调发起取消时，由工作线程释放注册和捕获对象。移动或销毁句柄时，调用方应确保其他线程已经结束对该句柄的访问。快捷键与托盘每个句柄最多保留 256 个待处理事件，回调长时间阻塞时，超出容量的新事件会丢弃。

## 桌面快捷方式

`Query(Capability::DESKTOP_SHORTCUT)` 查询可用性。`CreateDesktopShortcut(options)` 接收 UTF-8 名称和可选的绝对本地路径。目标路径留空时为当前应用创建启动入口。名称是单个可见的文件名，文件扩展名由后端添加。已有同名条目时返回 `CONFLICT`，原条目会保留。

- Windows 创建 Shell Link（`.lnk`），macOS 创建 Finder 替身。两者支持应用、文件和目录。
- Linux 及启用了 XDG 桌面的 BSD、Solaris 为可执行文件创建 `.desktop` 启动器，为文档和目录创建符号链接。部分桌面环境首次启动时会询问是否信任该文件。部分 Unix 系统需要显式提供目标路径。Haiku 使用 Tracker 的桌面目录和文件系统链接。
- Android 8.0 及以上在启动器支持固定快捷方式、应用有启动 Activity，并运行在前台 Activity 或前台服务时，可请求将当前应用添加到主屏幕。Wear OS 使用同样的运行时查询，启动器缺少该能力时返回 `UNSUPPORTED`。 [Android ShortcutManager](https://developer.android.com/reference/android/content/pm/ShortcutManager#requestPinShortcut(android.content.pm.ShortcutInfo,android.content.IntentSender))
- 具备 AppGallery Kit 加桌能力的 HarmonyOS 设备可以请求为当前应用创建主屏幕图标，由用户确认。可用性由宿主和设备能力共同决定。 [HarmonyOS 加桌接口](https://developer.huawei.com/consumer/en/doc/harmonyos-guides/appgallery-productview-addshortcut/)
- iOS、iPadOS、watchOS、tvOS、visionOS、WASI 及 Emscripten 等无对应宿主接口的目标返回 `UNSUPPORTED`。

`CREATED` 带有生成文件的绝对路径。`REQUESTED` 表示请求已进入系统或宿主的确认流程，`path_` 为空。缺少桌面目录或宿主当前不可用时返回相应错误。

`HasDesktopShortcut(name, completion)` 按创建时使用的名称读取。回调收到 `true` 表示已存在，`false` 表示未找到。只提交了请求、仍待确认的移动端快捷方式不计为存在。查询错误可能直接返回或由异步回调返回。用 `Query(Capability::DESKTOP_SHORTCUT_QUERY)` 查询读取能力。Android 查询读取当前应用自己的已固定记录，宜从工作线程调用。HarmonyOS 的读取能力需要 6.1.1（API 24）或以上的 AppGallery Kit，低版本仍可按系统支持情况创建。 [HarmonyOS 快捷方式查询](https://developer.huawei.com/consumer/en/doc/harmonyos-references/store-productviewmanager/)

## 登录自启动

用 `Query(Capability::LOGIN_STARTUP)` 查询能力，用 `GetLoginStartup()` 读取状态，用 `SetLoginStartup(bool)` 开启或关闭。这里管理当前用户登录时的应用启动。

- macOS 13+ 的签名应用包通过 ServiceManagement 注册。首次注册前没有登录项时返回 `DISABLED`，可以直接调用 `SetLoginStartup(true)`。登记后系统可能要求用户批准，此时返回 `AWAITING_APPROVAL`。
- Windows 使用当前用户的 Run 注册项，Linux 使用 XDG Autostart。两者返回 `REGISTERED` 表示存在登录登记，实际启动由系统和用户设置决定。Linux 按 XDG 优先级读取用户项与系统项，关闭继承的系统项时写入当前用户的 `Hidden=true` 覆盖。 [Windows Run 键](https://learn.microsoft.com/en-us/windows/win32/setupapi/run-and-runonce-registry-keys) · [XDG Autostart](https://specifications.freedesktop.org/autostart/latest/)
- Android（含 Wear OS）、iOS、watchOS、tvOS、visionOS、HarmonyOS 和其他后备目标可调用同样的查询与设置 API，当前返回 `UNSUPPORTED`。Android 的开机广播用于受系统约束的后台任务，宿主需要单独声明接收和执行逻辑。 [Android 开机广播限制](https://developer.android.com/about/versions/15/behavior-changes-15#fgs-boot-completed)

## 日历和提醒

`Query(ScheduleCapability)` 分别检查日历读取 `READ_CALENDAR`、写入 `WRITE_CALENDAR`、系统提醒事项 `SYSTEM_REMINDER` 和应用通知 `LOCAL_NOTIFICATION`。日历查询使用开始与结束时间区间，时间统一传入 `std::chrono::system_clock::time_point`。

- `ListCalendars()` 返回可见日历和写入标记，`GetCalendarEvents(start, end)` 读取区间内的事件，`AddCalendarEvent(event)` 创建事件并返回系统标识。系统提醒事项通过 `AddSystemReminder()` 写入。请求通知提交和最后结果分别由返回值和完成回调提供。
- macOS / iOS 使用 EventKit。通过 `RequestScheduleAccess()` 在用户操作时请求授权。写入默认日历可用仅写权限，列出日历、查询事件或指定日历 ID 需要完整访问。宿主按系统版本配置 Calendar 和 Reminders 对应的 `Info.plist` 用途说明，以及 macOS 沙盒所需权限。
- Android 使用 CalendarContract。在应用权限中授权读写日历后，可以列出日历、查询事件并创建带提前提醒的事件。没有唯一的主日历或可写日历时，调用方通过 `calendar_id_` 选择。提醒需要应用通知权限及已启用的提醒频道，用户可用 `OpenSettings(SettingsPage::THIS_APP)` 进入设置。关闭通知后仍可取消已安排的提醒。
- `AddSystemReminder()` 在支持 EventKit 的平台写入系统提醒事项。`ScheduleLocalReminder()` 用应用通知实现提醒，并通过回调返回系统提交结果。同 ID 可更新，`CancelLocalReminder()` 取消待触发提醒。Android 在没有精确闹钟权限或提交时精确闹钟被拒绝的情况下使用非精确闹钟，设备重启后需要由宿主根据自己的持久数据重新安排。
- macOS 和 iOS 按提醒 ID 排定本地通知的提交和取消顺序。已开始提交的操作按顺序回调，即使后来提交的系统操作立即完成。回调中可以再提交提醒。取消会在已开始的提交完成后请求移除，排队中被替换的请求可立即收到 `CANCELLED`。
- Windows、Linux 和 HarmonyOS 的日历及提醒目前由统一接口返回不支持。

## HarmonyOS

从项目根目录使用 HarmonyOS SDK 构建独立后端。架构按 SDK 支持列表选择。

```sh
xmake f -P components/platform -p harmony -a arm64-v8a --toolchain=hdk --sdk=/path/to/harmony/native
xmake build -P components/platform platform_backend
```

如果 SDK 将 libc++ 头文件放在 `native/llvm/include/libcxx-ohos/include/c++/v1` 且编译器无法自动找到该目录，可在配置时通过 `--cxflags` 添加对应的 `-isystem` 搜索路径。

输入设备枚举和插拔通知需要 API 13 引入的 InputKit 声明。构建时探测这些声明，运行时再检查系统库里的符号。使用 API 12 SDK 构建时，输入设备查询和订阅返回 `UNSUPPORTED`。[Huawei InputKit 接口](https://developer.huawei.com/consumer/en/doc/harmonyos-references/capi-oh-input-manager-h/)

本实现包含基础系统信息、内存、临时目录、存储空间、系统时钟，以及动态可用的原生 NDK 蓝牙状态、电量和外部供电（API 13）与媒体音量读取（API 20）。蓝牙原生通知与开关确认通过 [ArkTS 宿主](#蓝牙) 接入。Wi‑Fi、屏幕亮度、日历与提醒当前返回 `UNSUPPORTED`。鸿蒙旧机型的 Android 兼容运行和 HarmonyOS NDK 目标分开验收。

鸿蒙桌面快捷方式需要 Stage 模型宿主接入一次。SDK 安装后的 `share/nxr/platform/harmonyos-host/desktop-shortcuts.ets` 提供 `CreateDesktopShortcutHandler`，由前台 `UIAbility` 传入上下文、沙盒内不超过 100 KB 的 PNG 或 WebP 图标路径和最终结果回调。应用已有的 Node-API 模块链接同一个 `NXR::platform_backend`，使用 `<platform/backend/impls/harmonyos/host/desktop-shortcut-binding.h>` 中的 `BindHarmonyDesktopShortcuts` 暴露绑定入口，并传入 ArkTS 处理函数和 `SupportsDesktopShortcutLookup()` 的结果。ArkTS 宿主使用 API 24 或以上 SDK 编译，按运行时实际功能查询。传入工厂返回的 `null` 表示设备不支持，Ability 离开前台时传入 `undefined` 解除绑定。业务层仍调用统一的 `CreateDesktopShortcut()` 和 `HasDesktopShortcut()`。宿主创建回调收到 AppGallery Kit 的最终结果码，零表示系统确认已添加。 [HarmonyOS AppGallery Kit](https://developer.huawei.com/consumer/en/doc/harmonyos-references/store-productviewmanager/)

## 验证

桌面目标可用 `xmake test -P components/platform --group=platform-release` 执行发布测试组。Linux 托盘可用 `--nxr_platform_linux_tray=required` 在配置时要求 GIO，发布测试也会要求私有 D-Bus 集成通过。默认值 `auto` 按依赖启用，`disabled` 关闭 Linux 托盘构建。

### 逐模块验收

- **文件打开**运行 `platform_tests/file_open`。Windows 的 `file_open_mta` 注册后清理一次性 Shell 处理器，验证 MTA 调用方可以发送文件。Linux 的 `file_open_handler` 验证应用收到完整路径，`platform_linux_file_open_portal_tests/private_portal` 在私有 D-Bus 上检查没有显示变量时的选择器选项和文件描述符。Android 宿主还应验证接收应用获得的是临时只读权限。
- **系统、目录、环境变量与存储**运行 `platform_tests/platform`、`directories`、`environment`、`resources` 和独立 SDK 消费测试。WASI 额外检查映射目录和访问失败。系统分发、设置和电源操作应在目标会话检查能力和权限，常规发布测试只验证无副作用的路径。
- **进程与单实例**运行 `platform_tests/platform`，核对 PID 顺序、当前进程元数据、并发锁和非法路径拒绝。Linux 从同一个 `/proc` 描述符读取进程目录和元数据，减少每项记录的路径分配。测试也会主动耗尽描述符，验证枚举返回 `RESOURCE_EXHAUSTED`。
- **状态和硬件**运行 `status_accuracy`、`peripherals`、`network_interfaces`、`unsupported`、`read_recovery` 和 `resource_recovery`。鼠标位置、剪贴板、USB、耳麦、摄像头、蓝牙、Wi‑Fi、显示、时钟及输入法的实际权限和硬件变化仍由目标会话验证。Linux 有独立 BlueZ、输入法和电量用例。
- **文件监控**运行 `file_changes`、`native_notifications`、`retired_callbacks`、`cancel_drain` 和 `resource_churn`，覆盖创建、修改、删除、原生后端、取消与资源回收。Windows 在原生 Windows 会话验证 IOCP，同一安装包也可在兼容环境验证回退路径。
- **全局输入、快捷键和托盘**运行 `global_input`、`background_shortcut`、`platform-linux-x11` 和 `status_notifier`。涉及授权、桌面协议或无焦点交付的行为要在对应的真实桌面会话复查。
- **桌面快捷方式和登录自启动**运行 `desktop_shortcut`、`platform_tests/platform`，再分别运行 macOS 签名应用登录项和 Android 模拟器快捷方式用例。HarmonyOS 还需验收带 ArkTS 宿主的安装包。
- **日历、提醒和本地通知**运行 `schedule_reentry`、`schedule_errors` 和 `reminder_reentry`。公共 API 将原生权限失败与内存不足转为 `PERMISSION_DENIED` 和 `RESOURCE_EXHAUSTED`，提交失败的用例会检查回调未被调用。授权界面、实际持久化和通知触发需要对应系统宿主。
- **发布包和移植目标**通过 `verify-installed-sdk.py` 验证迁移后的 CMake 消费和不兼容版本拒绝。交叉链接、模拟器运行和真实硬件运行分别记录，各系统缺少的能力通过 `UNSUPPORTED` 返回。

### 热路径与专项测试

- `xmake run -P components/platform platform_linux_system_benchmark` 测量 Linux 进程枚举和系统助手关闭输出后的回收延迟，输出进程数量、100 轮的中位数和 P95。支持 `pidfd` 的内核能直接通知助手退出，旧内核和限制该接口的宿主继续使用有截止时间的等待。 [Linux `pidfd_open` 说明](https://man7.org/linux/man-pages/man2/pidfd_open.2.html)
- 同一主题在两次通知之间可以批量追加监听。每次分发按注册顺序使用固定快照，回调内新注册的监听从下一次分发开始生效。一条唤醒回调抛出异常时，其余监听者继续接收通知。时钟能力查询跳过可选的时区读取，摄像头、音频端点和输入设备的存在性查询直接检查原生清单。
- 状态事件通过移动交付新旧快照。时钟订阅另外保留最近一次采样，用于区分正常走时和时钟跳变。全局输入、快捷键和托盘在队列由空变为非空时唤醒工作线程。
- 文件监控交替复用两块快照缓冲区。扫描后按路径排序，再做线性差异比较。扫描失败时继续保留最近完整快照。Linux 进程与挂载清单直接借用 procfs 字段解析，跳过逐字段字符串分配。
- `platform_file_watch_tests/resource_churn` 在有 256 个文件的目录上重复创建、触发和取消并行监听。运行 `xmake run -P components/platform platform_file_watch_tests --stress 250` 可执行更长的压力测试，报告所有并发监听完成单次交付的 P95 延迟，以及首轮和末轮清理后的进程句柄或文件描述符数量。兼容运行时缺少有效计数时会标明不可用。观测结果取决于本机文件系统、系统调度和采样间隔。
- `platform_status_relay_tests/status_relay` 验证主题隔离、回调内重入、并发分发，以及批量取消后剩余回调的顺序。`xmake run -P components/platform platform_status_relay_tests --benchmark` 报告单主题和十六主题已注册时的每次分发开销，以及同一主题连续注册 4096 个监听的总耗时。结果取七轮中位数，测量范围为进程内通知分发层。
- `platform_desktop_shortcut_tests/desktop_shortcut` 验证真实快捷方式文件的目标、查询、同名冲突和并发创建。Android 用 `sh benchmark/platform/verify-android-desktop-shortcut.sh <SDK 安装目录> <模拟器序列号>` 验证确认前后和旧系统的查询结果。

### SDK 与平台验收

SDK 当前版本为 `0.1.0`，通过 `find_package(NXRPlatform 0.1 CONFIG REQUIRED)` 选择同一发布系列内满足要求的补丁版本。已安装的 C++ SDK 和消费程序使用兼容的目标架构、编译器 ABI 和 C++ 运行库。附带 Common 静态库的构建需要同一目标的 Abseil 20260817 CMake 包。Android 使用同一套 NDK 的 `c++_shared`，并用 `OperatingSystem::ANDROID_OS` 避开 NDK CMake 工具链定义的 `ANDROID` 宏。

独立消费项目可验证 SDK。桌面使用本机工具链，交叉构建时为 CMake 指定与 SDK 一致的目标工具链。冒烟测试调用 `IsCurrentSystemSupported()`，连续创建和释放 8 个后端，逐次确认时钟订阅交付初始快照、取消后释放回调对象，并检查文件监控的能力查询和错误返回是否一致。

```sh
cmake -S benchmark/tests/platform-sdk-consumer -B /path/to/smoke-build \
    '-DCMAKE_PREFIX_PATH=/path/to/sdk;/path/to/abseil'
cmake --build /path/to/smoke-build
ctest --test-dir /path/to/smoke-build --output-on-failure
```

当交叉工具链只从目标搜索根目录查找包时，传入 `-DNXRPlatform_DIR=/path/to/target-sdk/lib/cmake/NXRPlatform` 可直接指定目标架构的安装包。

`platform-sdk.yml` 在 Windows、macOS 和 Linux 运行原生发布测试，并验证迁移到新路径的 SDK 可以独立链接和执行。Linux 额外运行私有 X11 和 D-Bus 测试。移动端发布任务按下表交叉构建、安装、迁移 SDK，并链接独立的 CMake 消费项目。手动运行工作流可下载对应架构的 SDK。系统权限、后台调度和硬件事件需要在目标运行环境验收。

| 运行系统 | 发布工作流的设备目标 | 宿主集成 |
| --- | --- | --- |
| Android、Wear OS | `arm64-v8a`、`armeabi-v7a`、`x86_64`、`x86`，最低 Android API 21 | 打包匹配设备 ABI 的库和 Android 宿主。宿主初始化后通过系统手表特性识别 Wear OS。 |
| iOS、iPadOS | iOS 15.0，ARM64 | 同一份设备库可供 iPhone 和 iPad 应用链接。 |
| watchOS | watchOS 9.0 的 `arm64_32`、watchOS 10.0 的 `arm64` | 按手表应用的目标架构链接。 |
| tvOS | tvOS 15.0，ARM64 | 链接到 Apple TV 应用目标。 |
| visionOS | visionOS 1.0，ARM64 | 链接到原生 visionOS 应用目标。 |

模拟器应用需要使用模拟器 SDK 重新构建，即使设备和模拟器均为 ARM64。移动端可用同一个 `Query()` 检查具体能力，已知不受系统支持的操作返回 `ErrorCode::UNSUPPORTED`。

Android 发布任务还会用安装包内的 Java 宿主、清单、原生库和同一 NDK 的 `libc++_shared.so` 打包验收应用，检查 APK 的 16 KiB 对齐。运行验收时，准备 JDK、Android SDK Platform 35、Build Tools 35.0.0 和 NDK，设置 `ANDROID_SDK_ROOT`、`ANDROID_NDK_HOME`。使用与安装包 ABI 匹配的临时 Android 或 Wear OS 模拟器执行 `sh benchmark/platform/verify-android-sdk.sh <SDK 安装目录> <模拟器序列号>`。测试会核对设备类型、系统名称和后端生命周期，完成后卸载测试应用。

在本机桌面会话中可通过同一个入口执行安装、独立消费和发布测试。

```sh
python3 benchmark/run-clean.py -P components/platform -m release \
    --abseil_root=/path/to/abseil -- \
    python3 benchmark/platform/verify-installed-sdk.py --group=platform-release \
    --cmake-arg=-DCMAKE_PREFIX_PATH=/path/to/abseil
```

Generic 可在本机用宿主编译器验证，以下示例适用于 arm64，其他架构调整 `-a`。测试要求实际选择 Generic，并检查系统信息、环境变量、用户目录和文件监控的降级。

```sh
python3 benchmark/run-clean.py -P components/platform -m release -p cross -a arm64 \
    --toolchain=clang --target_os=generic -- \
    python3 benchmark/platform/verify-installed-sdk.py --cmake-arg=-DPLATFORM_SDK_EXPECT_GENERIC=ON
```

Linux、FreeBSD、NetBSD、OpenBSD、DragonFly BSD 和 Solaris 的独立 SDK 用例会用临时用户目录测试 XDG 路径、同名快捷方式、超限配置和 FIFO，并核对单实例锁或对应的不支持结果。交叉编译和链接只能验证目标头文件及符号。发布前应在对应系统运行消费程序，检查实际文件系统、权限和回调行为。

WASI Preview 1 发布任务通过 Node.js 运行同一个消费程序。本地可执行 `node benchmark/platform/verify-wasi-sdk.cjs /path/to/platform_sdk_consumer`。验收覆盖宿主环境、映射目录内的临时文件和应用数据写入、`HOME` 回退，以及相对或未映射的目录。

Emscripten 运行 `verify-installed-sdk.py` 时传入 Emscripten 的 CMake 工具链和指向 Node 的 `CMAKE_CROSSCOMPILING_EMULATOR`。CTest 会运行公共 API 和虚拟文件系统目录两组用例。

如果 WASI 编译器未自动找到 `cstddef`，为 xmake 和消费项目的 C++ 编译配置传入与各自目标三元组对应的 libc++ 头文件目录，例如 WASI SDK 29 的 `share/wasi-sysroot/include/wasm32-wasip1/c++/v1`。

iOS、tvOS 和 visionOS 的消费项目生成测试 `.app`。应用启动后在后台执行同一组检查，主线程处理系统通知。应用界面显示结果，应用数据容器的 `tmp/nxr-platform-sdk-result.txt` 同时记录 `PASS` 或 `FAIL`。在已启动的对应模拟器中可使用 `xcrun simctl install` 和 `xcrun simctl launch --terminate-running-process`，应用 ID 为 `org.nxr.platform-sdk-test`。运行结果可在 `xcrun simctl get_app_container booted org.nxr.platform-sdk-test data` 返回的目录读取。

`xmake test -P components/platform platform_tests/platform` 在桌面目标验证目录、资源信息、进程枚举和详情、单实例锁的互斥和释放、进程匹配、输入验证、并发取消和回调内取消。macOS 额外验证长采样间隔下的原生时钟通知。Linux 上另外在临时配置目录中验证登录项的注册、关闭及异常文件处理。

`xmake test -P components/platform platform_status_recovery_tests/native_recovery` 使用可控制的状态源验证首次连接失败后仍能恢复原生订阅，以及关闭周期采样后，连接失败的重试不会额外读取状态。

`xmake test -P components/platform platform_status_recovery_tests/retired_callbacks` 验证已卸载的原生观察者延迟回调时，替代观察者仍可正常报告变化。

`xmake test -P components/platform platform_status_recovery_tests/cross_cancel` 验证状态订阅与桌面事件回调能够互相取消，待处理事件会被丢弃，原生注册和捕获对象会释放。文件监听的互相取消在 `platform_file_watch_tests/file_changes` 中验证。

`platform_status_recovery_tests` 的 `read_recovery`、`clock_extremes` 和 `cancel_drain` 用例分别验证关闭采样时的临时错误恢复、系统时间极值之间的前后跳变，以及有超时的注销和资源回收。Android、iOS、watchOS、tvOS、visionOS 和 HarmonyOS 目标也可构建该测试程序，在对应运行环境中使用 `--read-recovery`、`--clock-extremes` 和 `--cancel-drain` 运行。该程序使用进程内测试适配器，移动端的系统通知还需用接入真实后端的宿主验证。

同一程序的 `--cancel-registration` 验证取消后正在返回的重连不会追加系统读取。`--sampled-registration-recovery` 验证关闭定期采样时，恢复的原生注册仍刷新一次快照，即使该注册的观测来源仍为 `SAMPLED`。

`--subscription-reentry` 验证回调内替换当前订阅。`--schedule-reentry` 验证回调内查询、提交提醒和取消活动中的订阅，并验证重复原生完成只交付一次。`--reminder-reentry` 验证同 ID 的提醒被连续替换时，完成回调仍按顺序串行执行。

watchOS、tvOS 和 visionOS 构建中的 `platform_apple_target_tests` 链接实际后端，用于验证系统标识和不支持能力的查询、调用及订阅结果。tvOS 和 visionOS 的独立消费应用启动时也运行这些检查。

`xmake test -P components/platform platform_status_recovery_tests/peripherals` 验证 UTF-8 剪贴板读写和边界检查、USB 插拔批次和恢复、耳机状态与音量回调。该用例使用进程内测试适配器。

macOS 可将 `platform_tests` 放入临时签名的 `.app`，使用以 `org.nxr.platform-startup-test.` 开头且唯一的 bundle ID。这个用例验证首次注册、状态查询、注销及重复关闭。

```sh
open -n -W --stdout /tmp/nxr-startup-test.out --stderr /tmp/nxr-startup-test.err \
    /path/to/StartupTest.app --args --mac-login-startup
```

通过时标准输出记录 `macOS login startup registration and cleanup passed`，失败原因写入标准错误。

桌面目标可用 `xmake test -P components/platform platform_file_watch_tests/file_changes` 验证文件创建、修改、删除、递归范围和取消。

`platform_file_watch_recovery_tests/retired_callbacks` 模拟监控路径重新绑定，确认已卸载的文件观察者发送断线事件时，新观察者继续工作。

`platform_file_watch_recovery_tests/cancel_drain` 验证取消期间原生观察者可以再次发出通知，以及回调内取消、等待超时、再次等待和最终释放资源的行为。

`platform_file_watch_recovery_tests/setup_recovery` 在首次注册原生观察者时注入内存分配失败，验证文件监控继续按配置的周期采样、报告新建文件，并在稍后重新建立原生注册。

Linux 上可运行 `xmake test -P components/platform platform_linux_command_tests/command_output`。测试覆盖本地系统命令的读取和退出超时、输出上限、权限错误、标准输入隔离和子进程回收。查询和事件监听使用的命令在独立进程组中运行，超时或取消时清理仍在该组内的进程。普通同步查询中的每条系统命令默认最多等待 5 秒，需要系统授权的电源操作有独立超时。

Linux 发布组的 `platform_linux_clipboard_tests/helpers` 验证纯文本字节保真、空和非文本选区、错误脱敏、只通过元数据探测能力，以及读写能力独立判断。装有 `Xvfb` 和 `xclip` 的 Linux 环境可通过 `xmake f -P components/platform --nxr_platform_linux_x11_tests=y` 启用集成测试。运行 `xmake test -P components/platform --group=platform-linux-x11` 可在独立 X 服务器上验证采样关闭时的原生通知和重启恢复。

Linux 上可运行 `xmake test -P components/platform platform_linux_power_tests/power_status`。测试使用独立的 sysfs 电源数据，覆盖 USB-PD 可编程供电、外设供电、输入状态缺失和多个供电类型同时在线。

Linux 上可运行 `xmake test -P components/platform platform_linux_tray_tests/status_notifier` 检查菜单和图标协议数据。安装 `dbus-daemon` 后，同一测试会启动隔离会话总线，验证首次注册、菜单回调、watcher 和总线分别重启后的恢复，以及断线期间移除。测试不会修改当前桌面的托盘状态。
