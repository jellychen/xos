# Link Probe

`link-probe` 是项目的 C++20 网络诊断组件。它负责 IPv4/IPv6 ICMP Ping、逐跳路由追踪和 TCP 端口连接探测。实现独立使用操作系统网络接口，功能设计参考 [Trippy 的公开说明](https://trippy.rs/)。

## 快速开始

启用原生探测的构建需要带线程支持的 c-ares 1.34.9 或更新版本。xmake 可自动引入，也可用 `--link_probe_cares_root=/path/to/c-ares` 指向目标平台的静态构建。CMake 可通过 `CMAKE_PREFIX_PATH` 查找 c-ares。无原生后端的构建无需此依赖。

xmake 目标添加 `add_deps("link-probe")`。使用 CMake 时，可以通过 `add_subdirectory` 加载本目录，也可以安装库后通过 `find_package(XOSLinkProbe 0.1 CONFIG REQUIRED)` 引入，两种方式均链接 `XOS::LinkProbe`。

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

三个操作都提供对应的 `Async` 入口。ICMP 和 TCP 探测共用一个 I/O 事件循环，支持 32 路在途探测及 256 个等待任务，队列满时返回 `BUSY`。Linux、Android 和 OpenHarmony 使用 epoll，Apple 和 BSD 使用 kqueue，Windows 使用 IOCP。Windows TCP 通过重叠 `ConnectEx` 直接投递完成包，ICMP 的原生完成事件转发到同一端口。同步入口提交到同一个事件循环，然后等待结果。释放 future 不影响已提交的探测。界面可用 `pending.wait_for(std::chrono::milliseconds{0}) == XOS::LinkProbe::FutureStatus::ready` 检查结果。需要取消时，在入口最后传入 `XOS::LinkProbe::StopSource` 生成的 token，再调用 `request_stop()`。

异步返回值可用 `auto` 或 `ProbeFuture` 接收。有线程支持时，`ProbeFuture` 是 `std::future<Result>` 的别名。缺少标准线程库的 SDK 使用立即就绪的结果类型，仍可调用 `wait_for()`、`wait()` 和 `get()`。

IP 字面量直接提交到事件循环。主机名由 c-ares 的原生事件循环异步解析，查找期间不占用在途探测槽位。取消及时完成诊断，已发出的 DNS 查询由解析器收尾，迟到结果不会启动探测。Windows ICMP 取消后会先收齐系统的完成通知，再释放请求缓冲区。

默认 Ping 测三次，Trace 每跳测一次，CheckTcp 建立一次连接。需要指定地址族、超时或采样次数时，使用 `Run(host, options)` 或 `RunAsync(host, options)`。

## 结果与时限

- `Result.status_` 表示诊断结束的原因，`destination_` 是解析结果中的首个可用单播地址。用 `family_` 指定 IPv4 或 IPv6，用 `count_` 指定每跳或每个直连目标的探测次数。
- `hops_` 保留已完成的探测，包括无应答样本。Ping 和 TCP 连接探测使用跳数为 0 的记录。追踪从 `first_hop_` 到 `max_hops_` 逐跳递增，收到目标应答或不可达应答时结束。
- `Hop::GetStatistics()` 计算应答数、无应答比例和最小、平均、最大往返时间。TCP 端口返回拒绝时状态为 `REFUSED`，该响应也有往返时间。
- `timeout_` 是每次探测的等待时限，同一次发送重试沿用原时限。取消会保留此前完成的样本。TCP 模式在指定端口建立连接，路由追踪使用 ICMP。
- 路由样本中的地址来自实际应答的 IP 接口。二层交换机和接入点通常不会生成这类应答，跳地址相同也无法单独确认设备在同一户、同一栋楼或同一小区。

## 平台

- Windows 桌面使用 IP Helper 和 Winsock。
- Linux、Android、Wear OS 和 HarmonyOS/OpenHarmony 使用 Linux 套接字后端。优先使用 ping socket 与内核错误队列。系统关闭 ping socket 时尝试 raw socket，是否可用取决于进程权限。HarmonyOS/OpenHarmony 构建时会检查目标 SDK 的 epoll 和 ICMP 错误队列接口。
- Android 应用需要声明 `INTERNET`。面向 API 26 及以上的应用如需解析主机名，还需声明 `ACCESS_NETWORK_STATE`，并在首次解析前按 c-ares 的 JNI 流程注册 JVM 和 `ConnectivityManager`。已通过 Net 的 `InitializeAndroidDns` 初始化同一份 c-ares 库的应用可以沿用现有初始化。IP 字面量只需要套接字权限。[c-ares Android 初始化说明](https://c-ares.org/docs/ares_library_init_android.html)
- macOS、iOS、iPadOS、watchOS、tvOS 和 visionOS 使用 Darwin 套接字。真机的套接字权限由宿主应用和系统沙箱决定。
- FreeBSD、NetBSD、OpenBSD、DragonFly BSD 和通用 BSD 使用 kqueue 与 raw socket。构建时会检查目标 SDK 的 kqueue 和 ICMP 接口。xmake 的自定义交叉工具链也可用 `--target_os=posix` 触发同一检查。
- Solaris、AIX、Haiku、Cygwin、Emscripten、WASI、Generic、未识别的目标，以及上述 SDK 接口编译或链接检查失败的目标，均使用降级实现。

应用可通过 `IsSupported()` 检查 SDK 是否包含原生后端。降级实现先检查参数和取消状态，分别返回 `INVALID_ARGUMENT` 和 `CANCELLED`。其余请求同步返回 `Status::UNSUPPORTED`，异步结果立即就绪且状态相同。原生后端运行时遇到套接字权限限制会返回 `PERMISSION_DENIED`。

使用 xmake 的 `cross` 工具链时，可通过 `--target_os` 指定目标系统。也可用 `--link_probe_stub=y` 或 CMake 的 `-DXOS_LINK_PROBE_STUB=ON` 在任意目标显式构建降级库。

## 测试

在仓库根目录用 PowerShell 独立构建 Windows 版本并执行本机回环测试。已有 c-ares 静态库时，可在配置命令后添加 `--link_probe_cares_root="D:/deps/c-ares"`，该目录应包含 `include/ares.h` 和 `lib` 下的静态库。请确保架构与 MSVC 运行库一致。

```powershell
xmake f -P components/link-probe -m release --link_probe_stub=n
xmake test -P components/link-probe
```

Windows 的 TCP 栈可能在连接被拒后重试。默认 1 秒时限内未收到最终结果时，`CheckTcp` 会返回 `TIMEOUT`。如需等待明确的拒绝结果，可用 `Run` 设置更长的 `timeout_`。本机回环测试为关闭端口的用例预留了 5 秒，仍要求返回 `REFUSED`。

无法使用回环网络时，可配置 `--link_probe_stub=y` 测试参数校验、取消和降级返回值。以下命令用于仓库级测试与 SDK 发布检查。

```sh
python3 benchmark/run-clean.py --link_probe_only=y
xmake lua benchmark/link-probe/platform-tests.lua
python3 benchmark/link-probe/release-check.py --require-loopback
python3 benchmark/link-probe/release-check.py --expect-unsupported -D XOS_LINK_PROBE_STUB=ON
```

发布检查会运行诊断测试，安装并移动 CMake SDK，再用独立项目构建和运行消费端测试。严格模式要求 IPv4 和 IPv6 的 TCP、ICMP 回环均可用。`--expect-unsupported` 验证 SDK 不含原生依赖，并检查同步和异步接口的返回值。交叉构建可传入 `--toolchain` 和 `--build-only`，或通过 `-D CMAKE_CROSSCOMPILING_EMULATOR=...` 配置执行器。

## 安装 SDK

```sh
cmake -S components/link-probe -B build/link-probe -DCMAKE_BUILD_TYPE=Release
cmake --build build/link-probe --config Release
cmake --install build/link-probe --config Release --prefix build/link-probe-sdk
```

独立项目将 SDK 的安装前缀加入 `CMAKE_PREFIX_PATH`。使用原生后端时也加入 c-ares 的安装前缀。SDK 包含公开头文件、静态库和 CMake 目标配置。
