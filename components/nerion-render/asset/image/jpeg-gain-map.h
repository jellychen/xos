/**
 * @file jpeg-gain-map.h
 * @brief Locate and borrow the two JPEG images that make up an Ultra HDR panorama.
 */

#ifndef NXR_RENDER_ASSET_IMAGE_JPEG_GAIN_MAP_H
#define NXR_RENDER_ASSET_IMAGE_JPEG_GAIN_MAP_H

#include <cstdint>
#include <span>
#include <string_view>

namespace XOS::Nerion::Detail {

/**
 * @brief Borrow validated JPEG spans and their gain metadata from the source file.
 */
struct JpegGainMap {
    /**
     * @brief Primary SDR JPEG and the secondary JPEG with the gain values.
     */
    std::span<const std::uint8_t> primary_;
    std::span<const std::uint8_t> gain_;

    /**
     * @brief XMP gain metadata and optional binary ISO metadata, without segment prefixes.
     */
    std::string_view              xmp_;
    std::span<const std::uint8_t> iso_;
};

/**
 * @brief Follow a JPEG Multi-Picture Format index to its gain image.
 * @param bytes Complete encoded panorama, retained while the returned views are used.
 * @return The two JPEG images and their gain metadata.
 * @throws std::invalid_argument If the container is malformed or has no HDR gain image.
 */
[[nodiscard]] JpegGainMap FindJpegGainMap(std::span<const std::uint8_t> bytes);

}  // namespace XOS::Nerion::Detail
#endif
