# Service

一个 C++20 头文件和一个事件循环。每次调用 `Listen…()` 增加一个监听器，调用一次 `Run()` 即可让所有服务器同线程并行处理连接。协议实现位于 `protocol/<协议>/`，操作系统 I/O 和原生加密位于 `backend/`。

## 启动 HTTP

```sh
xmake f --service_only=y -m release
xmake build service
```

在应用的 xmake 目标中添加 `add_deps("service")`。与项目其他模块一起构建时使用 `--service=y`。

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

打开 `http://127.0.0.1:8080/` 即可访问。这个入口负责启动监听、运行事件循环和返回错误。

需要同时运行多个协议时，创建一个 `EventLoop`，依次调用各个 `Listen…()`，检查每个 `ListenResult`，最后调用一次 `Run()`。建监听前可调用 `loop.Supports(Protocol::HTTPS)` 等方法检测协议是否已编译且有系统后端。端口占用、证书读取和密钥验证仍由监听入口返回。

省略地址时监听 IPv4 回环。传 `{0}` 自动分配端口，实际端口在 `result.port_`。传 `{8080, "::1"}` 监听 IPv6 回环，IPv4 和 IPv6 独立配置。已有主循环时用 `Poll()`，用 `Stop()` 结束 `Run()`，用 `Close(result.id_)` 关闭一个监听器。除 `Stop()` 外，操作和回调都在事件循环线程执行。

## 常用入口

- Web 服务用 `ListenHttp({8080}, handleRequest)` 或 `ListenHttps({8443}, identity, handleRequest)`。可再传一个 WebSocket 回调来复用端口，也可单独调用 `ListenWebSocket({8081}, handleEvent)` 或 `ListenWss({8444}, identity, handleEvent)`。用 `SendWebSocket(id, bytes)` 回发文本，第三个参数传 `true` 发送二进制。
- DNS 用 `ListenDns({5353}, answerQuestion)`，同端口监听 UDP 和 TCP。返回 `DnsReply`，用 `AddA({127, 0, 0, 1})` 或 `AddAaaa(…)` 加地址记录。对时用 `ListenNtp({123})`，从本机 UTC 时钟生成 NTPv3/v4 单播应答。
- 邮件接收用 `ListenSmtp({2525}, deliver)` 或 `ListenSmtps({465}, identity, deliver)`。回调收到信封地址和完整邮件，返回 `true` 表示接受。可传入收件地址检查函数。使用 `ListenImap()`、`ListenPop3()` 或其隐式 TLS 版本 `ListenImaps()`、`ListenPop3s()` 读取邮箱。认证回调按用户名和密码返回应用持有的只读 `MailboxEntry` 快照。应用负责持久化和邮件投递策略。
- MQTT 用 `ListenMqtt({1883})`。可再传用户名和密码检查函数。服务支持 MQTT 3.1.1 清理会话、通配订阅、取消订阅、入站 QoS 0/1 和出站 QoS 0。
- SSH 用 `ListenSsh({2222}, identity, authenticate, runCommand)`。命令回调返回 `SshResult`，由应用决定可运行的命令和结果。SFTP 用 `ListenSftp({2223}, identity, authenticate, {{"/hello.txt", "Hello!\n"}})`，提供只读的内存虚拟文件。两者均使用持久的 ECDSA P-256 主机身份。

`TlsOptions identity{"server.p12", "bundle-password"};` 使用 PKCS#12 容器。容器包含服务器私钥和证书链。SSH 和 SFTP 可使用这个容器，也可以直接传入 `TlsOptions{"host.pem"}`。用 `ssh-keygen -t ecdsa -b 256 -m PEM -N '' -f host.pem` 可生成所需的主机密钥。所有入口返回 `ListenResult`，只有启动成功时才有监听 ID 和端口。Windows 如果已经在当前用户的个人证书存储中配置了服务器身份，可以只设置 `identity.windows_thumbprint_`。Schannel 在部分系统配置下要求使用证书存储中的持久私钥。 [Microsoft Schannel 文档](https://learn.microsoft.com/en-us/dotnet/core/extensions/sslstream-troubleshooting)

可用 `SetErrorHandler()` 收集运行中的错误。单个会话失败只会关闭该会话，监听器暂时不能继续接收时会间隔重试。事件队列自身发生错误时，`Run()` 返回相应的错误码。

## 按协议裁剪构建

`--service_http`、`--service_websocket`、`--service_dns`、`--service_smtp`、`--service_ntp`、`--service_mqtt`、`--service_imap`、`--service_pop3`、`--service_ssh`、`--service_sftp` 默认开启。传 `=n` 移除协议实现。TLS 单独由 `--service_tls` 控制。WebSocket 会保留 HTTP 握手解析，SFTP 会保留 SSH 传输层。

例如只构建 DNS 和 NTP，用逗号分隔协议名：

```sh
xmake f --service_only=y --service_protocols=dns,ntp -m release
xmake build service
```

## 平台和协议范围

- Windows 原生套接字使用 IOCP，Linux、Android 和 HarmonyOS 使用 epoll，Apple 和 BSD 目标使用 kqueue。其他已列入构建的 POSIX 平台走 `poll`。通用交叉工具链通过 `--target_os` 声明目标操作系统，未单列但具备 BSD 套接字和 `poll` 的系统可以指定 `--target_os=posix`。
- 加密后端使用目标系统提供的密码学接口。TLS 1.2 在 macOS 15+、iOS/iPadOS 和 tvOS 18+、watchOS 11+、visionOS 2+ 使用 Apple Security，在 Windows 使用 Schannel。SSH 和 SFTP 在这些 Apple 目标使用 Apple Security，在 Windows 8.1 及以上使用 CNG。Apple 移动和嵌入式目标的监听仍受系统权限和前后台策略限制。Linux、Android 和其余未提供原生加密后端的构建，加密监听会返回 `operation_not_supported`，明文服务仍可启动。浏览器和无原生入站套接字的 Wasm 运行时也返回该错误。
- 内置 HTTP 每个连接处理一个请求，支持分块请求体和 `100 Continue`。DNS 是单问题非递归应答。SMTP 提供明文及隐式 TLS 接收，IMAP/POP3 提供只读 INBOX。NTP 使用宿主系统时钟，服务库不负责校准宿主。SSH 支持密码认证和由应用处理的 exec 请求，SFTP v3 支持列出及读取虚拟文件。
- 默认最多保留 1024 个 TCP 会话，空闲超时为 60 秒。HTTP 请求体和 WebSocket 单条消息上限为 1 MiB。SMTP 单封 10 MiB，最多 100 个收件人。

协议参考 [HTTP/1.1](https://www.rfc-editor.org/rfc/rfc9112.html)、[WebSocket](https://www.rfc-editor.org/rfc/rfc6455.html)、[DNS over TCP](https://www.rfc-editor.org/rfc/rfc7766.html)、[SMTP](https://www.rfc-editor.org/rfc/rfc5321.html)、[NTP](https://www.rfc-editor.org/rfc/rfc5905.html)、[MQTT](https://docs.oasis-open.org/mqtt/mqtt/v3.1.1/os/mqtt-v3.1.1-os.html) 和 [SSH](https://www.rfc-editor.org/rfc/rfc4253.html)。

## 验证

测试需要 Python 3。macOS 安全协议测试还使用本机 `openssl` 命令生成临时证书，以及系统 `ssh`、`sftp` 客户端。库本身无需这些命令或第三方库。

```sh
python3 benchmark/run-clean.py --service_only=y -m release -- xmake test -g service-release
```
