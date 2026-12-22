# LanHello 局域网设备发现

LanHello 是 C++20 静态库，从头实现固定服务类型 `_lanhello._tcp.local.` 的 mDNS/DNS-SD 发布与发现。任意运行 LanHello 的设备都可以同时发布自己的 TCP 服务并查找同一局域网中的其他设备。模块用 PTR、SRV、TXT 和 A/AAAA 记录交换实例 ID、显示名称、端口和地址，依赖项目内的 Common 工具和操作系统套接字。[Multicast DNS](https://www.rfc-editor.org/rfc/rfc6762.html) · [DNS-Based Service Discovery](https://www.rfc-editor.org/rfc/rfc6763.html)

## 接入

在应用的 xmake 目标中加入 `add_deps("lanhello")`。应用先监听自己的 TCP 端口，再创建一个 `Discovery` 对象。对象存在期间会发布本机，扫描会自动排除本机。

```cpp
#include <lanhello/lanhello.h>

using namespace std::chrono_literals;
using namespace XOS::LanHello;

Discovery lan("会议室设备", 8080);
auto result = lan.TryScan(1500ms);
if (result.error_ == std::errc::operation_not_supported) {
    // 在界面隐藏自动发现，或允许用户手动输入地址。
} else if (!result.error_) {
    // 使用 result.devices_。列表也可能为空。
}
```

## 异步扫描

两种调用方式共用同一个 I/O 事件循环和结果类型。

**回调**

```cpp
auto stop = lan.ScanAsync([](ScanResult result) {
    if (result.error_) {
        // 显示 result.error_.message() 或按错误码降级。
        return;
    }
    // 使用 result.devices_。result.canceled_ 表示用户提前停止。
}, 1500ms);

// 用户取消时调用 stop.Cancel()。无需取消时可直接忽略返回值。
```

**Promise 风格的 C++ 任务**

```cpp
auto scan = lan.ScanAsync(1500ms);
if (scan.IsReady()) {
    auto result = scan.GetResult();
    // 使用同样的 error_、canceled_ 和 devices_。
}
```

`GetResult()` 只读取一次，未就绪时会等待。销毁任务会请求取消并立即释放句柄。取消后仍可从回调或任务读取已发现的设备。

同一进程内的所有发布和扫描共用一个 I/O 线程和一组非阻塞组播套接字。在 POSIX 平台，I/O 线程使用 poll 等待网络事件和截止时间。在 Windows 上，WaitForMultipleObjects 同时等待 Winsock 读事件和自动重置事件，提交任务、取消和退出时的线程唤醒无需发送 UDP 回环包。每次扫描独立计时并收集结果。首次提交需要 I/O 的回调时，模块会再启动一个共享的完成线程，顺序执行应用回调。回调可以同步扫描、创建或销毁发布实例。零超时、无效参数和 `unsupported` 直接产生就绪任务，无需分配异步状态。回调的立即结果和提交失败可能在调用返回前交付。将 UI 更新转交给 UI 线程。

每个设备提供四个字段。

- `id_` 是本次发布的唯一标识，用于列表去重。
- `name_` 是用于界面展示的设备名。
- `port_` 是设备的 TCP 服务端口。
- `addresses_` 是可连接的数值地址列表。IPv6 链路本地地址使用收包网卡的作用域，例如 `fe80::1%4`。

## 超时与错误

- 默认扫描 2 秒。正常完成且没有响应时，返回成功和空列表。零超时立即返回，负超时通过 `invalid_argument` 报告。
- 具备原生后端时，应用可以离线创建 `Discovery`。后台发布会自动重试，恢复后继续使用同一个 ID。`PublicationError()` 返回当前发布错误，恢复后会清空。
- IPv4 或 IPv6 收包失败时，健康的套接字继续工作，故障链路会在后台尝试恢复。网卡枚举暂时失败时，模块继续使用已有的组播连接。
- `TryScan()` 和 `GetResult()` 通过 `error_` 返回扫描错误。网卡不可用、权限不足与 `operation_not_supported` 可按错误码区分。支持异常和线程的原生构建也可使用 `Scan()` 和 `Get()`。
- `IsCurrentSystemSupported()` 返回 `XOS::SystemSupport::SUPPORTED` 或 `XOS::SystemSupport::UNSUPPORTED`。`IsSupported()` 是对应的布尔查询。两者只检查构建后端与网卡枚举入口，不打开套接字。实际发布和扫描仍需检查错误码。

## 平台条件

原生后端使用 Winsock 或 POSIX UDP。运行需要支持本地 UDP 组播的网卡与系统权限，网络需允许端点之间的组播，并允许 UDP 5353。

| 目标系统 | 默认处理 |
| --- | --- |
| Windows（含 MinGW） | Winsock 及 IP Helper |
| macOS、Linux、iOS、iPadOS、tvOS、visionOS、HarmonyOS/OpenHarmony | 原生 POSIX UDP 后端 |
| Android、Wear OS | 共用 Android 后端。运行时缺少网卡枚举接口时返回 `unsupported` |
| FreeBSD、NetBSD、OpenBSD、DragonFly BSD、其他 BSD、Solaris、AIX、Haiku、Cygwin | 用目标 SDK 编译并链接检查网卡枚举、组播、事件等待、线程和 Promise。检查失败时自动降级 |
| watchOS | 直接返回 `unsupported`。[Apple TN3135](https://developer.apple.com/documentation/technotes/tn3135-low-level-networking-on-watchos) 说明该平台无法使用 BSD 套接字联网 |
| Emscripten、WASI、Generic、未知目标 | 使用可移植接口，直接返回 `unsupported` |

交叉编译使用目标系统配置。Wear OS 可用 Android 工具链，iPadOS 可用 iPhoneOS 工具链。使用 `-p cross` 时通过 `--target_os` 指定目标，例如 `--target_os="DragonFly BSD"`。使用 WASI 工具链时优先选择 WASI。配置检查仅编译和链接，不执行目标程序。

不支持的平台仍可使用相同的 `Discovery`、`TryScan()`、`ScanAsync()` 和 `GetResult()`。此时 `Id()` 为空，`PublicationError()` 和扫描结果的 `error_` 均为 `std::errc::operation_not_supported`。任务立即就绪，非空回调在调用线程执行一次，不等待超时。降级构建不会启动后台线程或打开套接字。若系统提供了接口却在启动时报告缺少必要能力，当前对象也会进入这一状态。离线或权限不足仍保留实际错误，允许后台重试。

- Apple 应用按平台设置局域网隐私说明。iOS 使用原生 UDP 组播时，还需要为应用配置组播 entitlement。 [Apple 局域网权限](https://developer.apple.com/documentation/technotes/tn3179-understanding-local-network-privacy)
- Android API 24 或更高才提供原生网卡枚举。以较旧 API 构建的应用可在较新系统上使用发现功能，在旧系统上会得到 `operation_not_supported`。宿主应用声明 `INTERNET`，在 Wi-Fi 上需要时持有 `WifiManager.MulticastLock` 并声明 `CHANGE_WIFI_MULTICAST_STATE`。以 Android 17（API 37）及以上为目标时，按系统要求申请局域网运行时权限。 [Android 网卡枚举接口](https://android.googlesource.com/platform/bionic/+/refs/heads/main/libc/include/ifaddrs.h) · [Android 组播锁](https://developer.android.com/reference/android/net/wifi/WifiManager.MulticastLock) · [Android 局域网权限](https://developer.android.com/privacy-and-security/local-network-permission)

## 验证

检查平台别名、目标库、SDK 检查失败和强制降级的选择逻辑。此检查无需安装各平台 SDK。

```sh
xmake lua benchmark/lanhello/platform-tests.lua
```

在仓库根目录可单独构建、测试和安装 LanHello。Windows PowerShell 示例使用 MSVC 和 C++20。

```powershell
xmake f -P components/lanhello -m release
xmake test -P components/lanhello
xmake install -P components/lanhello -o build/lanhello-sdk lanhello
```

手动使用安装目录时，将 `include` 加入头文件搜索路径，使用 `/utf-8`，并链接 `lanhello.lib`、`ws2_32.lib`、`iphlpapi.lib` 和 `bcrypt.lib`。

以下命令在临时构建目录运行当前平台的测试。Windows 原生后端的运行时测试离线验证线程唤醒和网络错误映射。macOS 和 Linux 还可运行 `lanhello_runtime_tests/runtime`，在测试进程内模拟网卡接口缺失与权限错误。

```sh
python3 benchmark/run-clean.py --lanhello_only=y -m release -- xmake test
```

本机需要可用的组播网卡才能运行集成检查。它验证两个广告实例互相发现、排除自身、同步超时、异步取消、任务释放和停止发布。

```sh
python3 benchmark/run-clean.py --lanhello_only=y -m release -- \
    sh -c 'xmake build lanhello_tests && xmake run lanhello_tests --network'
```

macOS 上可再运行独立进程对测。它在不同进程里同时扫描，验证与系统 Bonjour 的双向发现和端口解析，并检查只返回 PTR 的设备能否通过后续查询补全。

```sh
python3 benchmark/run-clean.py --lanhello_only=y -m release -- sh -c '
    xmake build lanhello_tests &&
    python3 benchmark/lanhello/process-tests.py \
        "$NXR_TEST_RUN_DIR/build/macosx/$(uname -m)/release/lanhello_tests" --bonjour --split
'
```

原生主机可强制使用降级后端来测试应用的 unsupported 分支。

```sh
python3 benchmark/run-clean.py --lanhello_only=y --lanhello_stub=y -m release -- \
    xmake test lanhello_tests/lanhello
```
