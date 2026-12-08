# ICMP 路由追踪

`net-icmp-tracer` 保留原有的 C++20 ICMP 路由追踪接口，实际探测由 [Link Probe](../link-probe/README.md) 执行。新代码统一使用 `link-probe`。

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
        std::cerr << "Trace submission rejected\n";
    }
}
```

`Trace()` 同步返回结果。`TraceAsync()` 将探测提交到 Link Probe 的共享 I/O 事件循环。调用成功时交付一次回调，队列无法接收时返回 `false`。输入无效或没有原生后端时，接口会在调用线程交付结果。回调应快速返回并且不能抛出异常，调用方要保证回调访问的数据在完成前有效。

`hops_` 按探测顺序包含跳数、应答地址、状态和有应答时的往返耗时。超时条目保留跳数，地址为空。地址是 ICMP 应答的源 IP，只有返回应答的三层节点才会显示地址。每跳发送一个探测包，实际业务流量可能走不同路径。`status_` 区分到达目标、达到最大跳数、不可达、不支持、权限受限以及其他错误。

共享网关、运营商 NAT 或 VPN 都可能让不同地点的设备出现相似的 IP 跳点。相似跳点只能用作网络路径线索，无法确定设备在同一住户、楼栋或小区，也无法确定用户之间的关系。

```sh
python3 benchmark/run-clean.py --net_icmp_tracer_only=y
python3 benchmark/run-clean.py --net_icmp_tracer_only=y --net_icmp_tracer_stub=y
```
