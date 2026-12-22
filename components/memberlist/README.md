# Memberlist

`memberlist` 是独立的 C++20 集群成员库。节点通过已知种子加入集群，通过 SWIM Gossip 传播成员状态，并用 UDP 探测、间接探测和 TCP 回退检测故障。库提供可靠 TCP 消息、尽力而为的 UDP 消息、应用广播、成员事件和应用状态同步。构建与运行使用 C++ 标准库和系统网络 API，Go 仅用于上游互操作测试。

## 快速开始

xmake 应用目标使用 `add_deps("memberlist")`，代码包含 `<memberlist/memberlist.h>`。

在第一台机器上调用 `Memberlist::Open("alpha")`，然后在应用事件循环里定期调用 `alpha->Poll()`。也可以显式调用一次 `alpha->Start()`，让共享 I/O 线程负责处理网络。第二台机器把种子换成第一台机器的地址，再运行下面的代码。两端默认使用 TCP 和 UDP 端口 7946，节点名在集群中必须唯一。同一台机器运行两个节点时，通过 `Open("beta", "127.0.0.1:7946", 0)` 给第二个节点自动分配端口。

```cpp
#include <memberlist/memberlist.h>

#include <array>
#include <iostream>

int main() {
    using XOS::Memberlist::Memberlist;

    auto cluster = Memberlist::Open("beta", "192.168.1.10:7946");
    if (!cluster) {
        std::cerr << cluster.error_.message() << '\n';
        return 1;
    }

    const std::array<std::uint8_t, 3> data{1, 2, 3};
    if (const auto sent = cluster->Send("alpha", data); !sent) {
        std::cerr << sent.error_.message() << '\n';
        return 1;
    }

    for (const auto& node : cluster->Members()) {
        std::cout << node.name_ << ' ' << node.address_.ToString() << '\n';
    }

    const auto left = cluster->Close();
    if (!left) {
        std::cerr << left.error_.message() << '\n';
        return 1;
    }
    return 0;
}
```

`Open` 和 `Create` 不创建线程。通过 `DrainEvents()` 取出 `JOIN`、`LEAVE`、`UPDATE`、`CONFLICT`、`MESSAGE` 和 `REMOTE_STATE` 事件，`MESSAGE` 的 `payload_` 是收到的应用数据。通知队列有上限，持续接收时应定期取出事件。

`Send` 成功表示本地 TCP 写入完成。应用需要确认对端已经处理消息时，由对端另发一条确认消息。`Leave()` 在关闭前传播主动退出；析构或 `Shutdown()` 会释放套接字并取消待完成的操作。

## 异步与自定义配置

异步操作可以返回 `std::future<Result>`，也可以用回调。原生节点首次提交异步操作时才启动或复用进程的共享 I/O 线程。线程使用非阻塞 UDP/TCP 套接字，等待所有已注册节点的套接字就绪或最近的协议定时器。同步调用也可以在当前线程驱动 I/O。

```cpp
using namespace std::chrono_literals;

auto pending = cluster->SendAsync("alpha", data, 2s);
// 继续处理其他任务，在事件循环的下一轮检查结果。
if (pending.wait_for(0ms) == std::future_status::ready) {
    if (const auto sent = pending.get(); !sent) {
        std::cerr << sent.error_.message() << '\n';
    }
}
```

回调写法适合已经有事件循环的应用。每轮调用 `Poll()` 后，就绪的回调会在调用 `Poll()` 的线程上执行，可以在回调中查询成员或提交下一次异步操作。

```cpp
cluster->SendAsync("alpha", data, [](XOS::Memberlist::Result sent) {
    if (!sent) {
        std::cerr << sent.error_.message() << '\n';
    }
});
// 在应用事件循环的每一轮调用 cluster->Poll()。
```

`JoinAsync`、`PingAsync`、`SendAsync` 和 `LeaveAsync` 提供直接的回调重载。其他异步操作可通过 `OnComplete(std::move(future), callback)` 注册回调。显式调用 `Shutdown()` 会向尚未完成的回调交付取消错误。

需要自定义端口、IPv6、密钥或超时时，使用 `Config::DefaultLANConfig(name)`、`DefaultLocalConfig(name)` 或 `DefaultWANConfig(name)`，再调用 `Memberlist::Create(config, error)`。例如，`config.bind_ = Address::Parse("::", 7946)` 绑定 IPv6，`config.bind_.port_ = 0` 使用系统分配的端口。`LocalNode().address_` 返回实际发布的端点。调用 `Start()` 会注册到共享线程。注入传输的节点默认由调用方的 `Poll()` 驱动。测试和受限平台可以通过 `Create(config, std::move(transport), error)` 注入非阻塞传输。

`Join("host:port")` 通过系统解析器解析域名。异步加入使用 `JoinAsync(Address::Parse("192.168.1.10", 7946))` 或已解析的地址列表，避免在事件循环上等待 DNS。操作失败时读取 `Result::error_`，同步和异步接口使用相同的状态码。默认超时来自配置或探测参数，也可以显式传入毫秒数。

## 加密与互操作

设置 `config.keys_` 启用上游兼容的 AES-GCM。密钥长度为 16、24 或 32 字节，集群成员使用相同密钥。列表首项用于发送，每项都可用于接收。`SetKeys` 原子替换密钥列表，滚动换钥时先让所有节点接受新旧密钥，再切换首项。没有配置密钥时使用上游默认的明文行为。受限宿主可以用 `config.random_bytes_` 提供加密随机数。

互操作基准固定为 [HashiCorp memberlist v0.7.0](https://github.com/hashicorp/memberlist/releases/tag/v0.7.0)。协议 v1 的旧端口规则要求集群节点监听相同端口。C++ 使用成员事件队列和错误码；Go 的回调、日志和指标接口由各自运行时提供。

## 平台

只想启动节点时，直接调用 `Open`，检查 `error_` 即可。需要提前禁用界面上的联网功能时，可以查询当前构建的内置 UDP/TCP 能力。查询不会打开套接字、创建线程或申请权限。

```cpp
#include <memberlist/memberlist.h>

bool CanStartCluster() noexcept {
    return XOS::Memberlist::IsCurrentSystemSupported() == XOS::SystemSupport::SUPPORTED;
}
```

| 目标系统 | 后端 | 内置 UDP/TCP |
| --- | --- | --- |
| Windows（含 MinGW） | `backend/windows` | Winsock |
| macOS、iOS、iPadOS、tvOS、visionOS | `backend/posix` | 通过目标 SDK 检查后启用 |
| Linux、Android、Wear OS、HarmonyOS、OpenHarmony | `backend/posix` | 通过目标 SDK 检查后启用 |
| FreeBSD、NetBSD、OpenBSD、DragonFly BSD、BSD | `backend/posix` | 通过目标 SDK 检查后启用 |
| Solaris、AIX、Haiku、Cygwin | `backend/posix` | 通过目标 SDK 检查后启用 |
| watchOS、Emscripten、WASI、Generic、未知目标 | `backend/portable` | `UNSUPPORTED` |

- 原生后端可用时返回 `SUPPORTED`。应用没有网络权限、端口被占用等运行时问题由 `Open` 或 `Create` 返回具体错误。
- 缺少内置网络后端时返回 `UNSUPPORTED`。有效配置下，`Open` 和未注入传输的 `Create` 返回 `std::errc::operation_not_supported`。仍可通过 `Create(config, std::move(transport), error)` 注入宿主传输并调用 `Poll()`。数字 IP 可以直接解析，域名需要宿主解析。
- 交叉编译时，xmake 按 `-p cross --target_os=<目标系统>` 和目标工具链选择后端。例如 `wearos` 复用 Android，`ipados` 复用 iOS，`ohos`、`harmonyos`、`openharmony` 共用一个实现。POSIX 构建检查非阻塞套接字、`poll`、SIGPIPE 防护和相关链接库。检查失败时自动使用 `portable`。
- [watchOS 无法使用 BSD sockets 联网](https://developer.apple.com/documentation/technotes/tn3135-low-level-networking-on-watchos)。单线程 WebAssembly 使用异步方法和 `Poll()`，同步等待宿主 I/O 时返回 `operation_would_block`。
- iOS 和部分 macOS 应用需要[局域网访问权限](https://developer.apple.com/documentation/technotes/tn3179-understanding-local-network-privacy)。Android 和 Wear OS 应用需声明 [INTERNET 权限](https://developer.android.com/reference/android/Manifest.permission#INTERNET)。Android 最低 API 低于 24 的构建或缺少 [`getifaddrs`](https://android.googlesource.com/platform/bionic/+/master/libc/include/ifaddrs.h) 的 SDK 默认发布回环地址，跨设备通信请显式设置 `config.advertise_ = Address::Parse("192.168.1.10", 0)`，将示例 IP 换成本机可达地址。

## 构建与验证

在仓库根目录用 PowerShell 单独构建、测试和安装 Windows 版本。原生测试需要允许本机 IPv4 和 IPv6 回环通信。直接使用安装后的 MSVC 静态库时，请同时链接 `ws2_32.lib` 和 `bcrypt.lib`。

```powershell
xmake f -P components/memberlist -m release --memberlist_portable=n
xmake test -P components/memberlist
xmake install -P components/memberlist -o build/memberlist-sdk memberlist
```

可用 `--memberlist_portable=y` 显式选择宿主传输，在没有套接字权限的环境测试虚拟节点和消息处理。此时内置 UDP/TCP 返回 `UNSUPPORTED`。切回原生后端时使用 `--memberlist_portable=n`。

在仓库根目录构建和执行回归。测试使用本机 IPv4、IPv6 回环和注入传输。

```sh
xmake f --memberlist_only=y
xmake build memberlist
python3 benchmark/run-clean.py --memberlist_only=y -- xmake run memberlist_tests
python3 benchmark/run-clean.py --memberlist_only=y -- xmake run memberlist_latency
```

双向互操作用 `xmake build memberlist_interop_peer` 构建 C++ 测试节点，用 Go 1.25 或更新版本从 `benchmark/memberlist/go-peer` 构建 Go 测试节点。将两个可执行文件的路径传给 `python3 benchmark/memberlist/check-interop.py`。测试覆盖双向加入、探测、UDP 与压缩 TCP 消息、主动离群，以及明文和加密模式。
