# 本地 IPC

IPC 让同一台电脑上的两个应用进程互相发消息。例如，应用已经打开时，再启动一次可以把文件交给原来的窗口。

## 一条命令体验

在终端打开项目文件夹。需要先安装 Python 3、xmake 3.0 或更新版本，以及支持 C++20 的编译器。[Python 下载](https://www.python.org/downloads/) · [xmake 安装说明](https://xmake.io/guide/quick-start.html#installation)

**macOS / Linux**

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
- **构建未完成**。确认已安装 C++20 编译器。macOS 配置 Xcode 或命令行工具，Windows 配置带 C++ 工作负载的 Visual Studio Build Tools，Linux 配置 GCC 或 Clang。脚本末尾会显示编译器的原始错误。
- **无法访问文件**。确认文件存在、你有权访问它，并用引号包住含空格的路径。
- **接收进程启动超时**。可以重新运行命令，每次都会创建新的临时环境。如果提示权限不足，请在系统的本机终端运行。
- **无法确认交接结果**。主实例可能已经收到路径。先核对结果，再决定是否重试。
- **当前系统不支持**。一键体验运行在 macOS、Linux 和 Windows 桌面端，其他目标保留 SDK 的 `unsupported` 返回。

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

### 自定义地址与二进制消息

- 常用名称只使用小写 ASCII 字母、数字、点和连字符，最多 48 字节，以字母或数字开头。用不同名称区分应用或配置。
- macOS 和 Linux 用 `Endpoint::Named()` 时，`Bind()` 会按需创建并验证当前用户的私有目录 `/tmp/xos-ipc-<UID>`。客户端连接时使用同一目录。需要隔离环境时，可以传 `Endpoint{privateDirectory, name}`，目录由宿主预先创建。Windows 按登录会话和名称查找。
- 二进制消息继续用 `Send()`、`Receive()`。持续接收时可用 `ReceiveInto(buffer, deadline)` 复用容量。每个句柄串行使用，离开作用域会自动关闭。放在工作线程运行阻塞操作。
- POSIX 正常退出会清理套接字文件，崩溃留下的套接字可在重新绑定时回收。锁文件由库管理。Windows 若仍有已接入的通道，待全部关闭后系统才会完全释放管道名称。

`ipc_activation_demo` 演示如何配合 `platform` 的单实例锁使用。主实例收下第一个有效请求后在主线程处理，随后退出。[示例源码](../../benchmark/ipc/activation-demo.cc)

### 应用如何处理错误

用 `DescribeError(result.GetError())` 显示简短的英文提示。应用要决定下一步或显示自己的翻译时，用 `ClassifyError(result.GetError())` 获取跨平台的错误类别。在日志里保留 `GetError()`，方便排查系统原始错误。

- **不支持**。用 `IsSupported()` 决定是否显示 IPC 功能。收到 `operation_not_supported` 时继续执行应用的其他功能。
- **尚未就绪或暂时繁忙**。用 `ConnectWhenReady()` 在同一个截止时间内自动退避重试连接。地址无效、权限不足和不支持会立即返回。监听等待超时后可以继续等。
- **调用时已经超过截止时间**。返回超时，保留原通道和未读取的消息，可以用新的截止时间继续。
- **传输开始后超时或对端退出**。通道会关闭，可以用 `IsOpen()` 检查本地句柄，并在需要时重新连接。请求可能已送达却没有收到确认时，先核对结果，再决定是否重发。
- **消息过大**。缩短消息或分批发送。发送前的大小检查失败时，已有通道仍可使用。
- **权限不足或地址已占用**。确认两个进程使用相同账户和配置，检查目录权限或已有实例。

单实例示例的 `accepted` 表示主进程已将有效请求放入分派队列。明确拒绝和确认丢失会给出不同提示。应用需要确认处理结果时，可以在自己的消息协议里增加结果回复。

## 开发验证和 SDK

在项目根目录运行回归。第二条命令验证不支持时的返回值。

```sh
python3 benchmark/run-clean.py --ipc_only=y -- xmake test ipc_tests/ipc
python3 benchmark/run-clean.py --ipc_only=y --ipc_stub=y -- xmake test ipc_tests/ipc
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
