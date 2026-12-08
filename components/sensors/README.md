# XOS Sensors

C++20 跨平台传感器模块。应用统一通过 `XOS::Sensors` 查询和读取设备传感器。每个原生后端放在 `backend/<系统>/`，公共接口只依赖标准库和仓库的 `Common::Result`。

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

- `IsCurrentSystemSupported()` 返回 `XOS::SystemSupport`。它查询当前构建的系统接入级别，可以在启动时调用。
- `HasSensor(Kind::LIGHT)` 查询当前系统是否报告光照传感器。先检查查询结果是否成功，再取其中的布尔值。
- `GetSensorInfo(Kind::LIGHT)` 返回默认设备的描述、标识符、已知采样范围、输出范围和可选能力。
- `ListSensors()` 返回当前目录中的所有设备和衍生传感器。标识符可传给 `Sensor::Start(options, id)`。
- `CheckSensor(Kind::LIGHT)` 实际启动设备、等待一条有效数据并关闭。设备权限、驱动未就绪、真实硬件缺失或超时会返回相应错误。系统可能在打开设备时发起授权。浏览器列出的构造器和 iPhone 的接近传感器候选都需要实际打开才能确认。

`SensorInfo::Supports(Feature::ACCELERATION_MODE)` 可以查询能否选择重力或用户加速度。采样频率、量程和视场角以设备报告的内容为准。采样频率请求使用 Hz。若平台只提供快照，频率表示应用读取频率。

## 异步回调和 Future

```cpp
#include <components/sensors/sensors.h>
#include <iostream>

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
}

// 将 stream 保留在应用对象中，直到不需要再接收更新。
// stream.GetValue()->Stop();

auto pending = ReadSensorAsync(Kind::ACCELEROMETER);
auto reading = pending.get();  // 在允许等待的原生线程上获取结果
```

`Subscribe()` 返回订阅句柄。保留句柄即可接收连续读数。默认等待首条读数最多一秒，之后即使数值长期没有变化也会保持订阅。显式传入超时会限制首条读数及后续每两条读数之间的等待时间。回调返回 `false` 时结束订阅，也可以调用 `Stop()` 请求停止。

异步启动失败或设备断开时会调用错误回调。也可以在 `IsRunning()` 返回 `false` 后通过 `GetError()` 取得最终错误，正常结束或取消时返回空值。

原生订阅通常在工作线程串行执行回调。需要更新界面时，通过宿主 UI 的调度器提交更新。浏览器回调在事件循环执行，Future 需要先用 `wait_for(std::chrono::milliseconds(0))` 确认可读，再调用 `get()`。iPhone 的 UIKit 接近传感器在主线程执行异步回调。该传感器的 Future 在主线程也需要检查就绪状态，同步会话应在主线程创建、轮询和释放。

## 读数类型

- `ACCELEROMETER` 返回 `Vector`，单位 m/s²。 `GYROSCOPE` 返回 `Vector`，单位 °/s。 `MAGNETOMETER` 返回 `Vector`，单位 T。
- `ROTATION` 和 `TILT` 返回 `Vector`，单位为度。 `ORIENTATION` 返回 `Orientation`。
- `LIGHT` 返回以 lx 表示的 `double`。 `AMBIENT_LIGHT` 返回 `LightLevel`。 `AMBIENT_TEMPERATURE` 返回以摄氏度表示的 `double`。
- `COMPASS` 返回 `Compass`。 `HUMIDITY` 返回 `Humidity`。 `PRESSURE` 返回以 Pa 表示的 `Pressure`。 `PROXIMITY` 返回布尔值。
- `CUSTOM` 由应用通过 `Backend::Discover()` 和 `Backend::Open()` 注册到自己的提供者里。 `Sensor(Kind::CUSTOM, backend).StartCustom(...)` 按类型名选择端点。自定义值由 `std::vector<double>` 表示。

加速度、角速度和磁场默认使用设备坐标。应用可以提供屏幕角度，在会话中调用 `SetDisplayOrientation()` 更新角度。设置 `skip_duplicates_` 会跳过连续相同读数。安装 `SetFilter()` 可再执行应用自己的过滤。倾斜传感器可用 `CalibrateTilt()` 将最近一次测量设为零。传感器提供不了的附加读数，例如气温或绝对湿度，用 `std::nullopt` 表达。

## 系统接入范围

- **Android** 使用 NDK Sensor Manager。在系统支持的设备上读取运动、磁场、光照、气压、环境温度、湿度和接近。接近采用 Android 二值传感器的零距离约定。高频读数和后台采样受系统限制。
- **iOS / iPadOS** 使用 Core Motion 读取设备运动、磁场、磁航向和气压，iPhone 另通过 UIKit 提供接近候选。宿主需要在 Info.plist 设置 `NSMotionUsageDescription`。
- **Windows** 通过 MSVC 或 clang-cl 和 C++/WinRT 读取系统暴露的默认加速度计、陀螺仪、磁力计、光照计、罗盘、姿态、方向和气压计。需要含 C++/WinRT 头文件的 Windows SDK。
- **Linux** 从 Industrial I/O 的 sysfs 通道读取三轴运动、磁场、光照、明确标为环境温度的温度通道、湿度和气压。设备由内核驱动提供。模块不改写全局采样配置。
- **watchOS** 使用 Core Motion 读取手表报告的运动和气压端点。宿主需要配置运动访问说明。
- **macOS** 从 macOS 14 及以上版本提供兼容耳机的 Core Motion 加速度、角速度和相对姿态。需要兼容硬件和宿主的运动访问说明。
- **HarmonyOS / OpenHarmony** 通过 API 11 及以上的原生 Sensor Service Kit。宿主按系统要求申请加速度计和陀螺仪权限。原生服务按类型寻址。同类型已有本模块会话时，新会话会收到 `BUSY`。
- **浏览器 WebAssembly** 使用 Emscripten 和浏览器 Generic Sensor API。需要安全上下文和对应的浏览器 API、授权和 Permissions Policy。
- **其他构建目标** 使用可移植后端。原生硬件接口明确返回 `UNSUPPORTED_PLATFORM`。应用可传入实现了 `Backend` 的自定义提供者。没有后台调度器的 WASI 构建可使用同步和轮询接口。

已发现的原生光照或加速度端点也会提供对应的环境光等级、设备方向、无航向旋转或倾斜候选。

传感器种类、硬件能力与错误行为参考 [Qt Sensors C++ 接口](https://doc.qt.io/qt-6/qtsensors-cpp.html) 和 [Qt Sensors 通用后端](https://doc.qt.io/qt-6/genericbackend.html)。模块从头实现，无 Qt 链接依赖。Qt 对象、QML 类型、插件 ABI 和旧版 Qt 5 专用后端不在该 C++ API 的兼容范围内。

## 构建和测试

从仓库根目录构建。

```sh
xmake f --sensors_only=y
xmake build sensors
python3 benchmark/run-clean.py --sensors_only=y
```

也可以从模块目录直接构建。

```sh
xmake f -P components/sensors
xmake build -P components/sensors sensors
```

在仓库的其他 xmake 目标中使用 `add_deps("sensors")`。配置 `--sensors_portable=y` 可为目标显式选择可移植后端。

## 处理错误

`Error::code_` 用于程序分支，`Message()` 用于日志或错误展示，`native_code_` 保留系统状态码。`CanRetryRead()` 标识可以继续等待的读数错误。`Read()` 在时限内自动重试暂时忙碌或无效样本，`Read(0ms)` 只尝试一次。设备断开会关闭会话，之后可以再次调用 `Start()`。

`ReadBatch()` 会保留已接受的读数。如果后续读取失败，下一次 `Poll()` 会报告该错误。停止或重新启动会话时会清除这条诊断。
