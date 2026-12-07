# ICMP 路由追踪

`net-icmp-tracer` 是一个 C++20 静态库。它使用 IPv4 ICMP 或 IPv6 ICMPv6 Echo Request，从 TTL 或 Hop Limit 为 1 开始逐跳探测。路由器返回 Time Exceeded 时记录应答源 IP，目标返回 Echo Reply 时结束。

在宿主的 xmake 目标中添加 `add_deps("net-icmp-tracer")`，然后包含 `<net-icmp-tracer/icmp-tracer.h>`。

```cpp
#include <net-icmp-tracer/icmp-tracer.h>

#include <chrono>
#include <iostream>

using namespace XOS::NetIcmpTracer;

void PrintTrace(const TraceResult& result) {
    for (const auto& hop : result.hops_) {
        std::cout << hop.hop_limit_ << ' '
                  << (hop.address_.empty() ? "*" : hop.address_) << '\n';
    }
}

void TraceHost() {
    TraceOptions options;
    options.max_hops_ = 20;
    options.timeout_ = std::chrono::milliseconds(750);

    PrintTrace(Trace("example.com", options));

    if (!TraceAsync("example.com", [](TraceResult result) { PrintTrace(result); }, options)) {
        std::cerr << "Missing trace callback\n";
    }
}
```

`Trace()` 同步返回结果。`TraceAsync()` 复制目标和选项，在后台线程完成，并调用一次回调。没有原生后端的平台会直接在调用线程交付 `UNSUPPORTED`。回调不能抛出异常，调用方要保证回调访问的数据在完成前有效。

`hops_` 按探测顺序包含跳数、应答地址、状态和有应答时的往返耗时。超时条目保留跳数，地址为空。地址是 ICMP 应答的源 IP，只有返回应答的三层节点才会显示地址。每跳发送一个探测包，实际业务流量可能走不同路径。`status_` 区分到达目标、达到最大跳数、不可达、不支持、权限受限以及其他错误。

共享网关、运营商 NAT 或 VPN 都可能让不同地点的设备出现相似的 IP 跳点。相似跳点只能用作网络路径线索，无法确定设备在同一住户、楼栋或小区，也无法确定用户之间的关系。

原生后端面向 Windows 桌面、Linux、Android、Apple 各平台和 BSD。Linux 优先使用内核提供的 ICMP datagram socket。需要 raw socket 时，操作系统可能要求额外套接字权限。没有可用后端的平台仍提供相同 API。

Windows 后端位于 `backend/windows/`，Linux 和 Android 的套接字实现位于 `backend/linux/`，Apple 平台的套接字实现位于 `backend/darwin/`。这些 POSIX 平台与 BSD 共用 `backend/posix/` 中的探测和 raw socket 实现。

```sh
python3 benchmark/run-clean.py --net_icmp_tracer_only=y
python3 benchmark/run-clean.py --net_icmp_tracer_only=y --net_icmp_tracer_stub=y
```
