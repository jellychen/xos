/**
 * @file decode.h
 * @brief Decode 2D glTF Basis Universal textures into their original RGBA8 mip levels.
 */

#ifndef NXR_ASSET_KTX2_DECODE_H
#define NXR_ASSET_KTX2_DECODE_H

#include "../../core/image.h"

#include <span>

namespace XOS::Nerion::Detail {

/**
 * @brief Identify a KTX2 container by its file signature.
 * @param bytes Encoded image data, possibly containing a different image format.
 * @return True when the bytes begin with the full KTX2 signature.
 */
[[nodiscard]] bool IsKtx2(std::span<const std::uint8_t> bytes) noexcept;

/**
 * @brief Transcode a top-down 2D ETC1S or UASTC texture without changing the RGB transfer function.
 * @param bytes Complete borrowed KTX2 container, valid through this call.
 * @param includeMipmaps Whether mip level data below the base is used by the sampler.
 * @return Owned RGBA8 levels including the base image, in sampling order.
 * @throws std::runtime_error For invalid or unsupported data or orientation.
 * @throws std::length_error If decoded storage exceeds the per-texture limit.
 */
[[nodiscard]] std::vector<Image> DecodeKtx2(
    std::span<const std::uint8_t> bytes,
    bool                          includeMipmaps);

}  // namespace XOS::Nerion::Detail
#endif
