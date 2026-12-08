# io-bluetooth

`io-bluetooth` 是独立的 C++20 蓝牙低功耗客户端。`Client` 默认使用系统的蓝牙适配器，每个实例管理一条远端 GATT 连接。接口覆盖状态查询、附近设备扫描、服务发现、特征值读写和通知。模块直接调用系统 API，没有 SimpleBLE 运行时依赖。

## 构建

在仓库根目录运行以下命令构建独立目标。

```sh
xmake f --io_bluetooth_only=y
xmake build io-bluetooth
```

其他 xmake 目标可通过 `--io_bluetooth=y` 启用模块，并添加 `add_deps("io-bluetooth")`。CMake 项目可用 `add_subdirectory(path/to/pet/components/io-bluetooth)` 和 `target_link_libraries(my_app PRIVATE XOS::Bluetooth)`。

Linux 的 BlueZ 后端需要运行中的 `bluetoothd`、系统 D-Bus 及 `gio-2.0` 开发文件。只构建通用接口时，xmake 使用 `--io_bluetooth_bluez=n`，CMake 使用 `-DXOS_BLUETOOTH_NATIVE=OFF`。

## 同步使用

用 `ConnectToService()` 连设备，用 `Read()` 读一个特征。下面连接广播电池服务 `180F` 的设备，再读取电量特征 `2A19`。

```cpp
#include <components/io-bluetooth/bluetooth.h>

#include <iostream>

namespace Bluetooth = XOS::Bluetooth;

int main() {
    Bluetooth::Client client;
    if (const auto connected = client.ConnectToService("180F"); !connected) {
        std::cerr << connected.Message() << '\n';
        return 1;
    }

    const auto battery = client.Read("2A19");
    if (!battery) {
        std::cerr << battery.Message() << '\n';
        return 1;
    }
    if (!battery.Value().empty()) {
        std::cout << static_cast<int>(battery.Value().front()) << "%\n";
    }
}
```

如果有多个设备广播同一个服务，`ConnectToService()` 返回 `AMBIGUOUS`。用 `ScanForService("180F")` 列出匹配项，让用户选择后把对应的 `Device` 传给 `Connect()`。设备广播省略服务时，使用 `Scan()` 查看所有候选。连接后，`GetServices()` 会列出设备实际提供的服务和特征。

单参数 `Read("2A19")` 会在已连接设备的服务列表中查找唯一的特征。找不到时返回 `NOT_FOUND`，有重复时返回 `AMBIGUOUS_CHARACTERISTIC`。如果同一个特征 UUID 出现在不同服务里，用 `Read("180F", "2A19")` 指定服务。这种写法也适合已知两个 UUID 的频繁操作，可以跳过设备范围的查找。

## 异步使用

异步方法发起后立即返回 `std::future<Result<T>>`。应用可先发起操作，再在工作线程等待结果，或在界面事件循环中用 `wait_for(0ms)` 检查是否完成。

```cpp
// 发起操作，界面可继续响应事件。
auto connecting = client.ConnectToServiceAsync("180F");

// 在工作线程等待结果，确认连接成功后再读。
const auto connected = connecting.get();
if (connected) {
    auto reading = client.ReadAsync("2A19");
    const auto battery = reading.get();
    if (!battery) {
        std::cerr << battery.Message() << '\n';
    }
}
```

同一 `Client` 的异步蓝牙命令按提交顺序执行，并复用一个工作线程。同步调用仍在调用线程执行。混用时，在下一条依赖的同步操作前先等异步结果。每个客户端最多排队 64 条命令，满时立即返回 `BUSY`。丢弃 future 不会阻塞，也不会撤销已经入队的命令。已入队的命令会保留会话直到执行结束。

## 写入与接收通知

连接成功后，向自己的设备特征写入数据。默认等待远端确认，设备仅支持无响应写入时传入 `Bluetooth::WriteMode::WITHOUT_RESPONSE`。单次写入长度由目标设备和系统 GATT API 决定。

```cpp
const auto written = client.Write(commandUuid, {0x01, 0x02});
if (!written) {
    std::cerr << written.Message() << '\n';
}

if (const auto subscribed = client.Subscribe(eventUuid); subscribed) {
    auto incoming = client.WaitForNotificationAsync();
    // 从工作线程取得结果。
    if (const auto update = incoming.get(); update) {
        const auto& bytes = update.Value().value_;
        std::cout << bytes.size() << " bytes\n";
    } else {
        std::cerr << update.Message() << '\n';
    }
} else {
    std::cerr << subscribed.Message() << '\n';
}
```

`commandUuid` 和 `eventUuid` 分别是设备的写入和通知特征 UUID。写入和订阅支持同样的 UUID 查找规则。使用 `Unsubscribe(eventUuid)` 停止接收新通知。

连接成功后再调用 `WaitForNotification()` 或 `WaitForNotificationAsync()`。异步等待在调用时绑定到当前连接，可和读写同时进行。每个客户端最多可登记 64 个异步等待，并保留最多 128 条待取通知，缓冲区满时先丢弃最旧的一条。断开或会话释放时，待取通知被清空，正在等待的调用返回 `DISCONNECTED`。

Apple 平台用同一个回调交付读取结果和推送通知，读取同一个正在订阅的特征会返回 `BUSY`。可以先关闭该特征的订阅再读。

## 系统支持和错误

`IsCurrentSystemSupported() noexcept` 查询当前构建默认后端提供的能力。`GetStatus()` 查询当前能看到的硬件、电源和权限。系统尚未提供的状态字段显示为 `UNKNOWN`。操作成功后可以用 `Value()` 取值。失败时，`GetError()` 用于程序分支，`Message()` 提供可读的错误说明。

- `UNSUPPORTED` 表示当前构建或系统缺少相应能力。
- `HOST_NOT_READY` 表示 Android 或 HarmonyOS 应用还需要注册自己的蓝牙宿主。
- `WRONG_THREAD` 表示应用线程需要使用相应的 `Async` 方法。
- `NO_ADAPTER`、`POWERED_OFF` 和 `PERMISSION_DENIED` 分别表示缺少适配器、蓝牙关闭和权限不足。
- `AMBIGUOUS` 表示服务扫描有多个匹配项。用 `ScanForService()` 列出候选。
- `AMBIGUOUS_CHARACTERISTIC` 表示设备上有多个特征使用同一个 UUID。用 `GetServices()` 查看它们所属的服务。

- Apple 平台走 CoreBluetooth。宿主需在 `Info.plist` 声明 `NSBluetoothAlwaysUsageDescription`。首次扫描可触发系统授权，查询状态本身不会发起授权。沙盒 macOS 应用还需允许蓝牙设备访问。
- Linux 使用 BlueZ。运行用户需要系统 D-Bus 对 `org.bluez` 的访问权限。其他系统部署了兼容的 BlueZ 服务和 GIO 时，可以用 CMake 的 `-DXOS_BLUETOOTH_BLUEZ=ON` 选择该后端。
- Windows 使用 C++/WinRT。Windows 10 2004 起可读取广播地址类型，较早的运行时会按设备地址查找。请使用包含 C++/WinRT 头文件的 Windows SDK 和适配目标架构的构建。打包应用需在 `Package.appxmanifest` 声明 `bluetooth` 能力。 [Windows SDK 版本说明](https://learn.microsoft.com/en-us/uwp/api/windows.devices.bluetooth.advertisement.bluetoothleadvertisementreceivedeventargs)
- Android 使用 NDK 与 Android SDK。编译 SDK 至少为 33，运行设备至少为 Android 6.0（API 23）。将 `backend/android/host/src/main/java` 加入应用 Java 源目录。从应用 JNI 初始化入口调用 `XOS::Bluetooth::InitializeAndroidBluetooth(env, context)`，声明并请求系统蓝牙权限。Android 12 起需要 `BLUETOOTH_SCAN` 和 `BLUETOOTH_CONNECT`，旧版本的扫描需要位置权限。Android UI 线程请使用异步操作。开启 R8 时保留 `org.xos.bluetooth.BluetoothHost` 类及其成员。
- HarmonyOS 和 OpenHarmony 使用 ConnectivityKit 应用宿主，支持扫描、连接、服务发现、读写、通知和指示。带 Node-API 的构建可在应用启动时安装宿主。仅有公开蓝牙 NDK 时，构建提供 API 13 起的开关查询并报告 `PARTIALLY_SUPPORTED`。 [HarmonyOS 接入](#harmonyos-接入)
- 其他系统的默认构建报告 `UNSUPPORTED`。若系统、应用宿主或外接控制器能提供蓝牙通信，可继承 `Backend` 并传给 `Client(std::make_unique<YourBackend>())`，使用相同的同步和异步接口。可编译性取决于目标上的 C++20 标准库与线程支持。

## HarmonyOS 接入

将 `backend/harmonyos/host` 中的两个 `.ets` 文件放进应用的 ArkTS 源码目录。应用的 native addon 链接 `XOS::Bluetooth`，在已有的 Node-API 初始化函数中导出蓝牙绑定。

```cpp
#include <components/io-bluetooth/backend/harmonyos/harmony-host.h>

napi_value Init(napi_env env, napi_value exports) {
    return XOS::Bluetooth::ExportHarmonyBluetooth(env, exports);
}
```

在 ArkTS 入口用应用的 native addon 安装宿主。addon 的类型声明可用 `BluetoothHost.ets` 中的 `BluetoothNative` 接口描述这四个导出。

```ts
import native from 'libentry.so';
import { InstallBluetoothHost } from './BluetoothHost';

const bluetoothStatus = InstallBluetoothHost(native); // 0 表示安装成功。
```

在 `module.json5` 中声明 `ohos.permission.ACCESS_BLUETOOTH`，按系统要求在应用界面申请授权。界面线程上的蓝牙操作使用 `Async` 接口，在工作线程可以使用同步接口。 [ConnectivityKit BLE](https://developer.huawei.com/consumer/en/doc/harmonyos-references/js-apis-bluetooth-ble/) · [Node-API 线程约束](https://developer.huawei.com/consumer/en/doc/harmonyos-guides/napi-faq-about-common-basic/)

## 验证

```sh
python3 benchmark/run-clean.py --io_bluetooth_only=y -- xmake test io_bluetooth_tests/client
```

回归测试使用内存中的后端，覆盖 UUID、异步命令顺序、队列满载、输入生命周期、服务筛选、宿主回复校验，以及通知超时、断开和重连。验证系统蓝牙需要相应的系统与 BLE 外设。

[参考设计 SimpleBLE](https://docs.simpleble.org/simpleble/api) · [BlueZ GATT](https://github.com/bluez/bluez/blob/master/doc/org.bluez.GattCharacteristic.rst) · [Android 蓝牙权限](https://developer.android.com/develop/connectivity/bluetooth/bt-permissions) · [HarmonyOS 蓝牙 NDK](https://developer.huawei.com/consumer/en/doc/harmonyos-references/capi-oh-bluetooth-h/)
