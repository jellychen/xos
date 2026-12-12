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

同步、异步和终止测试均在 `benchmark/net-p2p` 中。直连测试需要 IPv4 回环 UDP 权限，具备 IPv6 时也验证 IPv6。可用 `--net_p2p_only=y` 只配置本模块，或用 `xmake f -P components/net-p2p` 和 `xmake build -P components/net-p2p net_p2p` 从模块入口独立构建。

## 平台与能力查询

`XOS::NetP2p::IsCurrentSystemSupported()` 查询当前构建，返回 `XOS::SystemSupport::SUPPORTED` 或 `XOS::SystemSupport::UNSUPPORTED`。简写为 `Endpoint::IsSupported()`。这两个查询均不打开套接字。需要立即使用时，直接调用 `Endpoint::Bind(error)` 即可。

| 目标系统 | xmake 平台 | 原生 QUIC 的依赖来源 |
| --- | --- | --- |
| Windows、macOS、Linux | `windows` / `mingw`、`macosx`、`linux` | 自动查找 OpenSSL 包，也可指定 SDK |
| Android、Wear OS | `android` | Android NDK 和目标架构的 OpenSSL 包或 SDK |
| iOS、iPadOS | `iphoneos` | iPhoneOS 设备或模拟器对应的 OpenSSL 包或 SDK |
| watchOS、tvOS、visionOS | `watchos`、`appletvos`、`applexros` | 指定设备或模拟器对应的 SDK |
| HarmonyOS / OpenHarmony | `harmony` | 自动查找 OpenSSL 包，也可指定 SDK |
| FreeBSD、NetBSD、OpenBSD、DragonFly BSD、BSD | `bsd` | 自动查找 OpenSSL 包，也可指定 SDK |
| Solaris、Haiku、Cygwin | `solaris`、`haiku`、`cygwin` | 指定目标 SDK。Cygwin 使用 POSIX 套接字 |
| AIX 和其他已识别的原生交叉目标 | `cross --target_os=AIX` 等 | 指定目标工具链和 SDK |
| Emscripten、WASI、Generic、未知交叉目标 | `wasm` 或 `cross` | 当前无原生传输，直接返回 `UNSUPPORTED`，不拉取 OpenSSL |

`--net_p2p_openssl_root` 指向包含 `include/openssl` 和 `lib` 或 `lib64` 的目录。所有 `-p cross` 构建都需要显式指定目标系统和匹配的 SDK 才会尝试原生后端。库文件必须与目标架构、运行时及头文件匹配。缺少后端、设置 `--net_p2p_quic=n`、OpenSSL 版本过低或缺少必要功能时，仍可使用身份编码和支持查询。`Bind` 返回空结果，并将错误码设为 `std::errc::operation_not_supported`。无异常构建只提供 `Bind` 创建入口。

原生后端也可能在运行时缺少所请求的 UDP 地址族，此时 `Bind` 同样返回 `operation_not_supported`。IPv4 可用时仍可独立使用。无效地址、端口占用、权限不足分别按 `invalid_argument`、`address_in_use` 和 `permission_denied` 处理。

以下命令分别验证平台选择规则、禁用后端、Generic 宿主配置和两个 WebAssembly 运行环境。WebAssembly 测试使用 Node.js，需先设置对应的 SDK 路径。

```sh
xmake lua benchmark/net-p2p/platform-check.lua
python3 benchmark/run-clean.py --net_p2p_only=y --net_p2p_quic=n -- xmake test
python3 benchmark/run-clean.py --net_p2p_only=y -p cross -a "$(uname -m)" --toolchain=clang --target_os=Generic -- xmake test
python3 benchmark/run-clean.py --net_p2p_only=y -p wasm -a wasm32 --emsdk="$EMSDK" -- xmake test
python3 benchmark/run-clean.py --net_p2p_only=y -p cross -a wasm32 --toolchain=wasi --target_os=wasi --sdk="$WASI_SDK_PATH" -- xmake test
```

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

## 调用方式

`WriteAllFor` 发送整段内容。`ReadToEndFor` 从流中读取到 FIN，并限制缓冲区总大小。发生超时时可用已写字节数继续发送剩余部分，或传入同一个接收缓冲区继续读取。

- **非阻塞异步 I/O**。调用 `Connect` 或 `Accept` 获得待认证的连接，调用 `Handshake` 完成认证，再使用 `OpenStream`、`AcceptStream`、`Read` 和 `Write`。收到 `PENDING` 或空结果后，继续用 `Endpoint::Poll` 驱动 UDP 事件和 QUIC 定时器，再重试操作。事件循环可同时驱动端点上的多个连接。
- **同步 I/O**。`ConnectFor`、`AcceptFor`、`OpenStreamFor`、`AcceptStreamFor`、`ReadFor`、`WriteFor` 和 `CloseFor` 在调用线程内驱动端点。便捷接口默认超时 5 秒，也接受自定义毫秒超时和可选的 `StopToken`。有标准取消接口时，`StopSource` 和 `StopToken` 分别是 `std::stop_source` 和 `std::stop_token` 的别名。其他有线程支持的工具链使用 Common 的兼容实现。建连或取流超时返回空结果，读写或关闭超时返回 `PENDING`。
- **结束和终止**。`Finish` 结束流的发送方向，`Reset` 丢弃该发送方向，`Close` 或 `CloseFor` 正常关闭连接，`Abort` 立即终止该连接的本地 I/O 并尽力发送关闭帧。另一线程可以用停止令牌取消一次同步等待，也可以调用 `Endpoint::RequestStop` 停止整个端点上的操作。取消以 `std::errc::operation_canceled` 报告，停止请求会唤醒正在等待套接字的事件循环。释放端点、连接和流句柄后回收资源。
- **线程和缓冲区**。同一个端点及其连接和流的 I/O 由同一事件循环串行调用，独立端点可在不同线程运行。写入可能只消耗输入前缀，以返回的字节数推进。写入返回 `PENDING` 后，使用相同内容和长度重试。流句柄会延长其连接及套接字的生命周期。

## 压力与延迟验证

`net_p2p_tests` 覆盖同一 UDP 套接字上的 16 路并发连接。构建后可用 `python3 benchmark/net-p2p/check-loss.py <net_p2p_tests>` 验证双向 UDP 丢包和重复包下的 QUIC 回显。

`xmake build net_p2p_wait_benchmark` 和 `xmake run net_p2p_wait_benchmark` 会测量 250 毫秒空闲期的唤醒次数，以及 32 次跨线程取消的延迟分位数。结果取决于平台、调度和 OpenSSL 版本。

## 互操作与平台验证

使用 `benchmark/net-p2p/iroh-peer/Cargo.toml` 构建固定版本的 Rust 测试对端，以 `python3 benchmark/net-p2p/check-interop.py <net_p2p_tests> <xos-iroh-peer>` 运行双向握手和回显。两个参数为已构建的可执行文件路径。Rust 仅用于测试。

- **运行测试**。macOS ARM64 在 OpenSSL 3.6.4 和 4.0.3 上通过了直连回归，并与 iroh 1.4.1 和 1.6.0 双向直连。Alpine Linux ARM64 在隔离虚拟机中通过了四轮 IPv4、IPv6、并发连接、端口冲突、不可达目标、取消和双向丢包测试。tvOS 26 ARM64 模拟器通过本机回环测试。Emscripten 和 WASI SDK 34 构建的程序均在 Node.js 中验证了 `operation_not_supported`。Generic 配置在 macOS 宿主上验证了同一返回值。
- **交叉构建**。Windows x86-64、Android ARM64 API 24 和 iOS ARM64 测试程序已编译并链接。FreeBSD ARM64 库和测试源已编译为目标文件。iOS、watchOS、tvOS、visionOS 的 ARM64 模拟器目标通过了原生源码语法检查和无后端程序编译链接。这些平台仍需运行验证。Android xmake 目标会将启用 NDK libc++ 取消接口所需的选项传给调用方。
- **平台选择测试**覆盖表中全部系统的依赖、系统链接库及禁用选项。其余系统尚无原生运行结果。

当前实现针对数字地址直连。iroh 的地址发现与发布、Relay 客户端和服务器、NAT 打洞、多路径和网络切换、QUIC DATAGRAM，以及 0-RTT 恢复仍未实现。上游功能和协议版本见 [iroh v1.6.0](https://github.com/n0-computer/iroh/releases/tag/v1.6.0)。
