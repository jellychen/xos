# 二维码扫描

链接 xmake 目标 `barcode`，传入像素即可。扫到码返回内容，扫不到或输入无效返回 `std::nullopt`。空内容也是成功结果。

```cpp
#include <components/barcode/barcode.h>

auto text = XOS::Barcode::ScanQr(grayPixels, width, height);
```

相机的 Y 平面可直接传入。彩色像素指定格式，有行填充时传入每行字节数。

```cpp
using XOS::Barcode::PixelFormat;
using XOS::Barcode::ScanQr;

auto cameraText = ScanQr(yPlane, width, height, PixelFormat::GRAY8, yRowBytes);
auto frameText = ScanQr(frame.bgra_, frame.width_, frame.height_, PixelFormat::BGRA8);
```

支持 `GRAY8`、`RGBA8`、`BGRA8`。像素行从上到下排列，色彩通道中的 Alpha 会被忽略。输入在调用期间保持有效即可，结果独立持有。每次调用读取一个 QR Code Model 2 符号，可以并发调用。文本返回 UTF-8，标为二进制的二维码保留原始字节。PNG、JPEG 等文件需先解码成像素。

## 平台支持

在应用启动时查询一次即可。只需包含 `<components/barcode/barcode.h>`。

```cpp
if (XOS::Barcode::IsCurrentSystemSupported() == XOS::SystemSupport::UNSUPPORTED) {
    // 当前构建无法扫码，可隐藏扫码入口。
} else if (auto text = XOS::Barcode::ScanQr(grayPixels, width, height)) {
    // *text 是扫码结果，可能是空字符串。
}
```

以下目标共用同一套 C++20 像素解码器，按编译器和标准库能力选择实现。查询结果只表示能否解码已有像素，与相机、权限和单帧识别结果无关。

- Windows、macOS、Linux、Cygwin
- Android、Wear OS、HarmonyOS/OpenHarmony
- iOS、iPadOS、watchOS、tvOS、visionOS
- FreeBSD、NetBSD、OpenBSD、DragonFly BSD、其他 BSD、Solaris、AIX、Haiku
- Emscripten、WASI、Generic

公开接口需要 C++20 的 `std::span`、`std::optional`、`std::string` 和 8 位的 `std::uint8_t`。解码器需要至少 32 位的 `int` 和 `size_t`、精确的 16 位和 32 位无符号整数，以及 `std::countr_zero`、`std::popcount`、`std::bit_width`。满足条件时查询返回 `SUPPORTED`。缺少 SIMD 时使用通用实现，仍可扫码。

若公开接口可用，但缺少上述解码能力，或编译整个库时定义了 `XOS_BARCODE_DISABLE_QR`，查询返回 `XOS::SystemSupport::UNSUPPORTED`。此时 `ScanQr` 直接返回 `std::nullopt`，不读取像素，也不分配内存。字符串 `"unsupported"` 仍可作为正常的二维码内容。

## 构建和复测

```sh
python3 benchmark/run-clean.py --barcode_only=y -m release -- xmake test
python3 benchmark/run-clean.py --barcode_only=y -m release -- xmake run barcode_tests --bench
```

二维码定位、透视采样、Reed–Solomon 纠错和内容解析均由本组件实现，构建与运行只依赖 C++20 标准库。字符编码映射表已随源码提供，更新映射时才需要运行 `python3 components/barcode/generate-encoding-tables.py`。灰度输入直接读取。二值化支持 ARM NEON、x86 SSE2 和启用 SIMD 的 WebAssembly，也提供通用实现。大图先尝试半分辨率扫描，未命中时读取原分辨率。

测试分别覆盖默认实现、禁用 SIMD 的通用实现和禁用解码器的回退行为。Emscripten 和 WASI 测试使用 Node.js 运行。其他交叉编译目标可构建 `barcode_tests`、`barcode_scalar_tests` 和 `barcode_unsupported_tests` 后在目标系统运行。

```sh
xmake f --barcode_only=y -m release -p harmony -a arm64-v8a --toolchain=hdk --sdk=/path/to/native
xmake build barcode

python3 benchmark/run-clean.py --barcode_only=y -m release -p wasm -a wasm32 --emsdk="$EMSDK" -- xmake test
python3 benchmark/run-clean.py --barcode_only=y -m release -p cross -a wasm32 --toolchain=wasi --target_os=wasi --sdk="$WASI_SDK_PATH" -- xmake test
```
