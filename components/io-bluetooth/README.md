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

下面读取标准电池服务。`180F` 是电池服务 UUID，`2A19` 是电量特征值 UUID。设备使用其他 UUID 时，可先连上并用 `GetServices()` 查看可用服务和读写能力。

```cpp
#include <components/io-bluetooth/bluetooth.h>

#include <algorithm>
#include <iostream>
#include <string_view>

namespace Bluetooth = XOS::Bluetooth;

int main() {
    if (Bluetooth::IsCurrentSystemSupported() == XOS::SystemSupport::UNSUPPORTED) {
        std::cerr << "This build has no native Bluetooth backend.\n";
        return 1;
    }

    const auto fail = [](Bluetooth::Error error) {
        std::cerr << Bluetooth::ErrorMessage(error) << '\n';
        return 1;
    };
    Bluetooth::Client client;
    const auto status = client.GetStatus();
    if (!status) {
        return fail(status.GetError());
    }
    if (status.Value().access_ == Bluetooth::Access::DENIED) {
        return fail(Bluetooth::Error::PERMISSION_DENIED);
    }
    if (status.Value().power_ == Bluetooth::Power::OFF) {
        return fail(Bluetooth::Error::POWERED_OFF);
    }

    const auto scan = client.Scan();
    if (!scan) {
        return fail(scan.GetError());
    }
    constexpr std::string_view battery = "0000180f-0000-1000-8000-00805f9b34fb";
    const auto& devices = scan.Value();
    const auto device = std::find_if(devices.begin(), devices.end(), [&](const auto& item) {
        return std::find(item.advertised_services_.begin(), item.advertised_services_.end(), battery)
            != item.advertised_services_.end();
    });
    if (device == devices.end()) {
        return fail(Bluetooth::Error::NOT_FOUND);
    }

    const auto connected = client.Connect(*device);
    if (!connected) {
        return fail(connected.GetError());
    }
    const auto value = client.Read("180F", "2A19");
    if (!value) {
        return fail(value.GetError());
    }
    if (!value.Value().empty()) {
        std::cout << static_cast<int>(value.Value().front()) << "%\n";
    }
}
```

部分设备在广告里省略服务 UUID。此时可以根据扫描结果中的名称让用户选择设备，再连接并发现服务。`Device::id_` 由系统生成，请把当前客户端扫描返回的 `Device` 原样传给 `Connect()`。

## 异步使用

每个操作都有一个 `Async` 版本，返回 `std::future<Result<T>>`。UI 线程可以先发起请求，再在工作线程或事件循环中检查结果。以下函数展示了调用顺序。

```cpp
#include <components/io-bluetooth/bluetooth.h>

namespace Bluetooth = XOS::Bluetooth;

Bluetooth::Result<Bluetooth::Bytes> ReadBattery(
    Bluetooth::Client& client, const Bluetooth::Device& selected) {
    auto connecting = client.ConnectAsync(selected);
    // 在应用的工作线程等待结果。界面可以继续响应事件。
    const auto connected = connecting.get();
    if (!connected) {
        return connected.GetError();
    }
    return client.ReadAsync("180F", "2A19").get();
}
```

同一 `Client` 上的扫描和 GATT 操作串行执行。前后依赖的操作应在上一步完成后再发起。异步方法会持有必要的输入和会话，`Client` 提前离开作用域时，已经发出的请求仍可完成。请保存返回的 future，直接丢弃 `std::async` 的 future 可能在调用线程上等待任务退出。

## 写入与接收通知

连接成功后，向自己的设备特征写入数据。默认等待远端确认，设备仅支持无响应写入时传入 `Bluetooth::WriteMode::WITHOUT_RESPONSE`。单次写入长度由目标设备和系统 GATT API 决定。

```cpp
const Bluetooth::Bytes command{0x01, 0x02};
const auto written = client.Write(serviceUuid, commandUuid, command);
if (!written) {
    std::cerr << Bluetooth::ErrorMessage(written.GetError()) << '\n';
}

if (const auto subscribed = client.SetNotifications(serviceUuid, eventUuid); subscribed) {
    auto incoming = client.WaitForNotificationAsync();
    // 从工作线程取得结果。
    if (const auto update = incoming.get(); update) {
        const auto& bytes = update.Value().value_;
        std::cout << bytes.size() << " bytes\n";
    }
}
```

通知等待可以和读写同时进行。每个客户端保留最多 128 条待取通知，队列满时先丢弃最旧的一条。`SetNotifications(serviceUuid, eventUuid, false)` 关闭订阅。断开后待取通知被清空，正在等待的调用返回 `DISCONNECTED`。Apple 平台用同一个回调交付读取结果和推送通知，读取同一个正在订阅的特征会返回 `BUSY`。可以先关闭该特征的订阅再读。

## 系统支持和错误

`IsCurrentSystemSupported() noexcept` 查询当前构建默认后端提供的能力。`GetStatus()` 查询当前能看到的硬件、电源和权限。系统可能只提供其中一部分，未能确定的字段返回 `UNKNOWN`。从 `Result` 取值前先判断成功，失败时用 `GetError()` 和 `ErrorMessage()`。

- Apple 平台走 CoreBluetooth。宿主需在 `Info.plist` 声明 `NSBluetoothAlwaysUsageDescription`。首次扫描可触发系统授权，查询状态本身不会发起授权。沙盒 macOS 应用还需允许蓝牙设备访问。
- Linux 使用 BlueZ。运行用户需要系统 D-Bus 对 `org.bluez` 的访问权限。其他系统部署了兼容的 BlueZ 服务和 GIO 时，可以用 CMake 的 `-DXOS_BLUETOOTH_BLUEZ=ON` 选择该后端。
- Windows 使用 C++/WinRT。扫描中读取广播地址类型需要 Windows 10 2004 或更新版本。请使用包含 C++/WinRT 头文件的 Windows SDK 和适配目标架构的构建。打包应用需在 `Package.appxmanifest` 声明 `bluetooth` 能力。 [Windows SDK 版本说明](https://learn.microsoft.com/en-us/uwp/api/windows.devices.bluetooth.advertisement.bluetoothleadvertisementreceivedeventargs)
- Android 使用 NDK 与 Android SDK。编译 SDK 至少为 33，运行设备至少为 Android 6.0（API 23）。将 `backend/android/host/src/main/java` 加入应用 Java 源目录。从应用 JNI 初始化入口调用 `XOS::Bluetooth::InitializeAndroidBluetooth(env, context)`，声明并请求系统蓝牙权限。Android 12 起需要 `BLUETOOTH_SCAN` 和 `BLUETOOTH_CONNECT`，旧版本的扫描需要位置权限。Android UI 线程请使用异步操作。开启 R8 时保留 `org.xos.bluetooth.BluetoothHost` 类及其成员。
- HarmonyOS 有 NDK 状态查询后端。带有公开蓝牙 NDK 头文件的构建报告 `PARTIALLY_SUPPORTED`，运行时开关查询要求 API 13。GATT 通信还需要宿主提供后端。
- 其他系统的默认构建报告 `UNSUPPORTED`。若系统、应用宿主或外接控制器能提供蓝牙通信，可继承 `Backend` 并传给 `Client(std::make_unique<YourBackend>())`，使用相同的同步和异步接口。可编译性取决于目标上的 C++20 标准库与线程支持。

## 验证

```sh
python3 benchmark/run-clean.py --io_bluetooth_only=y -- xmake test io_bluetooth_tests/client
```

回归测试使用内存中的后端，覆盖 UUID、同步和异步结果、输入生命周期、通知等待以及断开。验证系统蓝牙需要相应的系统与 BLE 外设。

[参考设计 SimpleBLE](https://docs.simpleble.org/simpleble/api) · [BlueZ GATT](https://github.com/bluez/bluez/blob/master/doc/org.bluez.GattCharacteristic.rst) · [Android 蓝牙权限](https://developer.android.com/develop/connectivity/bluetooth/bt-permissions) · [HarmonyOS 蓝牙 NDK](https://developer.huawei.com/consumer/en/doc/harmonyos-references/capi-oh-bluetooth-h/)
