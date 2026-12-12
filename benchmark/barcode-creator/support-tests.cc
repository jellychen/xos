/**
 * @file support-tests.cc
 * @brief Tests the QR generator and its unavailable build without linking a decoder.
 */

#include <components/barcode-creator/creator.h>

#include <array>
#include <cstdio>
#include <cstdlib>
#include <string>

namespace {

using XOS::SystemSupport;
using XOS::BarcodeCreator::GenerateQr;
using XOS::BarcodeCreator::GenerateQrInto;
using XOS::BarcodeCreator::IsCurrentSystemSupported;
using XOS::BarcodeCreator::QrErrorCorrection;

/**
 * @brief Checks a public contract even when assertions are disabled.
 * @param passed Whether the expectation was met.
 * @param scenario Description of the failed operation.
 */
void Check(bool passed, const char* scenario) {
    if (!passed) {
        std::fprintf(stderr, "FAIL: %s\n", scenario);
        std::exit(EXIT_FAILURE);
    }
}

#ifndef XOS_BARCODE_CREATOR_DISABLE_QR
/**
 * @brief Checks both output paths against the same pre-portability GRAY8 image.
 * @param text UTF-8 payload.
 * @param width Canvas width in pixels.
 * @param height Canvas height in pixels.
 * @param level Minimum correction level.
 * @param expected FNV-1a checksum over every pixel including the quiet zone.
 */
void CheckImage(
    std::string_view  text,
    int               width,
    int               height,
    QrErrorCorrection level,
    std::uint32_t     expected) {
    const auto pixels = GenerateQr(text, width, height, level);
    Check(pixels && pixels->size() == static_cast<std::size_t>(width) * height, "owned image");

    // Hash individual bytes to keep the reference independent of CPU byte order.
    std::uint32_t hash = 2166136261u;
    for (auto pixel : *pixels) {
        hash = (hash ^ pixel) * 16777619u;
    }
    Check(hash == expected, "reference pixels");

    std::vector<std::uint8_t> buffer(pixels->size(), 42);
    Check(GenerateQrInto(text, width, height, buffer, level), "caller-owned image");
    Check(buffer == *pixels, "identical output paths");
}
#endif

}  // namespace

/**
 * @brief Verifies availability and the matching public behavior of the linked build.
 * @return Zero when the selected implementation passes its checks.
 */
int main() {
    static_assert(noexcept(IsCurrentSystemSupported()));
    std::array<std::uint8_t, 29 * 29> buffer;
    buffer.fill(42);
    const auto original = buffer;

#ifdef XOS_BARCODE_CREATOR_DISABLE_QR
    Check(IsCurrentSystemSupported() == SystemSupport::UNSUPPORTED, "unavailable encoder");
    Check(!GenerateQr("PET", 29), "unsupported square image");
    Check(!GenerateQr("PET", 29, 31), "unsupported rectangular image");
    Check(!GenerateQrInto("PET", 29, 29, buffer), "unsupported caller-owned image");
#else
    Check(IsCurrentSystemSupported() == SystemSupport::SUPPORTED, "portable encoder");
    Check(!GenerateQrInto("PET", 28, 29, buffer), "invalid canvas");
    Check(IsCurrentSystemSupported() == SystemSupport::SUPPORTED, "input-independent support");

    // Exercise all three packed mask widths and a UTF-8 payload independent of source encoding.
    CheckImage("PET", 29, 29, QrErrorCorrection::MEDIUM, 0xb0e00122);
    CheckImage(
        "\xe4\xba\x8c\xe7\xbb\xb4\xe7\xa0\x81 \xf0\x9f\x90\xbe",
        239,
        241,
        QrErrorCorrection::HIGH,
        0xec955cb0);
    CheckImage(std::string(750, 'z'), 141, 150, QrErrorCorrection::MEDIUM, 0x90e73c56);
    CheckImage(std::string(7089, '7'), 185, 185, QrErrorCorrection::LOW, 0x098dde5a);
#endif
    Check(buffer == original, "unchanged output on failure");
    return EXIT_SUCCESS;
}
