/**
 * @file creator.h
 * @brief Generates QR Code Model 2 symbols as grayscale pixels.
 */

#ifndef XOS_COMPONENTS_BARCODE_CREATOR_CREATOR_H
#define XOS_COMPONENTS_BARCODE_CREATOR_CREATOR_H

#include "system-support.h"

#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace XOS::BarcodeCreator {

/**
 * @brief Minimum error correction level for the generated symbol.
 */
enum class QrErrorCorrection {
    /**
     * @brief Approximately 7 percent codeword recovery.
     */
    LOW,

    /**
     * @brief Approximately 15 percent codeword recovery.
     */
    MEDIUM,

    /**
     * @brief Approximately 25 percent codeword recovery.
     */
    QUARTILE,

    /**
     * @brief Approximately 30 percent codeword recovery.
     */
    HIGH,
};

/**
 * @brief Generates a QR code centered on a rectangular canvas.
 * @param text Borrowed, well-formed UTF-8 text, including empty text and embedded NULs.
 * @param width Canvas width in pixels.
 * @param height Canvas height in pixels.
 * @param correction Minimum error correction level. It may increase at the same symbol size.
 * @return Owned, tightly packed top-down GRAY8 pixels. Returns std::nullopt when unsupported
 *     or when the payload, correction level, or requested dimensions cannot be encoded.
 * @see IsCurrentSystemSupported()
 * @throws std::bad_alloc If the pixel buffer cannot be allocated.
 * @details Black is 0 and white is 255. Each module covers a whole number of pixels. The white
 *     quiet zone is at least four modules on every side. Calls can run concurrently.
 */
[[nodiscard]] std::optional<std::vector<std::uint8_t>> GenerateQr(
    std::string_view  text,
    int               width,
    int               height,
    QrErrorCorrection correction = QrErrorCorrection::MEDIUM);

/**
 * @brief Generates a QR code centered on a square canvas.
 * @param text Borrowed, well-formed UTF-8 text, including empty text and embedded NULs.
 * @param size Canvas width and height in pixels.
 * @param correction Minimum error correction level.
 * @return Owned top-down GRAY8 pixels, or std::nullopt when the symbol cannot be generated.
 * @throws std::bad_alloc If the pixel buffer cannot be allocated.
 * @see GenerateQr(std::string_view, int, int, QrErrorCorrection)
 */
[[nodiscard]] inline std::optional<std::vector<std::uint8_t>> GenerateQr(
    std::string_view  text,
    int               size,
    QrErrorCorrection correction = QrErrorCorrection::MEDIUM) {
    return GenerateQr(text, size, size, correction);
}

/**
 * @brief Generates the same QR image into caller-owned storage without heap allocation.
 * @param text Borrowed, well-formed UTF-8 text, including empty text and embedded NULs.
 * @param width Canvas width in pixels.
 * @param height Canvas height in pixels.
 * @param pixels Writable buffer of at least width times height bytes.
 * @param correction Minimum error correction level.
 * @return True when the full top-down GRAY8 image was written. Unsupported builds and invalid
 *     inputs return false and leave pixels unchanged.
 * @see IsCurrentSystemSupported()
 * @details Bytes past the image are untouched. Calls can run concurrently on separate buffers.
 */
[[nodiscard]] bool GenerateQrInto(
    std::string_view        text,
    int                     width,
    int                     height,
    std::span<std::uint8_t> pixels,
    QrErrorCorrection       correction = QrErrorCorrection::MEDIUM) noexcept;

}  // namespace XOS::BarcodeCreator

#endif  // XOS_COMPONENTS_BARCODE_CREATOR_CREATOR_H
