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

## 构建和验证

```sh
xmake f --barcode_creator_only=y -m release
xmake build barcode-creator
python3 benchmark/run-clean.py --barcode_creator_only=y -m release -- xmake test barcode_creator_tests/generate
python3 benchmark/run-clean.py --barcode_creator_only=y -m release -- xmake run barcode_creator_tests --bench
```

编码器按 ISO/IEC 18004 实现 QR Code Model 2。数据位打包、Reed–Solomon 纠错、模块布局和掩模评分均用 C++20 实现。生成目标只链接 C++ 标准库，码块参数与仓库内的扫码模块共用。测试用 `barcode` 解码生成的图像来核对往返结果。[QR Code 规范](https://www.iso.org/standard/83389.html)
