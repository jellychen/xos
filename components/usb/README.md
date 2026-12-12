# USB 主机访问

`XOS::Usb` 是独立的 C++20 USB 主机组件。它直接调用 IOKit、Linux usbfs、WinUSB 和 WebUSB。组件的构建与运行依赖目标系统 SDK，无需第三方 USB 库。应用包含 `<components/usb/usb.h>`，xmake 目标用 `add_deps("usb")` 接入。

## 列出设备和硬件信息

在仓库根目录运行。

```sh
xmake f -c --usb_only=y
xmake build usb_list
xmake run usb_list --details --strings
```

每行的 `1209:0001` 依次表示十六进制 VID 和 PID，都来自设备描述符。默认显示设备可用的总线、地址、速率与端口。加上 `--details` 可以查看配置、供电、接口、备用设置和端点。加上 `--strings` 可以读取厂商、产品和序列号，读取权限和字段是否存在取决于系统及设备。

C++ 中用 `XOS::Usb::ListDevices()` 得到已连接设备。每个 `Device` 可调用 `GetInfo()`、`GetConfigurations()`、`GetEndpoints()` 和 `ReadStrings()`。枚举无需预先知道 VID/PID，也无需占用接口。需要重复遍历时，重用同一批 `Device` 引用会保留快照。需要发现刚插入的设备时，再调用一次枚举。

## 频繁刷新设备列表

初始化时创建一次 `DeviceInventory`，之后用 `GetDevices()` 获取列表，或用 `Find(vid, pid)` 查找。macOS 会检查系统插拔通知，并在设备未变化时复用同一份数据。通知不可用时，`GetDevices()` 重新枚举，`Find()` 只扫描到第一个匹配设备，省去临时列表分配。调用 `Refresh()` 可强制重新枚举。

```cpp
auto inventory = XOS::Usb::DeviceInventory::Create();
if (!inventory) {
    return 1;
}
auto devices = inventory.GetValue().GetDevices();
if (!devices) {
    return 1;
}
for (const auto& device : devices.GetValue()) {
    const auto& info = device.GetInfo();
    std::cout << std::hex << info.vendor_id_ << ':' << info.product_id_ << '\n';
}
```

旧快照在刷新后仍可遍历。已拔出的设备无法继续打开。同一个 inventory 的调用需要串行执行，多处需要读同一批设备时可复制快照，复制只增加共享引用计数。

## 打开并传输

用设备协议中的 VID、PID、接口号和端点号替换示例值。三参数 `OpenDevice()` 在打开设备时声明指定接口，连接离开作用域时释放资源。

```cpp
#include <components/usb/usb.h>

#include <array>
#include <iostream>

int main() {
    using namespace XOS::Usb;
    auto device = OpenDevice(0x1209, 0x0001, 2);
    if (!device) {
        std::cerr << device.GetError().GetDiagnostic() << '\n';
        return 1;
    }

    std::array<std::uint8_t, 64> buffer{};
    const auto read = device.GetValue().ReadBulk(0x81, buffer);
    if (!read) {
        std::cerr << read.GetError().GetDiagnostic() << '\n';
        return 1;
    }
    std::cout << "Read " << read.GetValue() << " bytes\n";
}
```

- 对枚举得到的端点，用 `Read(endpoint, buffer)` 和 `Write(endpoint, buffer)` 按描述符选择批量或中断传输。明确知道端点地址时，也可直接调用 `ReadBulk()`、`WriteBulk()`、`ReadInterrupt()` 和 `WriteInterrupt()`。控制传输用 `ControlIn()` 和 `ControlOut()`。
- 重复 I/O 应复用已打开的 `DeviceHandle` 和调用方缓冲区。默认超时一秒，`std::chrono::milliseconds{0}` 表示不限时。成功返回实际字节数，短读是有效结果。出错时，`Error::transferred_` 保存后端报告的有效进度。Linux 同步 ioctl 可能无法报告超时前的部分进度。
- 当多个设备有相同 VID/PID 时，用 `ListDevices()` 按地址或序列号选中具体设备，再调用 `Device::Open()`。按 VID/PID 打开的便捷入口会在第一个匹配设备处停止搜索。
- 如果需要独立配置接口，请先调用两参数 `OpenDevice()`。接口声明、配置切换和关闭需要调用方与传输保持顺序。Linux 可显式启用自动分离内核驱动，缺省由系统驱动继续持有设备。

## 平台

- **macOS** 通过 IOKit 枚举和传输。能否打开设备取决于驱动占用和应用的系统权限；枚举与打开分别报告结果。
- **Linux** 从 sysfs 枚举，向 USB 设备节点发起 usbfs 请求。缺少 USB sysfs 目录时，枚举返回 `UNSUPPORTED`。写入和读取端点要求目标节点具备相应权限。 [Linux USB 文档](https://docs.kernel.org/driver-api/usb/usb.html)
- **Windows** 从 SetupAPI 枚举当前 PnP USB 设备。传输需要设备或复合设备功能注册 WinUSB 接口，并且应用能打开它。通过 `OpenSystemDevice()` 也可接收宿主已打开的兼容 WinUSB 文件句柄。 [WinUSB 文档](https://learn.microsoft.com/en-us/windows-hardware/drivers/usbcon/using-winusb-api-to-communicate-with-a-usb-device)
- **Android、Wear OS** 共用 Android 后端。设备需要具备 USB 主机能力。宿主先用 `UsbManager` 请求权限并打开设备，再通过 JNI 将 `UsbDeviceConnection.getFileDescriptor()` 传给 `OpenSystemDevice(fd)`。普通应用应使用宿主授权路径，系统也可能限制 sysfs 枚举。 [Android USB Host](https://developer.android.com/develop/connectivity/usb/host)
- **Emscripten** 用 `-p wasm` 构建。页面在 WebUSB 可用的安全上下文中，通过用户操作调用 `navigator.usb.requestDevice()`，授权后再执行 C++ USB 操作。没有 `navigator.usb` 时返回 `UNSUPPORTED`。实现使用 Asyncify，可以在无需共享内存的页面运行。已提交的请求超时后仍占用设备，直到浏览器完成该请求或连接关闭。 [WebUSB API](https://developer.mozilla.org/en-US/docs/Web/API/WebUSB_API)
- **iOS、iPadOS、watchOS、tvOS、visionOS、HarmonyOS/OpenHarmony、FreeBSD、NetBSD、OpenBSD、DragonFly BSD、BSD、Solaris、AIX、Haiku、Cygwin、WASI、Generic** 当前使用通用后端。应用照常包含 `usb.h`；创建上下文、枚举、创建 inventory 和打开设备返回 `ErrorCode::UNSUPPORTED`。

默认 `--usb_backend=auto` 按目标系统选后端。使用通用交叉工具链时，用 `-p cross --target_os=<目标系统>` 声明目标。`--usb_backend=none` 可强制使用通用后端，`--usb_backend=native` 则要求构建时有对应的 USB 后端。

本版公共接口覆盖同步控制、批量和中断传输。应用可按需重新枚举。异步传输队列、热插拔订阅和等时传输仍是待实现能力。设备协议由应用处理。

## 测试与基准

```sh
python3 benchmark/usb/check-platforms.py
python3 benchmark/run-clean.py --usb_only=y -- xmake test usb_tests/usb
python3 benchmark/run-clean.py --usb_only=y -- xmake test usb_inventory_tests/inventory
python3 benchmark/run-clean.py --usb_only=y --usb_backend=none -- xmake test usb_tests/usb
python3 benchmark/run-clean.py --usb_only=y -p wasm -- xmake test usb_webusb_tests/webusb
xmake build usb_enum_bench
xmake run usb_enum_bench
```

平台检查验证各目标选择的源文件和 WASI 构建选项。基准分别输出实时枚举、重复读取 inventory 和定向查找的平均耗时，并统计进程实际看到的设备数。WebUSB 测试使用 Node.js 模拟设备，验证描述符、UTF-8 字符串、读写和超时后的缓冲区保护。USB 传输吞吐量需要在相同系统、权限、设备和请求大小下对比。
