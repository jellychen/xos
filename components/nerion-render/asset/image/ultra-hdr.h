/**
 * @file ultra-hdr.h
 * @brief Reconstructs an HDR panorama from an SDR JPEG and its embedded gain map.
 */

#ifndef NXR_RENDER_ASSET_IMAGE_ULTRA_HDR_H
#define NXR_RENDER_ASSET_IMAGE_ULTRA_HDR_H

#include "decode-hdr.h"

#include <cstdint>
#include <span>

namespace XOS::Nerion::Detail {

/**
 * @brief Decode both JPEG images and recover scene-linear radiance using their gain metadata.
 * @param bytes Complete MPF JPEG container with an SDR sRGB base image.
 * @param mode Full radiance or the Three.js r187 XMP reference curve.
 * @return Decoded dimensions and three top-down linear float channels per pixel.
 */
[[nodiscard]] HdrImage DecodeUltraHdr(std::span<const std::uint8_t> bytes, HdrDecodeMode mode);

}  // namespace XOS::Nerion::Detail
#endif
