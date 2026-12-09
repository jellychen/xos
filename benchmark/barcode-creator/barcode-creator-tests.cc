/**
 * @file barcode-creator-tests.cc
 * @brief Tests QR raster geometry, payload round trips and generation throughput.
 */

#include <components/barcode-creator/creator.h>
#include <components/barcode/barcode.h>
#include <components/barcode/qr-decode.h>
#include <components/barcode/qr-layout.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <string>
#include <string_view>
#include <vector>

namespace {

using XOS::Barcode::ScanQr;
using XOS::BarcodeCreator::GenerateQr;
using XOS::BarcodeCreator::GenerateQrInto;
using XOS::BarcodeCreator::QrErrorCorrection;

/**
 * @brief Fails a check in both debug and release builds.
 * @param passed Whether the observed result meets the expectation.
 * @param scenario Description of the test case.
 */
void Check(bool passed, const char* scenario) {
    if (!passed) {
        std::fprintf(stderr, "FAIL: %s\n", scenario);
        std::exit(EXIT_FAILURE);
    }
}

/**
 * @brief Verifies a generated symbol using the repository's QR decoder.
 * @param text Payload bytes expected after decoding.
 * @param width Canvas width in pixels.
 * @param height Canvas height in pixels.
 * @param correction Minimum error correction level.
 */
void CheckRoundTrip(std::string_view text, int width, int height, QrErrorCorrection correction) {
    // Decode the exact generated image to cover symbol generation, scaling and character encoding.
    const auto pixels = GenerateQr(text, width, height, correction);
    Check(
        pixels && pixels->size() == static_cast<std::size_t>(width) * height, "canvas byte count");
    Check(ScanQr(*pixels, width, height) == text, "decoded payload");
}

/**
 * @brief Exercises every version and correction level at its byte-mode capacity.
 */
void TestAllVersions() {
    // Total codeword counts from the Model 2 version table. Capacities include parity.
    constexpr std::array kTotalWords{26,   44,   70,   100,  134,  172,  196,  242,  292,  346,
                                     404,  466,  532,  581,  655,  733,  815,  901,  991,  1085,
                                     1156, 1258, 1364, 1474, 1588, 1706, 1828, 1921, 2051, 2185,
                                     2323, 2465, 2611, 2761, 2876, 3034, 3196, 3362, 3532, 3706};
    constexpr std::string_view kPattern = "z73w?!uM4?jK9";
    for (int version = 1; version <= 40; ++version) {
        const int                 index  = version - 1;
        const int                 side   = 17 + 4 * version;
        const int                 canvas = side + 8;
        std::vector<std::uint8_t> modules(side * side);
        for (int level = 0; level < 4; ++level) {
            const int parity = XOS::Barcode::Detail::kQrBlockCounts[index][level] *
                               XOS::Barcode::Detail::kQrParityCounts[index][level];
            const int   count = kTotalWords[index] - parity - (version < 10 ? 2 : 3);
            std::string text(count, 'z');
            for (int i = 0; i < count; ++i) {
                text[i] = kPattern[i % kPattern.size()];
            }
            const auto correction = static_cast<QrErrorCorrection>(level);
            const auto pixels     = GenerateQr(text, canvas, correction);
            Check(pixels.has_value(), "capacity at requested version and correction level");
            Check(!GenerateQr(text + 'z', canvas, correction), "rejects one byte over capacity");
            // Sample the exact one-pixel modules between the four-pixel quiet zones.
            for (int y = 0; y < side; ++y) {
                for (int x = 0; x < side; ++x) {
                    modules[y * side + x] = (*pixels)[(y + 4) * canvas + x + 4] == 0;
                }
            }
            if (XOS::Barcode::Detail::DecodeQrGrid(modules, side) != text) {
                std::fprintf(stderr, "Version %d, correction index %d\n", version, level);
                Check(false, "full-capacity grid round trip");
            }
        }
    }
}

/**
 * @brief Verifies integer module scaling, centering and buffer reuse.
 */
void TestRaster() {
    // Version 1 has 21 modules. A 151-pixel short side fits a scale of five with its quiet zone.
    constexpr int kWidth  = 257;
    constexpr int kHeight = 151;
    constexpr int kScale  = 5;
    constexpr int kExtent = 21 * kScale;
    constexpr int kLeft   = (kWidth - kExtent) / 2;
    constexpr int kTop    = (kHeight - kExtent) / 2;

    const auto pixels = GenerateQr("PET", kWidth, kHeight);
    Check(pixels && pixels->size() == kWidth * kHeight, "rectangular image size");

    // Every quiet-zone pixel is white. The first finder row has seven dark modules.
    for (int y = 0; y < kHeight; ++y) {
        for (int x = 0; x < kWidth; ++x) {
            const auto pixel = (*pixels)[y * kWidth + x];
            if (x < kLeft || x >= kLeft + kExtent || y < kTop || y >= kTop + kExtent) {
                Check(pixel == 255, "white quiet zone");
            } else {
                const int moduleX = kLeft + (x - kLeft) / kScale * kScale;
                const int moduleY = kTop + (y - kTop) / kScale * kScale;
                Check(pixel == 0 || pixel == 255, "black and white pixels");
                Check(pixel == (*pixels)[moduleY * kWidth + moduleX], "integer module scaling");
            }
        }
    }
    const auto finder = pixels->begin() + kTop * kWidth + kLeft;
    Check(
        std::all_of(finder, finder + 7 * kScale, [](auto pixel) { return pixel == 0; }),
        "finder alignment");

    // A larger output span exposes any accidental write past the requested image.
    std::vector<std::uint8_t> reused(pixels->size() + 1, 17);
    Check(GenerateQrInto("PET", kWidth, kHeight, reused), "render into existing storage");
    Check(std::equal(pixels->begin(), pixels->end(), reused.begin()), "same output bytes");
    Check(reused.back() == 17, "untouched trailing byte");
}

/**
 * @brief Verifies the public failure and capacity contracts.
 */
void TestLimits() {
    // The minimum canvas includes four blank modules on each side of version 1.
    Check(!GenerateQr("A", 28), "quiet zone would not fit");
    Check(GenerateQr("A", 29).has_value(), "one pixel per module fits exactly");
    Check(!GenerateQr("A", -1, 200), "negative dimensions");
    Check(!GenerateQr("A", 200, 0), "zero dimensions");
    Check(!GenerateQr("A", 200, static_cast<QrErrorCorrection>(-1)), "unknown correction level");
    Check(!GenerateQr("\xc0\x80", 200), "overlong UTF-8");
    Check(!GenerateQr("\xed\xa0\x80", 200), "UTF-8 surrogate");
    Check(!GenerateQr("\xf4\x90\x80\x80", 200), "code point beyond Unicode range");
    Check(!GenerateQr("\xe2\x82", 200), "truncated UTF-8");
    Check(!GenerateQr("\xe2Z\x82", 200), "invalid continuation byte");

    // A maximum-length numeric payload fits only at version 40-L.
    const std::string digits(7089, '7');
    Check(!GenerateQr(digits, 184, QrErrorCorrection::LOW), "version 40 needs 185 pixels");
    CheckRoundTrip(digits, 555, 555, QrErrorCorrection::LOW);
    Check(!GenerateQr(digits + '7', 555, QrErrorCorrection::LOW), "version 40-L digit limit");

    // The UTF-8 ECI header leaves room for exactly 2,952 UTF-8 bytes at version 40-L.
    std::string utf8;
    for (int i = 0; i < 984; ++i) {
        utf8 += "码";
    }
    CheckRoundTrip(utf8, 555, 555, QrErrorCorrection::LOW);
    Check(!GenerateQr(utf8 + 'a', 555, QrErrorCorrection::LOW), "version 40-L UTF-8 limit");

    // Check failures after both buffer-size validation and encoding without exposing partial
    // output.
    std::array<std::uint8_t, 29 * 29> reused;
    reused.fill(42);
    Check(!GenerateQrInto("A", 30, 29, reused), "short output buffer");
    Check(!GenerateQrInto(digits, 29, 29, reused), "payload will not fit");
    Check(
        !GenerateQrInto(
            "A", std::numeric_limits<int>::max(), std::numeric_limits<int>::max(), reused),
        "oversized byte count");
    Check(
        std::all_of(reused.begin(), reused.end(), [](auto pixel) { return pixel == 42; }),
        "untouched buffer on failure");
}

/**
 * @brief Measures end-to-end generation using a preallocated square image.
 * @param text Payload, borrowed throughout the measurement.
 * @param size Canvas width and height in pixels.
 * @param correction Minimum correction level for the payload.
 * @param iterations Number of measured generations after warmup.
 */
void Benchmark(std::string_view text, int size, QrErrorCorrection correction, int iterations) {
    std::vector<std::uint8_t> pixels(static_cast<std::size_t>(size) * size);

    // Warm the code and pixel buffer before measuring the full encode and raster path.
    Check(GenerateQrInto(text, size, size, pixels, correction), "benchmark warmup");
    const auto start = std::chrono::steady_clock::now();
    for (int i = 0; i < iterations; ++i) {
        Check(GenerateQrInto(text, size, size, pixels, correction), "benchmark iteration");
    }
    const std::chrono::duration<double, std::micro> elapsed =
        std::chrono::steady_clock::now() - start;
    std::printf(
        "%d x %d, %zu payload bytes: %.1f us/code (%d iterations)\n",
        size,
        size,
        text.size(),
        elapsed.count() / iterations,
        iterations);
}

}  // namespace

/**
 * @brief Runs either correctness tests or the release benchmark.
 * @param argc Number of command-line arguments.
 * @param argv Optional --bench flag.
 * @return Zero when all selected checks succeed.
 */
int main(int argc, char** argv) {
    if (argc == 2 && std::string_view(argv[1]) == "--bench") {
        constexpr std::string_view kUrl = "https://example.com/qr?source=pet";
        Benchmark(kUrl, 256, QrErrorCorrection::MEDIUM, 1000);
        Benchmark(kUrl, 1024, QrErrorCorrection::MEDIUM, 1000);
        Benchmark(std::string(750, 'z'), 640, QrErrorCorrection::MEDIUM, 300);
        Benchmark(std::string(7089, '7'), 555, QrErrorCorrection::LOW, 100);
        return EXIT_SUCCESS;
    }

    CheckRoundTrip({}, 129, 129, QrErrorCorrection::MEDIUM);
    CheckRoundTrip("https://example.com/qr?source=pet", 401, 257, QrErrorCorrection::MEDIUM);
    CheckRoundTrip("12345678901234567890", 257, 401, QrErrorCorrection::LOW);
    CheckRoundTrip("PET 2026", 160, 160, QrErrorCorrection::QUARTILE);
    CheckRoundTrip("PET", 59, 61, QrErrorCorrection::MEDIUM);
    CheckRoundTrip("PET", 119, 121, QrErrorCorrection::MEDIUM);
    CheckRoundTrip("二维码 \U0001F43E", 239, 241, QrErrorCorrection::HIGH);
    CheckRoundTrip(std::string_view("A\0B", 3), 127, 129, QrErrorCorrection::MEDIUM);
    TestRaster();
    TestLimits();
    TestAllVersions();
    return EXIT_SUCCESS;
}
