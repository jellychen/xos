/**
 * @file creator.cc
 * @brief Encodes UTF-8 QR symbols and rasterizes them at an integer module scale.
 */

#include "creator.h"

#include "qr-support.h"

#if XOS_BARCODE_CREATOR_HAS_QR
#include "qr-symbol.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstring>
#include <limits>
#endif

namespace XOS::BarcodeCreator {

/**
 * @brief Reports the encoder selected when building this library.
 * @return SUPPORTED for the portable implementation, or UNSUPPORTED for the fallback.
 */
SystemSupport IsCurrentSystemSupported() noexcept {
    return XOS_BARCODE_CREATOR_HAS_QR ? SystemSupport::SUPPORTED : SystemSupport::UNSUPPORTED;
}

#if XOS_BARCODE_CREATOR_HAS_QR
namespace {

/**
 * @brief Model 2 versions range from 1 to 40. Their side is four times the version plus 17.
 */
constexpr int kMaxVersion        = 40;
constexpr int kVersionSideOffset = 17;

/**
 * @brief Minimum clear area in modules and smallest possible canvas in pixels.
 */
constexpr int kQuietZone     = 4;
constexpr int kMinCanvasSide = 21 + 2 * kQuietZone;

/**
 * @brief Checks canvas size before encoding or addressing pixels.
 * @param width Canvas width in pixels.
 * @param height Canvas height in pixels.
 * @return Number of bytes in the tightly packed image, or zero for an invalid canvas.
 */
std::size_t PixelCount(int width, int height) noexcept {
    // Reject small canvases and check multiplication before converting dimensions to a byte count.
    if (width < kMinCanvasSide || height < kMinCanvasSide ||
        static_cast<std::size_t>(height) > std::numeric_limits<std::size_t>::max() / width) {
        return 0;
    }
    return static_cast<std::size_t>(width) * height;
}

/**
 * @brief Creates a symbol only when permitted by both the payload and the canvas.
 * @param text Borrowed UTF-8 payload.
 * @param canvasSide Shorter canvas dimension, at least kMinCanvasSide.
 * @param correction Minimum error correction level.
 * @param symbol Destination module grid.
 * @return True when the payload fits with its quiet zone.
 */
bool Encode(
    std::string_view  text,
    int               canvasSide,
    QrErrorCorrection correction,
    Detail::QrSymbol& symbol) noexcept {
    const int maxVersion =
        std::min((canvasSide - kVersionSideOffset - 2 * kQuietZone) / 4, kMaxVersion);
    Detail::QrCodewords words;
    if (!Detail::EncodeQrCodewords(text, maxVersion, correction, words)) {
        return false;
    }
    Detail::BuildQrSymbol(words, symbol);
    return true;
}

/**
 * @brief Expands a row with fixed-size stores for the smallest scaled modules.
 * @tparam Scale Pixels per module.
 * @param source One row of grayscale modules.
 * @param target Output row segment with room for side times Scale pixels.
 * @param side Number of modules in the row.
 */
template <int Scale>
void ExpandSmallRow(const std::uint8_t* source, std::uint8_t* target, int side) noexcept {
    for (int x = 0; x < side; ++x) {
        std::array<std::uint8_t, Scale> module;
        module.fill(source[x]);
        std::memcpy(target + x * Scale, module.data(), Scale);
    }
}

/**
 * @brief Fills a validated canvas with the symbol and its quiet zone.
 * @param symbol Encoded module grid.
 * @param width Canvas width in pixels.
 * @param height Canvas height in pixels.
 * @param pixels Destination for exactly width times height grayscale bytes.
 */
void Rasterize(
    const Detail::QrSymbol& symbol,
    int                     width,
    int                     height,
    std::uint8_t*           pixels) noexcept {
    // Fit square modules on both axes and center the QR symbol within the requested canvas.
    const int side   = symbol.side_;
    const int scale  = std::min(width, height) / (side + 2 * kQuietZone);
    const int extent = side * scale;
    const int top    = (height - extent) / 2;
    const int left   = (width - extent) / 2;
    const int right  = width - left - extent;

    // Fill each module row once and copy it for the remaining pixel rows at this scale.
    const auto rowBytes = static_cast<std::size_t>(width);
    auto*      row      = pixels + top * rowBytes;
    std::memset(pixels, 255, top * rowBytes);
    for (int y = 0; y < side; ++y) {
        std::memset(row, 255, left);
        const auto* source = symbol.modules_.data() + y * side;
        auto*       module = row + left;
        switch (scale) {
        case 1: std::memcpy(module, source, side); break;
        case 2: ExpandSmallRow<2>(source, module, side); break;
        case 3: ExpandSmallRow<3>(source, module, side); break;
        case 4: ExpandSmallRow<4>(source, module, side); break;
        default:
            for (int x = 0; x < side; ++x) {
                std::memset(module + x * scale, source[x], scale);
            }
            break;
        }
        std::memset(module + extent, 255, right);
        for (int repeat = 1; repeat < scale; ++repeat) {
            std::memcpy(row + repeat * rowBytes, row, rowBytes);
        }
        row += scale * rowBytes;
    }
    std::memset(row, 255, (height - top - extent) * rowBytes);
}

}  // namespace

/**
 * @brief Returns an owned image after validating the canvas and encoding the payload.
 * @param text Borrowed UTF-8 text.
 * @param width Canvas width in pixels.
 * @param height Canvas height in pixels.
 * @param correction Minimum error correction level.
 * @return Tightly packed grayscale bytes or std::nullopt when no image can be generated.
 * @throws std::bad_alloc If the pixel buffer cannot be allocated.
 */
std::optional<std::vector<std::uint8_t>>
GenerateQr(std::string_view text, int width, int height, QrErrorCorrection correction) {
    const auto                count = PixelCount(width, height);
    std::vector<std::uint8_t> pixels;
    Detail::QrSymbol          symbol;
    if (count == 0 || count > pixels.max_size() ||
        !Encode(text, std::min(width, height), correction, symbol)) {
        return std::nullopt;
    }

    // Allocate only after the payload and canvas have been confirmed to fit.
    pixels.resize(count);
    Rasterize(symbol, width, height, pixels.data());
    return pixels;
}

/**
 * @brief Writes directly into a preallocated image after all checks pass.
 * @param text Borrowed UTF-8 text.
 * @param width Canvas width in pixels.
 * @param height Canvas height in pixels.
 * @param pixels Borrowed grayscale output buffer.
 * @param correction Minimum error correction level.
 * @return True on success. Failure leaves the buffer untouched.
 */
bool GenerateQrInto(
    std::string_view        text,
    int                     width,
    int                     height,
    std::span<std::uint8_t> pixels,
    QrErrorCorrection       correction) noexcept {
    const auto       count = PixelCount(width, height);
    Detail::QrSymbol symbol;
    if (count == 0 || count > pixels.size() ||
        !Encode(text, std::min(width, height), correction, symbol)) {
        return false;
    }

    Rasterize(symbol, width, height, pixels.data());
    return true;
}

#else

/**
 * @brief Rejects generation without allocating an image when no encoder is available.
 * @param text Ignored payload.
 * @param width Ignored width.
 * @param height Ignored height.
 * @param correction Ignored correction level.
 * @return An empty optional.
 */
std::optional<std::vector<std::uint8_t>> GenerateQr(
    std::string_view /* text */,
    int /* width */,
    int /* height */,
    QrErrorCorrection /* correction */) {
    return std::nullopt;
}

/**
 * @brief Rejects generation without accessing caller storage when no encoder is available.
 * @param text Ignored payload.
 * @param width Ignored width.
 * @param height Ignored height.
 * @param pixels Borrowed buffer left untouched.
 * @param correction Ignored correction level.
 * @return False.
 */
bool GenerateQrInto(
    std::string_view /* text */,
    int /* width */,
    int /* height */,
    std::span<std::uint8_t> /* pixels */,
    QrErrorCorrection /* correction */) noexcept {
    return false;
}

#endif

}  // namespace XOS::BarcodeCreator
