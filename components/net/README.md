# Net

Net 是 C++20 网络库。常用协议由 libcurl 和非阻塞套接字实现，Apple 平台另提供基于 URLSession 的 HTTP(S) 客户端与下载配置。公开入口位于 `Net` 命名空间，使用项目根目录的 Xmake 构建。

## 快速开始

准备 Xmake 3.0 或更新版本、支持 C++20 的编译器和 Python 3。

```sh
python3 benchmark/net/run.py
```

在项目根目录执行，Windows 使用 `py -3 benchmark/net/run.py`。首次运行通过 Xmake 下载并校验依赖，然后自动构建并运行本机示例。成功时打印 `HTTP 200` 和 `Hello from Net`。用 `python3 benchmark/net/run.py --url https://example.com/` 可以请求指定地址。每轮构建和配置在临时目录中完成，退出时自动清理。

```sh
python3 benchmark/net/run.py check
```

核心验收自动构建并运行 HTTP API 回归和三个本地协议套件。需要 Python 3.10 或更新版本和 PATH 中的 `openssl`，用于生成测试证书。

在已有的 Net Xmake 配置中，可以用 `xmake run net_quickstart https://example.com/` 请求指定网址，或用 `xmake run net_check` 运行核心验收。

## HTTP 上手

如果用过 Axios，可以把 `Net::Client` 当作 `axios.create()` 返回的实例。基础地址、请求头和超时配置一次，之后直接传相对路径。

```cpp
#include <net/net.h>
#include <chrono>
#include <string>

using namespace std::chrono_literals;

Net::Client api({
    .base_url_ = "https://example.com/api",
    .headers_ = {{"Accept", "application/json"}},
    .timeout_ = 5s,
});

auto users = api.Get("/users", {.params_ = {{"page", "1"}}}).Json();

std::string name = "Ada";
auto created = api.PostJson("/users", Net::JsonObject({
    {"name", name},
    {"active", true},
})).Json();
```

`JsonObject` 和 `JsonArray` 接受动态字符串、数字、布尔值、空值和嵌套值，由库转义字符串。构造时会拒绝重复字段和超出有符号 64 位范围的整数。用 `created.FindScalar<std::string>("name")` 读取字符串字段，缺失或类型不匹配时返回空指针。字段指针在 `created` 有效且内容未改变时可用。原始响应仍可从 `body_` 读取。

`GetAsync`、`PostJsonAsync` 等方法提交后返回 future。调用 `.get()` 会等待完成，UI 线程可使用 `GetWithCallbacks` 或 `PostJsonWithCallbacks`，再把结果投递给 UI。

```cpp
Net::StopSource stop;
auto pending = api.GetAsync("/users/42", {
    .timeout_ = 2s,
    .stop_token_ = stop.get_token(),
});

// 例如取消按钮触发时调用 stop.request_stop()。
try {
    auto user = pending.get().Json();  // 在后台任务或命令行程序中等待
} catch (const Net::Error& error) {
    if (error.Status() == 404) {
        // 资源不存在
    } else if (error.Kind() == Net::ErrorKind::CANCELLED) {
        // 请求已取消
    } else {
        // 超时、网络失败或 JSON 解析失败
    }
}
```

`error.Status()` 返回服务端状态，超时和取消时为空。`GetResponse()` 可取出 HTTP 失败的响应体。非法 JSON 通过 `INVALID_RESPONSE` 报告解析位置。

启用 Cookie 持久化后，HTTP 状态错误和传输错误会保留原始分类。请求成功但 Cookie 无法写入时，返回 `COOKIE_STORAGE`，后续请求会重试保存。

用 `python3 benchmark/net/run.py json` 本地运行 [JSON 样例](../../benchmark/net/examples/http-json.cc)，输出 `HTTP 201` 和 `Ada`。macOS 可追加 `--native` 体验 URLSession 后端，或用 `python3 benchmark/net/run.py check --native` 运行该后端的 HTTP 和下载回归。

## 接入应用

同一 Xmake 项目中为应用添加 `add_deps("net")`，然后包含 `<net/net.h>`。最小 GET 示例见 [http-get.cc](../../benchmark/net/examples/http-get.cc)。

```cpp
#include <net/net.h>

Net::Client client;
auto response = client.Get("https://example.com/");
```

如需同时构建渲染器，使用 `xmake f --net_only=n --net=y`。自动构建固定使用 libcurl 8.23.0，启用异步 DNS、HTTP/2、HTTPS、WSS、MQTTS 和 SFTP。自带 libcurl 时通过 `--libcurl_root=/path/to/libcurl` 指定目标平台和 ABI 的安装目录。

接入静态 libcurl SDK 时，用 `--libcurl_static=y` 启用静态声明，并通过 `--libcurl_links` 传入按顺序排列的库名。将 SDK 的依赖库放在同一 `lib/` 目录，系统库由目标 SDK 提供。链接列表取决于 libcurl 的编译选项。例如 HarmonyOS 上启用了 c-ares、OpenSSL、libssh2 和 zlib 的 SDK 可用 `--libcurl_links=curl,cares,ssh2,ssl,crypto,z,dl`。用 `xmake build net_http_api_test` 验证应用端链接。

libcurl 后端要求使用 c-ares 解析普通域名，启动时会检查实际链接的库。接入外部 SDK 时使用 `-DENABLE_ARES=ON` 构建 libcurl，常规构建的版本下限为 8.16。`--net_production=y` 还要求 8.23.0 或更新版本以及 TLS 支持，并按启用的协议检查 HTTPS 和 WSS。[curl 安全公告](https://curl.se/docs/security.html)

交付静态库给其他项目时，将库和公开头文件安装到新的 SDK 目录。在消费端加入 SDK 的 `include` 和 `include/net` 头文件搜索路径。原生网络配置链接 `net`、`common` 和启用的协议依赖。启用 IP Ping 时还需安装并链接 `link-probe`。仅提供能力查询的配置只需安装和链接 `net`。手动集成裁剪过的 SDK 时，可用对应的 `NXR_NET_HAS_*=0` 编译定义隐藏共享头文件中被关闭的接口。

```sh
xmake install -o ./net-sdk common
xmake install -o ./net-sdk net
xmake install -o ./net-sdk link-probe  # If Ping is enabled
```

## 配置协议

修改 [xmake.config.lua](xmake.config.lua) 中的 `NET_PROTOCOLS`。配置项默认都是 `true`。把不使用的协议改为 `false`，再运行 `xmake f -c -y --net_only=y` 和 `xmake build net`。例如 `smb = false` 会排除 SMB 客户端和 libsmb2 依赖。使用 `add_deps("net")` 的目标由 Xmake 继承 `NXR_NET_HAS_*=0/1` 编译定义。

- DNS over HTTPS 会保留内部 HTTP 传输。禁用 HTTP 时，公共 HTTP 客户端和下载器被排除，Ping 仍可检查 IP 字面量。关闭 HTTP 的构建无法用于依赖 HTTP 流播放的 Audio。
- FTP 和 SFTP 共用文件传输 API。SMTP、IMAP 和 POP3 各自控制 `MailClient` 中对应的方法。关闭 SSH 命令执行后，启用的 SFTP 仍会通过 libcurl 使用 libssh2。
- 关闭抓包后，仍可按需启用 ARP 或 ICMP 解码器。两种解码器都关闭时，抓包也随之关闭。URLSession 配置支持 HTTP、Ping 以及 ARP 和 ICMP 解码。
- Xmake 托管的 libcurl 按所选协议构建。自带 SDK 保留其原有功能，Net 只编译这里选中的客户端。关闭 DoH 不影响 libcurl 使用 c-ares 解析域名。旧的 `--net_ssh`、`--net_smb` 和 `--net_capture` 参数仍可覆盖对应配置。

## 协议目录

协议入口与实现位于 `components/net/protocol/`。HTTP、WebSocket、DNS、NTP、DHCP、SNMP、SSDP、MQTT、SSH 和 SMB 各自有独立目录。SMTP、IMAP、POP3 分别位于 `smtp/`、`imap/`、`pop3/`，对外统一使用 `mail/client.h`。FTP 与 SFTP 分别位于 `ftp/` 和 `sftp/`，使用 `file-transfer/client.h`。抓包入口位于 `capture/`，平台实现放在 `capture/backend/`。ARP 和 ICMP 的解析各有独立目录。

协议目录已经表明所属协议，文件名使用 `client.h`、`options.h` 等职责名称。Net 源码使用引号包含头文件。同目录和子目录从当前目录引用，跨目录从 Net 根目录引用，例如 `#include "core/error.h"`。

`<net/net.h>` 集中提供 HTTP、WebSocket、DNS、Ping 和 SSDP 入口。其他协议按需包含 `net/protocol/` 下各自的头文件。各协议共用的类型、传输、回调派发和 I/O 调度位于 `components/net/core/`。已有代码可将 `<net/client.h>`、`<net/url.h>` 等旧路径统一换成 `<net/net.h>`。

启用 SSH、SMB 或实时及离线抓包后，分别包含 `<net/protocol/ssh/client.h>`、`<net/protocol/smb/client.h>` 或 `<net/protocol/capture/packet-sniffer.h>`。Android DNS 初始化入口位于 `<net/protocol/dns/android/runtime.h>`。

## 判断当前平台支持哪些协议

所有目标都可以包含 `<net/net.h>`，调用 `Net::IsCurrentSystemSupported()` 查询整体能力。返回值为 `XOS::SystemSupport::SUPPORTED`、`PARTIALLY_SUPPORTED` 或 `UNSUPPORTED`。应用只依赖某个协议时，直接调用 `Net::GetProtocolSupport()`。例如要建立加密 WebSocket 连接，可查询 `Net::Protocol::WSS`。明文连接对应 `Net::Protocol::WEBSOCKET`。

```cpp
#include <net/net.h>

const auto wss = Net::GetProtocolSupport(Net::Protocol::WSS);
const auto https = Net::GetProtocolSupport(Net::Protocol::HTTPS);
```

查询会检查已编译的协议和链接库的能力，不发起网络请求，也不检查运行时权限。需要判断业务地址是否可达时使用 Ping。实时采集与离线读取分别查询 `CAPTURE` 和 `CAPTURE_FILE`。watchOS 支持 URL 探测，IP 探测返回 `PingStatus::UNAVAILABLE`，因此 Ping 整体为部分支持。

通过 Xmake 接入时，使用 `#if NXR_NET_HAS_WEBSOCKET` 包住引用 `WebSocketClient` 的代码。编译时裁掉的客户端没有对应的类和符号，能力查询始终保留。已编译的 WebSocket 客户端如果缺少所需的 libcurl 协议或解析器，同步连接抛出 `Net::Error`，future 的 `.get()` 和回调也会传递该错误，类别为 `Net::ErrorKind::UNSUPPORTED`。超时和连接失败仍有独立分类。

| 目标 | 默认选择及可用条件 |
| --- | --- |
| Windows、macOS、Linux | 使用对应的原生工具链和 Xmake 托管依赖。macOS 可显式选择 URLSession。 |
| Android、Wear OS | 使用 Android NDK，同一 ABI 共用构建配置。 |
| iOS、iPadOS、tvOS、visionOS | 未指定目标 libcurl 时使用 URLSession。需要 WebSocket 时提供支持 WS/WSS 和 c-ares 的目标 libcurl。iPadOS 使用 `iphoneos`。 |
| watchOS | 使用 URLSession，WebSocket 返回 `UNSUPPORTED`。 |
| HarmonyOS/OpenHarmony | 使用 `harmony` 和目标 libcurl。缺少 libcurl 时仅提供能力查询。 |
| FreeBSD、NetBSD、OpenBSD、DragonFly BSD、BSD | 使用 `-p bsd` 和对应的 `--target_os`。使用 `-p cross` 时需提供目标 libcurl。 |
| Solaris、AIX、Haiku、Cygwin | 使用 `-p cross --target_os=系统名`。提供目标 libcurl 时选择 POSIX 路径，实时采集不可用。未提供时仅保留查询。 |
| Emscripten、WASI、Generic、未知目标 | 仅提供能力查询，返回 `UNSUPPORTED`。无须原生套接字、线程或 libcurl。 |

表中说明构建选择。外部 SDK 需要与目标 ABI 匹配，并满足相应的版本和依赖要求。非托管目标的 SSH 和 SMB 分别由 `--libssh2_root` 和 `--libsmb2_root` 启用。用 `xmake lua benchmark/net/platform-check.lua` 检查平台选择，配置目标后用 `xmake build net_support_test` 构建能力测试，在目标环境执行。桌面端的 `net_check` 和 `net_release_verify` 已包含这项检查。

## 平台接入

- macOS、Windows、Linux 使用各自的 Xmake 平台配置。Windows 原生套接字走 Winsock。包含 Windows SDK 头文件的代码可用 `Net::Method::Delete` 发起 DELETE 请求。实时抓包使用各平台的原生接口，需要系统授予对应权限。
- iOS arm64 从 `xmake f -p iphoneos -a arm64 --target_minver=16.3 --net_only=y --libcurl_root=/path/to/ios-curl` 配置。启用独立 SSH 时通过 `--libssh2_root` 指定同 ABI 的 libssh2。应用访问局域网时需要配置 `NSLocalNetworkUsageDescription`，DHCP 广播还需要 Apple 授予的 multicast entitlement。[Apple 局域网权限](https://developer.apple.com/documentation/technotes/tn3179-understanding-local-network-privacy)
- Android 与 Wear OS 使用同一 NDK 构建。ARM64 示例为 `xmake f -p android -a arm64-v8a --ndk=/path/to/ndk --ndk_sdkver=26 --net_only=y`。应用在清单声明 `android.permission.INTERNET` 和 `android.permission.ACCESS_NETWORK_STATE`，打包时带上同 ABI 的动态依赖和 `libc++_shared.so`。使用默认的 c-ares 依赖时，从应用的 JNI 初始化方法调用 `Net::InitializeAndroidDns(env, connectivityManager)`，随后创建 Net 客户端。使用外部 Android libcurl 时，传入它所使用的 `--cares_root` 可启用同一入口。使用托管的 OpenSSL 版本时，为 TLS 客户端通过 `ca_file_` 提供应用信任的 PEM 证书包。[c-ares Android 初始化](https://c-ares.org/docs/ares_library_init_android.html) · [Android 网络权限](https://developer.android.com/develop/connectivity/network-ops/connecting) · [Wear OS 网络通信](https://developer.android.com/training/wearables/data/network-communication)
- HarmonyOS NEXT arm64 的构建配置为 `xmake f -p harmony -a arm64-v8a --toolchain=hdk --sdk=/path/to/native --net_only=y --libcurl_root=/path/to/ohos-curl`。Net 为缺少 `<stop_token>` 的 C++20 SDK 提供兼容取消令牌。启用独立 SSH 时通过 `--libssh2_root` 指定同 ABI 的 libssh2。应用在模块清单声明 `ohos.permission.INTERNET`。[HarmonyOS 网络权限](https://developer.huawei.com/consumer/en/doc/harmonyos-guides/permissions-for-all/)
- watchOS 默认通过 URLSession 提供 `Client` 和 `HttpDownloader`，可以发起 HTTP(S) 请求并下载到文件。网络连接受系统策略和当前应用状态约束。[Apple watchOS 网络限制](https://developer.apple.com/documentation/technotes/tn3135-low-level-networking-on-watchos)
- iOS、tvOS、visionOS 和 HarmonyOS 的 libcurl 配置使用同 ABI 的外部 SDK。启用 SMB 时可用 `--libsmb2_root` 提供目标库。普通移动应用可以解析已有以太网帧，实时读取物理网卡的 ARP 帧需要系统提供二层采集权限。iOS 和 Android 的 VPN 接口提供 IP 包，可送入 `PacketDecoder::DecodeIp()`。[iOS Packet Tunnel](https://developer.apple.com/documentation/networkextension/nepackettunnelflow) · [Android VpnService](https://developer.android.com/reference/android/net/VpnService)
- DHCPv4 接口用于报文交换和读取租约。标准广播还受系统权限、网卡路由和本机 DHCP 服务的端口占用限制。

Android 配置可用 `xmake build net_android_jni_link_test` 验证含 c-ares 初始化入口的 JNI 共享库能否链接。供设备运行的下载验收程序由 `xmake build net_download_test` 构建。

Android 与 Wear OS 模拟器可运行同一套 HTTP 和 HTTPS 下载验收。将运行库路径替换为该 ABI 对应的 NDK `libc++_shared.so`。有多台模拟器时用 `--android-serial` 指定 ADB 序列号。

```sh
python3 benchmark/net/tests/http-server.py build/android/arm64-v8a/release/net_download_test \
  --android-runtime /path/to/ndk/libc++_shared.so --android-serial emulator-5554
```

在 ADB 已授权的 Android 或 Wear OS 真机上，使用设备序列号并追加 `--android-reverse`。验收脚本为 HTTP 和 HTTPS 各建立一条临时转发，退出时清理转发和设备上的测试文件。

### Apple 原生 HTTP 配置

```sh
xmake f -p watchos -a arm64_32 --appledev=watchtv --target_minver=9.0 --net_only=y
xmake build net
```

macOS、iOS、tvOS 和 visionOS 配置时可加 `--net_native_downloads=y` 使用同一个后端。该配置导出 `Client`、`HttpDownloader` 和公共 HTTP 类型，链接系统 Foundation 与 Security。外部项目直接使用已安装的静态库时，编译消费代码需定义 `NXR_NET_NATIVE_DOWNLOADS`。通过 Xmake 的 `add_deps("net")` 接入时会自动继承该定义。在 macOS 上可构建并运行 `net_http_api_test` 和 `net_download_test`。

用 `--appledev=simulator` 为目标平台编译测试程序。启动兼容的模拟器后，通过 `xcrun simctl list devices booted` 查找它的标识。以下以 tvOS 为例，将标识填入 `SIMULATOR_UDID`。

```sh
xmake f -p appletvos -a arm64 --appledev=simulator --net_only=y --net_native_downloads=y
xmake build net_http_api_test
xmake build net_download_test
python3 benchmark/net/tests/http-server.py build/appletvos/arm64/release/net_http_api_test \
  --requests-only --apple-simulator "$SIMULATOR_UDID"
python3 benchmark/net/tests/http-server.py build/appletvos/arm64/release/net_download_test \
  --downloads-only --apple-simulator "$SIMULATOR_UDID"
```

URLSession 默认使用 Apple 系统证书，可用 `ca_file_` 指定应用的 PEM 信任根。Cookie 保存在会话内存中，可新建一个 `Client` 开启独立会话。总超时包含排队时间，`connect_timeout_` 在该配置下作为网络空闲超时。显式允许跨源跳转时会移除调用方请求头，需要转发上传体的跨源跳转会以传输错误结束。明文 HTTP 和应用前后台网络行为遵循系统策略。

## 网络连通性

包含 `<net/net.h>`，用 `Net::PingClient` 检查业务实际依赖的目标。`Ping(target)` 同步返回，`PingAsync(target)` 返回 future，两者的结果都用 `IsReachable()` 判断。默认每个目标等 1.5 秒，末尾可传入 `std::chrono::milliseconds` 自定义超时。

`PingAll({ip, url})` 同时提交多个目标，完成后按输入顺序返回结果。`PingAllAsync({ip, url})` 可继续使用 future 读取结果。`PingAsync(target, callback)` 和 `PingAllAsync({ip, url}, callback)` 则在每项完成时直接交付结果。批量回调收到输入序号及结果，调用顺序由完成时机决定。回调版本返回的 future 可用于等待派发结束或接收异常，也可以直接忽略。ICMP 通过 Link Probe 的共享 I/O 反应器等待套接字或原生完成事件。IP 字面量会直接进入该反应器。达到并发和队列容量上限时返回 `PingStatus::BUSY`。

裸 IPv4 或 IPv6 使用 ICMP Echo，带 `http://` 或 `https://` 的目标使用 HEAD。收到 HTTP 响应即代表目标可达，具体状态码在 `http_status_`。需要判断服务健康时，可继续检查状态码。HTTPS 验证证书链和主机名，使用私有 CA 时可在构造客户端时传入 PEM 文件路径。HTTP 会话在首次 URL 探测时初始化，裸 IP 探测可独立运行。

`Close()` 或析构会取消未完成的探测。关闭后的新请求返回 `CANCELLED`。IP 探测的 `UNAVAILABLE` 表示本机缺少能力或权限。watchOS 的裸 IP 探测直接返回 `UNAVAILABLE`，判断跨平台业务连通性时可用业务的 HTTPS 地址。超时和不可达只描述本次探测的目标。[Apple watchOS 网络限制](https://developer.apple.com/documentation/technotes/tn3135-low-level-networking-on-watchos)

回调版 Ping 在进程内最多保留 8,192 个尚未完成派发的结果（含进行中的探测）。剩余容量不足以接收整批目标时，提交直接抛出 `ErrorKind::BACKPRESSURE`，该批次不会启动。

## HTTP 与 Cookie

### libcurl Cookie 持久化

```cpp
#include <net/net.h>
#include <chrono>

using namespace std::chrono_literals;

Net::Client api({
    .base_url_ = "https://example.com/api",
    .cookie_file_ = "app-data/session.cookies",
});

const auto login = api.PostJson("/login", R"({"name":"demo"})");
auto pending = api.GetAsync("/profile", {
    .params_ = {{"include", "settings"}},
    .timeout_ = 5s,
});
const auto profile = pending.get();

api.ClearCookies();
```

### 异步回调与请求选项

有异步 I/O 的操作提供两种用法。调用 `...Async()` 得到 C++ `std::future<T>`，由调用方决定何时取结果。调用 `...WithCallback()` 可以在完成时直接处理结果。两种入口使用同一个非阻塞传输，支持对应操作的超时和取消选项。

```cpp
#include <net/protocol/ntp/client.h>

#include <iostream>

auto future = Net::NtpClient::QueryAsync("127.0.0.1");

Net::NtpClient::QueryWithCallback("127.0.0.1",
    [](std::optional<Net::NtpSample> sample, std::exception_ptr error) {
        if (error) {
            try {
                std::rethrow_exception(error);
            } catch (const std::exception& reason) {
                std::cerr << reason.what() << '\n';
            }
            return;
        }
        std::cout << static_cast<unsigned>(sample->stratum_) << '\n';
    });
```

有返回值的回调接收 `std::optional<T>` 和 `std::exception_ptr`。成功时收到结果，失败时收到原始异常。只返回完成状态的操作，例如上传和下载到文件，回调只接收异常参数，成功时为空。回调接口返回的 `std::future<void>` 可忽略，也可用于等待回调返回并观察操作或回调异常。统一入口共用 8,192 个回调名额和 64 MiB 的待派发结果预算，满载时报告 `BACKPRESSURE`。

HTTP 的 `RequestWithCallback()` 支持所有 HTTP 方法，`GetWithCallback()` 是 GET 快捷入口。已有的 HTTP 成功/错误双回调、WebSocket 事件、Ping 批量回调和 SSDP 回调重载也可继续使用。实时抓包通过 `NextAsync()` 或 `NextWithCallback()` 读取单包，通过 `CaptureAsync()` 或 `CaptureWithCallback()` 批量处理数据并观察结束。

Net 各协议的异步回调在进程内共用同一个后台线程，逐个执行。回调应尽快返回。等待另一个回调结束会阻塞该线程。UI 更新可交回应用的主线程。

用 `Net::Error::Kind()` 判断超时、取消、背压、HTTP 状态错误和文件写入失败等类别。对于带系统错误的 UDP、实时抓包和 HTTP 文件操作，`SystemCode()` 返回原始 `std::error_code`。例如，文件父目录不存在时，可以与 `std::errc::no_such_file_or_directory` 比较。

```cpp
#include <iostream>

auto dispatched = api.GetWithCallbacks("/profile", {
    .on_response_ = [](const Net::Response& response) {
        std::cout << response.body_ << '\n';
    },
    .on_error_ = [](const Net::Error& error) {
        std::cerr << error.what() << '\n';
    },
});
```

- `RequestWithCallbacks`、`GetWithCallbacks`、`PostWithCallbacks` 和 `PostJsonWithCallbacks` 在 Net 共用的回调线程上派发。返回的 future 在回调结束后完成，并保留请求或回调抛出的异常。回调参数在调用期间有效。已提交的回调可以在客户端销毁后继续执行。
- 全进程的排队中和传输中 HTTP 请求共用 128 MiB 输入预算，计入请求 URL、请求体、按请求设置的请求头和查询参数。预算满时通过 future 和已设置的错误回调报告 `BACKPRESSURE`。完成或取消后，在交付结果前返还预算。
- 排队和传输中的 HTTP 请求合计最多 8,192 项，包含 DoH 请求。每个 HTTP I/O 分片最多同时打开 2,048 个 libcurl 连接。到达连接上限时，已接收的请求等待可用连接，等待时间计入总超时。请求数上限耗尽时，新请求报告 `BACKPRESSURE`。
- 全进程同时接收最多 8,192 个尚未完成派发的 HTTP 回调请求。超过容量时，提交调用会抛出 `Net::ErrorKind::BACKPRESSURE`。
- HTTP 回调池为待派发和执行中的响应共预留 64 MiB 载荷空间，计入响应体、响应头和 URL。响应放不下时，通过 `on_error_` 和 future 报告 `BACKPRESSURE`。同步请求和返回 `std::future<Net::Response>` 的请求可以独立完成。
- `Get`、`Post`、`Put`、`Patch`、`Delete`、`Head` 和 `Options` 均提供同步与 `Async` 入口。`PostJson`、`PutJson` 和 `PatchJson` 默认设置 JSON Content-Type，单次请求可以覆盖。通用的 `Request`、`RequestAsync`、`RequestWithCallbacks` 接受任意已支持的方法。响应拥有原始字节，后台请求在提交时保存所需输入。
- 同一个 `Client` 复用连接和会话。请将 `cookie_file_` 放在应用私有目录。客户端独占同目录的 `<文件名>.lock`，加载最多 8 MiB 的 Cookie 文件，并在 Cookie 变更后刷新临时文件再原子替换。锁被占用或文件超限时报告 `COOKIE_STORAGE`。锁文件保留在目录内，客户端关闭或进程退出后系统会释放锁。路径留空时使用内存会话。
- `ClearCookies()` 清除内存 Cookie 并删除文件，`ClearCookiesAsync()` 返回可等待的 future。两者都可传入排队超时，默认使用 `ClientOptions::timeout_`。排队超时会取消本次清除。开始清除后的文件系统操作由系统完成。手动添加的 `Cookie` 请求头由调用方管理。
- HTTP 默认总超时 30 秒，包含排队时间，连接阶段默认 10 秒。单次请求通过 `RequestOptions::timeout_` 覆盖总超时。默认将非 2xx 响应作为 `Net::Error` 抛出，使用 `GetResponse()` 获取原响应。通过 `throw_on_http_error_` 可以直接取得任意 HTTP 状态的响应。
- HTTP 默认只跟随同源重定向，协议、主机和端口均须相同。同源跳转在读完响应头后验证目标，并跳过中间响应体。201 等非 3xx 响应的 `Location` 保留给调用方。已确认重定向目标可信时，可通过 `RequestOptions::allow_cross_origin_redirects_` 对单次请求放行，或用 `ClientOptions` 的同名选项设置客户端默认值。启用后，自定义请求头和部分请求的上传内容可能随重定向转发。所有跳转共用原请求的总超时，最多跟随 20 次。
- 服务端接收外部提供的请求地址时，应按业务允许的目标校验初始地址，并用部署环境的出站策略控制可达网络。
- 每个 `Client` 默认最多排队 1,024 个请求或 Cookie 清除操作，排队中的请求体合计最多 64 MiB。正在处理的请求数由 `max_concurrent_requests_` 限制。队列的数量或字节预算已满时，提交的操作以 `BACKPRESSURE` 结束，已接受的操作继续执行。
- 单次 HTTP 请求体和解码后的响应体默认各限 32 MiB，整次传输收到的响应头默认限 256 KiB。用 `ClientOptions` 调整上限，或用 `RequestOptions::max_response_body_bytes_` 调整单次响应体限制。超大请求体在复制前以 `INVALID_REQUEST` 拒绝。超大的响应体或响应头以 `RESPONSE_TOO_LARGE` 中止传输。
- 所有正在接收的 HTTP 响应共用 128 MiB 缓冲预算，计入解码后的响应体、响应头内容及条目开销、最终 URL。超出预算的传输以 `BACKPRESSURE` 结束。成功交付、重定向丢弃旧响应或传输失败时归还相应预算。调用方取得响应后自行管理其生命周期。

### 主动取消 HTTP 请求

```cpp
#include <net/core/stop-token.h>

Net::StopSource pageRequests;
auto profile = api.GetAsync("/profile", {.stop_token_ = pageRequests.get_token()});
auto activity = api.GetAsync("/activity", {.stop_token_ = pageRequests.get_token()});
pageRequests.request_stop();
```

同步、future 和回调接口均接受 `RequestOptions::stop_token_`。同一个 `Net::StopSource` 可以撤销一组请求。在提供标准停止令牌的平台上，`Net::StopToken` 和 `Net::StopSource` 是标准类型的别名。排队或传输中的请求被取消后，同步调用抛出类别为 `ErrorKind::CANCELLED` 的 `Net::Error`，异步接口通过 future 和已设置的 `on_error_` 报告该错误。I/O 线程已选定的完成结果会照常交付。取消会释放队列和响应缓冲，Cookie 清除仍按提交顺序执行。已经发往服务端的操作仍可能生效。

### HTTP 同步与异步下载

```cpp
#include <net/protocol/http/downloader.h>

Net::HttpDownloader downloader;
auto response = downloader.DownloadToMemory("https://example.com/icon.png",
    {.timeout_ = std::chrono::seconds(5)});
auto file = downloader.DownloadToFileAsync("https://example.com/archive.zip", "archive.zip",
    {.timeout_ = std::chrono::seconds(30)});

// 二进制内容位于 response.body_
file.get();  // 下载完成并发布到当前目录的 archive.zip
```

- `DownloadToMemory` 和 `DownloadToFile` 阻塞等待结果，对应的 `Async` 方法返回 future。所有方法都接受 `RequestOptions::timeout_`，未设置时从 `ClientOptions::timeout_` 读取默认值。超时包含队列等待和下载传输。默认下载上限为解码后 32 MiB，可用 `RequestOptions::max_response_body_bytes_` 逐次调整。下载器析构会等待已提交的工作，取消可通过 `stop_token_` 发起。
- 文件下载边收边写，完整成功并同步到磁盘后原子替换目标。相对路径按提交时的工作目录解析。目标父目录须已存在并由调用方信任。下载失败或在提交文件前取消时，旧文件内容保持原样，写盘和替换失败报告 `ErrorKind::FILE_STORAGE`。
- 所有下载方法都将非 2xx 响应作为 `ErrorKind::HTTP` 报告。文件入口也拒绝 HTTP 206，防止把部分内容覆盖到目标文件。文件 I/O 使用独立工作线程。下载器逐跳校验重定向，已进入 HTTPS 的下载始终保持 HTTPS。显式允许跨源跳转时，下载器会移除调用方请求头。

## URL

```cpp
#include <net/net.h>

const Net::Url url("https://example.com:8443/api?q=hello%20world#result");
const auto host = url.Host();
const auto port = url.Port();
const auto query = url.Query();
```

`Net::Url` 解析绝对 HTTP(S) 和 WS(S) URL。各字符串组件返回依附于 URL 对象的视图，`Port()` 只在地址中显式写出端口时返回值。

## WebSocket

异步接口在共享 I/O 线程上完成握手和收发。同一连接的事件在 Net 共用的回调线程按顺序交付。

```cpp
#include <net/net.h>
#include <iostream>

Net::WebSocketClient socket;
auto connected = socket.ConnectAsync("wss://example.com/ws", {
    .on_open_ = [&] {
        static_cast<void>(socket.SendTextAsync("hello"));
    },
    .on_message_ = [](const Net::WebSocketMessage& message) {
        std::cout << message.data_ << '\n';
    },
    .on_error_ = [](const Net::Error& error) {
        std::cerr << error.what() << '\n';
    },
    .on_close_ = [](const Net::WebSocketMessage& close) {
        std::cout << "closed: " << close.data_ << '\n';
    },
});
```

- `ConnectAsync`、`SendTextAsync`、`SendBinaryAsync`、`PingAsync` 和 `CloseAsync` 返回可选等待的 future。回调内可以提交异步操作。跨线程持有消息时，可以把所需字段复制到应用自己的消息队列。
- 同一个客户端可以由多个线程同时发送文本和二进制消息，无需在调用方加锁。`ConnectAsync()` 或 `ConnectWithCallback()` 建立的连接使用 future 或回调发送接口。各线程提交的消息按入队顺序完整发送，提交时复制数据。`Disconnect()` 可以与发送并发调用，已绑定到旧连接的操作始终留在旧连接。销毁客户端前应保证各线程已退出对它的成员调用。
- 使用 `ConnectAsync()` 且省略 `on_message_` 时，可以调用 `ReceiveAsync(timeout)` 或同步 `Receive(timeout)`。省略超时会使用 `receive_timeout_`。启用 `buffer_received_messages_` 后，可以先发送再读取，消息会在配置的队列条数和字节上限内按顺序缓存。缓冲超限时连接会报告 `BACKPRESSURE` 并关闭。关闭通知通过 `on_close_` 交付。
- 收到关闭帧时，`on_close_` 会带上对端的关闭码和原因。连接失败或本地主动断开时，关闭事件可能没有关闭码。`CloseAsync()` 入队后，`IsOpen()` 返回 `false`，新发送会收到连接正在关闭的错误。`Disconnect()` 可以取消正在握手的连接。
- 接收空闲达到 `receive_timeout_` 时会回调 `on_error_`，错误类型为 `Net::ErrorKind::TIMEOUT`，随后继续监听。收到帧分片时刷新空闲计时，消息组装完整后才交付。
- `message_timeout_` 单独限制一条消息从首段数据到组装完成的时间，默认 30 秒，适用于同步和异步接收。期限到达时连接以 `TIMEOUT` 结束，并丢弃未完成的消息。普通的单次 `Receive(timeout)` 超时后，可以继续接收仍在组装期限内的消息。
- 异步发送、Ping 和关闭从提交时计时，包含握手期间和发送队列里的等待。发送遇到背压时，接收和事件回调可以继续运行。
- 握手或连接出现终止性错误时，等待该连接的异步操作会收到同一个失败原因，例如握手超时会让排队发送和接收报告 `TIMEOUT`。
- `max_pending_operations_` 和 `max_pending_bytes_` 分别限制每条连接的待发送队列和回调队列。发送队列满时，提交的 future 返回 `Net::ErrorKind::BACKPRESSURE`。回调积压超过限额时，连接报告错误并关闭。
- 全进程同时接收最多 8,192 条异步 WebSocket 连接，计入等待升级、正在传输和仍有回调待派发的连接。容量用尽时，`ConnectAsync()` 的 future 返回 `BACKPRESSURE`。
- 全进程的 WebSocket 异步发送共用 128 MiB 载荷预算，计入排队和正在发送的数据。容量耗尽时，新提交的发送返回 BACKPRESSURE。发送完成、超时或取消后立即归还容量。
- 全进程的 WebSocket 回调另有 64 MiB 消息载荷预算，包含排队和执行中的回调。预算耗尽时，无法交付当前消息的连接会报告 `BACKPRESSURE` 并关闭。已接收的其他连接事件仍按原有顺序派发。
- WebSocket 尚未组装完成的消息与同步 Ping 期间暂存的待读消息共用 64 MiB 接收预算。连接超限时报告 `BACKPRESSURE` 并关闭。Ping、Pong 和关闭帧仍可以通过独立的小缓冲处理。
- 构建或渲染 UI 的应用可以把回调携带的数据投递回自己的主线程。事件参数在回调期间有效。

也可以按下面的方式同步调用。

```cpp
#include <net/net.h>
#include <chrono>

using namespace std::chrono_literals;

Net::WebSocketClient socket({
    .connect_timeout_ = 3s,
    .handshake_timeout_ = 5s,
    .send_timeout_ = 5s,
    .receive_timeout_ = 15s,
    .ping_timeout_ = 2s,
    .close_timeout_ = 2s,
});

socket.Connect("wss://example.com/ws");
socket.SendText("hello");
auto message = socket.Receive(5s);
socket.Ping();
socket.Close();
```

- 支持文本、二进制和分片消息。服务端 Ping 即使分多次到达，也会在完整接收后原样回复 Pong。`Ping()` 等待匹配的 Pong，期间收到的业务消息可以用后续 `Receive()` 读取。
- `Connect()` 建立的连接允许多个线程调用 `SendText()` 和 `SendBinary()`。同一连接一次写一条完整消息，等待写锁计入发送超时。发送期间，调用方应保持输入有效且内容不变。读和写可在不同线程进行，`Receive()` 与 `Ping()` 共用接收端。`Close()` 等待对端确认，超时会断开并报告错误。`Disconnect()` 会唤醒等待中的操作。另一个线程可用它取消正在等待的同步 `Connect()`，使该次调用报告 `CANCELLED`。取消后可立即在同一客户端重新连接。
- 接收或等待 Pong 超时后可继续使用连接。发送过程中超时会断开连接，避免继续使用可能已写入部分帧的连接。消息上限默认 8 MiB，可通过 `max_message_size_` 配置。
- HTTP 通过 libcurl Multi 运行并发请求。WebSocket 基于 libcurl 的非阻塞收发和 `curl_multi_poll`，同步调用按各自超时等待完成。

## TLS

HTTPS 和 WSS 都校验证书链和主机名。从 HTTPS 发起的请求只跟随 HTTPS 重定向。生产构建使用 TLS 1.2 或更高版本。常规服务使用 libcurl TLS 后端的默认信任配置。私有 CA 路径和 SFTP 信任文件、私钥路径以构造客户端时的工作目录为基准。

## SMTP、IMAP 和 POP3

`MailClient` 提供 SMTP 提交、IMAP 邮箱列表和按 UID 读取、POP3 列表和按邮件编号读取。发送接受完整的 RFC 5322 或 MIME 邮件，正文和附件由调用方组装。收取返回原始邮件，可直接写成 `.eml`。IMAP Fetch 可能让服务器把邮件标为已读。

```cpp
#include <net/protocol/mail/client.h>
#include <array>

Net::MailClient mail({
    .smtp_url_ = "smtp://mail.example.com:587",
    .imap_url_ = "imaps://mail.example.com:993",
    .username_ = username,
    .password_ = password,
});

const std::array recipients{std::string_view{"recipient@example.com"}};
auto sent = mail.SendAsync("sender@example.com", recipients, message);
auto raw = mail.FetchImap(42, "INBOX");
sent.get();
```

同步方法和相应的 `Async` 方法都接受 `Net::StopToken`。异步操作与其他协议共享 I/O 反应器，实例可以先销毁。默认校验证书和主机名，使用明文协议名连接时必须升级为 TLS。私有 CA 通过 `MailOptions::ca_file_` 配置。超时和邮件字节上限分别由 `timeout_` 和 `max_message_bytes_` 控制。

项目自动构建的 libcurl 8.23.0 在 IMAP STARTTLS 成功后重新查询服务器能力，并按 TLS 内的能力选择认证方式，兼容升级后只提供 `LOGIN` 的旧服务器。使用自带 libcurl 时，此行为取决于该构建是否包含同等修复。[IMAP STARTTLS 规范](https://www.rfc-editor.org/rfc/rfc9051.html#section-6.2.1)

## ARP 和 ICMP 抓包

`PacketSniffer` 直接读取 PCAP 和 PCAPNG 文件，支持以太网 VLAN、回环、原始 IP 和 Linux cooked 链路，并保留时间戳和包长。实时采集依赖操作系统的抓包权限，所有平台都使用同一个 `Open` 接口。

- macOS 和 BSD 使用 BPF 设备。Linux、Android 和 HarmonyOS 使用 AF_PACKET，需有系统授予的原始套接字权限。
- Windows 使用 Winsock 采集网卡上的 IPv4，需管理员权限。以太网 ARP 和 IPv6 可通过离线文件或应用提供的包解析。
- iOS、tvOS 和 visionOS 的 libcurl 构建可以读取离线文件。普通应用可使用获授权的 VPN 接口提供 IP 包，通过 `PacketDecoder::DecodeIp()` 解码。

```sh
xmake f --net_only=y
xmake build net_protocol_test
NET_REQUIRE_TLS=1 xmake run net_protocol_test
```

```cpp
#include <net/protocol/capture/packet-sniffer.h>
#include <chrono>
#include <utility>

using namespace std::chrono_literals;

auto capture = Net::PacketSniffer::OpenFile("sample.pcap");
auto first = capture.Next();
Net::StopSource cancel;
auto completed = std::move(capture).CaptureAsync(
    [](const Net::CapturedPacket& packet) {
        // Handle ARP or ICMP via packet.payload_.
    },
    2s,
    cancel.get_token());
completed.get();
```

`Interfaces()` 返回可传给 `Open()` 的接口名。`OpenFile()` 同步载入有内存上限的快照，随后关闭文件。`Next()` 和 `NextAsync()` 都读取一条记录，实时来源可以设置单次等待超时，离线快照的 `NextAsync()` 直接返回就绪的 future。`Capture()` 在调用线程逐条交付，`CaptureAsync()` 成功提交后接管抓包对象。提交失败可用原对象重试。异步回调在 Net 共用的回调线程分批调度，每批最多 32 条，同一来源仍按顺序逐条调用处理函数。回调批次完成后会直接唤醒 I/O 线程。达到期限或收到停止请求时，尚未开始的回调会被跳过，已开始的处理函数返回后再结束抓包。异步处理函数持有的对象在共用回调线程释放，释放可以晚于抓包 future 完成。同一抓包来源已经在读取时，并发读取或回调内再次读取会报告 `BACKPRESSURE`。回调参数在回调期间有效。

`PacketDecoder::DecodeEthernet()` 和 `DecodeIp()` 直接处理应用提供的帧或 IP 包，使用 `std::span` 借用输入，返回拥有字段的结果。对应的解码器随 Net 默认构建。

## DNS over HTTPS

`DnsClient::Resolve()` 和 `ResolveAsync()` 通过 HTTPS POST 发送 DNS 二进制查询，支持 A、AAAA、CNAME、NS、PTR、MX、TXT 和 SRV。结果保留 DNS 响应码，例如 NXDOMAIN 对应 `response_code_ == 3`。记录 TTL 会扣除 HTTP `Age`。每次查询可以设置超时和停止令牌。

```cpp
#include <net/net.h>

Net::DnsClient dns("https://dns.example.net/dns-query");
auto pending = dns.ResolveAsync("example.com", Net::DnsType::AAAA);
auto reply = pending.get();
```

## 文件传输、SSH 和消息

- `FileTransferClient` 提供 FTP、FTPS 和 SFTP 的 `Download`、`Upload` 和 `List`，对应方法加 `Async` 后从后台执行。FTP 默认要求 TLS，SFTP 需要 `TransferOptions::known_hosts_`。下载返回二进制字符串，列表返回服务端文件名，上传会写入指定文件。SFTP 要求 libcurl 启用 SSH 后端。
- `SshClient::Execute()` 和 `ExecuteAsync()` 使用 libssh2，一次执行一条调用方提供的命令并返回 stdout、stderr 和退出码。可用 `--libssh2_root=PATH` 指向现有依赖。连接校验 OpenSSH `known_hosts`，支持密码或私钥。
- `MqttClient` 提供 MQTT 3.1.1 QoS 0 的 `Publish` 和 `Receive`。`Receive` 订阅后返回第一条完整消息；两者都有 `Async` 对应方法。URL 路径保留字面主题层级，订阅通配符可用 `%23` 和 `%2B` 编码。发布只接受具体主题，收到的消息须匹配订阅过滤器。默认要求 `mqtts://`，所链接的 libcurl 必须包含对应 MQTT 和 TLS 支持。
- `SmbClient` 提供签名 SMB2/3 共享的下载、上传和目录列表，每项都有 `Async` 方法。传输块由 SMB 协商结果和协议额度决定，每块最多 256 KiB。目录列表逐页检查 `max_bytes_`，超限时停止请求后续页面。可用 `--libsmb2_root=PATH` 指向现有依赖。使用 `TransferOptions::require_tls_` 要求 SMB3 加密，默认开启。

Xmake 管理的 SSH 和 SFTP 共用固定的 libssh2 上游提交。首次安装下载该提交的源码归档并验证 SHA-256。外部依赖也应使用通过 AES-GCM 堆检查与已知主机密钥校验的版本。macOS 堆检查复现了原版 1.11.1 在 AES-GCM 握手中的逐连接泄漏。[libssh2 构建版本](https://github.com/libssh2/libssh2/tree/dd1546700d0ed8ff7138bc1ccc288286fb3ab2b4)

邮件、文件传输、MQTT、SSH、SMB 和 UDP 查询共用四个 I/O 线程。每个分片最多接收 1,024 项操作，共 4,096 项。SMB 固定在同一分片，保护 libsmb2 的进程级状态。其他协议遇到分片满载时会尝试其余分片。请求超时和取消会释放对应套接字及数据缓冲，提交超限报告 `BACKPRESSURE`。销毁 future 会放弃接收结果，操作仍会在完成、取消或到期时回收。文件数据按 `max_bytes_` 限制，FTP、SFTP 和 SMB 上传失败时，服务器可能已收到部分内容。

## UDP 协议

- `NtpClient::Query()` 和 `QueryAsync()` 查询 NTP 服务器，返回服务器时间、时差估计、网络往返时延和 stratum。每次请求使用随机关联值，发送时间保留在本地。UDP NTP 为未经认证的时间来源，结果用于应用层判断与展示。
- `DhcpClient::Request()` 和 `RequestAsync()` 执行 DHCPv4 发现，可继续请求并返回已确认的租约。发现和确认阶段都使用随机指数退避重传，整个事务遵守调用方指定的期限。默认期限为 4 秒，给丢包场景预留重试时间时可适当延长。调用方提供网卡 MAC。标准广播使用 UDP 67/68，需要对应权限，且本机 DHCP 客户端可能已占用 68 端口。API 返回租约参数供调用方处理。
- `SnmpClient::Get()` 和 `GetAsync()` 对一个指定代理和 OID 执行 SNMPv2c GET，返回 ASN.1 标签和值字节。首包发送后若剩余期限至少为 400 ms，无响应时会在剩余时间过半后重试一次。SNMPv2c community 在传输层为明文，适合已有隔离的管理网络。

这三个客户端接受数字 IP、可配置端口、单次期限和停止令牌。DHCPv4 使用 IPv4，NTP 和 SNMP 支持 IPv4 及 IPv6。

## SSDP 设备发现

`Net::SsdpClient::Discover()` 在本地 IPv4 链路发现 UPnP 设备。`DiscoverAsync()` 可返回结果 future，也可以接收形如 `void(SsdpClient::Devices, std::exception_ptr)` 的完成回调。回调在 Net 共用的后台回调线程执行，返回的 `std::future<void>` 可用于等待回调结束。两种调用都支持 `Net::StopToken`。在搜索期限内没有收到匹配的回复时，返回空列表。

用 `SsdpOptions::search_target_` 选择设备或服务，用 `timeout_` 和 `max_results_` 控制搜索上限。设置 `ipv4_interface_` 可选择出站网卡的 IPv4 地址，设置 `ipv6_interface_` 可按系统网卡索引进行 IPv6 链路本地组播。已知设备的数字 IP 可填入 `address_` 直接查询。结果包含 USN、ST 和设备描述 URL，应用可自行决定是否访问该 URL。[UPnP 设备架构](https://upnp.org/specs/arch/UPnP-arch-DeviceArchitecture-v1.1.pdf#page=37)

SSDP 使用系统 UDP 和 Net 共用的 I/O 反应器。使用仅启用 URLSession 的 Apple 构建配置时，该协议不可用。测试入口是 `xmake run net_ssdp_test`，本地网络允许回环组播时可设置 `NET_TEST_SSDP_MULTICAST=1` 验证 IPv4 组播收发。

## 桌面发布验收

```sh
python3 -m pip install -r benchmark/net/tests/requirements.txt
python3 benchmark/net/run.py release
```

在测试用 Python 环境中执行。Windows 使用 `py -3`。脚本在构建前检查 Python 依赖和 `openssl`，再启用生产配置，运行 HTTP API、内存与文件下载回归，以及五套协议用例。发布检查要求启用全部协议，并验证加密传输及 IPv6 回环。任一用例失败都会使命令返回非零状态。

也可以用 `xmake f -c -y --net_only=y --net_full=y -m release` 配置当前 Xmake 项目，再运行 `xmake run net_release_verify` 或下面的单套验收。此配置会重新解析依赖并复用匹配的已安装包。直接用 Xmake 时，可用 `NET_TEST_PYTHON` 指定装有测试依赖的 Python。

```sh
NET_REQUIRE_TLS=1 xmake run net_http_test
NET_REQUIRE_TLS=1 xmake run net_download_test
NET_REQUIRE_TLS=1 xmake run net_protocol_test
NET_REQUIRE_TLS_TRANSPORT=1 NET_REQUIRE_IPV6=1 xmake run net_transport_test
xmake run net_secure_transfer_test
NET_REQUIRE_IPV6=1 xmake run net_ssdp_test
```

- HTTP、HTTPS、WS、WSS 和 DoH 用例覆盖响应截断、WebSocket 非法帧、DNS 问题不匹配、超时取消和故障后重连。HTTP 另用独立进程检查后台线程退出时能及时取消进行中和排队的请求。
- SMTP、IMAP、POP3 同时覆盖隐式 TLS 与 STARTTLS/STLS，验证鉴权失败、证书主机名错误、强制 TLS、传输超时和取消。IMAP 额外验证 TLS 内的 `LOGINDISABLED` 会阻止凭据发送，托管 libcurl 还验证升级后启用 `LOGIN`。ARP 与 ICMP 使用逐字节截断的包及离线 pcap 样本，覆盖 VLAN、IPv6 扩展头和抓包回调异常。
- FTP、隐式及显式 FTPS、MQTT、MQTTS 用例覆盖接收上限、传输停顿、取消和故障后再次收发。NTP 与 SNMP 同时覆盖 IPv4 和 IPv6 回环。丢包用例覆盖 DHCPv4 的 DISCOVER 与 REQUEST，以及 SNMP 首次 GET 和短期限。
- SSH、SFTP 与签名 SMB2 用例覆盖错误凭据、接收上限、超时取消和并行操作。SMB 用例额外验证服务端只读写部分请求数据时能续传、空文件、多页 Unicode 目录、超限后停止分页、等待下一页超时，以及要求加密时拒绝 SMB2。
- SSDP 用例覆盖 IPv4 与 IPv6 单播、回复去重、非法数据报、无回复时到期、搜索提前停止及取消。通过与 Ping 对照检查异步完成回调使用同一共用线程。
- 设置 `NET_SMB3_TEST_PORT` 可将加密 SMB3 用例加入发布测试。该端口须连接一个启用强制加密的本地测试服务器，提供可写的 `FIXTURE` 共享和仅供测试的 `fixture`／`fixture-password` 凭据。用例验证同步与异步传输、目录列表，以及失败认证后重新连接。[Samba 加密配置](https://www.samba.org/samba/docs/current/man-html/smb.conf.5#SERVERSMBENCRYPT)

在文件描述符额度至少为 8,192 的环境中，使用 `NET_TRANSPORT_STRESS=1 xmake run net_transport_test` 运行三轮 4,000 个同时挂起的 UDP 请求。每轮检查健康查询仍能完成、超时和取消类型正确，以及 macOS 上的 FD 和线程数均回到预热基线。

## 并发压测

HTTP 客户端按分片共享四个 libcurl Multi I/O 工作线程，各实例保留自己的 Cookie。异步 WebSocket 使用另外四个 I/O 线程轮询套接字。每条连接或请求只向现有 I/O 调度器登记工作，应用回调共用一个后台线程。

压测服务逐批确认 HTTP 请求到达，等待超时的短期限请求在其余连接就绪后开始。服务在峰值处确认 HTTP 连接仍然打开，直到每条 WebSocket 都完成一次消息交换才放行 HTTP 响应。默认使用 3,000 个独立 HTTP 客户端和 400 条 WebSocket，每条连接验证五次往返。

```sh
xmake build net_load_test
xmake run net_load_test
NET_LOAD_TLS=1 xmake run net_load_test
```

可以用 `NET_LOAD_HTTP` 和 `NET_LOAD_WS` 调整并发量。TLS 模式使用 `openssl` 生成临时证书，并通过 HTTPS 和 WSS 跑同样的场景。回环压测中的服务端和客户端进程都需要足够的文件描述符来保持峰值连接。

macOS arm64 和 libcurl 8.23.0 的本地回环实测达到 5,000 个独立 HTTP 客户端与 600 条 WS 连接，以及 3,000 个独立 HTTPS 客户端与 400 条 WSS 连接。两组测试均确认每条 WebSocket 都在 HTTP 峰值期间交换了消息。HTTPS 测试分批发起握手，所有请求都到达后才放行响应。

## 弱网与断线测试

`xmake run net_http_test` 包含回环故障注入。HTTP 测试发送分段响应，模拟响应体停顿和 TCP 重置，并验证同一客户端随后仍可发起请求。WS 和 WSS 测试在接收分片、等待 Pong 和发送受阻时断开链路，检查进行中及排队的操作都能结束、半截消息不会交付，以及同一 I/O 线程上的健康连接继续收发。掉线后由应用调用 `ConnectAsync()` 重新连接。

```sh
NET_LOAD_FAULTS=1 NET_LOAD_HTTP=5000 NET_LOAD_WS=600 xmake run net_load_test
NET_LOAD_FAULTS=1 NET_LOAD_TLS=1 xmake run net_load_test
```

macOS 本地回环故障压测中，5,000 HTTP + 600 WS 组注入了 250 次 HTTP 中断、250 次停顿和 60 次 WebSocket 掉线，其余 4,500 个 HTTP 请求和 540 条 WebSocket 完成预期操作。3,000 HTTPS + 400 WSS 组注入了 150 次中断、150 次停顿和 40 次掉线，其余 2,700 个 HTTPS 请求和 360 条 WSS 完成预期操作。

## 资源回收测试

macOS 的 `net_resource_test` 在建连、掉线、超时、主动取消和关闭后读取进程的文件描述符、TCP 套接字与已分配堆。每轮默认发起 640 个 HTTP 请求和 192 条 WebSocket，含两轮预热和十二轮测量。HTTP 轮次同时覆盖 future 和回调两种接口，默认每轮主动取消 64 个已开始传输的请求。

```sh
xmake build net_resource_test
xmake run net_resource_test
NET_LOAD_TLS=1 xmake run net_resource_test
NET_LOAD_HTTP=128 NET_LOAD_WS=48 NET_RESOURCE_LEAKS=1 xmake run net_resource_test
```

启用 `NET_RESOURCE_LEAKS=1` 时，夹具为资源测试程序创建带调试权限的临时副本，检查结束后删除。验收同时核对 `leaks` 结果和资源测试完成标记。

TLS 压测访问 IPv4 回环地址，并校验证书中的 IP SAN。macOS 上已复现仅监听 IPv4 时，`localhost` 的 IPv6 连接可能与本机临时端口重合并连回自身，随后握手报告 `unexpected message`。域名证书校验由独立的协议验收用例覆盖。

HTTP 每个 I/O 工作线程缓存最多 64 个可复用的空闲连接，全局上限为 256 个。WebSocket 在末次回调执行后释放捕获对象。连续重连时，若旧连接回调积压达到 `max_pending_operations_`，连接提交会报告 `BACKPRESSURE`。

macOS arm64 和 libcurl 8.23.0 的 HTTP/WS 和 HTTPS/WSS 两组各完成 8,960 次 HTTP 请求和 2,688 次 WebSocket 连接生命周期。关闭连接后，每轮 FD 数量回到预热基线，TCP 套接字回到 0。三轮 keep-alive 测试均回落到 256 个 TCP 套接字。使用 128 个 HTTP 客户端和 48 条 WebSocket 的明文循环退出时，macOS `leaks` 报告 0 个泄漏对象、0 个泄漏字节。
