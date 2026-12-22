# 本地 IPC

IPC 让同一台电脑上的两个应用进程互相发消息。例如，应用已经打开时，再启动一次可以把文件交给原来的窗口。

## 一条命令体验

在终端打开项目文件夹。需要先安装 Python 3、xmake 3.0 或更新版本，以及支持 C++20 的编译器。[Python 下载](https://www.python.org/downloads/) · [xmake 安装说明](https://xmake.io/guide/quick-start.html#installation)

**macOS / Linux / BSD / Solaris**

```sh
python3 benchmark/ipc/try-ipc.py
```

**Windows PowerShell**

```powershell
py -3 benchmark/ipc/try-ipc.py
```

直接回车就能用两个示例路径体验。想试自己的文件，在命令末尾加一个空格，把文件拖到终端里再回车。可以一次拖入多个文件，也可以手动输入带引号的路径。

看到 **IPC 体验成功**，就表示主实例已收到路径。体验只传递路径，文件本身保持原样。脚本会自动构建、启动和清理，第一次运行请稍等。中途可按 `Ctrl+C`。

- **找不到 Python 或 xmake**。先安装缺少的工具，再重新打开终端执行命令。
- **构建未完成**。确认已安装 C++20 编译器。macOS 配置 Xcode 或命令行工具，Windows 配置带 C++ 工作负载的 Visual Studio Build Tools，Linux 和 BSD 配置 GCC 或 Clang。脚本末尾会显示编译器的原始错误。
- **无法访问文件**。确认文件存在、你有权访问它，并用引号包住含空格的路径。
- **接收进程启动超时**。可以重新运行命令，每次都会创建新的临时环境。如果提示权限不足，请在系统的本机终端运行。
- **无法确认交接结果**。主实例可能已经收到路径。先核对结果，再决定是否重试。
- **当前系统不支持一键体验**。其他系统可以从应用里调用 SDK，以 `IsSupported()` 和实际操作的返回值为准。

## 系统支持

各系统使用同一套接口。应用可以先用 `XOS::Ipc::IsSupported()` 判断当前构建是否包含原生通信功能，再决定是否显示入口。

| 目标系统 | 通信方式 | 两端如何约定地址 |
| --- | --- | --- |
| Windows 桌面、Windows Server | 当前登录会话内的命名管道 | 使用同一个名字 |
| macOS、Linux、FreeBSD、NetBSD、OpenBSD、DragonFly BSD | Unix 域套接字 | 使用同一个名字 |
| Android、Wear OS、HarmonyOS/OpenHarmony 的 Linux 原生目标、iOS、iPadOS、watchOS、tvOS、visionOS | Unix 域套接字 | 使用同一个名字和双方均可访问的应用私有目录 |
| 通用 BSD、Solaris / illumos、AIX、Haiku、Cygwin | 目标 SDK 通过能力检测后使用 Unix 域套接字，否则返回 `UNSUPPORTED` | 优先指定私有目录 |
| Emscripten、WASI、Generic、Windows Store / UWP、其他未接入目标 | 返回 `UNSUPPORTED` | 无需配置 |

CMake 和 xmake 会检查可选平台是否具备线程、本地套接字、文件锁、对端用户身份校验和防止断连写入触发 `SIGPIPE` 的能力。Cygwin 使用自己的 POSIX 接口。Wear OS 使用 Android 工具链，iPadOS 使用 iOS 工具链。构建需要提供 C++20 标准库，包括 `std::filesystem::path`。

**不支持时可以直接跳过 IPC。** 此时 `IsSupported()` 返回 `false`，`IsCurrentSystemSupported()` 返回 `XOS::SystemSupport::UNSUPPORTED`。监听、连接、启动服务和提交异步请求都会直接返回 `std::errc::operation_not_supported`，无需重试或等待回调。

即使构建包含原生通信功能，运行环境也可能缺少相应能力。用 `ClassifyError(error) == ErrorKind::UNSUPPORTED` 处理这种情况。目录权限不足、地址冲突、超时等错误有各自的分类。为 MiniOS 等仅提供部分 Linux 接口的环境构建时，可以显式开启 `XOS_IPC_STUB` 或 `ipc_stub`。

## 在应用中使用

xmake 目标加上 `add_deps("ipc")`，代码包含 `#include <ipc/ipc.h>`。接口位于 `XOS::Ipc`，支持文本和二进制消息。

两个进程只约定**同一个名字**，例如 `org.example.app`。普通文本消息可直接用 `SendText()` 和 `ReceiveText()`。

下面两段分别放在接收进程和发送进程的 `main()` 中。都包含 `<ipc/ipc.h>` 和 `<iostream>`。先启动接收端，再在 30 秒内启动发送端。

**接收端**

```cpp
using namespace XOS::Ipc;

auto listener = Listener::Bind(Endpoint::Named("org.example.app"));
if (!listener) {
    std::cerr << DescribeError(listener.GetError()) << '\n';
    return 1;
}

auto peer = listener.GetValue().Accept(XOS::Common::Deadline::After(std::chrono::seconds(30)));
if (!peer) {
    std::cerr << DescribeError(peer.GetError()) << '\n';
    return 1;
}

auto message = peer.GetValue().ReceiveText();
if (!message) {
    std::cerr << DescribeError(message.GetError()) << '\n';
    return 1;
}
std::cout << message.GetValue() << '\n';
auto sent = peer.GetValue().SendText("received");
if (!sent) {
    std::cerr << DescribeError(sent.GetError()) << '\n';
    return 1;
}
// Keep the peer alive until the sender reads its reply and closes.
auto closed = peer.GetValue().ReceiveText();
return !closed && ClassifyError(closed.GetError()) == ErrorKind::DISCONNECTED ? 0 : 1;
```

**发送端**

```cpp
using namespace XOS::Ipc;

auto peer = Channel::ConnectWhenReady(Endpoint::Named("org.example.app"));
if (!peer) {
    std::cerr << DescribeError(peer.GetError()) << '\n';
    return 1;
}

auto sent = peer.GetValue().SendText("hello");
if (!sent) {
    std::cerr << DescribeError(sent.GetError()) << '\n';
    return 1;
}
auto reply = peer.GetValue().ReceiveText();
if (!reply) {
    std::cerr << DescribeError(reply.GetError()) << '\n';
    return 1;
}
std::cout << reply.GetValue() << '\n';
```

`Accept()`、`ConnectWhenReady()` 和文本操作默认各等最多 5 秒，也可以传自己的 `Common::Deadline`。文本接口按原字节传递，单条最多 64 KiB。需要确认接收端已处理时，由接收端回一条消息。

### 异步请求和回调

接收端用 `TextServer::StartConcurrent()` 注册回调。回调收到请求后返回字符串，库会把字符串发给发送端。

```cpp
using namespace XOS::Ipc;

auto server = TextServer::StartConcurrent(Endpoint::Named("org.example.app"),
    [](std::string_view request) {
        return std::string("received: ") + std::string(request);
    },
    [](std::error_code error) {
        std::cerr << DescribeError(error) << '\n';
    });
if (!server) {
    std::cerr << DescribeError(server.GetError()) << '\n';
    return 1;
}
// Keep server alive while the application handles events.
```

另一个进程用 `RequestTextAsync()` 发送并注册回复回调。提交后应用可以继续处理界面或其他工作。

```cpp
using namespace XOS::Ipc;

auto queued = RequestTextAsync(Endpoint::Named("org.example.app"), "hello",
    [](TextReply reply) {
        if (reply) {
            std::cout << reply.GetValue() << '\n';
            return;
        }
        const auto& error = reply.GetError();
        std::cerr << DescribeError(error.code_) << '\n';
        if (error.delivery_unknown_) {
            std::cerr << "请先核对接收结果再决定是否重试。\n";
        }
    });
if (!queued) {
    std::cerr << DescribeError(queued.GetError()) << '\n';
}
```

两端的回调都运行在后台线程。更新界面时，把结果投递回应用主线程。回调里适合做简短操作。

- 多个独立客户端可以用 `TextServer::StartConcurrent(endpoint, handler)` 同时服务。最多同时处理 4 条连接，一个迟迟不发消息的客户端只占一个位置，其他客户端仍可收发。这个模式的处理和错误回调需要线程安全，回复顺序取决于各请求完成的时间。需要串行回调的应用继续用 `Start()`。
- 接收端默认给每个客户端 1 秒完成一轮收发。客户端断开、逾时或处理回调抛出异常时，库会通知错误回调，然后继续接收下一条请求。监听发生不可恢复的错误时，库会先释放地址，再通知应用。
- 关闭时调用 `server.GetValue().Stop()` 即可立即返回。正在等连接或等客户端发请求的 I/O 会取消，已经开始的处理回调可以完成回复。需要等地址释放或回调结束时，用 `WaitStopped(deadline)`，超过截止时间会返回 `false`。应用回调里的文件、网络和其他耗时操作应设置自己的超时或取消条件。
- 发送端后台并发有上限，满载会立即返回 `ErrorKind::BUSY` 对应的错误。每次请求使用一条连接，连接、发送、接收共用一个截止时间。连续、高频消息可以复用同一个 `Channel`。
- 需要在页面关闭或用户取消时结束等待，可以创建 `RequestCancellation cancellation;`，把它作为最后一个参数传给 `RequestTextAsync(endpoint, text, callback, deadline, cancellation)`。调用 `cancellation.Cancel()` 会立即返回，已提交的请求通过后台回调报告取消或刚完成的结果。对方可能已经收到的请求仍会标记 `delivery_unknown_`。

### 自定义地址与二进制消息

- 常用名称只使用小写 ASCII 字母、数字、点和连字符，最多 48 字节，以字母或数字开头。用不同名称区分应用或配置。
- 桌面 Unix 使用默认地址时，`Bind()` 会按需创建并验证当前用户的私有目录 `/tmp/xos-ipc-<UID>`。Windows 按登录会话和名称查找。
- 在移动端和需要指定目录的桌面沙盒中，客户端和服务端都用 `Endpoint::Named("app", privateDirectory)`。由宿主预先创建仅进程所属用户可访问的绝对目录。系统限制了套接字完整路径的字节数，请选择简短的目录和名称。
- Android 可以在 `Context.getDir("ipc", MODE_PRIVATE)` 返回的目录下创建权限为 `0700` 的子目录。Apple App 与扩展可以在共同有权访问的 App Group 容器内创建私有子目录。两端还须遵守系统沙盒和进程生命周期限制。[Android Context](https://developer.android.com/reference/android/content/Context#getDir(java.lang.String,int)) · [Apple App Groups](https://developer.apple.com/documentation/bundleresources/entitlements/com.apple.security.application-groups)
- 二进制消息使用 `Send()`、`Receive()`。持续接收时，文本用 `ReceiveTextInto(buffer)`，二进制用 `ReceiveInto(buffer, deadline)`，两者都会复用缓冲区容量。每个句柄串行使用，离开作用域会自动关闭。放在工作线程运行阻塞操作。
- POSIX 正常退出会清理套接字文件，崩溃留下的套接字可在重新绑定时回收。锁文件由库管理。Windows 若仍有已接入的通道，待全部关闭后系统才会完全释放管道名称。

`ipc_activation_demo` 通过监听地址确定主实例。地址已被占用时，新进程就连接现有实例。主实例收下第一个有效请求后在主线程处理，随后退出。[示例源码](../../benchmark/ipc/activation-demo.cc)

### 应用如何处理错误

用 `DescribeError(result.GetError())` 显示简短的英文提示。应用要决定下一步或显示自己的翻译时，用 `ClassifyError(result.GetError())` 获取跨平台的错误类别。在日志里保留 `GetError()`，方便排查系统原始错误。

- **不支持**。用 `IsSupported()` 决定是否显示 IPC 功能。收到 `operation_not_supported` 时继续执行应用的其他功能。
- **尚未就绪或暂时繁忙**。用 `ConnectWhenReady()` 在同一个截止时间内自动退避重试连接。地址无效、权限不足和不支持会立即返回。监听等待超时后可以继续等。
- **进程崩溃或重启**。新的请求可以连接重启后的实例。收到 `DISCONNECTED` 或 `TIMED_OUT` 时，异步回调的 `delivery_unknown_` 表明对方是否可能已经收到请求。为 `true` 时先核对结果，再决定是否重发。为 `false` 时，可以在对端恢复后重新提交尚未发送的请求。
- **本进程退出**。后台会取消正在等待的连接和收发，可通过 `CANCELLED` 识别这类结束。正在执行的应用回调需要自行返回。
- **调用时已经超过截止时间**。返回超时，保留原通道和未读取的消息，可以用新的截止时间继续。
- **传输开始后超时或对端退出**。通道会关闭，可以用 `IsOpen()` 检查本地句柄，并在需要时重新连接。请求可能已送达却没有收到确认时，先核对结果，再决定是否重发。
- **消息过大**。缩短消息或分批发送。发送前的大小检查失败时，已有通道仍可使用。
- **权限不足或地址已占用**。确认两个进程使用相同账户和配置，检查目录权限或已有实例。

单实例示例的 `accepted` 表示主进程已接收并验证请求。明确拒绝和确认丢失会给出不同提示。应用需要确认处理结果时，可以在自己的消息协议里增加结果回复。

## 开发验证和 SDK

### 生成可分发的 SDK

在项目根目录运行下面的命令。需要 Python 3、CMake 和 C++20 编译器。Windows 上可以把 `python3` 换成 `py -3`。

```sh
python3 benchmark/ipc/release-check.py --output build/ipc-release
```

脚本先构建并安装 SDK，再把 ZIP 解压到新目录，从解压后的包独立构建下游示例，验证异步收发、取消和慢连接隔离。通过后会在 `build/ipc-release` 下生成带版本和目标信息的 ZIP，以及校验文件 `SHA256SUMS`。重复运行时可指定新的输出目录，已有发行包会保留。

接入方解压与目标系统、架构和 C++ 工具链匹配的 SDK，把解压目录加入 `CMAKE_PREFIX_PATH`，再在项目中加入两行。Windows 使用 Release 配置链接发行包。

```cmake
find_package(XOSIpc 0.1 CONFIG REQUIRED)
target_link_libraries(your_app PRIVATE XOS::Ipc)
```

只验证时省略 `--output`。包名和 CMake 变量 `XOSIpc_BACKEND` 会标出实际选择的 `native` 或 `stub`。要求发行包必须支持通信时加 `--expect native`。用 `--expect stub` 检查自动降级，用 `--stub` 强制构建不支持通信的版本。交叉构建可用 `--toolchain` 并配置 `CMAKE_CROSSCOMPILING_EMULATOR`。只有交叉编译环境时，用 `--build-only` 验证安装和下游链接。

### 本地回归

在项目根目录运行回归。回归和基准使用 Common 的构建依赖。一键体验和独立 IPC SDK 可单独构建。第二条命令验证不支持时的返回值。

```sh
python3 benchmark/run-clean.py --ipc_only=y -- xmake test ipc_tests/ipc
python3 benchmark/run-clean.py --ipc_only=y --ipc_stub=y -- xmake test ipc_tests/ipc
```

Windows 上也可在 Visual Studio 的 x64 开发者命令提示符中独立验证 SDK，无需安装 Abseil。原生测试覆盖命名管道等待超时后的再次接入、实例忙时的错误分类和并发收发。

```bat
py -3 benchmark/ipc/release-check.py --generator "NMake Makefiles" --expect native
py -3 benchmark/ipc/release-check.py --generator "NMake Makefiles" --stub --expect stub
```

启动两个独立进程，预热连接后测量 32 字节、4 KiB 和 64 KiB 消息。输出平均往返时间、P50、P99 和双向有效负载吞吐量。收发两端使用可复用缓冲区。启动、预热和退出时间不计入结果。

```sh
python3 benchmark/run-clean.py --ipc_only=y -- xmake run ipc_bench
```

独立安装到项目内的 `build/ipc-sdk`，无需管理员权限。

```sh
cmake -S components/ipc -B build/ipc-sdk-build
cmake --build build/ipc-sdk-build --config Release
cmake --install build/ipc-sdk-build --config Release --prefix build/ipc-sdk
```

下游 CMake 项目把安装目录加入 `CMAKE_PREFIX_PATH`，使用 `find_package(XOSIpc 0.1 CONFIG REQUIRED)`，链接 `XOS::Ipc`。[独立接入示例](../../benchmark/ipc/sdk-consumer/CMakeLists.txt)
