# Net P2P

`net_p2p` 提供 C++20 QUIC 直连。双方通过 TLS 1.3 的 Ed25519 原始公钥认证身份，并用 ALPN 选择应用协议。同一个端点的 UDP 套接字可以接受和发起多个连接。端点支持 IPv4 或 IPv6，调用方提供对端公钥、数字 IP 和 UDP 端口。连接提供双向流、单向流和流量控制。

## 构建与测试

需要 xmake 3.0+ 和 C++20 工具链。原生直连使用开启 QUIC 与 Ed25519 原始公钥的 OpenSSL 3.6+。应用的 xmake 目标可以使用 `add_deps("net_p2p")`，代码通过 `#include <net-p2p/endpoint.h>` 引用接口。

在项目根目录执行以下命令。选项 `--net_p2p_openssl_root=/path/to/sdk` 可指定目标平台的 OpenSSL SDK，交叉编译时 SDK 需要和目标架构匹配。

```sh
xmake f --net_p2p_only=y
xmake build net_p2p
python3 benchmark/run-clean.py --net_p2p_only=y -- xmake test 'net_p2p*/*'
```

同步、异步和终止测试均在 `benchmark/net-p2p` 中。测试需要能绑定 IPv4 和 IPv6 回环 UDP 端口。只构建此模块时使用 `--net_p2p_only=y`。

## 快速开始

`PeerAddress` 只需要对端公钥、数字 IP 和 UDP 端口。客户端和服务端必须使用同一个 ALPN。

```cpp
#include <net-p2p/endpoint.h>

using namespace XOS::NetP2p;
using namespace std::chrono_literals;

void Exchange(const PeerAddress& peer, std::span<const std::byte> request) {
    std::error_code error;
    auto endpoint = Endpoint::Bind(error);
    if (!endpoint) {
        // error 为 operation_not_supported 时可以禁用直连功能。
        return;
    }
    auto connection = endpoint->ConnectFor(peer, "my-app/1", 2s);
    if (!connection) {
        return; // 同步建连超时。
    }
    auto stream = connection->OpenStreamFor();
    std::size_t sent = 0;
    if (!stream || stream->WriteAllFor(request, sent, 2s) != Progress::READY) {
        return;
    }
    stream->Finish();

    std::vector<std::byte> reply;
    if (stream->ReadToEndFor(reply, 64 * 1024, 2s) == Progress::END_OF_STREAM) {
        // 处理完整回复。
    }
}
```

异步建连使用 `auto pending = endpoint->Connect(peer, "my-app/1", 2s)`。事件循环调用 `Poll` 和 `pending.Handshake()`。握手完成后可开流，超过设定时间后 `Handshake` 抛出的异常错误码为 `std::errc::timed_out`。服务端以 `Endpoint::Bind(error, {"0.0.0.0", port, {"my-app/1"}})` 绑定，再调用同步的 `AcceptFor()` 或非阻塞的 `Accept()`。

`Endpoint::IsSupported()` 可在创建前判断当前构建是否包含原生后端。WebAssembly、WASI 或缺少 QUIC 的 OpenSSL 构建保留可链接的公开接口，`Bind` 返回空结果和 `std::errc::operation_not_supported`。这个错误也适用于原生系统缺少请求的 UDP 地址族。无异常工具链使用 `Bind` 获取错误码。

## 调用方式

`WriteAllFor` 发送整段内容。`ReadToEndFor` 从流中读取到 FIN，并限制缓冲区总大小。发生超时时可用已写字节数继续发送剩余部分，或传入同一个接收缓冲区继续读取。

- **非阻塞异步 I/O**。调用 `Connect` 或 `Accept` 获得待认证的连接，调用 `Handshake` 完成认证，再使用 `OpenStream`、`AcceptStream`、`Read` 和 `Write`。收到 `PENDING` 或空结果后，继续用 `Endpoint::Poll` 驱动 UDP 事件和 QUIC 定时器，再重试操作。事件循环可同时驱动端点上的多个连接。
- **同步 I/O**。`ConnectFor`、`AcceptFor`、`OpenStreamFor`、`AcceptStreamFor`、`ReadFor`、`WriteFor` 和 `CloseFor` 在调用线程内驱动端点。便捷接口默认超时 5 秒，也接受自定义毫秒超时和可选的 `std::stop_token`。建连或取流超时返回空结果，读写或关闭超时返回 `PENDING`。
- **结束和终止**。`Finish` 结束流的发送方向，`Reset` 丢弃该发送方向，`Close` 或 `CloseFor` 正常关闭连接，`Abort` 立即终止该连接的本地 I/O 并尽力发送关闭帧。另一线程可以用停止令牌取消一次同步等待，也可以调用 `Endpoint::RequestStop` 停止整个端点上的操作。取消以 `std::errc::operation_canceled` 报告，停止请求会唤醒正在等待套接字的事件循环。释放端点、连接和流句柄后回收资源。
- **线程和缓冲区**。同一个端点及其连接和流的 I/O 由同一事件循环串行调用，独立端点可在不同线程运行。写入可能只消耗输入前缀，以返回的字节数推进。写入返回 `PENDING` 后，使用相同内容和长度重试。流句柄会延长其连接及套接字的生命周期。

## 压力与延迟验证

`net_p2p_tests` 覆盖同一 UDP 套接字上的 16 路并发连接。构建后可用 `python3 benchmark/net-p2p/check-loss.py <net_p2p_tests>` 验证双向 UDP 丢包和重复包下的 QUIC 回显。

`xmake build net_p2p_wait_benchmark` 和 `xmake run net_p2p_wait_benchmark` 会测量 250 毫秒空闲期的唤醒次数，以及 32 次跨线程取消的延迟分位数。结果取决于平台、调度和 OpenSSL 版本。

## 互操作与平台验证

使用 `benchmark/net-p2p/iroh-peer/Cargo.toml` 构建固定版本的 Rust 测试对端，以 `python3 benchmark/net-p2p/check-interop.py <net_p2p_tests> <xos-iroh-peer>` 运行双向握手和回显。两个参数为已构建的可执行文件路径。Rust 仅用于测试。

- **运行测试**。macOS ARM64 在 OpenSSL 3.6.4 和 4.0.3 上通过了直连回归，并与 iroh 1.4.1 和 1.6.0 双向直连。Alpine Linux ARM64 在隔离虚拟机中通过了四轮 IPv4、IPv6、并发连接、端口冲突、不可达目标、取消和双向丢包测试。tvOS 26 ARM64 模拟器通过本机回环测试。WebAssembly 在 Node.js 中验证了 `operation_not_supported`。
- **交叉构建**。Windows x86-64、Android ARM64 API 24 和 iOS ARM64 测试程序已编译并链接。FreeBSD ARM64 库和测试源已编译为目标文件。visionOS 和 watchOS 模拟器 SDK 已通过源码语法检查。这些平台仍需运行验证。Android xmake 目标会将启用 NDK libc++ 取消接口所需的选项传给调用方。

当前实现针对数字地址直连。iroh 的地址发现与发布、Relay 客户端和服务器、NAT 打洞、多路径和网络切换、QUIC DATAGRAM，以及 0-RTT 恢复仍未实现。上游功能和协议版本见 [iroh v1.6.0](https://github.com/n0-computer/iroh/releases/tag/v1.6.0)。
