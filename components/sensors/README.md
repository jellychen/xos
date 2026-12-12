# XOS Sensors

C++20 跨平台传感器模块。应用统一通过 `XOS::Sensors` 查询和读取设备传感器。各系统的构建入口位于 `backend/<系统>/xmake.lua`，公共接口只依赖标准库和仓库的 `Common::Result`。

## 直接读取一次

```cpp
#include <components/sensors/sensors.h>
#include <iostream>

int main() {
    using namespace XOS::Sensors;

    const auto reading = ReadSensor(Kind::ACCELEROMETER);
    if (!reading) {
        std::cerr << reading.GetError().Message() << '\n';
        return 1;
    }

    if (const auto* acceleration = reading.GetValue().As<Vector>()) {
        std::cout << acceleration->x_ << ' ' << acceleration->y_ << ' '
                  << acceleration->z_ << " m/s²\n";
    }
}
```

`ReadSensor()` 自动选用默认设备，默认等待一秒。`Sensor::Start()` 适合反复读取或选择指定设备。使用 `Read()` 等待下一条，`Poll()` 只检查已经到达的读数，`ReadBatch()` 等到第一条后继续取出已经到达的读数。会话销毁时自动关闭。

## 查系统、设备和权限

```cpp
#include <components/sensors/sensors.h>
#include <iostream>

void CheckLight() {
    using namespace XOS::Sensors;
    if (IsCurrentSystemSupported() == XOS::SystemSupport::UNSUPPORTED) {
        std::cout << "当前系统不支持传感器\n";
        return;
    }

    const auto light = HasSensor(Kind::LIGHT);
    if (!light) {
        std::cerr << light.GetError().Message() << '\n';
    } else if (!light.GetValue()) {
        std::cout << "没有发现光照传感器\n";
    } else if (const auto access = CheckSensor(Kind::LIGHT); !access) {
        std::cerr << access.GetError().Message() << '\n';
    } else {
        std::cout << "光照传感器可用\n";
    }
}
```

- `IsCurrentSystemSupported()` 查询当前构建和运行环境的接入级别，不会打开硬件或请求权限。返回 `SUPPORTED` 或 `PARTIALLY_SUPPORTED` 时，可以继续查具体设备。
- `HasSensor(Kind::LIGHT)` 查询当前系统是否报告光照传感器。先检查查询结果是否成功，再取其中的布尔值。
- `GetSensorInfo(Kind::LIGHT)` 返回默认设备的描述、标识符、已知采样范围、输出范围和可选能力。
- `ListSensors()` 返回当前目录中的所有设备和衍生传感器。标识符可传给 `Sensor::Start(options, id)`。
- `CheckSensor(Kind::LIGHT)` 实际启动设备、等待一条有效数据并关闭。设备权限、驱动未就绪、真实硬件缺失或超时会返回相应错误。系统可能在打开设备时发起授权。浏览器列出的构造器和 iPhone 的接近传感器候选都需要实际打开才能确认。

`SensorInfo::Supports(Feature::ACCELERATION_MODE)` 可以查询能否选择重力或用户加速度。采样频率、量程和视场角以设备报告的内容为准。采样频率请求使用 Hz。若平台只提供快照，频率表示应用读取频率。

## 异步回调和 Future

```cpp
#include <components/sensors/sensors.h>
#include <iostream>

int main() {
    using namespace XOS::Sensors;

    auto stream = Subscribe(
        Kind::LIGHT,
        [](const Reading& reading) {
            if (const auto* lux = reading.As<double>()) {
                std::cout << *lux << " lx\n";
            }
            return true;
        },
        [](const Error& error) {
            std::cerr << error.Message() << '\n';
        });

    if (!stream) {
        std::cerr << stream.GetError().Message() << '\n';
        return 1;
    }

    // 桌面命令行示例。等待加速度读数期间，光照订阅保持有效。
    auto pending = ReadSensorAsync(Kind::ACCELEROMETER);
    auto reading = pending.get();
    if (!reading) {
        std::cerr << reading.GetError().Message() << '\n';
    }
    stream.GetValue()->Stop();
    return reading ? 0 : 1;
}
```

`Subscribe()` 返回订阅句柄。保留句柄即可接收连续读数。默认等待首条读数最多一秒，之后即使数值长期没有变化也会保持订阅。显式传入超时会限制首条读数及后续每两条读数之间的等待时间。回调返回 `false` 时结束订阅，也可以调用 `Stop()` 请求停止。

如果系统没有可用后端，`Subscribe()` 会直接返回 `UNSUPPORTED_PLATFORM`，不创建工作线程，也不调用回调。`ReadSensorAsync()` 会返回已经就绪的 Future，调用 `get()` 能立即取得同一错误。

成功取得订阅句柄后，异步启动失败或设备断开时会调用错误回调。也可以在 `IsRunning()` 返回 `false` 后通过 `GetError()` 取得最终错误，正常结束或取消时返回空值。

`ReadingFuture` 在提供标准 Future 的平台上是 `std::future<Result<Reading>>` 的别名。没有标准 Future 的单线程运行时提供同名的立即失败结果。两者都可以用 `auto` 接收，通过 `pending.wait_for(std::chrono::milliseconds(0)) == FutureStatus::ready` 查询，再用 `get()` 消费一次。

原生订阅通常在工作线程串行执行回调。需要更新界面时，通过宿主 UI 的调度器提交更新。浏览器回调在事件循环执行，Future 需要先用 `wait_for(std::chrono::milliseconds(0))` 确认可读，再调用 `get()`。iPhone 的 UIKit 接近传感器在主线程执行异步回调。该传感器的 Future 在主线程也需要检查就绪状态，同步会话应在主线程创建、轮询和释放。

## 读数类型

- `ACCELEROMETER` 返回 `Vector`，单位 m/s²。 `GYROSCOPE` 返回 `Vector`，单位 °/s。 `MAGNETOMETER` 返回 `Vector`，单位 T。
- `ROTATION` 和 `TILT` 返回 `Vector`，单位为度。 `ORIENTATION` 返回 `Orientation`。
- `LIGHT` 返回以 lx 表示的 `double`。 `AMBIENT_LIGHT` 返回 `LightLevel`。 `AMBIENT_TEMPERATURE` 返回以摄氏度表示的 `double`。
- `COMPASS` 返回 `Compass`。 `HUMIDITY` 返回 `Humidity`。 `PRESSURE` 返回以 Pa 表示的 `Pressure`。 `PROXIMITY` 返回布尔值。
- `CUSTOM` 由应用通过 `Backend::Discover()` 和 `Backend::Open()` 注册到自己的提供者里。 `Sensor(Kind::CUSTOM, backend).StartCustom(...)` 按类型名选择端点。自定义值由 `std::vector<double>` 表示。

加速度、角速度和磁场默认使用设备坐标。应用可以提供屏幕角度，在会话中调用 `SetDisplayOrientation()` 更新角度。设置 `skip_duplicates_` 会跳过连续相同读数。安装 `SetFilter()` 可再执行应用自己的过滤。倾斜传感器可用 `CalibrateTilt()` 将最近一次测量设为零。传感器提供不了的附加读数，例如气温或绝对湿度，用 `std::nullopt` 表达。

## 系统接入范围

下表列出默认系统后端。传感器是否存在由设备、驱动和权限决定。系统支持某类传感器但没有找到设备时，`HasSensor()` 成功返回 `false`，读取时返回 `NOT_FOUND`。系统后端不可用时，查询、打开和读取均返回 `UNSUPPORTED_PLATFORM`。

| 系统 | `IsCurrentSystemSupported()` | 数据来源与限制 |
| --- | --- | --- |
| Windows | `SUPPORTED` | MSVC 或 clang-cl 加 C++/WinRT，读取默认运动、光照、罗盘、方向和气压设备。缺少所需 SDK 或链接库时返回 `UNSUPPORTED`。 |
| macOS | `PARTIALLY_SUPPORTED` | macOS 14 起可读取兼容耳机的加速度、角速度和相对姿态。更早版本返回 `UNSUPPORTED`。 |
| Linux | `SUPPORTED` | Industrial I/O 的 sysfs 通道。读取三轴运动、磁场、光照、明确标为环境温度的温度通道、湿度和气压，保留驱动全局采样配置。 |
| Android、Wear OS | `SUPPORTED` | NDK Sensor Manager 提供的运动、磁场、光照、气压、环境温度、湿度和接近。接近采用零距离约定。高频与后台采样受系统限制。 |
| iOS、iPadOS | `SUPPORTED` | Core Motion 运动、磁场、磁航向和气压。仅 iPhone 另提供 UIKit 接近候选。 |
| watchOS | `PARTIALLY_SUPPORTED` | Core Motion 在手表上提供的运动和气压端点。 |
| visionOS | `PARTIALLY_SUPPORTED` | Core Motion 暴露的加速度、角速度和相对姿态。排除磁力计、罗盘和气压计。 |
| HarmonyOS / OpenHarmony | `SUPPORTED` | API 11 起使用 Sensor Service Kit。缺少所需头文件或链接库时返回 `UNSUPPORTED`。同一类型已有会话时返回 `BUSY`。 |
| Emscripten | `PARTIALLY_SUPPORTED` | 需要安全上下文和至少一个可访问的 Generic Sensor 构造器，否则返回 `UNSUPPORTED`。实际使用还受浏览器授权和 Permissions Policy 约束。 |
| tvOS、FreeBSD、NetBSD、OpenBSD、DragonFly BSD、BSD | `UNSUPPORTED` | 当前未接入系统硬件服务，使用可移植后端。 |
| Solaris、AIX、Haiku、Cygwin、Generic、未知目标 | `UNSUPPORTED` | 使用可移植后端。 |
| WASI | `UNSUPPORTED` | 可传入应用自己的同步提供者，支持轮询。没有后台调度器时，自定义提供者的异步请求返回 `UNSUPPORTED_FEATURE`。 |

使用 Apple Core Motion 的宿主需要在 Info.plist 设置 `NSMotionUsageDescription`。HarmonyOS / OpenHarmony 宿主按系统要求申请加速度计和陀螺仪权限。

应用也可通过 `Sensor(kind, backend)`、`ListSensors(backend)` 等接口传入自己的 `Backend`。系统支持查询只描述默认后端，自定义提供者在系统返回 `UNSUPPORTED` 时仍然可用。

已发现的原生光照或加速度端点也会提供对应的环境光等级、设备方向、无航向旋转或倾斜候选。

传感器种类、硬件能力与错误行为参考 [Qt Sensors C++ 接口](https://doc.qt.io/qt-6/qtsensors-cpp.html) 和 [Qt Sensors 通用后端](https://doc.qt.io/qt-6/genericbackend.html)。模块从头实现，无 Qt 链接依赖。Qt 对象、QML 类型、插件 ABI 和旧版 Qt 5 专用后端不在该 C++ API 的兼容范围内。

## 构建和测试

从仓库根目录构建。

```sh
xmake f --sensors_only=y
xmake build sensors
python3 benchmark/run-clean.py --sensors_only=y
python3 benchmark/run-clean.py --sensors_only=y --sensors_portable=y
xmake lua benchmark/sensors/platform-check.lua
```

也可以从模块目录直接构建。

```sh
xmake f -P components/sensors
xmake build -P components/sensors sensors
```

在仓库的其他 xmake 目标中使用 `add_deps("sensors")`。配置 `--sensors_portable=y` 可为目标显式选择可移植后端。平台选择测试无需目标 SDK，只检查名称解析和构建入口。编译目标程序需要相应的 C++20 工具链和 SDK。

常规构建按 Xmake 目标平台选择后端。Wear OS 使用 `-p android --target_os=wearos`，iPadOS 使用 `-p iphoneos --target_os=ipados`，tvOS 使用 `-p appletvos`，visionOS 使用 `-p applexros`。通用交叉工具链用 `-p cross --target_os=<系统名>` 指定目标，例如 `--target_os="DragonFly BSD"`。WASI 工具链优先于普通 WebAssembly 后端。

## 处理错误

`Error::code_` 用于程序分支，`Message()` 用于日志或错误展示，`native_code_` 保留系统状态码。`CanRetryRead()` 标识可以继续等待的读数错误。`Read()` 在时限内自动重试暂时忙碌或无效样本，`Read(0ms)` 只尝试一次。设备断开会关闭会话，之后可以再次调用 `Start()`。

`ReadBatch()` 会保留已接受的读数。如果后续读取失败，下一次 `Poll()` 会报告该错误。停止或重新启动会话时会清除这条诊断。
