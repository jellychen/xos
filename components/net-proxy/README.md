# 系统代理与虚拟网卡

`net-proxy` 是独立的 C++20 组件。系统代理模式把采用系统设置的应用指向已有 HTTP 代理。虚拟网卡模式让应用收发完整的 IPv4 和 IPv6 包，并统计接口流量。两种模式各自管理资源。

## 构建

```sh
xmake f --net_proxy_only=y
xmake build net-proxy
python3 benchmark/run-clean.py --net_proxy_only=y -- xmake test net_proxy_tests/net_proxy
```

仓库内用 `add_deps("net-proxy")`。也可以用 `xmake f -P components/net-proxy` 独立配置，随后构建或安装 `net-proxy`。公共头为 `<net-proxy/net-proxy.h>`，命名空间是 `XOS::NetProxy`。

## 系统代理

`SystemProxy::Apply()` 保存原始配置，并使 HTTP 和 HTTPS 目标使用同一个 HTTP 代理。HTTPS 经由代理的 HTTP `CONNECT` 服务。代理地址使用 ASCII 主机名或无方括号的 IP。例外名单沿用目标系统的匹配规则。 [HTTP CONNECT](https://www.rfc-editor.org/rfc/rfc9110.html#name-connect)

```cpp
#include <net-proxy/net-proxy.h>

auto proxy = XOS::NetProxy::SystemProxy::Apply({
    .host_ = "127.0.0.1",
    .port_ = 8080,
    .bypass_ = {"localhost", "127.0.0.1"},
});
if (!proxy) {
    return proxy.GetError();
}

// 在持有 proxy 期间使用该设置。正常停止时显式检查恢复结果。
const auto restored = proxy.GetValue().Restore();
if (!restored) {
    return restored.GetError();
}
```

同一进程同时持有一个设置更改。重复应用会返回 `device_or_resource_busy`。恢复前比较当前值，检测到外部修改时返回 `state_not_recoverable` 并保留外部设置。对系统设置的比较以原生接口提供的同步能力为限。析构会尽力恢复，显式调用 `Restore()` 可检查或重试常规错误。异常进程退出后，原生配置可能继续生效，应在系统设置中检查。远端代理的数据统计取自提供代理服务的进程。

## 虚拟网卡

`VirtualNetwork::Open()` 直接创建接口。Linux 指定 IPv4 或 IPv6 CIDR 后由系统生成直连路由。Windows 同时提供可信、已签名的 Wintun DLL 绝对路径。需要全隧道、应用分流或自定义 DNS 时，宿主负责设置相应路由及 DNS，并安排上游套接字的出站路径。接入远端 VPN 或 SOCKS5 时，由调用方把收发的包交给相应的隧道协议或流转换层。

```cpp
#include <net-proxy/net-proxy.h>

#include <array>
#include <chrono>

auto opened = XOS::NetProxy::VirtualNetwork::Open({
    .mtu_ = 1500,
    .address_ = "192.0.2.1/24",
});
if (!opened) {
    return opened.GetError();
}

auto& network = opened.GetValue();
std::array<std::byte, 65575> packet;
const auto deadline = XOS::Common::Deadline::After(std::chrono::milliseconds(100));
const auto read = network.ReadPacket(packet, deadline);
if (read) {
    const auto outgoing = std::span(packet).first(read.GetValue());
    // 将 outgoing 交给你的转发端。对端返回的完整 IP 包经 WritePacket() 交给系统。
}
const auto stats = network.GetTrafficStats();
```

`packets_from_system_` 和 `bytes_from_system_` 统计应用从网卡读取的流量，`packets_to_system_` 和 `bytes_to_system_` 统计应用写入系统的流量。只累计通过校验且成功收发的完整 IP 包，包含 IP 首部。并发采样时各计数独立读取。每个实例支持一个读线程和一个写线程，销毁前先结束调用。`timed_out` 表示本轮未完成，可以使用新的截止时间继续。

## 平台接入

- **macOS**。系统代理使用当前主网络服务。虚拟网卡由签名的 Packet Tunnel Provider 配置，Objective-C++ 宿主包含 `<net-proxy/tun/apple-packet-flow.h>`，用 `AdoptApplePacketFlow(self.packetFlow)` 接管包收发。相同桥接也可用于 iOS、tvOS 和 visionOS 的受支持扩展。 [SystemConfiguration](https://developer.apple.com/documentation/systemconfiguration/scnetworkconfiguration) · [Network Extension](https://developer.apple.com/documentation/networkextension/nepackettunnelflow)
- **Windows**。系统代理使用当前用户的 WinINet 默认连接配置。服务若使用 WinHTTP，按服务自身的代理配置管理。虚拟网卡创建 Wintun 适配器，驱动和接口配置需要相应权限。 [WinINet 与 WinHTTP](https://learn.microsoft.com/en-us/windows/win32/winhttp/setting-wininet-proxy-configurations-in-winhttp) · [Wintun](https://www.wintun.net/)
- **Linux**。有 GIO 和 GNOME 代理 schema 时使用 GSettings。在配置有 TUN 的系统上，通过 `/dev/net/tun` 打开非持久接口，接口配置需网络管理权限。BSD 桌面可按同样条件使用 GSettings。 [GSettings](https://docs.gtk.org/gio/class.Settings.html) · [Linux TUN](https://docs.kernel.org/networking/tuntap.html)
- **Android 和 HarmonyOS**。分别用 `VpnService`、`VpnExtensionAbility` 创建和配置接口。将一个独占、无额外包头的 fd 转交 `VirtualNetwork::AdoptDescriptor(fd, name)`。Android 可从 `ParcelFileDescriptor.detachFd()` 转移所有权。宿主配置对应作用域内的代理及隧道参数。 [Android VPN](https://developer.android.com/develop/connectivity/vpn) · [HarmonyOS VPN](https://developer.huawei.com/consumer/cn/doc/HarmonyOS-Guides/net-vpnextension/)
- **其他宿主**。有 IP 包接口时，传入实现 `PacketDevice` 的对象并调用 `VirtualNetwork::Adopt()`。缺少原生后端时，直接打开或设置返回 `operation_not_supported`。`IsCurrentSystemSupported()` 汇总组件能力，`SystemProxy::IsSupported()` 和 `VirtualNetwork::IsSupported()` 分别判断是否提供直接入口。

## 运行验收

默认回归使用内存设备和私有数据报对，覆盖计数、包边界、截止时间、错误码与所有权释放。传入流式套接字或管道时，描述符会关闭并返回错误，数据报被截断时也会返回错误，避免把不完整的内容计入流量。

Linux 原生验收有单独的 xmake 目标。它需要可用的 `/dev/net/tun` 和创建网络命名空间的权限，目标用自己的路由表验证 IPv4 UDP 双向收发、IPv6 地址设置、流量统计与关闭后移除网卡。创建命名空间失败时退出码为 `77`。

```sh
xmake f --net_proxy_only=y
xmake build net_proxy_linux_smoke
xmake run net_proxy_linux_smoke
```

发布验收应分别记录原生运行、兼容层运行、模拟器运行和交叉编译结果。Windows Wintun 驱动及移动端授权应使用目标系统和正式宿主程序验证。WASI 可运行宿主自定义的包设备接口，系统代理和原生 TUN 创建返回 `operation_not_supported`。

Windows、Android、iOS 和 HarmonyOS 的宿主验收程序及配置见 [原生网络验收](../../benchmark/net-proxy/native-acceptance.md)。
