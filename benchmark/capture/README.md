# Capture 测试与示例

在仓库根目录运行。平台选择检查只验证构建逻辑，设备能力需在对应系统实际运行探针。

```sh
xmake lua benchmark/capture/platform-check.lua
xmake f --capture_only=y --capture_stub=y -m release
xmake test capture_tests/capture
```

关闭 `--capture_stub` 后，可用 `--capture_ffmpeg=n` 单独测试原生采集。启用编码时需准备 [Capture 构建依赖](../../components/capture/README.md)。桌面回归会解码并验证 PNG 像素和 MP4 的帧、时间戳、缩放与补边。无编码构建检查文件输出的错误码，回退构建还会检查系统查询、所有来源和两个 `Open` 重载。

```sh
xmake f --capture_only=y --capture_stub=n --capture_ffmpeg=y -m release
xmake test capture_tests/capture capture_pixel_tests/pixels
xmake run capture_pixel_benchmark
```

像素测试和性能基准要求有视频后端。基准使用 1920 × 1080 的合成画面，预热 5 次后测量 51 次转换，报告中位数和 P95。测量不含设备等待、帧分配、编码或磁盘写入。

## 设备探针

按需运行对应的探针。窗口 ID 传 `-` 表示使用系统选择器，Windows 和 X11 需提供实际 ID。探针返回 77 表示不支持，78 表示权限被拒绝。移动平台通过宿主应用授权和验收，另见 [Android 示例](android/README.md)。

```sh
xmake build capture_tests
xmake test capture_tests/capture
xmake build capture_probe
xmake run capture_probe screen - screenshot.png
xmake run capture_probe record <window-id> window.mp4 15
xmake run capture_probe camera
xmake run capture_probe microphone
```

## 在工作线程中调用

```cpp
#include <components/capture/capture.h>

#include <atomic>
#include <thread>

namespace Capture = XOS::Capture;

// 在工作线程执行。失败时可读取 result.GetError().code_ 和 message_。
const auto result = Capture::SaveScreenshot("screen.png");

Capture::Options microphone{.source_ = Capture::Source::MICROPHONE};
auto input = Capture::Open(microphone);
if (input) {
    auto sample = input.GetValue()->Read(Capture::Clock::now() + std::chrono::seconds(2));
    if (sample) {
        const auto& pcm = std::get<Capture::AudioBlock>(sample.GetValue());
        // 将 pcm.samples_ 交给音频处理模块。
    }
}
```
