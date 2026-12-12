# Service

`service` 用一个 C++20 事件循环运行多个网络服务。对外接口在 `<service/service.h>`，事件循环的共享实现放在模块根目录，协议实现位于 `protocol/<协议>/`，平台后端位于 `backend/`。

## 构建与运行

```sh
xmake f --service_only=y -m release
xmake build service
```

在应用的 xmake 目标中添加 `add_deps("service")`。与项目其他模块一起构建时使用 `--service=y`。

只启动一种服务时，可以把任意 `Listen…()` 交给 `Serve()`。它在调用线程运行事件循环，并返回启动或运行错误。HTTP 还可以直接调用 `ServeHttp()`。

```cpp
#include <service/service.h>

#include <iostream>

int main() {
    using namespace XOS::Service;
    if (const auto error = Serve([](EventLoop& loop) { return loop.ListenNtp({9123}); })) {
        std::cerr << error.message() << '\n';
        return 1;
    }
}
```

```cpp
#include <service/service.h>

#include <iostream>

int main() {
    using namespace XOS::Service;
    const auto error = ServeHttp({8080}, [](const HttpRequest&) {
        return HttpResponse::Text("Hello!");
    });
    if (error) {
        std::cerr << error.message() << '\n';
        return 1;
    }
}
```

下文每个 `Listen…()` 示例都可以替换以下模板里的 `const auto server = …`。示例会在启动成功后打印实际端口。

```cpp
#include <service/service.h>

#include <iostream>

int main() {
    using namespace XOS::Service;
    EventLoop loop;

    const auto server = loop.ListenNtp({9123});

    if (!server) {
        std::cerr << server.error_.message() << '\n';
        return 1;
    }
    std::cout << "Listening on port " << server.port_ << std::endl;
    if (const auto error = loop.Run()) {
        std::cerr << error.message() << '\n';
        return 1;
    }
}
```

多个协议可以分别调用各自的 `Listen…()`，最后在同一个 `EventLoop` 上调用一次 `Run()`。如果这组服务需要一起启动，用 `ListenAll()`。每个回调在该循环上调用一次 `Listen…()`，并直接返回它的结果。任何一项失败或抛异常，都会撤回本批已经打开的监听器。普通启动失败会返回失败项的下标和错误。

```cpp
const auto services = loop.ListenAll({
    [&] { return loop.ListenNtp({9123}); },
    [&] { return loop.ListenMqtt({1883}); },
});
if (!services) {
    std::cerr << "Listener " << *services.failed_index_ << ": "
              << services.error_.message() << '\n';
    return 1;
}
if (const auto error = loop.Run()) {
    std::cerr << error.message() << '\n';
    return 1;
}
```

已有主循环时用 `Poll()`，用 `Close(result)` 关闭一个监听器。结果只能在开出它的循环上使用，传给其他循环时 `Close()` 会返回 `false`。批量启动的结果从 `services.listeners_` 读取。可以从其他线程调用 `Stop()`，唤醒阻塞的 `Poll()` 并让 `Run()` 返回。其余操作与回调都在事件循环所属线程执行。

TCP 接受连接、UDP 收发、TLS 握手和协议读写由同一个事件循环推进。Windows 提交重叠 I/O 后从 IOCP 取完成事件，POSIX 在 epoll、kqueue 或 poll 报告就绪后操作非阻塞套接字。库无需为 I/O 创建工作线程。`Run()` 会等待就绪事件，`Poll()` 默认只处理已就绪事件。回调在循环线程内执行，需要访问慢速存储或外部服务的业务逻辑应使用应用自己的异步 I/O。

`{端口}` 和 `{端口, "localhost"}` 都绑定 IPv4 回环 `127.0.0.1`，无需查 DNS。传 `{0}` 可以让系统分配端口，通过 `result.port_` 读取实际端口。`{8080, "::1"}` 和 `{8080, "[::1]"}` 均可绑定 IPv6 回环，`{8080, "0.0.0.0"}` 绑定所有本机 IPv4 地址。以下示例均使用回环地址。

可以用 `SupportsProtocol(Protocol::HTTPS)` 在创建事件循环前检查协议，也可以用 `loop.Supports(Protocol::HTTPS)` 确认当前循环已初始化。端口占用和身份文件错误通过 `ListenResult::error_` 返回。传入 `SetErrorHandler()` 的回调可以收集运行错误。单个会话失败只会关闭该会话，监听器暂时无法接收时会间隔重试，事件队列故障通过 `Run()` 返回。

UDP 错误回调使用对应的 `ListenResult::id_`，TCP 会话错误使用会话 ID。已升级的 WebSocket 会话因处理回调抛出异常而关闭时，库会发送 `WebSocketEvent::CLOSE`，应用可以用它清理会话状态。

## TLS 身份准备

HTTPS、WSS、SMTPS、IMAPS 和 POP3S 都接收一个 `TlsOptions`。以下命令为本地测试生成带主机名和回环 IP 的自签名证书，并将证书和私钥装入 PKCS#12 容器。测试客户端使用 `localhost.crt` 指定信任证书。

```sh
openssl req -x509 -newkey rsa:2048 -nodes -days 7 \
  -keyout localhost.key -out localhost.crt -subj /CN=localhost \
  -addext 'subjectAltName=DNS:localhost,IP:127.0.0.1,IP:::1'
openssl pkcs12 -export -inkey localhost.key -in localhost.crt \
  -out localhost.p12 -passout pass:demo-password
```

业务环境中将示例容器替换为实际的服务器私钥和证书链。Windows 如果已经在当前用户的个人证书存储中配置了服务器身份，可以改用 `TlsOptions{.windows_thumbprint_ = "证书指纹"}`。有些 Schannel 配置要求使用证书存储中的持久私钥。[Microsoft Schannel 文档](https://learn.microsoft.com/en-us/dotnet/core/extensions/sslstream-troubleshooting)

下文使用文件路径的示例会在 `Listen…()` 配置监听器时同步读取一次凭据。应用已有异步文件 I/O 时，可以把读完的二进制 PKCS#12 数据传给 `identity_bytes_`。监听器会在调用返回前导入身份，缓冲区只需在调用期间有效。

```cpp
const auto server = loop.ListenHttps(
    {8443},
    {.password_ = "demo-password", .identity_bytes_ = pkcs12},
    [](const HttpRequest&) { return HttpResponse::Text("Hello over TLS!\n"); });
```

`pkcs12` 是应用已读取的 `std::string` 或 `std::string_view`，保留数据内的零字节。WSS、SMTPS、IMAPS 和 POP3S 用同一个参数。SSH/SFTP 也接受内存中的 SEC1 PEM 或 PKCS#12 主机密钥。凭据来源只选一种。文件不存在、路径指向目录或文件超过大小限制时，`ListenResult::error_` 会返回对应错误。

## HTTP、HTTPS 与 WebSocket

### HTTP

回调接收 `HttpRequest`。可通过 `method_`、`target_`、`GetHeader()` 和 `body_` 读取请求。返回 `HttpResponse`，可以指定状态码、响应头和正文。

```cpp
const auto server = loop.ListenHttp({8080}, [](const HttpRequest& request) {
    if (request.target_ == "/health") {
        return HttpResponse::Text("ok\n");
    }
    return HttpResponse::Text("not found\n", 404);
});
```

```sh
curl http://127.0.0.1:8080/health
```

### HTTPS

回调与 HTTP 相同，增加 TLS 身份即可。

```cpp
const auto server = loop.ListenHttps(
    {8443}, {"localhost.p12", "demo-password"}, [](const HttpRequest&) {
        return HttpResponse::Text("Hello over TLS!\n");
    });
```

```sh
curl --cacert localhost.crt https://127.0.0.1:8443/
```

### WebSocket

先在 `main()` 内准备事件回调。回调会收到连接 ID、事件类型和借用的数据。可用 `SendWebSocket()` 发送文本或二进制消息，第三个参数为 `true` 时发送二进制。

```cpp
std::error_code lastSendError;
const auto echo = [&](std::uintptr_t id, WebSocketEvent event, std::string_view data) {
    if (event == WebSocketEvent::TEXT || event == WebSocketEvent::BINARY) {
        if (const auto error = loop.SendWebSocket(id, data, event == WebSocketEvent::BINARY)) {
            lastSendError = error;
        }
    }
};
```

```cpp
const auto server = loop.ListenWebSocket({8081}, echo, [](const HttpRequest& request) {
    return request.target_ == "/echo";
});
```

用 WebSocket 客户端连接 `ws://127.0.0.1:8081/echo` 后发送文本或二进制消息，即可收到回显。可选的最后一个参数用来检查升级请求，例如限制路径或来源。省略时使用默认升级处理。

### WSS

复用上面的 `echo`，增加 TLS 身份。使用信任该证书的 WebSocket 客户端连接 `wss://127.0.0.1:8444/echo`。

```cpp
const auto server = loop.ListenWss(
    {8444}, {"localhost.p12", "demo-password"}, echo, [](const HttpRequest& request) {
        return request.target_ == "/echo";
    });
```

### HTTP 与 WebSocket 独立监听或共用链路

独立启动时使用 `ListenHttp()` 或 `ListenHttps()` 提供 HTTP 服务，使用 `ListenWebSocket()` 或 `ListenWss()` 提供 WebSocket 服务。两种服务可以在同一个 `EventLoop` 上监听不同端口。

共用端口时，把 WebSocket 回调传给 `ListenHttp()` 或 `ListenHttps()`。普通请求进入 HTTP 回调，符合条件的升级请求进入 WebSocket 回调。开启 `response.keep_alive_` 后，客户端可以先读取普通 HTTP 响应，再在同一条 HTTP/1.1 TCP 或 TLS 连接上发起 WebSocket 升级。收到 `101 Switching Protocols` 后，该连接进入 WebSocket 模式。

```cpp
const auto server = loop.ListenHttp(
    {8080},
    [](const HttpRequest&) {
        auto response = HttpResponse::Text("HTTP and WebSocket\n");
        response.keep_alive_ = true;
        return response;
    },
    echo,
    [](const HttpRequest& request) { return request.target_ == "/echo"; });
```

客户端可以访问 `http://127.0.0.1:8080/`，也可以连接 `ws://127.0.0.1:8080/echo`。需要在同一 TCP 连接上连续使用时，由客户端在读取 HTTP 响应后在原连接上提交 Upgrade。使用 TLS 时，配置同一个证书即可提供 HTTPS 和 WSS：

```cpp
const auto server = loop.ListenHttps(
    {8443},
    {"localhost.p12", "demo-password"},
    [](const HttpRequest&) {
        auto response = HttpResponse::Text("HTTPS and WSS\n");
        response.keep_alive_ = true;
        return response;
    },
    echo,
    [](const HttpRequest& request) { return request.target_ == "/echo"; });
```

## DNS、NTP 与 MQTT

### DNS

一次调用会在同一端口启动 UDP 和 TCP 监听。问题名称以小写绝对域名传入，末尾带点。用 `AddA()` 和 `AddAaaa()` 返回地址，也可自定义 `DnsAnswer` 的类型、TTL 和线格式 RDATA。

```cpp
const auto server = loop.ListenDns({5353}, [](const DnsQuestion& question) {
    DnsReply reply;
    if (question.name_ != "example.test.") {
        reply.code_ = 3;
    } else if (question.class_ == 1 && question.type_ == 1) {
        reply.AddA({127, 0, 0, 1}, 60);
    } else if (question.class_ == 1 && question.type_ == 28) {
        reply.AddAaaa({0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1}, 60);
    }
    return reply;
});
```

```sh
dig @127.0.0.1 -p 5353 example.test A
dig @127.0.0.1 -p 5353 example.test AAAA +tcp
```

### NTP

无需提供回调。服务用宿主系统的 UTC 时钟回答 NTPv3/v4 单播请求。示例监听非特权端口 `9123`。

```cpp
const auto server = loop.ListenNtp({9123});
```

用 Python 3 发送一个 NTPv4 请求并查看服务器时间：

```python
import datetime
import socket
import struct

with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as client:
    client.settimeout(3)
    timestamp = struct.pack("!II", int(datetime.datetime.now().timestamp()) + 2208988800, 0)
    client.sendto(bytes([0x23]) + bytes(39) + timestamp, ("127.0.0.1", 9123))
    response, _ = client.recvfrom(512)
    assert len(response) == 48 and response[0] & 7 == 4
    seconds, fraction = struct.unpack_from("!II", response, 40)
    utc = seconds - 2208988800 + fraction / 2**32
    print(datetime.datetime.fromtimestamp(utc, datetime.timezone.utc))
```

### MQTT

`ListenMqtt()` 启动 MQTT 3.1.1 Broker。可选的第二个参数是用户名和密码检查回调。示例只监听回环地址，省略了认证回调。

```cpp
const auto server = loop.ListenMqtt({1883});
```

在两个终端分别运行订阅和发布命令：

```sh
mosquitto_sub -h 127.0.0.1 -p 1883 -V mqttv311 -t 'demo/#'
mosquitto_pub -h 127.0.0.1 -p 1883 -V mqttv311 -t demo/status -m ready
```

## 邮件服务

### SMTP

收件人检查可选。完整邮件交给投递回调，其中 `sender_` 和 `recipients_` 是 SMTP 信封，`data_` 是完整的 RFC 5322 消息。回调返回 `true` 确认接收，业务应用可以在保存成功后再确认。

```cpp
MailMessage lastMail;
const auto server = loop.ListenSmtp(
    {2525},
    [&](const MailMessage& mail) {
        lastMail = mail;
        return true;
    },
    [](std::string_view address) { return address == "alice@example.test"; });
```

```python
from smtplib import SMTP

with SMTP("127.0.0.1", 2525, timeout=3) as client:
    client.sendmail("sender@example.test", ["alice@example.test"],
                    "Subject: SMTP test\r\n\r\nHello!\r\n")
```

### SMTPS

`ListenSmtps()` 使用隐式 TLS，客户端连接后立即进行 TLS 握手。投递和收件人回调与 SMTP 相同。

```cpp
MailMessage lastMail;
const auto server = loop.ListenSmtps(
    {2465},
    {"localhost.p12", "demo-password"},
    [&](const MailMessage& mail) {
        lastMail = mail;
        return true;
    },
    [](std::string_view address) { return address == "alice@example.test"; });
```

```python
import ssl
from smtplib import SMTP_SSL

trust = ssl.create_default_context(cafile="localhost.crt")
with SMTP_SSL("127.0.0.1", 2465, context=trust, timeout=3) as client:
    client.sendmail("sender@example.test", ["alice@example.test"],
                    "Subject: SMTPS test\r\n\r\nHello!\r\n")
```

### IMAP、IMAPS、POP3 和 POP3S 共用的邮箱回调

先在 `main()` 内定义登录回调。登录失败返回空指针，登录成功时返回由应用持有的只读 INBOX 快照。条目的 UID 需为非零且按严格递增顺序排列。示例凭据和邮件仅用于本地测试，业务应用可从自己的存储加载快照。

```cpp
const auto openMailbox = [](std::string_view user, std::string_view password)
    -> std::shared_ptr<const std::vector<MailboxEntry>> {
    if (user != "alice" || password != "demo-password") {
        return {};
    }
    return std::make_shared<const std::vector<MailboxEntry>>(
        std::vector<MailboxEntry>{{1, "Subject: Demo message\r\n\r\nHello!\r\n"}});
};
```

### IMAP

```cpp
const auto server = loop.ListenImap({1143}, openMailbox);
```

```python
from imaplib import IMAP4

with IMAP4("127.0.0.1", 1143, timeout=3) as client:
    client.login("alice", "demo-password")
    print(client.select("INBOX", readonly=True))
    print(client.search(None, "ALL"))
```

### IMAPS

```cpp
const auto server = loop.ListenImaps({1993}, {"localhost.p12", "demo-password"}, openMailbox);
```

```python
import ssl
from imaplib import IMAP4_SSL

trust = ssl.create_default_context(cafile="localhost.crt")
with IMAP4_SSL("127.0.0.1", 1993, ssl_context=trust, timeout=3) as client:
    client.login("alice", "demo-password")
    print(client.select("INBOX", readonly=True))
```

### POP3

```cpp
const auto server = loop.ListenPop3({1110}, openMailbox);
```

```python
from poplib import POP3

client = POP3("127.0.0.1", 1110, timeout=3)
try:
    client.user("alice")
    client.pass_("demo-password")
    print(client.list())
finally:
    client.quit()
```

### POP3S

```cpp
const auto server = loop.ListenPop3s({1995}, {"localhost.p12", "demo-password"}, openMailbox);
```

```python
import ssl
from poplib import POP3_SSL

trust = ssl.create_default_context(cafile="localhost.crt")
client = POP3_SSL("127.0.0.1", 1995, context=trust, timeout=3)
try:
    client.user("alice")
    client.pass_("demo-password")
    print(client.list())
finally:
    client.quit()
```

## SSH 与 SFTP

先生成用于本地测试的 P-256 主机密钥。PEM 文件使用 SEC1 格式和命名曲线 `prime256v1`。也可以使用包含 P-256 主机私钥的 PKCS#12 容器。

```sh
(
  umask 077
  openssl ecparam -name prime256v1 -genkey -noout -out host.pem
)
```

在 `main()` 内为两种服务准备登录回调：

```cpp
const auto authenticate = [](std::string_view user, std::string_view password) {
    return user == "alice" && password == "demo-password";
};
```

### SSH

`ListenSsh()` 将 exec 请求交给应用。命令回调返回标准输出和退出状态。示例只接受 `hello`。

```cpp
const auto server = loop.ListenSsh(
    {2222}, {"host.pem"}, authenticate, [](std::string_view user, std::string_view command) {
        if (command == "hello") {
            return SshResult{"Hello, " + std::string(user) + "!\n", 0};
        }
        return SshResult{"Unknown command\n", 1};
    });
```

```sh
ssh -p 2222 -o PreferredAuthentications=password alice@127.0.0.1 hello
```

### SFTP

`ListenSftp()` 把绝对虚拟路径映射到文件内容。示例提供一个只读文件，客户端可列目录和下载。

```cpp
const auto server = loop.ListenSftp(
    {2223}, {"host.pem"}, authenticate, {{"/greeting.txt", "Hello over SFTP!\n"}});
```

```sh
sftp -P 2223 -o PreferredAuthentications=password alice@127.0.0.1
```

连接后在 `sftp>` 提示符输入 `ls` 和 `get greeting.txt`。

## 按协议裁剪构建

`--service_http`、`--service_websocket`、`--service_dns`、`--service_smtp`、`--service_ntp`、`--service_mqtt`、`--service_imap`、`--service_pop3`、`--service_ssh`、`--service_sftp` 默认开启。传 `=n` 移除协议实现。TLS 单独由 `--service_tls` 控制。WebSocket 会保留 HTTP 握手解析，SFTP 会保留 SSH 传输层。

只构建 DNS 和 NTP 时，可以用逗号分隔协议名：

```sh
xmake f --service_only=y --service_protocols=dns,ntp -m release
xmake build service
```

协议名写错或列表包含空项时，构建会报告配置错误。

## 平台和协议范围

只需包含 `<service/service.h>`。`IsCurrentSystemSupported()` 按当前系统及编译选项检查全部 15 种监听方式，返回 `XOS::SystemSupport::SUPPORTED`、`PARTIALLY_SUPPORTED` 或 `UNSUPPORTED`。只使用一种协议时直接查该协议即可。

```cpp
#include <service/service.h>
#include <iostream>

int main() {
    using namespace XOS::Service;
    if (!SupportsProtocol(Protocol::HTTPS)) {
        std::cerr << "HTTPS unsupported\n";
        return 1;
    }
    EventLoop loop;
    const auto server = loop.ListenHttps(
        {8443}, {"localhost.p12", "demo-password"},
        [](const HttpRequest&) { return HttpResponse::Text("Hello!"); });
    if (!server) {
        std::cerr << server.error_.message() << '\n';
        return 1;
    }
    return loop.Run() ? 1 : 0;
}
```

不支持或已裁剪的协议在 `Listen…()` 中返回 `std::errc::operation_not_supported`，可以直接比较 `server.error_`。端口冲突、权限不足和凭据错误会返回各自的错误码。系统权限及前后台策略仍会影响实际监听。

- Windows 使用 IOCP，TLS 1.2 使用 Schannel。启用 SSH 或 SFTP 时需要 Windows 8.1 及以上的 CNG。
- macOS、iOS、iPadOS、watchOS、tvOS、visionOS 使用 kqueue。TLS 1.2 和 PKCS#12 内存导入需要支持该接口的 SDK，以及 macOS 15、iOS/iPadOS 18、watchOS 11、tvOS 18、visionOS 2 或更新系统。SSH 和 SFTP 也可以用 PEM 主机密钥。
- Linux、Android、Wear OS、HarmonyOS 和 OpenHarmony 使用 epoll。FreeBSD、NetBSD、OpenBSD、DragonFly BSD 和通用 BSD 使用 kqueue。缺少对应头文件或系统不允许创建队列时回退到 `poll`。
- Solaris、AIX、Haiku 和 Cygwin 使用 `poll`。这些系统和上述非 Apple 的 POSIX 目标支持 HTTP、WebSocket、DNS、NTP、MQTT、SMTP、IMAP 和 POP3。缺少原生加密后端时，TLS、SSH 和 SFTP 返回不支持。
- Emscripten、WASI、Generic、未识别的交叉目标，以及裁剪后没有可用协议的构建使用无套接字实现。此时 `IsCurrentSystemSupported()` 返回 `UNSUPPORTED`，`loop.IsSupported()` 返回 `false`，监听和运行接口返回 `operation_not_supported`。

优先使用 xmake 的平台名，例如 Android 和 Wear OS 选 `-p android`，iOS 和 iPadOS 选 `-p iphoneos`，OpenHarmony 选 `-p harmony`。通用交叉编译使用 `-p cross --target_os=目标系统` 并配置匹配的工具链和 SDK。系统名可用 `wearos`、`ipados`、`harmonyos`、`openharmony`、`ohos`、`dragonflybsd` 等。其他具备 BSD 套接字和 `poll` 的系统可以显式选择 `--target_os=posix`。

### 协议和资源限制

- HTTP 默认在响应后关闭连接。返回 `keep_alive_ = true` 的 HTTP/1.1 响应可以复用连接，客户端的 `Connection: close` 优先。支持分块请求体和 `100 Continue`。DNS 提供非递归的单问题应答。邮件服务提供 SMTP 接收及 IMAP/POP3 只读访问。NTP 使用宿主系统时钟。MQTT 支持清理会话、通配订阅、取消订阅、入站 QoS 0/1 和出站 QoS 0。SSH 支持密码认证和由应用处理的 exec，SFTP v3 支持列目录和下载。
- 默认最多保留 1024 个 TCP 会话，空闲超时 60 秒。分段发送时，每次成功发送都会刷新空闲计时。HTTP 请求体和 WebSocket 单条消息上限为 1 MiB。SMTP 单封 10 MiB，最多 100 个收件人。MQTT 支持最长 65,535 字节的主题过滤器。每个会话最多保存 128 条订阅，过滤器文本合计最多 64 KiB，取消订阅后可重新使用释放的额度。

协议参考 [HTTP/1.1](https://www.rfc-editor.org/rfc/rfc9112.html)、[WebSocket](https://www.rfc-editor.org/rfc/rfc6455.html)、[DNS over TCP](https://www.rfc-editor.org/rfc/rfc7766.html)、[SMTP](https://www.rfc-editor.org/rfc/rfc5321.html)、[NTP](https://www.rfc-editor.org/rfc/rfc5905.html)、[MQTT](https://docs.oasis-open.org/mqtt/mqtt/v3.1.1/os/mqtt-v3.1.1-os.html) 和 [SSH](https://www.rfc-editor.org/rfc/rfc4253.html)。

## 验证

测试需要 Python 3。macOS 安全协议测试使用本机 `openssl` 生成临时证书，并调用系统提供的 `ssh` 和 `sftp`。这些工具只用于测试。

```sh
python3 benchmark/run-clean.py --service_only=y -m release -- xmake test -g service-release
```

发行检查在 macOS、Linux 和 Windows 上跑回环测试，并单独构建只启用 DNS 和 NTP 的变体。macOS 回环测试覆盖 TLS、SSH 和 SFTP，Linux 和 Windows 回环任务覆盖明文协议。

在 macOS 或装有 Clang 和 LLVM 工具的 Linux 上，可以生成行、函数和分支覆盖率报告。协议单元测试直接检查增量解析、回包和会话状态。事件循环测试通过可控的传输完成事件复现启动失败、UDP 重试和部分写入。macOS 回环测试会分别运行原生 kqueue 和模拟 kqueue 不可用后的 poll 回退。所有监听器由同一个事件循环驱动。

```sh
python3 benchmark/service/coverage-check.py --report-only --output-dir /tmp/service-coverage
```

省略 `--report-only` 后，任一已编译指标低于 100% 时命令返回失败。检查 `coverage-inventory.json` 可查看本次构建未计入的其他平台源码和没有生成覆盖率映射的头文件。
