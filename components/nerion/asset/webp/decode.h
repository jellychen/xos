/**
 * @file decode.h
 * @brief Identify and decode a still WebP image for texture upload.
 */

#ifndef NXR_ASSET_WEBP_DECODE_H
#define NXR_ASSET_WEBP_DECODE_H

#include "../../core/image.h"

#include <cstdint>
#include <span>

namespace XOS::Nerion::Detail {

/**
 * @brief Check the RIFF container signature and WebP form type.
 * @param bytes Borrowed encoded image data, which may be incomplete.
 * @return True for a WebP container header.
 */
[[nodiscard]] bool IsWebp(std::span<const std::uint8_t> bytes) noexcept;

/**
 * @brief Decode a lossy or lossless still WebP image into top-down RGBA8.
 * @param bytes Complete bitstream borrowed for the duration of the call.
 * @return Owned RGBA8 image with straight alpha. The texture binding assigns its color space.
 * @throws std::runtime_error If the bitstream is invalid, animated or incomplete.
 * @throws std::length_error If the decoded extent cannot describe a memory buffer.
 */
[[nodiscard]] Image DecodeWebp(std::span<const std::uint8_t> bytes);

}  // namespace XOS::Nerion::Detail

#endif
