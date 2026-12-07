/**
 * @file decode-hdr.h
 * @brief Decodes Radiance panoramas for environment-map processing.
 */

#ifndef NXR_ASSET_IMAGE_DECODE_HDR_H
#define NXR_ASSET_IMAGE_DECODE_HDR_H

#include "../../core/hdr-image.h"

#include <filesystem>

namespace XOS::Nerion::Detail {

/**
 * @brief Validates and decodes a Radiance RGBE file into top-down linear RGB.
 * @param path Local HDR panorama path.
 * @return Decoded dimensions and owned float pixels.
 */
[[nodiscard]] HdrImage DecodeHdrImage(const std::filesystem::path& path);

}  // namespace XOS::Nerion::Detail

#endif
