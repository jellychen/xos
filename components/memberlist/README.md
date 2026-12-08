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

互操作基准固定为 HashiCorp memberlist v0.7.0。协议 v1 的旧端口规则要求集群节点监听相同端口。C++ 使用成员事件队列和错误码；Go 的回调、日志和指标接口由各自运行时提供。

## 平台

- `backend/posix` 供 macOS、iOS、tvOS、Android、Linux 和同类系统共享。`backend/windows` 使用 Winsock。两种后端共用非阻塞套接字传输。
- watchOS、浏览器 WebAssembly 和当前 WASI 构建使用 `backend/portable`。协议引擎可在注入 `Transport` 后运行。在 Apple Watch 真机上，Apple 禁止普通应用使用 BSD sockets，因此无法直接作为原生 UDP/TCP memberlist 对等节点。可由宿主或伴侣应用提供传输。
- 单线程 WebAssembly 的网络入口应使用 `Poll()` 和异步方法。同步方法在必须等待宿主处理下一次 I/O 时返回 `operation_would_block`。
- `IsCurrentSystemSupported()` 在原生 UDP/TCP 后端返回 `XOS::SystemSupport::SUPPORTED`，在需要传输适配器的构建返回 `PARTIALLY_SUPPORTED`。它不检查端口是否可用或应用是否已获网络权限。
- iOS 及启用本地网络隐私的 macOS 需要允许应用访问局域网。Android 应用需要在 manifest 中声明 `android.permission.INTERNET`。

[上游发布版本](https://github.com/hashicorp/memberlist/releases/tag/v0.7.0) · [Apple watchOS 网络限制](https://developer.apple.com/documentation/technotes/tn3135-low-level-networking-on-watchos) · [Apple 本地网络隐私](https://developer.apple.com/documentation/technotes/tn3179-understanding-local-network-privacy) · [Android INTERNET 权限](https://developer.android.com/reference/android/Manifest.permission#INTERNET)

## 构建与验证

在仓库根目录构建和执行回归。测试使用本机 IPv4、IPv6 回环和注入传输。

```sh
xmake f --memberlist_only=y
xmake build memberlist
python3 benchmark/run-clean.py --memberlist_only=y -- xmake run memberlist_tests
python3 benchmark/run-clean.py --memberlist_only=y -- xmake run memberlist_latency
```

双向互操作用 `xmake build memberlist_interop_peer` 构建 C++ 测试节点，用 Go 1.25 或更新版本从 `benchmark/memberlist/go-peer` 构建 Go 测试节点。将两个可执行文件的路径传给 `python3 benchmark/memberlist/check-interop.py`。测试覆盖双向加入、探测、UDP 与压缩 TCP 消息、主动离群，以及明文和加密模式。
