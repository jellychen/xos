# OS 系统接口

OS 是 C++20 静态库。xmake 目标名为 `os`，使用 `add_deps("os")` 接入，入口为 `<os/os.h>`，命名空间为 `XOS::OS`。

```cpp
#include <os/os.h>

namespace Os = XOS::OS;

if (Os::Supports("os.getenv")) {
    const auto value = Os::GetEnv("PATH");
    if (value && value.GetValue()) {
        const auto& path = *value.GetValue();
        // Use the owned value for as long as the result remains in scope.
    }
}
```

## 原生 C++ 接口

- `GetEnvironment()` 获取进程当前可见的所有环境变量快照。`GetEnv()` 区分已设置的空字符串和缺失变量。`PutEnv()`、`UnsetEnv()` 修改当前进程的环境。POSIX 保留原生字节，Windows 通过 Unicode API 读取并返回 UTF-8。POSIX 也提供 `GetEnvironmentBytes()` 和 `GetEnvBytes()`。`GetExecPath()` 读取并拆分可执行文件搜索路径。直接调用系统环境接口的代码需要由宿主协调并发访问。
- `GetCwd()`、`Chdir()`、`ListDir()`、`ScanDir()`、`MkDir()`、`RmDir()`、`Rename()`、`Replace()`、`Remove()`、`Unlink()`、`Link()`、`Symlink()`、`ReadLink()` 提供文件和目录操作。`ScanDir()` 返回拥有目录游标的 `DirectoryScan`，调用 `Next()` 逐项获取条目，释放对象时关闭游标。当前工作目录由整个进程共享。
- `Open()`、`Close()`、`Dup()`、`Read()`、`Write()`、`LSeek()`、`FSync()`、`FTruncate()`、`IsATty()`、`GetInheritable()`、`SetInheritable()` 在 POSIX 和 Windows Universal CRT 后端提供描述符操作。`Open()` 接受系统 `O_*` 标志，调用方负责关闭返回的描述符。`Write()` 可能只写入部分字节。POSIX 管道关闭时，写入返回系统错误，进程的 SIGPIPE 处理配置保持原样。
- `Access()`、`Chmod()`、`Umask()` 和 `Truncate()` 提供访问、权限和大小操作。`Stat()`、`LStat()` 和 `FStat()` 在 POSIX 和 Windows 上可用。POSIX 提供 `Chown()`、`LChown()` 和 `FChmod()`。
- `Pipe()`、`Pipe2()`、`Dup2()`、`CloseRange()` 和 `ReadInto()` 提供管道及描述符操作。POSIX 提供 `PRead()`、`PWrite()`、阻塞模式查询和切换，以及 `FChdir()`。
- 支持目录描述符的 POSIX 后端提供 `OpenAt()`、`StatAt()`、`MkDirAt()`、`UnlinkAt()`、`RmDirAt()`、`RenameAt()`、`ReplaceAt()`、`LinkAt()`、`SymlinkAt()`、`ReadLinkAt()` 和 `AccessAt()`。
- 桌面 POSIX 后端提供 `Fork()`、`PosixSpawn()`、`PosixSpawnP()`、`ExecV()`、`ExecVe()`、`ExecVp()`、`ExecVpe()`、`Wait()`、`WaitPid()`、`Kill()` 和 `KillPg()`。用 `WaitStatusToExitCode()` 解码退出状态。调用 `PosixSpawn()` 后由调用方等待子进程。
- `SysConf()`、`ConfStr()`、`PathConf()` 和 `FPathConf()` 接受系统提供的数值选择器。`GetTerminalSize()` 读取描述符对应终端的列数和行数。
- `GetBackend()` 返回选中的后端名。`GetName()`、`GetPid()`、`GetPpid()`、`GetCpuCount()` 返回系统和进程信息。POSIX 提供 `Uname()` 与用户、组 ID 查询。`Urandom()` 使用仓库原有的系统随机源。
- `XOS::OS::Path` 是 `XOS::Common::Path` 的别名，提供 `os.path` 对应的路径处理接口。

`Supports("os.open")` 和 `Supports("open")` 都查询当前原生后端。布尔值表示构建是否提供该操作。可传入第二个参数查询可选能力，例如 `Supports("os.stat", Capability::DIRECTORY_DESCRIPTOR)`。C++ 接口目前覆盖本页列出的 `os` 操作。其余 `os` 成员查询返回 `false`。调用失败时，`IsUnsupported(result.GetError())` 识别不支持的错误。文件系统权限等错误保留原有错误码。

`backend/` 按操作系统划分目录，共用的实现位于 `backend/detail/`。Windows 和 POSIX 后端提供原生环境及文件接口。WASI 和 Emscripten 提供各自 C 运行时的环境及目录扫描。WASI 访问宿主映射的预打开目录，Emscripten 访问应用的虚拟文件系统。未识别目标使用通用后端，缺少实现的操作返回 `unsupported`。

原生接口的语义参考 [Python os](https://docs.python.org/3.14/library/os.html) 和 [Python os.path](https://docs.python.org/3.14/library/os.path.html)。

## 当前系统用户

`GetCurrentUser()` 读取运行当前进程的系统账户。POSIX 使用真实 UID 查询账户资料，同时返回真实和有效 UID、GID 及补充组。Windows 使用进程访问令牌，返回账户名、SID、域和用户配置目录。POSIX 还可提供显示名称、账户主目录和登录 Shell。

```cpp
#include <os/os.h>
#include <iostream>

int main() {
    auto user = XOS::OS::GetCurrentUser();
    if (!user) {
        std::cerr << user.GetError().message() << '\n';
        return 1;
    }
    std::cout << user.GetValue().name_.value_or("未知账户") << '\n';
    if (const auto& home = user.GetValue().home_directory_) {
        std::cout << *home << '\n';
    }
}
```

账户资料以系统查询结果为准。`USER`、`USERNAME` 或 `HOME` 的改动不会覆盖该结果。账户数据库、域或配置目录不可读时，相应字段留空，已获得的 UID 或 SID 仍可使用。移动端可能只公开应用进程的账户，精简 Linux 容器可能只提供数字身份。WASI、Emscripten 和通用后端返回 `unsupported`。可用 `Supports("get_current_user")` 查询构建是否提供此能力。

## 端口和进程

```cpp
#include <os/os.h>
#include <iostream>

namespace OS = XOS::OS;

int main() {
    auto port = OS::GetPortUsage(8080);  // 默认 TCP，UDP 传入 OS::PortProtocol::UDP
    if (!port) {
        std::cerr << port.GetError().message() << '\n';
        return 1;
    }
    std::cout << (port.GetValue().occupied_ ? "端口已占用\n" : "端口可用\n");
    for (auto pid : port.GetValue().process_ids_) {
        if (auto process = OS::GetProcessInfo(pid)) {
            std::cout << pid << ' ' << process.GetValue().name_.value_or("未知进程") << '\n';
        }
    }
}
```

- `IsPortOccupied(port)` 只查端口是否占用。`GetPortUsage(port)` 同时返回可见的占用 PID，涵盖当前网络命名空间的 IPv4 和 IPv6。`owners_complete_ == false` 时，仍可使用已经识别的 PID。受保护进程、内核套接字或尚未出现在系统所有权表中的套接字可能没有可返回的 PID。
- 同一进程内可并发查询端口。查询仍是瞬时快照，后续绑定时应检查系统返回值。Linux 在内核开放套接字诊断时，也可识别已绑定、尚未开始监听或连接的 TCP 套接字。诊断不可用时，系统仍可报告已确认的占用状态和其他可见的 PID。
- Linux 容器缺少 `/proc`，或挂载的 `/proc` 使用外层 PID 命名空间时，进程枚举和父进程查询返回 `unsupported`。查询自身仍可读取基础 CPU 和峰值常驻内存。端口查询保留已确认的占用状态，归属标记为不完整。
- `ListProcesses()` 返回当前有权限看到的进程快照，按 PID 排序。`GetProcessInfo(pid)` 查询名称、可执行路径、父 PID、启动时间、线程数、内存、累计 CPU 时间、I/O 和其他可读资源。内存以字节计，权限不足或平台缺少的字段返回空 `optional`。
- `GetParentProcessInfo(pid)` 根据子进程 PID 返回其当前父进程的详情。查询当前进程的父 PID 可直接调用 `GetPpid()`，用 `Supports("getppid")` 检查支持。Windows 返回创建当前进程时记录的父 PID。查询其他进程的父 PID 可读 `GetProcessInfo(pid)` 结果中的 `parent_pid_`。
- `ForceTerminateProcess(pid)` 强制结束一个正 PID 对应的进程。系统接受请求后立即返回，退出可能稍后完成。PID 会被系统复用，使用旧列表中的 PID 前应重新核对进程身份。
- 能力名与接口对应，包括 `is_port_occupied`、`get_port_usage`、`get_port_owners`、`list_processes`、`get_process_info`、`get_parent_process_info` 和 `force_terminate_process`。`IsUnsupported(result.GetError())` 可识别缺少能力的情况，参数无效和权限错误使用各自的错误码。

Linux、macOS 和 Windows 提供端口归属和系统进程枚举。FreeBSD 和 NetBSD 提供原生进程枚举与资源查询。其他 POSIX 后端可检测端口占用、读取当前进程的基础资源和请求终止。Android 和 HarmonyOS 的可见进程与端口归属取决于 procfs、应用权限和沙箱。WASI、Emscripten 和通用后端返回 `unsupported`。

Android、Wear OS、HarmonyOS 及 Apple 移动端在系统归属表受限时，会检查当前应用的套接字。仅 `GetPortUsage()` 执行这项检查。描述符目录无法打开时最多检查前 1024 个描述符。找到自己的 PID 时仍需检查 `owners_complete_`，其他占用者可能不可见。Apple 移动端可以读取自身的进程名称、可执行路径、父 PID、CPU 时间、常驻内存、虚拟内存和系统计入的物理内存，系统级进程枚举和父进程详情返回 `unsupported`。

## 系统信息与偏好

- `GetSystemName()` 和 `GetSystemVersion()` 查询产品名称和系统版本。Linux 优先使用发行版信息，其他 POSIX 后端可返回内核版本。WebAssembly 运行时报告运行环境名称，宿主未公开的系统版本返回 `unsupported`。
- `GetSystemLanguage()` 返回首选界面语言，例如 `zh-Hans`。Windows 和 Apple 使用系统语言设置，Linux 使用进程的消息语言环境，浏览器使用 `navigator.language`。
- `GetSystemTheme()` 返回 `SystemTheme::LIGHT` 或 `SystemTheme::DARK`。macOS 和 Windows 使用当前用户的系统外观设置，浏览器使用 `prefers-color-scheme`。Linux 和 BSD 可通过 GIO 读取 XDG Desktop Portal，优先连接 `DBUS_SESSION_BUS_ADDRESS`。未设置该地址时，GIO 2.36 及更新版本会尝试 `$XDG_RUNTIME_DIR/bus`。连接和查询共享 350 毫秒的超时。无桌面会话、查询超时或来源未提供明确主题时，返回 `unsupported`。
- `SubscribeSystemLanguage(callback)` 和 `SubscribeSystemTheme(callback)` 返回可移动的订阅对象。调用 `Unsubscribe()` 或销毁对象解除订阅。订阅时记住当前值，值变化时才调用回调。订阅时缺少值的情况下，首次得到值也会调用回调。轮询后端仅在订阅需要原生数据时每 500 毫秒检查变化。回调访问界面时应切换至 UI 线程。
- 语言和主题的回调串行调用。回调期间可以读取配置、更新配置或解除订阅。尚未送达的同一设置更新可能合并到最新值。跨线程解除订阅会等待该订阅正在执行的回调完成。
- 移动应用和受限运行时可以在初始化及系统配置回调中调用 `UpdateSystemLanguage()`、`UpdateSystemTheme()` 转发应用收到的系统偏好。传入 `std::nullopt` 恢复后端查询。这两个函数更新库内的观察值。对于 Android 可使用系统的 `Configuration`，Apple 移动端可从跟随系统外观的界面读取 UIKit trait，HarmonyOS 可使用应用的配置更新回调。

能力查询支持 `get_system_name`、`get_system_version`、`get_system_language`、`get_system_theme`、`subscribe_system_language` 和 `subscribe_system_theme`。语言和主题的查询能力包含宿主更新入口，当前值仍以各查询的结果为准。

### Android 和 Wear OS

使用 `-p android` 构建通用库。将下面的注册调用放进应用现有的 `JNI_OnLoad`。库只保存进程的 Java VM，原生线程可直接读取系统配置。应用卸载库前应先解除订阅，停止并发查询，再调用 `SetAndroidJavaVM(nullptr)`。

```cpp
#include <os/os.h>

extern "C" JNIEXPORT jint JNICALL JNI_OnLoad(JavaVM* vm, void*) {
    XOS::OS::SetAndroidJavaVM(vm);
    return JNI_VERSION_1_6;
}
```

注册后，`GetSystemName()` 根据 Android 系统配置中的手表类型返回 `Wear OS` 或 `Android`。`GetSystemVersion()` 返回底层 Android 发行版本。语言和主题查询、订阅使用系统资源中的首选语言和夜间模式。未注册时，语言查询回退到进程环境，主题可由宿主提供。独立手表应用可指定 `--os_backend=wearos`，此时无需注册即可识别系统名称。

### iOS、iPadOS、tvOS、visionOS 和 watchOS

`-p iphoneos` 同时适用于 iPhone 和 iPad。`GetSystemName()` 在运行时识别 iPadOS，`GetBackend()` 返回构建时的后端名。仅面向 iPad 的构建可指定 `--os_backend=ipados`。其他目标分别使用 `-p appletvos`、`-p applexros`、`-p watchos`。

UIKit 外观需要在主线程读取，原生订阅会通过主队列采样。visionOS 使用当前界面上下文。缺少有效外观时查询返回 `unsupported`。watchOS 使用系统区域设置通知刷新语言，主题由 SwiftUI 提供。需要跟随指定窗口的应用也可以使用同一入口。

在 Swift 桥接头中引入 `#include <os/apple-preferences.h>`。以下示例用于 watchOS 10 及更新版本的根视图。外观值由进程共享，应选定一个根视图提供该值。

```swift
@Environment(\.colorScheme) private var scheme

var body: some View {
    ContentView()
        .onChange(of: scheme, initial: true) {
            XOSUpdateSystemDarkMode(scheme == .dark)
        }
        .onDisappear { XOSResetSystemDarkMode() }
}
```

## 构建和测试

```sh
python3 benchmark/run-clean.py --os_only=y -- xmake test os_tests/os
python3 benchmark/run-clean.py --os_only=y -- xmake test os_inspection_tests/inspection
python3 benchmark/run-clean.py --os_only=y --os_backend=generic -- xmake test os_tests/os
```

独立构建可在仓库根目录运行以下命令。

```sh
xmake f -P components/os -m release
xmake build -P components/os os
xmake install -P components/os -o /path/to/sdk os
```

安装目录可整体移动。CMake 项目使用 `find_package(NXROs CONFIG REQUIRED)` 和 `target_link_libraries(app PRIVATE XOS::os)`。原有的 `NXR::os` 仍可作为别名使用。已安装 SDK 的示例见 [sdk-consumer](../../benchmark/os/sdk-consumer)。

使用打包了 Common 的 SDK 时，CMake 还需要目标平台的 Abseil 20260817。若 Abseil 安装在自定义目录，可将其前缀加入 `CMAKE_PREFIX_PATH`。

从源码给 Zig/MinGW 构建 Abseil 20260817.0 时，其时区文件读取实现会引用该 CRT 缺少的 `O_NONBLOCK`。本次 Windows x64 核心回归使用了为 MinGW 选择 Abseil 自带 `fopen_s` 分支的依赖构建。使用此工具链打包时，需要提供兼容的目标平台 Abseil。

跨平台构建时，编译器和 SDK 决定目标系统和架构。需要显式选择时使用 `--os_backend=<目录名>`。用 `-p wasm --toolchain=wasi --sdk=<WASI SDK>` 构建 WASI，或用 `-p wasm --emsdk=<Emscripten SDK>` 构建 Emscripten。自定义 WASI 工具链可用 `-p cross --target_os=wasi` 选择后端。

发布验证应区分在目标系统执行、用兼容层执行、交叉构建三种结果。仅完成编译的目标仍需在对应设备或系统镜像上运行测试后再标记为稳定支持。

本次发行构建的回归测试在 macOS、Linux ARM64 虚拟机及 Windows x64 的 Wine 兼容环境通过。通用后端和搬迁后的 CMake 安装包在 macOS 通过。WASI Preview 1 的 SDK 冒烟测试及 Emscripten 的单线程和 pthread 偏好回调测试在 Node.js 通过。

移动端安装包的独立 CMake 消费程序已完成 iOS、iPadOS、tvOS、visionOS 的 ARM64 链接和 watchOS 的 ARM64、ARM64_32 链接。Android API 21 的 arm64-v8a、armeabi-v7a、x86、x86_64 和 Wear OS 的 arm64-v8a 构建均通过了可执行文件及 JNI 动态库链接。上述 SwiftUI 示例通过 watchOS 10、iOS 17、tvOS 17 和 visionOS 1 SDK 目标的类型检查。

同一测试 APK 在 Android API 35 和 Wear OS API 30 模拟器验证了系统识别、语言和主题读取、订阅与取消、进程信息及应用自身的端口归属。Android 手机模拟器还验证了亮暗双向切换。tvOS 26 模拟器通过 SDK 冒烟测试和主队列主题回调测试，模拟器缺少系统亮暗切换控制。移动端实机仍需单独验收。

此前的运行验收还覆盖 FreeBSD ARM64、NetBSD ARM64 和 Android API 21。OpenHarmony ARM64 完成了交叉构建。其他实验后端和 Windows 实机仍需单独验收。
