# Link Probe

`link-probe` 是项目的 C++20 网络诊断组件。它负责 IPv4/IPv6 ICMP Ping、逐跳路由追踪和 TCP 端口连接探测。实现独立使用操作系统网络接口，功能设计参考 [Trippy 的公开说明](https://trippy.rs/)。

## 快速开始

xmake 目标添加 `add_deps("link-probe")`。使用 CMake 时，通过 `add_subdirectory` 加载本目录，再链接 `XOS::LinkProbe`。

```cpp
#include <link-probe/link-probe.h>

using namespace XOS::LinkProbe;

auto ping = Ping("example.com");
auto route = Trace("example.com");
bool portOpen = CheckTcp("example.com", 443).IsSuccessful();

auto pending = TraceAsync("example.com");
// 在结果可用时取回，get() 会等待诊断结束。
auto asyncRoute = pending.get();
```

三个操作都提供对应的 `Async` 入口。异步调用把输入复制给共享工作线程，释放 future 后，后台诊断可以继续执行。界面可以用 `pending.wait_for(std::chrono::milliseconds{0})` 检查结果是否就绪。需要取消时，在入口最后传入 `XOS::Common::StopSource` 生成的 token，再调用 `request_stop()`。排队中的任务收到取消后立即完成并释放队列槽位。异步队列最多等待 256 个任务，达到上限时新请求直接返回 `BUSY`。

默认 Ping 测三次，Trace 每跳测一次，CheckTcp 建立一次连接。需要指定地址族、超时或采样次数时，使用 `Run(host, options)` 或 `RunAsync(host, options)`。

## 结果与时限

- `Result.status_` 表示诊断结束的原因，`destination_` 是系统解析器选出的首个可用单播地址。用 `family_` 指定 IPv4 或 IPv6，用 `count_` 指定每跳或每个直连目标的探测次数。
- `hops_` 保留已完成的探测，包括无应答样本。Ping 和 TCP 连接探测使用跳数为 0 的记录。追踪从 `first_hop_` 到 `max_hops_` 逐跳递增，收到目标应答或不可达应答时结束。
- `Hop::GetStatistics()` 计算应答数、无应答比例和最小、平均、最大往返时间。TCP 端口返回拒绝时状态为 `REFUSED`，该响应也有往返时间。
- `timeout_` 是每次探测的等待时限，同一次发送重试沿用原时限。取消会保留此前完成的样本，系统地址解析和 Windows 正在进行的单次 ICMP 调用会先返回。TCP 模式在指定端口建立连接，路由追踪使用 ICMP。

## 平台

- Windows 桌面使用 IP Helper 和 Winsock。
- Linux、Android 和 OpenHarmony 优先使用 ping socket 与内核错误队列。系统关闭 ping socket 时尝试 raw socket，是否可用取决于进程权限。在 Android 应用中由宿主声明 `INTERNET` 权限。
- macOS、iOS、tvOS、watchOS 和 visionOS 使用 Darwin 套接字。真机的套接字权限由宿主应用和系统沙箱决定。
- FreeBSD、OpenBSD、NetBSD 和 DragonFly BSD 使用 POSIX 后端。CMake 可为具备所需套接字接口的其他 Unix 系统启用同一后端。xmake 的自定义交叉工具链可以指定 `--target_os=posix`。ICMP 需要系统允许打开 raw socket。
- 没有原生后端的构建会返回 `UNSUPPORTED`。即使 `IsSupported()` 为真，目标地址族和当前进程权限仍由运行系统决定。

## 测试

```sh
python3 benchmark/run-clean.py --link_probe_only=y
```
