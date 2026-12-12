# Barcode Creator 二维码生成

在应用的 xmake 目标中添加 `add_deps("barcode-creator")`。传入 UTF-8 文本和像素尺寸即可生成二维码。

```cpp
#include <components/barcode-creator/creator.h>

using XOS::BarcodeCreator::GenerateQr;

auto square = GenerateQr("https://example.com", 256);
auto rectangle = GenerateQr("你好，二维码", 320, 240);
```

返回值是 `std::optional<std::vector<std::uint8_t>>`。成功时恰好有 `width * height` 个灰度像素，从上到下连续排列。黑色为 0，白色为 255，可直接用于灰度纹理或传给 `XOS::Barcode::ScanQr`。二维码按整数倍放大并居中，四侧至少留出 4 个模块的白边。

默认使用至少 M 级纠错。通过最后一个参数可指定 `QrErrorCorrection::LOW`、`MEDIUM`、`QUARTILE` 或 `HIGH`。库会选择能容纳内容的最小版本，并在版本尺寸允许时提高纠错等级。支持空文本和带内嵌 NUL 的 `std::string_view`。画布边长低于 29 像素、内容放不下或输入不是有效的 UTF-8 时返回 `std::nullopt`。分配图像失败时遵循标准库的内存分配语义。

频繁生成时，可以复用输出缓冲区。此调用不分配堆内存，失败时保留缓冲区原有字节。

```cpp
using XOS::BarcodeCreator::GenerateQrInto;

std::vector<std::uint8_t> pixels(256 * 256);
const bool generated = GenerateQrInto("https://example.com", 256, 256, pixels);
```

## 平台支持

通过 `creator.h` 或单独包含 `system-support.h` 查询当前链接的库。查询不分配内存，也不请求系统权限。

```cpp
const auto support = XOS::BarcodeCreator::IsCurrentSystemSupported();
if (support == XOS::SystemSupport::UNSUPPORTED) {
    // 当前构建没有可用的二维码编码器。
}
```

以下目标共用同一套 C++20 编码和光栅化实现，均无需系统图形接口。

- Windows、macOS、Linux、Cygwin
- Android、Wear OS、HarmonyOS/OpenHarmony
- iOS、iPadOS、watchOS、tvOS、visionOS
- FreeBSD、NetBSD、OpenBSD、DragonFly BSD、其他 BSD、Solaris、AIX、Haiku
- Emscripten、WASI、Generic

公开接口需要 C++20 标准库和 8 位字节。编码器需要至少 32 位的 `int`、能容纳 `unsigned int` 的 `size_t`、`uint16_t`、`uint64_t` 和 C++20 位运算支持。满足条件时查询返回 `SUPPORTED`，包括满足条件的 Generic 目标。缺少上述编码能力或编译库时定义了 `XOS_BARCODE_CREATOR_DISABLE_QR`，查询返回 `UNSUPPORTED`，`GenerateQr` 返回 `std::nullopt`，`GenerateQrInto` 返回 `false` 且不写入缓冲区。输入错误不会改变平台支持状态。

## 构建和验证

```sh
xmake f --barcode_creator_only=y -m release
xmake build barcode-creator
python3 benchmark/run-clean.py --barcode_creator_only=y -m release -- xmake test
python3 benchmark/run-clean.py --barcode_creator_only=y -m release -- xmake run barcode_creator_tests --bench
```

测试包含固定像素校验、禁用编码器的回退行为和 40 个版本 × 4 个纠错等级的回读。前两组可独立于扫码组件构建。交叉编译时可构建 `barcode_creator_support_tests` 后放到目标机运行。Emscripten 和 WASI 的测试使用 Node.js。

```sh
python3 benchmark/run-clean.py --barcode_creator_only=y -m release -p wasm -a wasm32 --emsdk="$EMSDK" -- xmake test
python3 benchmark/run-clean.py --barcode_creator_only=y -m release -p cross -a wasm32 --toolchain=wasi --target_os=wasi --sdk="$WASI_SDK_PATH" -- xmake test
```

编码器按 ISO/IEC 18004 实现 QR Code Model 2。数据位打包、Reed–Solomon 纠错、模块布局和掩模评分均用 C++20 实现。生成目标只链接 C++ 标准库，码块参数与仓库内的扫码模块共用。测试用 `barcode` 解码生成的图像来核对往返结果。[QR Code 规范](https://www.iso.org/standard/83389.html)
