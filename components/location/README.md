# Location

在 xmake 目标中加上 `add_deps("location")`。应用只需包含 `components/location/location.h` 就能查询状态和获取坐标。系统权限和初始化见下方「各系统接入」。

## 获取一次位置

```cpp
#include "components/location/location.h"

#include <iostream>

namespace GPS = XOS::Location;

void ShowPosition(const GPS::PositionResult& result) {
    if (!result) {
        std::cerr << GPS::DescribeError(result) << '\n';
        return;
    }

    const auto& position = result.GetValue();
    std::cout << position.latitude_ << ", " << position.longitude_ << '\n';
}

int main() {
    ShowPosition(GPS::GetCurrentPosition());
}
```

## 异步获取位置

用同一个 `GetCurrentPositionAsync`。带回调就交给回调处理，省略回调就拿到 Future。

```cpp
GPS::GetCurrentPositionAsync(ShowPosition);  // 回调

auto future = GPS::GetCurrentPositionAsync();
ShowPosition(future.Get());                 // Future
```

界面代码通常用回调。原生回调可能在工作线程执行，更新界面时切回 UI 线程。浏览器系统定位用异步接口，回调在页面主线程执行。浏览器中的 Future 可在 `IsReady()` 为真时读取，提前调用 `Get()` 会返回 `WOULD_BLOCK`。浏览器提供定位 API 时，同步定位返回 `WOULD_BLOCK`，缺少该 API 时返回 `UNSUPPORTED`。

## 查看系统、开关和权限

```cpp
const auto status = GPS::GetLocationStatus();

if (status.support_ == XOS::SystemSupport::UNSUPPORTED) {
    std::cout << "当前系统不支持定位。\n";
} else if (status.services_ == GPS::LocationServiceStatus::DISABLED) {
    std::cout << "请在系统设置里开启定位。\n";
} else if (status.permission_ == GPS::LocationPermissionStatus::DENIED) {
    std::cout << "请允许这个应用使用定位。\n";
}
```

- 只查系统支持时，调用 `GPS::IsCurrentSystemSupported()`。原生后端返回 `SUPPORTED`，只支持异步定位的浏览器返回 `PARTIALLY_SUPPORTED`，没有系统定位后端时返回 `UNSUPPORTED`。
- 缺少后端时，三种状态查询均可得到 `support_ == XOS::SystemSupport::UNSUPPORTED` 的快照，开关和权限均为 `UNKNOWN`。三种默认定位请求均返回 `GPS::Error::UNSUPPORTED`。仍可显式传入外部 GPS 或宿主数据源。
- `services_` 是系统定位开关，`permission_` 是应用定位权限。平台无法查询时，相应状态为 `UNKNOWN`。查询不会弹出授权提示。
- `GetLocationStatusAsync(callback)` 通过回调交付状态，`GetLocationStatusAsync()` 返回 Future。浏览器可通过异步状态查询读取站点权限，设备总开关仍为 `UNKNOWN`。

## 需要更多控制时

默认请求新位置，最多等待 15 秒。需要调整时传入 `RequestOptions`，例如 `GPS::GetCurrentPosition({.timeout_ = std::chrono::seconds(5)})`。`maximum_age_` 控制缓存可用时间，`high_accuracy_` 启用系统的高精度偏好。

坐标使用 WGS 84。高度、精度、速度和航向由系统按需提供，`source_` 标记系统披露的定位来源。要取消请求，传入 `Cancellation` 后调用它的 `Cancel()`。需要按原因处理失败时，用 `result.GetError()` 读取错误码。

## 各系统接入

- **macOS、iOS、iPadOS、tvOS、watchOS、visionOS** 使用 Core Location。应用应在 `Info.plist` 中配置定位用途说明。macOS 使用 `NSLocationUsageDescription`，前台授权使用 `NSLocationWhenInUseUsageDescription`。沙盒应用需要相应的位置授权配置。可在主线程调用 `GPS::Apple::RequestLocationPermission()`。声明在 `components/location/backend/apple/permission.h`。等待系统授权后再请求坐标。[Apple 定位权限说明](https://developer.apple.com/documentation/corelocation/requesting-authorization-to-use-location-services)
- **Windows** 构建时检查目标 SDK 的 C++/WinRT 是否支持 C++20。检查通过时优先使用 Windows Runtime。应用在前台 UI 线程调用 `Geolocator::RequestAccessAsync()` 获取权限，打包应用应声明 `location` capability。头文件缺失或不兼容时，改用桌面 Location API，依赖目标系统仍提供 Win32 定位服务。Windows 将系统关闭和应用拒绝合并报告时，服务开关字段保持为 `UNKNOWN`。[Windows 定位状态说明](https://learn.microsoft.com/en-us/uwp/api/windows.devices.geolocation.positionstatus)
  包含 `windows.h` 后，请使用 `Error::LOCATION_SERVICE_DISABLED`，它与 `Error::SERVICE_DISABLED` 等值，且不与 Windows 服务宏冲突。
- **Linux、FreeBSD、NetBSD、OpenBSD、DragonFly BSD、BSD、Solaris、AIX、Haiku、Cygwin** 可通过系统 D-Bus 接入 GeoClue 2。构建时缺少目标平台的 `gio-2.0`，或系统总线确认未注册 GeoClue 时，返回 `UNSUPPORTED`。已注册但尚未启动的服务仍算支持。运行时的服务连接故障和权限问题会单独报告。把应用的桌面 ID 放进选项即可，例如 `GPS::GetCurrentPosition({.desktop_id_ = "org.example.App"})`。桌面 ID 是已注册的 `.desktop` 文件名去掉后缀。GeoClue 没有统一的系统定位总开关或只读应用授权查询。服务公开可用精度时，模块可以报告服务已启用。
- **Android、Wear OS** 使用 LocationManager。将 `backend/android/LocationBridge.java` 加入应用，在加载链接了 `location` 的 JNI 动态库后调用 `org.xos.location.LocationBridge.Install(context)`。应用声明并请求 `ACCESS_COARSE_LOCATION`，需要高精度时同时申请 `ACCESS_FINE_LOCATION`。启用代码压缩时应用同目录的 `proguard-rules.pro`。
- **HarmonyOS/OpenHarmony** 使用 API 13 及以上的 Location Kit NDK。缺少 SDK 头文件或运行时必需的接口时返回 `UNSUPPORTED`。应用应声明并申请 `ohos.permission.APPROXIMATELY_LOCATION`，需要精确定位时还要申请 `ohos.permission.LOCATION`。
- **Emscripten** 使用浏览器 Geolocation API。宿主页面须运行在安全上下文，并允许站点使用定位。
- **WASI、Generic 和未识别的 C++20 目标** 默认返回 `UNSUPPORTED`。WASI 下自定义来源可以直接交付已有数据。

每个系统在 `backend/` 下都有构建入口。交叉编译时用 `-p cross --target_os=<系统名>` 指定目标系统，例如 `--target_os=wearos`、`--target_os=ipados`、`--target_os=openharmony` 或 `--target_os=dragonflybsd`。仍需使用对应的交叉编译工具链。组件独立实现，零 Qt 依赖。[Qt Positioning 后端参考](https://doc.qt.io/qt-6/qtpositioning-plugins.html)

## 已有 GPS 或宿主定位数据

外接 GPS 的串口、蓝牙或网络读取器收到一行完整的 NMEA 数据时，可调用 `PositionFeed::PublishNmea()`。已有宿主定位数据时也可直接调用 `PositionFeed::Publish()`。组件校验 NMEA 校验和，支持 RMC、GGA、GNS 和 GLL。同一时刻、同一坐标的 NMEA 报告可以补全已有的高度、速度和航向。外部传输由调用方管理。

```cpp
#include "components/location/location.h"
#include "components/location/position-feed.h"

namespace GPS = XOS::Location;

GPS::PositionFeed receiver;
GPS::RequestOptions options;
options.provider_ = receiver.MakeProvider();
options.maximum_age_ = std::chrono::seconds(2);

// 把外接 GPS 收到的一行交给 receiver.PublishNmea(line)。
// 调用 GPS::GetCurrentPosition(options) 或 GPS::GetCurrentPositionAsync(options) 读取。
```

也可以直接给 `options.provider_` 赋值，接入应用已有的定位服务。自定义来源应遵守传入的单调时钟截止时间、缓存年龄和取消信号。

## 构建和验证

在仓库根目录用 PowerShell 单独构建和测试。测试查询系统支持状态，通过模拟通知和自定义来源验证定位结果，无需读取本机坐标。

```powershell
xmake f -P components/location -m release
xmake test -P components/location
xmake install -P components/location -o build/location-sdk location
```

使用仓库的临时构建目录执行测试。

```sh
python3 benchmark/run-clean.py --location_only=y -- xmake test 'location*tests/*'
```
