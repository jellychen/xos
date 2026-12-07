/**
 * @file decode.h
 * @brief Identify an AVIF container and decode its first displayable image.
 */

#ifndef NXR_ASSET_AVIF_DECODE_H
#define NXR_ASSET_AVIF_DECODE_H

#include "../../core/image.h"

#include <cstdint>
#include <span>

namespace XOS::Nerion::Detail {

/**
 * @brief Recognize AVIF from its ISO-BMFF file type.
 * @param bytes Borrowed compressed bytes that may contain only a header.
 * @return True when the major or compatible file brand identifies AVIF.
 */
[[nodiscard]] bool IsAvif(std::span<const std::uint8_t> bytes) noexcept;

/**
 * @brief Decode the primary still image or first frame to top-down RGBA8.
 * @param bytes Complete encoded image, borrowed until decoding returns.
 * @return Owned pixels with straight alpha in display orientation.
 * @throws std::runtime_error If AVIF parsing, decoding or conversion fails.
 * @throws std::length_error If the decoded extent exceeds a supported texture allocation.
 */
[[nodiscard]] Image DecodeAvif(std::span<const std::uint8_t> bytes);

}  // namespace XOS::Nerion::Detail

#endif
