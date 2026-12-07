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

## 构建和复测

```sh
python3 benchmark/run-clean.py --barcode_only=y -m release -- xmake test barcode_tests/scan
python3 benchmark/run-clean.py --barcode_only=y -m release -- xmake run barcode_tests --bench
```

二维码定位、透视采样、Reed–Solomon 纠错和内容解析均由本组件实现，构建与运行只依赖 C++20 标准库。字符编码映射表已随源码提供，更新映射时才需要运行 `python3 components/barcode/generate-encoding-tables.py`。灰度输入直接读取。二值化支持 ARM NEON、x86 SSE2 和启用 SIMD 的 WebAssembly，也提供通用实现。大图先尝试半分辨率扫描，未命中时读取原分辨率。

交叉编译时使用该平台的 xmake 工具链。例如 OpenHarmony ARM64 和 WASI 可用以下配置。

```sh
xmake f --barcode_only=y -m release -p harmony -a arm64-v8a --toolchain=hdk --sdk=/path/to/native
xmake build barcode

xmake f --barcode_only=y -m release -p cross -a wasm32 --toolchain=wasi --sdk=/path/to/wasi-sdk
xmake build barcode_tests
```
