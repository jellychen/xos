# Comet 异步推送

Comet 提供 C++20 客户端和服务端。实例启动时用 `TransportProtocol::TCP` 或 `TransportProtocol::KCP` 选择传输。KCP 通过 UDP 运行，使用流模式。各平台共用 `backend/` 中的传输实现，目标系统和链接库由 `targets.lua` 选择。

## 平台支持

| 目标系统 | 默认构建方式 |
| --- | --- |
| Windows、macOS、Linux | 使用 Xmake 管理原生依赖，也可指定已安装的 SDK |
| Android、Wear OS | 使用 Android NDK，自动构建 libuv 需要 API 24 或更高版本。较低版本检查目标 SDK 中已有的库 |
| iOS、iPadOS、tvOS、visionOS | 分别使用 `iphoneos`（含 iPadOS）、`appletvos`、`applexros`，支持 Xmake 依赖和预装 SDK |
| HarmonyOS/OpenHarmony、FreeBSD、NetBSD、OpenBSD、DragonFly BSD、BSD、Solaris、AIX、Haiku、Cygwin | 检查工具链或指定 SDK 的头文件和库，目标程序能链接时启用原生实现 |
| watchOS、Emscripten、WASI、Generic、未识别目标 | 仅构建无网络依赖的 `unsupported` 实现 |

使用 `-p cross` 时，通过 `--target_os` 指定目标系统，例如 `--target_os="Wear OS"` 或 `--target_os="DragonFly BSD"`。自定义交叉工具链使用目标 SDK 做编译和链接检查，配置阶段不会在宿主机执行目标程序。普通 Android 和 Wear OS 工程均可使用 `-p android --ndk_sdkver=24`。watchOS 的网络能力无法满足当前后端对 TCP 监听和 UDP 的完整要求。

调用 `XOS::Comet::IsCurrentSystemSupported()` 检查当前构建。原生实现返回 `XOS::SystemSupport::SUPPORTED`。目标不支持、依赖不可用或指定 `--comet_stub=y` 时返回 `XOS::SystemSupport::UNSUPPORTED`。此时客户端和服务端均保持 `State::IDLE`，不创建工作线程、套接字或定时器。启动、HELLO、设置口令、单推和广播同步返回 `std::errc::operation_not_supported`，不会触发事件或完成回调。`Stop()` 可重复调用，在线数为零，删除口令返回 `false`。

支持查询只反映编译进库的能力。应用仍须具备相应的网络权限。原生 libuv 在运行时报告 `UV_ENOSYS` 或 `UV_ENOTSUP` 时，Comet 将其转换为 `std::errc::operation_not_supported`。客户端在本轮最终收到该错误时停止重试。Windows 应用可以使用 `Event::Kind::FAILURE`，它与原有的 `Event::Kind::ERROR` 数值相同，可避开 Windows SDK 的 `ERROR` 宏。

## 构建和验证

```sh
xmake f --comet_only=y -y
xmake build comet
xmake lua benchmark/comet/platform-tests.lua
python3 benchmark/run-clean.py --comet_only=y -y -- xmake test -y 'comet_*/*'
python3 benchmark/run-clean.py --comet_only=y --comet_stub=y -y -- xmake test -y 'comet_unsupported_tests/*'
```

原生构建依赖 libuv 1.48 及以上版本、LZ4 和 KCP 1.7。通过 `--comet_libuv_root`、`--comet_lz4_root`、`--comet_kcp_root` 指定各自包含 `include` 和 `lib` 的目标平台安装前缀。替换 SDK 后用 `xmake f -c` 重新配置。需要在 CI 中确保启用原生后端时，显式构建 `comet_tests`。仅回退实现提供 `comet_unsupported_tests`。默认 KCP 构建把内存分配失败变成协议错误并关闭受影响的连接。提供外部 KCP SDK 时应使用同样的分配失败处理，修改记录在 `backend/kcp/xmake.lua`。

## 接口与使用

```cpp
#include <comet/comet.h>

using namespace XOS::Comet;

ServerOptions options;
options.endpoint_ = {"127.0.0.1", 9000};
options.transport_ = TransportProtocol::TCP;

Server server(options, [](const Event& event) {
    // LISTENING supplies the bound port. AUTHENTICATED supplies the online session.
});
if (auto error = server.SetPassphrase("one-time-token")) {
    return error.value();
}
if (auto error = server.Start()) {
    return error.value();
}

ClientOptions clientOptions;
clientOptions.endpoint_ = options.endpoint_;
clientOptions.transport_ = options.transport_;
clientOptions.session_id_ = "user-42";
clientOptions.verification_ = "one-time-token";

Client client(clientOptions, [](const Event& event) {
    // TEXT and BINARY carry borrowed data bytes for this callback.
});
if (auto error = client.Start()) {
    return error.value();
}
```

等待服务端 `AUTHENTICATED` 后，可调用 `PushText`、`PushBinary`、`BroadcastText` 或 `BroadcastBinary`。可逐条指定 `Compression::NONE` 或 `Compression::LZ4`，后者只在编码更小时启用压缩。最大包限制同时约束线上包体和解压后的长度。超过接收上限即关闭连接。提交函数返回的是入队状态，`PushHandler` 回报目标数和底层接收发送请求的数量，应用层交付需要业务自行确认。

`SetPassphrase` 注册或续期一个口令。默认有效期为 5 分钟，默认最多 1024 个有效口令，均可配置。包体上限至少为 6 字节。口令须能与 4 字节长度字段及至少 1 字节的 session ID 一同放入认证包。`RemovePassphrase` 和过期仅影响后续认证。首个客户端包必须携带 session ID 和有效口令。错误口令会收到 `AUTH_FAILED`，随后服务器关闭连接。同一 session ID 只保留最新成功认证的连接，替换期间该会话的在线计数不变。两种传输的 Comet 帧均为明文。

服务端错开新连接的首次心跳并发送带序号的 `PING`，客户端自动回同序号的 `PONG`。双方分别按自己的时限淘汰无响应连接，包括只能单向收包的情况。客户端发起新一轮重试前会回收上一轮仍在排空的传输，因此允许将重连延迟设为零。KCP 监听器会在每分片最近关闭的 16384 个会话范围内丢弃 30 秒内的旧会话初始包。重试次数按一次故障计算，认证成功后重置。

DNS 和同一建连阶段的地址尝试共享 `connect_timeout_`。解析出多个可用地址时，客户端在剩余地址之间分配建连时间，给后续地址留出尝试机会。建连完成后用 `auth_timeout_` 等待认证。若传输在认证阶段失效并且还有备用地址，客户端为下一次建连开启新的建连期限。处理 I/O 时会先检查当前阶段的截止时间。

可用 `SendHello` 在在线连接上测 RTT，或配置 `ClientOptions::candidates_` 并行测量最多 32 个候选节点。候选先认证、再测 HELLO。服务端在 `candidate_timeout_` 到期时尝试发送 `CLOSE` 并移除候选。客户端收到关闭通知后立即将对应连接移出候选池。其余候选受建连、认证、探测和激活期限约束。客户端按测得的 RTT 尝试激活，首选连接失效时会转向本轮仍可用的候选，收到激活确认后关闭其余连接。

公开方法支持并发调用。单客户端、单分片的事件在其 I/O 线程上串行交付。多个服务端分片的回调可能并发执行，回调自行保护共享的业务数据，并尽快返回。事件中的字符串视图只在回调期间有效。通过 `GetState()` 可查询状态。对象销毁需与其他调用方协调。

`Stop()` 停止接收新的业务请求，取消待执行的重连，并在预算内尝试发送 `CLOSE`。每个 I/O 工作线程使用从收到停止请求起算的 `shutdown_timeout_`。传输排空后立即继续回收，到期则强制回收。正常运行期间，单条 TCP 连接在优雅关闭时最多等待 1 秒排空积压。还在业务队列的推送收到取消结果。外部线程析构会等待工作线程回收，最后的 `STOPPED` 事件表示资源已进入可释放状态。DNS 请求使用 libuv 异步解析，退出时会撤销可撤销的请求，已经开始的系统 DNS 调用需要等它返回。

## 单机多分片

设置 `Endpoint::shards_` 可在一个进程中启动多个独立的原生 I/O 循环。分片从配置的基础端口开始使用连续端口。客户端使用相同的基础端口和分片数，通过 session ID 自动选择分片。服务端用同一算法路由单推，将广播分批送入各分片，并用共享原子计数提供全局在线人数。广播先为所有分片预留队列额度，提交后各分片按开始处理时的在线会话确定目标。多个分片需要非零基础端口。服务端事件里的 `shard_` 标识监听端口所属分片。任一分片启动失败会关闭整个监听组，最终 `STOPPED` 事件保留触发停机的错误。

`max_connections_` 是整个服务端的连接预算，分配到每个分片，包含未认证连接。`max_push_requests_` 和 `max_push_queue_bytes_` 也分配到各分片，而 `max_peer_queue_bytes_` 按连接限制。`max_transport_queue_bytes_` 控制总的底层发送和 KCP 重传积压，并为认证、心跳等控制命令保留部分额度。需要保证单个分片的推送预算可容纳业务允许的最大包。连接池、已认证会话和口令用哈希索引，查询、插入和删除为均摊常数时间。可用 `reserve_connections_` 在监听前预留哈希桶。认证、心跳、口令过期、KCP 重传和重连通过分层时间轮调度。在线广播分批让出 I/O 循环，空闲连接不分配常驻读缓冲。

单机 1000 万连接是容量目标。验收应在目标硬件上分别对 TCP 和 KCP 做多源长连接压测，并记录认证和推送延迟、重连率、分片负载、RSS、CPU、网络吞吐及内核资源占用。TCP 每连接占用系统套接字，KCP 虽可共享 UDP 套接字，仍需要每连接的协议和重传状态。

`comet_capacity` 使用一个生成器 I/O 循环创建多条真实连接。回环保活时间达到 1 秒时，工具会轮流发送带序号的文本和 LZ4 二进制广播，检查每条连接在 10 秒交付期限内收到样本后才发送下一批。60 秒及以上的单轮长稳使用服务默认的心跳配置。短测试加快心跳以缩短失败检测时间。长稳运行约每分钟报告服务端在线数、生成器的套接字与待处理定时器、整个进程的 RSS 和广播耗时。

指定 `cycles` 后，生成器在每轮保活结束时直接关闭本轮传输，检查自身的套接字和定时器归零，并等待服务端回收本轮所有连接。下一轮用同样的 session ID 重新认证和验证广播。从三轮起，最后一轮前会在相同端口重启服务端。直接指定目标地址时，可从多台负载机同时运行，各进程使用不同的 session 前缀。

GitHub Actions 在 Linux、macOS 和 Windows 上运行回环与恢复回归。手动运行 Comet 工作流时，可启用 `soak` 选项，为每种传输单独运行 30 分钟万连接长稳。

```sh
xmake build comet_capacity
xmake run comet_capacity tcp 10000 1800000 4
xmake run comet_capacity kcp 10000 1800000 4
xmake run comet_capacity tcp 1000 2000 4 3
xmake run comet_capacity kcp 1000 2000 4 3
xmake run comet_capacity tcp 10000 60000 192.0.2.10 9000 16 load-a- test-token
xmake test -y 'comet_*/*'
```

协议头依次为 4 字节大端包体长度和 1 字节命令字。认证体包含 4 字节大端 session ID 长度、session ID、口令，长度的最高位标记暂存候选。PING、PONG 和 HELLO 传递 4 字节序号。压缩包体先写 4 字节原始长度，再写 LZ4 块。命令字定义见 `protocol/wire.h`。
