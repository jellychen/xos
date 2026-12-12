# 系统代理与虚拟网卡

`net-proxy` 是独立的 C++20 组件。系统代理模式把采用系统设置的应用指向已有 HTTP 代理。虚拟网卡模式让应用收发完整的 IPv4 和 IPv6 包，并统计接口流量。两种模式各自管理资源。

## 构建

```sh
xmake f --net_proxy_only=y
xmake build net-proxy
python3 benchmark/run-clean.py --net_proxy_only=y -- xmake test net_proxy_tests/net_proxy
```

仓库内用 `add_deps("net-proxy")`。从仓库根目录独立构建时，配置和构建都指定组件目录，避免 Xmake 向上查找整个项目。公共头为 `<net-proxy/net-proxy.h>`，命名空间是 `XOS::NetProxy`。

```sh
xmake f -P "$PWD/components/net-proxy" -m release
xmake build -P "$PWD/components/net-proxy" net-proxy
```

## 先判断能用的功能

调用具体操作即可处理错误。参数有效但目标平台没有相应后端时，检查 `result.GetError() == std::errc::operation_not_supported`。参数错误、权限不足、缺少驱动、设备断开和超时有各自的错误码。

| 想做什么 | 调用前可查询 | 执行操作 |
| --- | --- | --- |
| 修改系统代理 | `SystemProxy::IsSupported()` | `SystemProxy::Apply(host, port)` |
| 直接创建网卡 | `VirtualNetwork::IsSupported()` | `VirtualNetwork::Open(options)` |
| 接管宿主提供的包描述符 | `VirtualNetwork::SupportsDescriptor()` | `VirtualNetwork::AdoptDescriptor(fd)` |
| 等待异步收发事件 | `AsyncVirtualNetwork::IsSupported()` | `AsyncVirtualNetwork::Adopt(std::move(network))` |

`IsCurrentSystemSupported()` 返回 `XOS::SystemSupport`。可直接设置代理且可直接建卡时为 `SUPPORTED`。仅支持其中一项或仅能接管宿主描述符时为 `PARTIALLY_SUPPORTED`。没有这些能力时为 `UNSUPPORTED`。查询不会申请 VPN 权限、加载驱动或打开网卡。自定义 `PacketDevice` 在所有构建中都可以使用同步收发和流量统计。

异步接管要求设备能提供就绪通知。若 `AsyncVirtualNetwork::Adopt()` 失败，原来的 `network` 仍归调用方所有。直接传入 fd 时，先检查描述符支持，异步接管还应检查事件支持。缺少对应后端时 fd 仍归调用方所有。进入支持的描述符后端后，即便验证失败也会释放所接管的 fd，调用方不要再次关闭。

## 安装与下游项目

```sh
xmake f --net_proxy_only=y -m release
xmake build net-proxy
xmake install --installdir=/path/to/net-proxy-sdk net-proxy
```

在下游用 `cmake -S . -B build -DCMAKE_PREFIX_PATH=/path/to/net-proxy-sdk` 配置，再把库链接到应用。

```cmake
find_package(XOSNetProxy 0.2 CONFIG REQUIRED)
target_link_libraries(my_app PRIVATE XOS::NetProxy)
```

安装目录可以整体移动。导入目标包含 C++20、公共头路径和当前平台的链接依赖。启用了 GNOME 代理后端的 Linux 或 BSD SDK 需要下游环境提供 `gio-2.0`。Windows 的 Wintun DLL 和移动端宿主签名由应用提供。

从 0.1 升级时，应用和自定义 `PacketDevice` 都需要重新编译。0.2 增加了设备的就绪通知接口。

## 异步虚拟网卡

常驻数据面使用 `AsyncVirtualNetwork`。提交只登记请求，由调用方的事件循环调用 `Dispatch()` 执行可用的收发。默认立即返回，传入截止时间时才等待原生队列。库不会为每次读写开线程。

```cpp
#include <net-proxy/net-proxy.h>

#include <array>

auto ReadNextPacket(XOS::NetProxy::AsyncVirtualNetwork& network) {
    using namespace XOS::NetProxy;
    PacketBuffer buffer;
    std::array<PacketReadSlot, 1> slots{{{.buffer_ = buffer}}};
    const auto deadline = XOS::Common::Deadline::After(std::chrono::seconds(1));
    if (const auto queued = network.SubmitRead(slots, deadline); !queued) {
        return queued.GetError();
    }
    const auto done = network.Dispatch(deadline);
    if (!done.read_ || !*done.read_) {
        network.CancelRead();
        static_cast<void>(network.Dispatch());
        return done.read_ ? done.read_->GetError()
                          : std::make_error_code(std::errc::timed_out);
    }
    // Use slots[0].GetPacket() before reusing the backing buffer.
    return slots[0].error_;
}
```

每个通道可并行登记一个读和一个写。未完成时缓冲区需保持有效。取消后的下一次分发返回 `operation_canceled`。写入可能只完成前缀，调用方按 `packets_written_` 继续。销毁通道会释放队列和设备。

- Linux 使用 epoll。Android 和提供 epoll 的 HarmonyOS SDK 可接管 VPN fd。异步通路通过非阻塞描述符收发，原有等待完成的 `io_uring` 批量通路仍属于兼容接口。
- Apple 和 BSD 使用 kqueue。Apple Packet Tunnel 的 SDK 回调负责唤醒事件队列。先调用 `AdoptApplePacketFlow()`，再把返回的网卡交给 `AsyncVirtualNetwork::Adopt()`。
- Windows 把 Wintun 的原生接收通知转入 IOCP。Wintun 的发送接口没有可写事件，发送环满时返回 `no_buffer_space`。 [Wintun API](https://github.com/WireGuard/wintun/blob/master/README.md) · [Windows IOCP](https://learn.microsoft.com/en-us/windows/desktop/FileIO/i-o-completion-ports)
- Solaris、AIX、Haiku 和 Cygwin 使用 `poll`。其他已支持描述符的 POSIX 目标缺少 epoll 或 kqueue 头文件时也使用 `poll`。无原生事件后端的构建返回 `operation_not_supported`。

## 系统代理

`SystemProxy::Apply(host, port)` 把采用系统设置的应用指向已有的 HTTP 代理，原始设置由返回的对象持有。HTTPS 经由代理的 HTTP `CONNECT` 服务。代理地址使用 ASCII 主机名或无方括号的 IP。 [HTTP CONNECT](https://www.rfc-editor.org/rfc/rfc9110.html#name-connect)

```cpp
#include <net-proxy/net-proxy.h>

#include <iostream>

int main() {
    auto proxy = XOS::NetProxy::SystemProxy::Apply("127.0.0.1", 8080);
    if (!proxy) {
        std::cerr << "设置代理失败 [" << proxy.GetError() << "] "
                  << proxy.GetError().message() << '\n';
        return 1;
    }

    std::cout << "代理已启用，按回车恢复原设置\n";
    std::cin.get();

    const auto restored = proxy.GetValue().Restore();
    if (!restored) {
        std::cerr << "恢复代理失败 [" << restored.GetError() << "] "
                  << restored.GetError().message() << '\n';
        return 1;
    }
    return 0;
}
```

两参数形式使用空的绕过列表。使用 `SystemProxy::Apply({.host_ = "127.0.0.1", .port_ = 8080, .bypass_ = {"localhost"}})` 可指定绕过规则，匹配方式沿用操作系统。

同一进程同时持有一个设置更改。重复应用会返回 `device_or_resource_busy`。恢复前比较当前值，检测到外部修改时返回 `state_not_recoverable` 并保留外部设置。对系统设置的比较以原生接口提供的同步能力为限。析构会尽力恢复，显式调用 `Restore()` 可检查或重试常规错误。异常进程退出后，原生配置可能继续生效，应在系统设置中检查。远端代理的数据统计取自提供代理服务的进程。

## 虚拟网卡

`VirtualNetwork::Open()` 直接创建接口。Linux 指定 IPv4 或 IPv6 CIDR 后由系统生成直连路由。Windows 同时提供可信、已签名的 Wintun DLL 绝对路径。需要全隧道、应用分流或自定义 DNS 时，宿主负责设置相应路由及 DNS，并安排上游套接字的出站路径。接入远端 VPN 或 SOCKS5 时，由调用方把收发的包交给相应的隧道协议或流转换层。

```cpp
#include <net-proxy/net-proxy.h>

#include <iostream>

int main() {
    using namespace XOS::NetProxy;
    auto opened = VirtualNetwork::Open({.address_ = "192.0.2.1/24"});
    if (!opened) {
        std::cerr << "打开网卡失败 [" << opened.GetError() << "] "
                  << opened.GetError().message() << '\n';
        return 1;
    }

    auto& network = opened.GetValue();
    PacketBuffer buffer;
    const auto packet = network.ReadPacketView(buffer);
    if (!packet) {
        if (packet.GetError() == std::errc::timed_out) {
            std::cout << "本轮没有收到包\n";
            return 0;
        }
        std::cerr << "读取网卡失败 [" << packet.GetError() << "] "
                  << packet.GetError().message() << '\n';
        return 1;
    }

    std::cout << "收到 " << packet.GetValue().size() << " 字节\n";
    return 0;
}
```

`PacketBuffer` 可在循环外分配并重复使用。线程栈较小时，可以用 `std::make_unique<PacketBuffer>()` 在堆上创建，再用 `network.ReadPacketView(*buffer)` 读取。读出的视图指向这块缓冲区，有效期到下一次覆盖缓冲区或缓冲区销毁。将视图交给转发端，对端返回的完整 IP 包可以用 `network.WritePacket(reply)` 交给系统。读写默认最多等待一秒，也可传入 `XOS::Common::Deadline::After(...)` 指定自己的截止时间。

`packets_from_system_` 和 `bytes_from_system_` 统计应用从网卡读取的流量，`packets_to_system_` 和 `bytes_to_system_` 统计应用写入系统的流量。只累计通过校验且成功收发的完整 IP 包，包含 IP 首部。并发采样时各计数独立读取。每个实例支持一个读线程和一个写线程，销毁前先结束调用。`timed_out` 表示本轮未完成，可以使用新的截止时间继续。

### 批量收发

`ReadPackets(slots)` 最多处理 64 个槽位。从当前可用的包里取一批，返回的数量可能小于槽位数。只查看本次返回数量以内的槽位，并逐个检查 `error_`。其中一个包损坏或截断时，仍可处理同一批中的其他有效包。

```cpp
#include <net-proxy/net-proxy.h>

#include <array>
#include <iostream>
#include <vector>

void ReceiveBatch(XOS::NetProxy::VirtualNetwork& network) {
    using namespace XOS::NetProxy;
    std::vector<PacketBuffer> storage(32);
    std::array<PacketReadSlot, 32> slots;
    for (std::size_t index = 0; index < slots.size(); ++index) {
        slots[index].buffer_ = storage[index];
    }

    const auto count = network.ReadPackets(slots);
    if (!count) {
        std::cerr << "批量读失败 [" << count.GetError() << "]\n";
        return;
    }
    for (const auto& slot : std::span(slots).first(count.GetValue())) {
        if (slot.error_) {
            std::cerr << "包读取失败 [" << slot.error_ << "]\n";
        } else {
            std::cout << "收到 " << slot.GetPacket().size() << " 字节\n";
        }
    }
}
```

持续收包时，把缓冲区和槽位放在收包循环外重复使用。`WritePackets(packets)` 接收一组 `PacketView`，返回 `packets_written_` 和 `error_`。发送队列写满后可能只接收批次的前几个包。确认可以重试时，从 `packets.subspan(result.packets_written_)` 继续发送。读写每次最多处理前 64 个槽位或包。

由 `Open()` 创建的 Linux TUN 可以通过 `io_uring` 批量收发。每次调用提交最多 32 包，少于 8 包时走直接读写。读写环分别在首次使用时注册缓冲区，每方向约 2 MiB。内核或权限不允许创建和注册时自动回退。也可以把 `NetworkOptions::enable_native_batching_` 设为 `false` 使用直接读写。内核提交状态无法确认时，受影响方向返回 `state_not_recoverable`，调用方应停止重发并重新打开接口。 [io_uring 链式请求](https://man7.org/linux/man-pages/man7/io_uring_linked_requests.7.html)

Linux 数据报套接字使用 `recvmmsg` 和 `sendmmsg` 批量收发。Apple Packet Tunnel 可以一次提取多个已到达的包。宿主交给 `AdoptDescriptor()` 的 TUN 描述符、Wintun 和其余未提供原生批处理的后端，按同一接口逐包收发。 [recvmmsg](https://man7.org/linux/man-pages/man2/recvmmsg.2.html) · [sendmmsg](https://man7.org/linux/man-pages/man2/sendmmsg.2.html) · [NEPacketTunnelFlow](https://developer.apple.com/documentation/networkextension/nepackettunnelflow)

## 平台接入

下表列出构建时选择的后端。`不支持` 对应 `operation_not_supported`。宿主须先在系统允许的范围内获得包接口，接管描述符本身不会申请 VPN 权限。

| 目标系统 | 系统代理 | 直接建卡 | 宿主接入和异步等待 |
| --- | --- | --- | --- |
| Windows | WinINet | Wintun | Wintun 事件经 IOCP 分发，不支持 POSIX fd |
| macOS | SystemConfiguration | 不支持 | Packet Tunnel 或包 fd，kqueue |
| Linux | 可选 GNOME GSettings | Linux TUN | 包 fd，epoll |
| Android、Wear OS | 不支持 | 不支持 | 宿主提供包 fd，epoll |
| iOS、iPadOS、visionOS | 不支持 | 不支持 | Packet Tunnel 或包 fd，kqueue |
| tvOS | 不支持 | 不支持 | tvOS 17 起可接入 Packet Tunnel，也可使用包 fd |
| watchOS | 不支持 | 不支持 | 仅支持宿主包 fd，Apple Packet Tunnel 返回不支持 |
| HarmonyOS/OpenHarmony | 不支持 | 不支持 | 宿主提供包 fd，epoll 或 poll |
| FreeBSD、NetBSD、OpenBSD、DragonFly BSD、BSD | 可选 GNOME GSettings | 不支持 | 包 fd，kqueue 或 poll |
| Solaris、AIX、Haiku、Cygwin | 不支持 | 不支持 | 包 fd，poll |
| Emscripten、WASI、Generic 和未知目标 | 不支持 | 不支持 | 不支持原生 fd 和事件队列，可传入自定义包设备 |

使用 Xmake 交叉编译时，`-p cross --target_os=...` 指定目标系统，并配套使用目标 SDK 和编译器。Wear OS 共用 Android 工具链，iPadOS 共用 iPhoneOS 工具链。可使用 `wearos`、`ipados`、`openharmony`、`dragonflybsd` 等名称。对未知系统使用 Generic。安装的 CMake 包通过 `XOSNetProxy_SYSTEM` 提供归一化后的目标名。

- **macOS**。系统代理使用当前主网络服务。虚拟网卡由签名的 Packet Tunnel Provider 配置，Objective-C++ 宿主包含 `<net-proxy/tun/apple-packet-flow.h>`，用 `AdoptApplePacketFlow(self.packetFlow)` 接管包收发。相同桥接也可用于 iOS、tvOS 和 visionOS 的受支持扩展。 [SystemConfiguration](https://developer.apple.com/documentation/systemconfiguration/scnetworkconfiguration) · [Network Extension](https://developer.apple.com/documentation/networkextension/nepackettunnelflow)
- **Windows**。系统代理使用当前用户的 WinINet 默认连接配置。服务若使用 WinHTTP，按服务自身的代理配置管理。虚拟网卡创建 Wintun 适配器，驱动和接口配置需要相应权限。 [WinINet 与 WinHTTP](https://learn.microsoft.com/en-us/windows/win32/winhttp/setting-wininet-proxy-configurations-in-winhttp) · [Wintun](https://www.wintun.net/)
- **Linux**。有 GIO 和 GNOME 代理 schema 时使用 GSettings。在配置有 TUN 的系统上，通过 `/dev/net/tun` 打开非持久接口，接口配置需网络管理权限。BSD 桌面可按同样条件使用 GSettings。 [GSettings](https://docs.gtk.org/gio/class.Settings.html) · [Linux TUN](https://docs.kernel.org/networking/tuntap.html)
- **Android 和 HarmonyOS**。分别用 `VpnService`、`VpnExtensionAbility` 创建和配置接口。将一个独占、无额外包头的 fd 转交 `VirtualNetwork::AdoptDescriptor(fd, name)`。Android 可从 `ParcelFileDescriptor.detachFd()` 转移所有权。宿主配置对应作用域内的代理及隧道参数。 [Android VPN](https://developer.android.com/develop/connectivity/vpn) · [HarmonyOS VPN](https://developer.huawei.com/consumer/cn/doc/HarmonyOS-Guides/net-vpnextension/)
- **其他宿主**。有 IP 包接口时，传入实现 `PacketDevice` 的对象并调用 `VirtualNetwork::Adopt()`。缺少原生后端时，直接打开或设置返回 `operation_not_supported`。`IsCurrentSystemSupported()` 汇总组件能力，`SystemProxy::IsSupported()` 和 `VirtualNetwork::IsSupported()` 分别判断是否提供直接入口。

## 运行验收

默认回归使用内存设备和私有数据报对，覆盖计数、包边界、截止时间、错误码与所有权释放。传入流式套接字或管道时，描述符会关闭并返回错误。桌面 Linux 还会拒绝普通字符设备、TAP 和带 virtio 头的 TUN。接入方须在创建 TUN 时关闭包信息头。读取截断的数据报或桌面 Linux TUN 包会返回错误，避免把不完整的内容计入流量。

Linux 原生验收有单独的 xmake 目标。它需要可用的 `/dev/net/tun` 和创建网络命名空间的权限，目标用自己的路由表验证 IPv4 UDP 双向收发、IPv6 地址设置、流量统计与关闭后移除网卡。创建命名空间失败时退出码为 `77`。

```sh
xmake f --net_proxy_only=y
xmake build net_proxy_linux_smoke
xmake run net_proxy_linux_smoke
```

发布验收应分别记录原生运行、兼容层运行、模拟器运行和交叉编译结果。Windows Wintun 驱动及移动端授权应使用目标系统和正式宿主程序验证。WASI 可运行宿主自定义的包设备接口，系统代理和原生 TUN 创建返回 `operation_not_supported`。

Windows、Android、iOS 和 HarmonyOS 的宿主验收程序及配置见 [原生网络验收](../../benchmark/net-proxy/native-acceptance.md)。

### 发行前复核

```sh
xmake lua benchmark/net-proxy/platform-tests.lua
python3 benchmark/net-proxy/release-check.py
python3 benchmark/net-proxy/release-check.py --archive build/net-proxy-release/sdk.zip
```

第一条命令只检查平台选择规则。发行检查也会运行这些用例，并在临时目录构建、运行回归、安装并迁移 SDK，用独立 CMake 项目重新编译和运行，再验证卸载。启用了 GSettings 的原生构建还会用 `glib-compile-schemas` 创建内存测试配置，验证 IPv6 代理、精确恢复、外部修改冲突和不兼容 schema。发行带 GNOME 代理的包时可加 `--require-gsettings`，要求这组测试必须运行。`--archive` 在运行验证通过后生成 ZIP 并输出 SHA-256。交叉构建可以指定 `--build-only`、相应的 `--xmake-arg` 和 `--cmake-toolchain`，结果只覆盖平台选择、构建、安装和链接。

## 收发性能

```sh
python3 benchmark/run-clean.py --net_proxy_only=y -m release -- xmake run net_proxy_packet_bench
```

基准通过内存设备处理 64 字节 IP 包，输出单独读、单独写和并发读写的中位吞吐，每轮核对包数与字节数。它测量公共封装的开销。系统调用、驱动以及实际转发链路的吞吐应在目标环境中测量。

Linux 上可以用以下命令比较逐包和批量 API。基准在一对私有数据报套接字上收发 64 字节和 1400 字节 IP 包，校验包顺序和流量统计，输出相同负载下的中位吞吐。

```sh
python3 benchmark/run-clean.py --net_proxy_only=y -m release -- xmake run net_proxy_linux_packet_bench
```

真实 Linux TUN 基准在私有网络命名空间内反射 UDP，交替测量逐包、通用批量和允许原生批量的三种模式。它核对负载、顺序、截断、超时和双向流量。与原生冒烟测试一样，运行环境需要 `/dev/net/tun` 和创建私有网络命名空间的权限。

```sh
python3 benchmark/run-clean.py --net_proxy_only=y -m release -- xmake run net_proxy_linux_tun_bench
```
