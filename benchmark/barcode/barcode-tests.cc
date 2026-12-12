/**
 * @file barcode-tests.cc
 * @brief Exercises the public QR reader and measures its frame latency.
 */

#include "fixtures.h"

#include <components/barcode/barcode.h>
#include <components/barcode/qr-support.h>
#if XOS_BARCODE_HAS_QR
#include <components/barcode/reed-solomon.h>
#endif

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <vector>

namespace XOS::Barcode::Test {
namespace {

/**
 * @brief Renders a module grid into a monochrome image with a light quiet zone.
 * @param modules Row-major ASCII bits. An empty view renders a blank image.
 * @param side Module grid width and height.
 * @param width Output width in pixels.
 * @param height Output height in pixels.
 * @param scale Pixels per module.
 * @param rowBytes Row spacing, including optional padding.
 * @return A borrowed-input test buffer whose last row ends at the last pixel.
 */
std::vector<std::uint8_t>
Render(std::string_view modules, int side, int width, int height, int scale, std::size_t rowBytes) {
    // Center the symbol with a quiet zone and leave padding untouched.
    const int                 left = (width - side * scale) / 2;
    const int                 top  = (height - side * scale) / 2;
    std::vector<std::uint8_t> pixels((height - 1) * rowBytes + width, 255);
    if (modules.empty()) {
        return pixels;
    }
    for (int y = 0; y < side * scale; ++y) {
        auto* row = pixels.data() + (top + y) * rowBytes + left;
        for (int x = 0; x < side * scale; ++x) {
            row[x] = modules[(y / scale) * side + x / scale] == '1' ? 0 : 255;
        }
    }
    return pixels;
}

/**
 * @brief Fails the executable when a test condition is false, including in release builds.
 * @param passed Whether the check succeeded.
 * @param name Description printed when the check fails.
 */
void Check(bool passed, const char* name) {
    if (!passed) {
        std::fprintf(stderr, "FAIL: %s\n", name);
        std::exit(1);
    }
}

#if !XOS_BARCODE_HAS_QR
/**
 * @brief Ensures an unavailable build rejects a real QR without returning a text sentinel.
 */
void RunTests() {
    constexpr int kSide  = (kBasicSide + 8) * 3;
    const auto    pixels = Render(kBasic, kBasicSide, kSide, kSide, 3, kSide);
    Check(IsCurrentSystemSupported() == SystemSupport::UNSUPPORTED, "unsupported build");
    Check(!ScanQr(pixels, kSide, kSide), "valid QR without decoder");
    Check(!ScanQr({}, 0, 0), "invalid input without decoder");
}
#else
/**
 * @brief Verifies that a rendered QR symbol preserves its expected payload bytes.
 * @param modules Original QR module bits.
 * @param side Side length of the module grid.
 * @param payload Expected bytes, including any embedded zeros.
 * @param name Test case label.
 */
void CheckPayload(std::string_view modules, int side, std::string_view payload, const char* name) {
    const int extent = (side + 8) * 3;
    Check(
        ScanQr(Render(modules, side, extent, extent, 3, extent), extent, extent) == payload, name);
}

/**
 * @brief Rebuilds the largest fixture from its fixed hexadecimal module bits.
 * @return Row-major ASCII bits for the version 40 fixture.
 */
std::string UnpackVersion40() {
    std::string modules;
    modules.reserve(kVersion40Packed.size() * 4);
    for (char digit : kVersion40Packed) {
        const int value = digit <= '9' ? digit - '0' : digit - 'a' + 10;
        for (int bit = 3; bit >= 0; --bit) {
            modules.push_back((value & (1 << bit)) ? '1' : '0');
        }
    }
    modules.resize(177 * 177);
    return modules;
}

/**
 * @brief Projects a version 3 symbol onto a skewed plane with a quiet zone.
 * @return The warped grayscale image.
 */
std::vector<std::uint8_t> RenderPerspective() {
    constexpr int             kExtent       = 300;
    constexpr int             kCenter       = kExtent / 2;
    constexpr int             kScale        = 6;
    constexpr float           kSymbolCenter = kBasicSide * kScale / 2.0f;
    std::vector<std::uint8_t> pixels(kExtent * kExtent, 255);
    for (int y = 0; y < kExtent; ++y) {
        for (int x = 0; x < kExtent; ++x) {
            const float rx      = x + 0.5f - kCenter;
            const float ry      = y + 0.5f - kCenter;
            const float divisor = 1 + 0.00125f * rx - 0.0006f * ry;
            const float column  = (0.92f * rx + 0.39f * ry) / divisor + kSymbolCenter;
            const float row     = (-0.39f * rx + 0.92f * ry) / divisor + kSymbolCenter;
            if (column >= 0 && row >= 0 && column < 2 * kSymbolCenter && row < 2 * kSymbolCenter) {
                const int index =
                    static_cast<int>(row / kScale) * kBasicSide + static_cast<int>(column / kScale);
                pixels[y * kExtent + x] = kBasic[index] == '1' ? 0 : 255;
            }
        }
    }
    return pixels;
}

/**
 * @brief Verifies a version 1-L block with three independent codeword errors.
 */
void CheckCorrection() {
    // The final seven bytes are the remainder of the data polynomial at roots alpha^0..alpha^6.
    constexpr std::array<std::uint8_t, 26> kBlock{
        32, 91,  11, 120, 209, 114, 220, 77,  67,  64,  236, 17,  236,
        17, 236, 17, 236, 17,  236, 209, 239, 196, 207, 78,  195, 109,
    };
    auto damaged = kBlock;
    damaged[2] ^= 87;
    damaged[12] ^= 91;
    damaged[25] ^= 19;
    Check(Detail::CorrectQrBlock(damaged, 7) && damaged == kBlock, "three codeword errors");
    damaged[0] ^= 1;
    damaged[1] ^= 2;
    damaged[2] ^= 3;
    damaged[3] ^= 4;
    Check(!Detail::CorrectQrBlock(damaged, 7), "uncorrectable QR block");
}

/**
 * @brief Exercises QR text modes, orientation, error correction, and pixel buffer validation.
 */
void RunTests() {
    Check(IsCurrentSystemSupported() == SystemSupport::SUPPORTED, "available decoder");
    CheckPayload(kBasic, kBasicSide, "https://example.com/qr", "QR URL");
    CheckPayload(
        kUtf8,
        kUtf8Side,
        "\xe4\xbd\xa0\xe5\xa5\xbd\xef\xbc\x8c\xe4\xba\x8c\xe7\xbb\xb4\xe7\xa0\x81\x20\xf0\x9f\x8c"
        "\x8f",
        "UTF-8 ECI");
    CheckPayload(kHanzi, kHanziSide, "\xe4\xba\x8c\xe7\xbb\xb4\xe7\xa0\x81", "Hanzi mode");
    CheckPayload(kKanji, kKanjiSide, "\xe6\x97\xa5\xe6\x9c\xac\xe8\xaa\x9e", "Kanji mode");
    CheckPayload(kLatin, kLatinSide, "caf\xc3\xa9", "Latin-1 to UTF-8");
    CheckPayload(kZeroByte, kZeroByteSide, std::string_view("ab\0cd", 5), "embedded NUL");
    CheckPayload(kEmpty, kEmptySide, "", "empty payload");
    CheckPayload(kNumeric, kNumericSide, "12345678901234567890", "version 10 numeric");
    CheckPayload(UnpackVersion40(), 177, "version forty", "version 40 with unequal blocks");
    Check(ScanQr(RenderPerspective(), 300, 300) == "https://example.com/qr", "rotated perspective");
    CheckCorrection();

    // Change a data module in the bottom-right corner where it does not obscure the finders.
    std::string damaged(kBasic);
    damaged.back() = damaged.back() == '0' ? '1' : '0';
    CheckPayload(damaged, kBasicSide, "https://example.com/qr", "error correction");

    // The odd width exercises the final packed word and there is no padding after the last row.
    constexpr int              kWidth   = 171;
    constexpr int              kHeight  = 151;
    constexpr int              kStride  = 192;
    constexpr std::string_view kPayload = "https://example.com/qr";
    auto                       pixels   = Render(kBasic, kBasicSide, kWidth, kHeight, 4, kStride);
    Check(
        ScanQr(pixels, kWidth, kHeight, PixelFormat::GRAY8, kStride) == kPayload, "padded Y plane");

    // Each color fixture uses different red and blue values, and varying alpha must be ignored.
    constexpr int             kColorStride = 4 * kWidth + 13;
    std::vector<std::uint8_t> color((kHeight - 1) * kColorStride + 4 * kWidth);
    for (auto format : {PixelFormat::RGBA8, PixelFormat::BGRA8}) {
        const int red = format == PixelFormat::RGBA8 ? 0 : 2;
        for (int y = 0; y < kHeight; ++y) {
            for (int x = 0; x < kWidth; ++x) {
                const bool light = pixels[y * kStride + x] != 0;
                auto*      rgba  = color.data() + y * kColorStride + x * 4;
                rgba[red]        = light ? 245 : 5;
                rgba[1]          = light ? 230 : 15;
                rgba[2 - red]    = light ? 175 : 35;
                rgba[3]          = static_cast<std::uint8_t>(x);
            }
        }
        Check(ScanQr(color, kWidth, kHeight, format, kColorStride) == kPayload, "padded color");
    }

    for (int y = 0; y < kHeight; ++y) {
        auto* row = pixels.data() + y * kStride;
        std::reverse(row, row + kWidth);
    }
    Check(ScanQr(pixels, kWidth, kHeight, PixelFormat::GRAY8, kStride) == kPayload, "reflected QR");
    for (auto& value : pixels) {
        value = 255 - value;
    }
    Check(ScanQr(pixels, kWidth, kHeight, PixelFormat::GRAY8, kStride) == kPayload, "inverted QR");

    // The luminance of dark modules on the right exceeds light modules on the left.
    pixels = Render(kBasic, kBasicSide, kWidth, kHeight, 4, kStride);
    for (int y = 0; y < kHeight; ++y) {
        for (int x = 0; x < kWidth; ++x) {
            auto& value = pixels[y * kStride + x];
            value       = static_cast<std::uint8_t>(20 + 140 * x / kWidth + (value ? 70 : 0));
        }
    }
    Check(
        ScanQr(pixels, kWidth, kHeight, PixelFormat::GRAY8, kStride) == kPayload,
        "uneven lighting");

    Check(!ScanQr(pixels, 0, kHeight), "invalid width");
    Check(!ScanQr(pixels, kWidth, kHeight, PixelFormat::GRAY8, kWidth - 1), "short stride");
    Check(!ScanQr(pixels, kWidth, kHeight, PixelFormat::BGRA8), "missing color pixels");
    Check(
        !ScanQr(
            pixels, kWidth, kHeight, PixelFormat::GRAY8, std::numeric_limits<std::size_t>::max()),
        "excessive stride");
    pixels.pop_back();
    Check(!ScanQr(pixels, kWidth, kHeight, PixelFormat::GRAY8, kStride), "truncated final row");
    Check(!ScanQr(Render({}, 0, 64, 64, 1, 64), 64, 64), "blank image");

    Check(IsCurrentSystemSupported() == SystemSupport::SUPPORTED, "input-independent support");

    // One pixel per module cannot survive the half-resolution scan.
    Check(
        ScanQr(Render(kBasic, kBasicSide, 2561, 1441, 1, 2561), 2561, 1441) == kPayload,
        "full-resolution retry for a small QR");
}

/**
 * @brief Reports median and 95th-percentile latency for repeated scans of one workload.
 * @param width Image width in pixels.
 * @param height Image height in pixels.
 * @param format Grayscale or BGRA pixel layout.
 * @param scene Zero for blank, one for a clean code, or two for QR-free grayscale texture.
 */
void Measure(int width, int height, PixelFormat format, int scene) {
    // Build input up front so reports only include the public scanner call.
    const auto modules = scene == 1 ? kBasic : std::string_view{};
    auto       pixels  = Render(modules, kBasicSide, width, height, 6, width);
    if (scene == 2) {
        for (int y = 0; y < height; ++y) {
            for (int x = 0; x < width; ++x) {
                pixels[y * width + x] = static_cast<std::uint8_t>(
                    (49 + (x / 24) * 11 + (y / 19) * 17 + (x * y % 11)) & 255);
            }
        }
    }
    if (format == PixelFormat::BGRA8) {
        std::vector<std::uint8_t> color(pixels.size() * 4);
        for (std::size_t i = 0; i < pixels.size(); ++i) {
            std::fill_n(color.data() + 4 * i, 4, pixels[i]);
        }
        pixels = std::move(color);
    }

    // Discard warm-up calls, then keep each sample for the reported percentiles.
    using Clock = std::chrono::steady_clock;
    std::vector<double> samples;
    for (int i = 0; i < 45; ++i) {
        const auto start  = Clock::now();
        const auto result = ScanQr(pixels, width, height, format);
        const auto elapsed =
            std::chrono::duration<double, std::milli>(Clock::now() - start).count();
        Check(result.has_value() == (scene == 1), "benchmark result");
        if (i >= 5) {
            samples.push_back(elapsed);
        }
    }
    std::sort(samples.begin(), samples.end());
    std::printf(
        "%dx%d %-4s %-7s p50 %6.3f ms  p95 %6.3f ms\n",
        width,
        height,
        format == PixelFormat::BGRA8 ? "BGRA" : "GRAY",
        scene == 1   ? "QR"
        : scene == 2 ? "texture"
                     : "blank",
        samples[samples.size() / 2],
        samples[samples.size() * 95 / 100 - 1]);
}

#endif  // XOS_BARCODE_HAS_QR

}  // namespace
}  // namespace XOS::Barcode::Test

/**
 * @brief Runs the QR checks or the release timing workloads.
 * @param argc Number of command-line arguments.
 * @param argv Command-line arguments. Pass --bench to time the reader.
 * @return Zero after a successful run.
 */
int main(int argc, char** argv) {
    static_assert(noexcept(XOS::Barcode::IsCurrentSystemSupported()));
#if XOS_BARCODE_HAS_QR
    using XOS::Barcode::PixelFormat;
    using XOS::Barcode::Test::Measure;

    if (argc == 2 && std::string_view(argv[1]) == "--bench") {
        Measure(640, 480, PixelFormat::GRAY8, 1);
        Measure(1920, 1080, PixelFormat::GRAY8, 1);
        Measure(1920, 1080, PixelFormat::BGRA8, 1);
        Measure(1920, 1080, PixelFormat::GRAY8, 0);
        Measure(1920, 1080, PixelFormat::GRAY8, 2);
        Measure(3840, 2160, PixelFormat::GRAY8, 1);
        Measure(3840, 2160, PixelFormat::GRAY8, 2);
        return 0;
    }
#else
    (void)argc;
    (void)argv;
#endif
    XOS::Barcode::Test::RunTests();
    std::puts("Barcode tests passed");
    return 0;
}
