/**
 * @file pixel-import.cc
 * @brief Premultiplies straight RGBA and routes conversion to available ISA implementations.
 */

#include "pixel-import.h"

#include "../core/composite.h"

#if defined(XOS_PICASSO_SIMD)
#include "../opt/composite-opt.h"
#endif

namespace XOS::Picasso::Detail {

/**
 * @brief Uses packed channel scaling to convert RGBA pixels independent of host endianness.
 * @param rgba Four input bytes per pixel.
 * @param pixels Native packed destination words.
 */
void ImportRgbaScalar(
    std::span<const std::uint8_t> rgba,
    std::span<std::uint32_t>      pixels) noexcept {
    for (std::size_t index = 0; index < pixels.size(); ++index) {
        const std::size_t offset = index * 4;
        const auto        alpha  = static_cast<std::uint32_t>(rgba[offset + 3]);
        const auto        rgb    = static_cast<std::uint32_t>(rgba[offset]) << 16 |
                         static_cast<std::uint32_t>(rgba[offset + 1]) << 8 | rgba[offset + 2];
        pixels[index] = (alpha << 24) | ScalePixel(rgb, alpha);
    }
}

/**
 * @brief Invokes the converter available for the target baseline.
 * @param rgba Four input bytes per pixel.
 * @param pixels Native packed destination words.
 */
void ImportRgba(std::span<const std::uint8_t> rgba, std::span<std::uint32_t> pixels) noexcept {
#if defined(XOS_PICASSO_SIMD)
    static const auto kernel = SelectRgbaImportKernel();
    kernel(rgba, pixels);
#else
    ImportRgbaScalar(rgba, pixels);
#endif
}

}
