/**
 * @file barcode.h
 * @brief Reads QR codes from existing image pixels.
 */

#ifndef NXR_COMPONENTS_BARCODE_BARCODE_H
#define NXR_COMPONENTS_BARCODE_BARCODE_H

#include "system-support.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>

namespace XOS::Barcode {

/**
 * @brief Byte order for top-down image rows.
 */
enum class PixelFormat {
    /**
     * @brief One luminance byte per pixel, including a camera's Y plane.
     */
    GRAY8,

    /**
     * @brief Four bytes per pixel in red, green, blue, alpha order.
     */
    RGBA8,

    /**
     * @brief Four bytes per pixel in blue, green, red, alpha order.
     */
    BGRA8,
};

/**
 * @brief Finds and decodes one QR Code Model 2 symbol.
 * @param pixels Borrowed pixel bytes, kept readable for the call. Alpha is ignored.
 * @param width Image width in pixels.
 * @param height Image height in pixels.
 * @param format Pixel layout. The default reads grayscale or a camera's Y plane.
 * @param rowBytes Byte distance between rows. Zero means tightly packed rows.
 * @return An owned UTF-8 string, or the original bytes for a symbol explicitly marked binary.
 *     Returns std::nullopt for unsupported builds, invalid input or a failed scan.
 * @see IsCurrentSystemSupported()
 * @throws std::bad_alloc If the image or result cannot be allocated.
 * @details Calls can run concurrently. An empty decoded payload is an engaged optional.
 */
[[nodiscard]] std::optional<std::string> ScanQr(
    std::span<const std::uint8_t> pixels,
    int                           width,
    int                           height,
    PixelFormat                   format   = PixelFormat::GRAY8,
    std::size_t                   rowBytes = 0);

}  // namespace XOS::Barcode

#endif  // NXR_COMPONENTS_BARCODE_BARCODE_H
