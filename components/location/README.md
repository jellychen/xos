# Location

`location` 是一个 C++20 定位组件。它提供系统定位、外接 GPS 数据接入、状态查询、超时和取消。xmake 项目使用 `add_deps("location")`，应用包含 `components/location/location.h`。

## 查询系统状态

```cpp
#include "components/location/location.h"

namespace GPS = XOS::Location;

const auto support = GPS::IsCurrentSystemSupported();
const auto status = GPS::GetLocationStatus();

if (status.services_ == GPS::LocationServiceStatus::DISABLED) {
    // 告知用户到系统设置中开启定位服务。
}
if (status.permission_ == GPS::LocationPermissionStatus::DENIED) {
    // 告知用户检查该应用的定位权限。
}
```

`IsCurrentSystemSupported()` 只查询构建能力，可在打开系统服务前调用。`SUPPORTED` 表示构建包含系统后端。`PARTIALLY_SUPPORTED` 表示可以接入外部数据源，或通过浏览器异步定位。`GetLocationStatus()` 还会读取系统开关和应用授权。系统未提供查询能力，或当前服务不可达时，相应字段为 `UNKNOWN`。这三个状态可以分别判断。查询不会请求权限或获取坐标。

同一状态也可以通过 `GetLocationStatusAsync()` 返回 Future，或者由 `GetLocationStatusWithCallback(callback)` 交付。浏览器的异步状态查询使用 Permissions API 获取站点授权状态。设备的定位总开关在浏览器中为 `UNKNOWN`。浏览器系统定位和权限查询的回调在页面主线程执行。

## 获取坐标

```cpp
#include "components/location/location.h"
#include <iostream>

namespace GPS = XOS::Location;

void ShowPosition(GPS::PositionResult result) {
    if (!result) {
        std::cerr << GPS::DescribeError(result.GetError()) << '\n';
        return;
    }

    const auto& fix = result.GetValue();
    std::cout << fix.latitude_ << ", " << fix.longitude_ << '\n';
}

void Example() {
    using namespace std::chrono_literals;

    GPS::RequestOptions options;
    options.timeout_ = 10s;
    options.maximum_age_ = 2s;
    options.high_accuracy_ = true;

    ShowPosition(GPS::GetCurrentPosition(options));                  // 同步调用

    auto future = GPS::GetCurrentPositionAsync(options);              // Promise/Future
    ShowPosition(future.Get());

    GPS::GetCurrentPositionWithCallback(ShowPosition, options);       // 回调
}
```

坐标使用 WGS 84。高度、精度、速度和航向在系统提供时才有值。`high_accuracy_` 是对系统的精度偏好。系统可能使用卫星、Wi-Fi 或其他来源。`source_` 给出系统已披露的来源。

原生系统上，回调可能在工作线程执行。界面代码应将更新切回 UI 线程。Future 析构不会等待。浏览器的系统定位需要回到事件循环，因此应使用回调或等 `IsReady()` 后再调用 `Get()`。浏览器中的同步系统定位和未就绪的 Future 都返回 `WOULD_BLOCK`。WASI 等无工作线程的目标可直接读取宿主提供的当前数据。

调用时可传入 `GPS::Cancellation`，随后通过该句柄的任何副本调用 `Cancel()`。内置后端会检查取消信号并清理本次请求的订阅。权限拒绝、服务关闭、数据错误、超时和取消有独立的错误码。

## 各系统接入

- **macOS、iOS、tvOS、watchOS、visionOS** 使用 Core Location。应用应在 `Info.plist` 中配置定位用途说明。macOS 使用 `NSLocationUsageDescription`，前台授权使用 `NSLocationWhenInUseUsageDescription`。沙盒应用需要相应的位置授权配置。可在主线程调用 `GPS::Apple::RequestLocationPermission()`。声明在 `components/location/backend/apple/permission.h`。等待系统授权后再请求坐标。[Apple 定位权限说明](https://developer.apple.com/documentation/corelocation/requesting-authorization-to-use-location-services)
- **Windows** 优先使用 Windows Runtime。应用在前台 UI 线程调用 `Geolocator::RequestAccessAsync()` 获取权限，打包应用应声明 `location` capability。构建未提供 C++/WinRT 头文件时，可以使用存在于 Windows SDK 或 MinGW 中的桌面 Location API。这一路径依赖目标系统仍提供 Win32 定位服务。Windows 将系统关闭和应用拒绝合并报告时，服务开关字段保持为 `UNKNOWN`。[Windows 定位状态说明](https://learn.microsoft.com/en-us/uwp/api/windows.devices.geolocation.positionstatus)
- **Linux 及提供 GeoClue 2 的 Unix 系统** 使用系统 D-Bus。构建时通过 pkg-config 查找 `gio-2.0`，运行时由 GeoClue 处理定位和授权。将 `options.desktop_id_` 设置为已注册的应用桌面 ID，例如 `org.example.App`。GeoClue 没有统一的系统定位总开关或只读应用授权查询。服务公开可用精度时，模块可以报告服务已启用。
- **Android** 使用 LocationManager。将 `backend/android/LocationBridge.java` 加入应用，在加载链接了 `location` 的 JNI 动态库后调用 `org.xos.location.LocationBridge.Install(context)`。应用声明并请求 `ACCESS_COARSE_LOCATION`，需要高精度时同时申请 `ACCESS_FINE_LOCATION`。启用代码压缩时应用同目录的 `proguard-rules.pro`。
- **HarmonyOS** 使用 API 13 及以上的 Location Kit NDK。应用应声明并申请 `ohos.permission.APPROXIMATELY_LOCATION`，需要精确定位时还要申请 `ohos.permission.LOCATION`。较老版本可通过自定义来源接入。
- **Web** 使用 Emscripten 和浏览器 Geolocation API。宿主页面须运行在安全上下文，并允许站点使用定位。
- **其他 C++20 目标** 可通过自定义来源获取定位。没有可用的系统后端时，默认定位返回 `UNSUPPORTED`。

各系统实现放在 `backend/` 下。Apple 系统各有自己的 SDK 适配目录，共用 `backend/apple` 的定位实现。D-Bus 可用的 Unix 系统复用 GeoClue 后端。组件独立实现，零 Qt 依赖。[Qt Positioning 后端参考](https://doc.qt.io/qt-6/qtpositioning-plugins.html)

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
// 使用同一套 GetCurrentPosition、GetCurrentPositionAsync 或回调接口读取这个来源。
```

也可以直接给 `options.provider_` 赋值，接入应用已有的定位服务。自定义来源应遵守传入的单调时钟截止时间、缓存年龄和取消信号。

## 构建和验证

```sh
python3 benchmark/run-clean.py --location_only=y -- xmake test 'location_tests/*'
```
