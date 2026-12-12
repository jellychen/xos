/**
 * @file barcode.cc
 * @brief Validates pixel buffers and reads QR codes with the native detector and decoder.
 */

#include "barcode.h"

#include "qr-support.h"

#if XOS_BARCODE_HAS_QR
#include "binarize.h"
#include "qr-finder.h"
#include "simd.h"

#include <limits>
#include <memory>

namespace XOS::Barcode {
namespace {

/**
 * @brief Converts interleaved camera or screen pixels into a single luminance plane.
 * @tparam Red Index of the red byte. The blue byte is at 2 - Red.
 * @param pixels First row of the validated source.
 * @param width Source width in pixels.
 * @param height Source height in pixels.
 * @param rowBytes Byte distance between source rows.
 * @param output Caller-owned tightly packed grayscale plane.
 */
template <int Red>
void ConvertLuminance(
    const std::uint8_t* pixels,
    int                 width,
    int                 height,
    std::size_t         rowBytes,
    std::uint8_t*       output) noexcept {
    for (int y = 0; y < height; ++y) {
        const auto* src = pixels + static_cast<std::size_t>(y) * rowBytes;
        auto*       dst = output + static_cast<std::size_t>(y) * width;
        int         x   = 0;
#if defined(NXR_BARCODE_NEON)
        // Load red, green and blue as separate vectors while discarding the alpha lanes.
        for (; x <= width - 16; x += 16) {
            const auto color = vld4q_u8(src + x * 4);
            auto       low   = vmull_u8(vget_low_u8(color.val[Red]), vdup_n_u8(77));
            auto       high  = vmull_u8(vget_high_u8(color.val[Red]), vdup_n_u8(77));
            low              = vmlal_u8(low, vget_low_u8(color.val[1]), vdup_n_u8(150));
            high             = vmlal_u8(high, vget_high_u8(color.val[1]), vdup_n_u8(150));
            low              = vmlal_u8(low, vget_low_u8(color.val[2 - Red]), vdup_n_u8(29));
            high             = vmlal_u8(high, vget_high_u8(color.val[2 - Red]), vdup_n_u8(29));
            vst1q_u8(dst + x, vcombine_u8(vrshrn_n_u16(low, 8), vrshrn_n_u16(high, 8)));
        }
#endif
        for (; x < width; ++x) {
            const auto* pixel = src + x * 4;
            // Fixed-point Rec. 601 weights preserve grayscale exactly and vectorize across pixels.
            dst[x] = static_cast<std::uint8_t>(
                (77 * pixel[Red] + 150 * pixel[1] + 29 * pixel[2 - Red] + 128) >> 8);
        }
    }
}

}  // namespace

/**
 * @brief Reads one QR code from supplied pixels, trying local thresholds after the global scan.
 * @param pixels Borrowed pixel bytes, with optional padding between rows.
 * @param width Image width in pixels.
 * @param height Image height in pixels.
 * @param format Pixel byte layout.
 * @param rowBytes Byte distance between rows, or zero for tightly packed rows.
 * @return The owned payload, or std::nullopt on invalid input or decode failure.
 * @throws std::bad_alloc If the image or result cannot be allocated.
 */
std::optional<std::string> ScanQr(
    std::span<const std::uint8_t> pixels,
    int                           width,
    int                           height,
    PixelFormat                   format,
    std::size_t                   rowBytes) {
    // Model 2 starts at 21 modules. Leave headroom in the decoder's signed coordinate arithmetic.
    constexpr int kMinSide = 21;
    constexpr int kMaxSide = 1 << 20;
    if (width < kMinSide || height < kMinSide || width > kMaxSide || height > kMaxSide) {
        return std::nullopt;
    }

    // Validate all addressed pixels, including unpadded rows cropped from a larger image.
    if (format != PixelFormat::GRAY8 && format != PixelFormat::RGBA8 &&
        format != PixelFormat::BGRA8) {
        return std::nullopt;
    }
    const auto activeBytes =
        static_cast<std::size_t>(width) * (format == PixelFormat::GRAY8 ? 1 : 4);
    if (rowBytes == 0) {
        rowBytes = activeBytes;
    }
    if (rowBytes < activeBytes || pixels.size() < activeBytes ||
        static_cast<std::size_t>(height - 1) > (pixels.size() - activeBytes) / rowBytes ||
        static_cast<std::size_t>(height) > std::numeric_limits<int>::max() / std::size_t(width)) {
        return std::nullopt;
    }

    // Gray and camera Y input are borrowed directly. Color pixels are converted once for both
    // passes.
    Detail::LuminanceView           view{pixels.data(), width, height, rowBytes};
    std::unique_ptr<std::uint8_t[]> gray;
    if (format != PixelFormat::GRAY8) {
        // The conversion overwrites every byte, so the scratch plane needs no initialization.
        gray.reset(new std::uint8_t[static_cast<std::size_t>(width) * height]);
        if (format == PixelFormat::RGBA8) {
            ConvertLuminance<0>(pixels.data(), width, height, rowBytes, gray.get());
        } else {
            ConvertLuminance<2>(pixels.data(), width, height, rowBytes, gray.get());
        }
        view = {gray.get(), width, height, static_cast<std::size_t>(width)};
    }

    const int threshold = Detail::GlobalThreshold(view);
    if (threshold < 0) {
        return std::nullopt;
    }
    // The half-resolution pass reduces frame work starting at Full HD.
    constexpr int kPreviewWidth  = 1920;
    constexpr int kPreviewHeight = 1080;
    if (width >= kPreviewWidth && height >= kPreviewHeight) {
        // A failed preview always falls back to full resolution for small or faint codes.
        Detail::BitMatrix preview(width / 2, height / 2);
        Detail::BinarizePreview(view, threshold, preview);
        if (auto result = Detail::FindQr(preview)) {
            return result;
        }
    }
    Detail::BitMatrix matrix(width, height);
    if (!Detail::BinarizeGlobal(view, threshold, matrix)) {
        return std::nullopt;
    }
    if (auto result = Detail::FindQr(matrix)) {
        return result;
    }
    matrix.Invert();
    if (auto result = Detail::FindQr(matrix)) {
        return result;
    }

    matrix.Invert();

    // Local thresholding needs room for a five-by-five neighborhood of eight-pixel tiles.
    constexpr int kMinLocalSide = 40;
    if (width >= kMinLocalSide && height >= kMinLocalSide) {
        Detail::BinarizeLocal(view, matrix);
        return Detail::FindQr(matrix);
    }
    return std::nullopt;
}

}  // namespace XOS::Barcode

#else

namespace XOS::Barcode {

/**
 * @brief Preserves the public scan API when this build has no decoder.
 * @param pixels Ignored pixel buffer.
 * @param width Ignored image width.
 * @param height Ignored image height.
 * @param format Ignored pixel format.
 * @param rowBytes Ignored row spacing.
 * @return Always std::nullopt without accessing pixels or allocating memory.
 */
std::optional<std::string> ScanQr(
    std::span<const std::uint8_t> /*pixels*/,
    int /*width*/,
    int /*height*/,
    PixelFormat /*format*/,
    std::size_t /*rowBytes*/) {
    return std::nullopt;
}

}  // namespace XOS::Barcode

#endif  // XOS_BARCODE_HAS_QR
