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

`ScanAsync()` 返回一个任务，类似可取消的 Promise。

```cpp
auto scan = lan.ScanAsync(1500ms);

// 在 UI 的定时器或事件循环中检查。GetResult() 也可以在工作线程直接等待。
if (scan.IsReady()) {
    auto result = scan.GetResult();
    // 与同步调用使用相同的 error_ 和 devices_。
}
```

用户取消时调用 `scan.Cancel()`，完成后仍可以读取已收集的设备。每个任务的结果只读取一次。释放任务也会自动取消并等待工作线程退出。

扫描会合并分开发送的服务记录，主动查询缺少的端口或地址，并按记录有效期和撤销消息更新结果。同一设备的多个地址会去重。

每个设备提供四个字段。

- `id_` 是本次发布的唯一标识，用于列表去重。
- `name_` 是用于界面展示的设备名。
- `port_` 是设备的 TCP 服务端口。
- `addresses_` 是可连接的数值地址列表。IPv6 链路本地地址使用收包网卡的作用域，例如 `fe80::1%4`。

## 超时与错误

- 默认扫描 2 秒。正常完成且没有响应时，返回成功和空列表。零超时立即返回，原生后端的同步接口以 `invalid_argument` 报告负超时。
- 具备原生后端时，应用可以离线创建 `Discovery`。后台发布会自动重试，恢复后继续使用同一个 ID。`PublicationError()` 返回当前发布错误，恢复后会清空。
- `TryScan()` 和 `GetResult()` 通过 `error_` 返回扫描错误。网卡不可用、权限不足与 `operation_not_supported` 可按错误码区分。支持异常和线程的原生构建也可使用 `Scan()` 和 `Get()`。
- `IsSupported()` 检查当前构建是否包含原生后端，以及系统是否具备所需的网卡枚举接口。网络状态和组播权限由实际操作检查。

## 平台条件

原生后端使用 Winsock 或 POSIX UDP。运行需要支持本地 UDP 组播的网卡与系统权限，网络需允许端点之间的组播，并允许 UDP 5353。

浏览器、常规 WASI 和其他缺少原生组播后端的平台可以编译和运行相同的 `Discovery`、`TryScan()`、`ScanAsync()` 和 `GetResult()` 代码。发布状态和两种扫描都立即返回 `std::errc::operation_not_supported`。异步任务当场就绪，无需创建线程或套接字。

- Apple 应用按平台设置局域网隐私说明。iOS 使用原生 UDP 组播时，还需要为应用配置组播 entitlement。 [Apple 局域网权限](https://developer.apple.com/documentation/technotes/tn3179-understanding-local-network-privacy)
- Android API 24 或更高才提供原生网卡枚举。以较旧 API 构建的应用可在较新系统上使用发现功能，在旧系统上会得到 `operation_not_supported`。宿主应用声明 `INTERNET`，在 Wi-Fi 上需要时持有 `WifiManager.MulticastLock` 并声明 `CHANGE_WIFI_MULTICAST_STATE`。以 Android 17（API 37）及以上为目标时，按系统要求申请局域网运行时权限。 [Android 网卡枚举接口](https://android.googlesource.com/platform/bionic/+/refs/heads/main/libc/include/ifaddrs.h) · [Android 组播锁](https://developer.android.com/reference/android/net/wifi/WifiManager.MulticastLock) · [Android 局域网权限](https://developer.android.com/privacy-and-security/local-network-permission)

## 验证

```sh
python3 benchmark/run-clean.py --lanhello_only=y -m release -- xmake test lanhello_tests/lanhello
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
