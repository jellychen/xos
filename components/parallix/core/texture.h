/**
 * @file texture.h
 * @brief Describe sampled images and build immutable packed mip levels.
 */

#ifndef PARALLIX_CORE_TEXTURE_H
#define PARALLIX_CORE_TEXTURE_H

#include "nodes/element.h"

#include <cstddef>
#include <cstdint>
#include <span>

namespace XOS::Parallix {

/**
 * @brief Storage encoding of each interleaved channel.
 */
enum class TextureFormat {
    /**
     * @brief Full precision floating point.
     */
    F32,
    /**
     * @brief Binary16 payloads, supplied as 16-bit words.
     */
    F16,
    /**
     * @brief Unsigned normalized byte.
     */
    U8,
    /**
     * @brief Signed normalized byte.
     */
    I8,
    /**
     * @brief Unsigned normalized short.
     */
    U16,
    /**
     * @brief Signed normalized short.
     */
    I16,
    /**
     * @brief Unnormalized unsigned integer.
     */
    U32,
    /**
     * @brief Unnormalized signed integer.
     */
    I32
};

/**
 * @brief Neighbor selection within a level or between levels.
 */
enum class TextureFilter {
    /**
     * @brief Linear except for full-width integer channels.
     */
    DEFAULT,
    /**
     * @brief Choose one texel or mip level.
     */
    CLOSEST,
    /**
     * @brief Interpolate the two adjacent samples on each axis.
     */
    LINEAR
};

/**
 * @brief Addressing of texels outside an image on a single axis.
 */
enum class TextureAddress {
    /**
     * @brief Replicate edge texels.
     */
    CLAMP,
    /**
     * @brief Repeat the image.
     */
    WRAP,
    /**
     * @brief Reflect every other copy of the image.
     */
    MIRROR,
    /**
     * @brief Return zero for each missing neighbor.
     */
    BORDER
};

/**
 * @brief Static sampler settings shared by the host packer and device graph.
 */
struct TextureLayout {
    /**
     * @brief Width, optional height and optional depth, in that order.
     */
    ArrayShape shape_;

    /**
     * @brief One, two or four consecutive channels per texel.
     */
    unsigned channels_ = 1;

    /**
     * @brief Number of levels including the base. Zero requests the entire chain.
     */
    unsigned levels_ = 1;

    /**
     * @brief Native channel storage format.
     */
    TextureFormat format_ = TextureFormat::F32;

    /**
     * @brief Spatial filter.
     */
    TextureFilter filter_ = TextureFilter::DEFAULT;

    /**
     * @brief Independent mip-level filter.
     */
    TextureFilter mip_filter_ = TextureFilter::DEFAULT;

    /**
     * @brief One address mode for all axes or one per axis, defaulting to clamp.
     */
    std::vector<TextureAddress> address_{};

    /**
     * @brief Use unit coordinates. Otherwise coordinates refer to the base texel grid.
     */
    bool normalized_ = true;

    /**
     * @brief Resolve defaults and validate all levels before allocation or recording.
     * @return A checked layout with explicit filters, addresses and level count.
     * @throws std::invalid_argument For unsupported or unaddressable layouts.
     */
    [[nodiscard]] TextureLayout Resolved() const;

    /**
     * @brief Obtain the number of channels stored in one packed word.
     * @return One, two or four.
     * @throws std::invalid_argument For an unknown encoding.
     */
    [[nodiscard]] unsigned ChannelsPerWord() const;

    /**
     * @brief Calculate the channel offsets of the levels and the final end offset.
     * @return One offset per mip level followed by the total channel count.
     * @throws std::invalid_argument For invalid dimensions or excessive storage.
     */
    [[nodiscard]] std::vector<std::uint32_t> LevelOffsets() const;
};

/**
 * @brief Pack a base image and generate its mip chain once at upload time.
 * @param layout Static image and sampler properties.
 * @param pixels Native channel bytes in depth, row, column, channel order.
 * @return Packed words ready for a read-only table binding.
 * @throws std::invalid_argument For an incorrect byte count or unsupported layout.
 */
[[nodiscard]] std::vector<std::uint32_t> PackTexture(
    const TextureLayout&       layout,
    std::span<const std::byte> pixels);

}  // namespace XOS::Parallix

#endif
