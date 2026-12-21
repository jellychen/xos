/**
 * @file gain-map-metadata.h
 * @brief Normalizes Ultra HDR gain-map metadata for linear radiance reconstruction.
 */

#ifndef NXR_RENDER_ASSET_IMAGE_GAIN_MAP_METADATA_H
#define NXR_RENDER_ASSET_IMAGE_GAIN_MAP_METADATA_H

#include <array>
#include <cstdint>
#include <span>
#include <string_view>

namespace XOS::Nerion::Detail {

/**
 * @brief Per-channel adjustment from an SDR base image to its HDR rendition.
 */
struct GainMapMetadata {
    /**
     * @brief Log2 gain limits and exponent applied to encoded gain values, in RGB order.
     */
    std::array<double, 3> minimum_;
    std::array<double, 3> maximum_;
    std::array<double, 3> gamma_;

    /**
     * @brief Linear offsets added to the SDR image and subtracted from the HDR result.
     */
    std::array<double, 3> base_offset_;
    std::array<double, 3> alternate_offset_;

    /**
     * @brief Log2 display gains at which the map starts and finishes contributing.
     */
    double base_headroom_;
    double alternate_headroom_;
};

/**
 * @brief Decode the scalar and RDF sequence properties of an Adobe gain-map packet.
 * @param packet XMP text carried by the secondary JPEG.
 * @param threeDefaults Use r187's defaults for absent values in the reference fixture mode.
 * @return Validated gain-map parameters normalized to three channels.
 * @throws std::invalid_argument For unsupported or invalid metadata.
 */
[[nodiscard]] GainMapMetadata ReadXmpGainMap(std::string_view packet, bool threeDefaults);

/**
 * @brief Decode an ISO 21496-1 descriptor for an SDR base in its own color space.
 * @param packet Binary ISO metadata after its application segment identifier.
 * @return Validated gain-map parameters normalized to three channels.
 * @throws std::invalid_argument For unsupported or invalid metadata.
 */
[[nodiscard]] GainMapMetadata ReadIsoGainMap(std::span<const std::uint8_t> packet);

}  // namespace XOS::Nerion::Detail
#endif
