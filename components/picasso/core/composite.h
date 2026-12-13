/**
 * @file composite.h
 * @brief Premultiplied ARGB span blending contracts.
 */

#ifndef XOS_PICASSO_CORE_COMPOSITE_H
#define XOS_PICASSO_CORE_COMPOSITE_H

#include "blend-operator.h"

#include <cstddef>
#include <cstdint>
#include <span>

namespace XOS::Picasso::Detail {

/**
 * @brief Identifies operators for which scaling source alpha cannot represent coverage.
 * @param operation Selected blend rule.
 * @return Whether to interpolate the full blend with the untouched destination.
 */
[[nodiscard]] constexpr bool RequiresPostBlendCoverage(BlendOperator operation) noexcept {
    return operation == BlendOperator::CLEAR || operation == BlendOperator::SOURCE ||
           operation == BlendOperator::SOURCE_IN || operation == BlendOperator::SOURCE_OUT ||
           operation == BlendOperator::DESTINATION_IN ||
           operation == BlendOperator::DESTINATION_ATOP;
}

/**
 * @brief Multiplies every byte of an ARGB word by a normalized 8-bit weight.
 * @param color Premultiplied ARGB word.
 * @param weight Weight in [0, 255].
 * @return Channels rounded to nearest after scaling.
 */
[[nodiscard]] inline std::uint32_t ScalePixel(std::uint32_t color, unsigned weight) noexcept {
    /*
     * Separate alternating byte lanes to fit products and rounding without carries.
     */
    constexpr std::uint32_t kBytes = 0x00ff00ff;
    constexpr std::uint32_t kRound = 0x00800080;
    std::uint32_t           low    = (color & kBytes) * weight + kRound;
    std::uint32_t           high   = ((color >> 8) & kBytes) * weight + kRound;
    low                            = ((low + ((low >> 8) & kBytes)) >> 8) & kBytes;
    high                           = ((high + ((high >> 8) & kBytes)) >> 8) & kBytes;
    return low | (high << 8);
}

/**
 * @brief Composites one constant source over a destination span.
 * @param destination Contiguous premultiplied ARGB destination words.
 * @param color Premultiplied ARGB source.
 */
void BlendSpan(std::span<std::uint32_t> destination, std::uint32_t color) noexcept;

/**
 * @brief Runs the portable source-over kernel for a partially transparent source.
 * @param destination Contiguous premultiplied ARGB destination words.
 * @param color Premultiplied ARGB source.
 */
void BlendScalar(std::span<std::uint32_t> destination, std::uint32_t color) noexcept;

/**
 * @brief Blends equally sized, nonoverlapping source and destination spans.
 * @param destination Premultiplied destination pixels.
 * @param source Premultiplied source pixels.
 */
void BlendImageSpan(
    std::span<std::uint32_t>       destination,
    std::span<const std::uint32_t> source) noexcept;

/**
 * @brief Composites a uniformly covered row, selecting contiguous fast paths.
 * @param destination Writable destination pixels.
 * @param source Equally sized nonoverlapping input pixels.
 * @param coverage Uniform coverage from 0 to 255.
 * @param operation Compositing rule for the span.
 */
void CompositeImageSpan(
    std::span<std::uint32_t>       destination,
    std::span<const std::uint32_t> source,
    unsigned                       coverage,
    BlendOperator                  operation) noexcept;

/**
 * @brief Performs portable variable-source blending, including SIMD tails.
 * @param destination Premultiplied destination pixels.
 * @param source Premultiplied source pixels.
 */
void BlendImageScalar(
    std::span<std::uint32_t>       destination,
    std::span<const std::uint32_t> source) noexcept;

/**
 * @brief Composites a rectangular image region with independent row strides.
 * @param destination Destination beginning at the first covered pixel.
 * @param destinationStride Pixel distance between destination row starts.
 * @param source Source beginning at the first covered pixel.
 * @param sourceStride Pixel distance between source row starts.
 * @param width Number of pixels in each covered row.
 * @param height Number of covered rows.
 * @param coverage Uniform compositing coverage.
 * @param operation Compositing rule.
 */
void CompositeImageRows(
    std::span<std::uint32_t>       destination,
    std::size_t                    destinationStride,
    std::span<const std::uint32_t> source,
    std::size_t                    sourceStride,
    std::size_t                    width,
    std::size_t                    height,
    unsigned                       coverage,
    BlendOperator                  operation) noexcept;

/**
 * @brief Composites two pixels and interpolates the result by the geometric coverage.
 * @param destination Premultiplied ARGB destination.
 * @param source Premultiplied ARGB source.
 * @param coverage Geometric coverage from 0 to 255.
 * @param operation Operator evaluated inside the covered region.
 * @return Updated premultiplied destination.
 */
[[nodiscard]] std::uint32_t CompositePixel(
    std::uint32_t destination,
    std::uint32_t source,
    unsigned      coverage,
    BlendOperator operation) noexcept;

/**
 * @brief Applies the selected blend through an independent alpha mask.
 * @param destination Current destination pixel.
 * @param source Premultiplied source pixel.
 * @param mask Alpha coverage from the mask.
 * @param operation Blend rule.
 * @return Result before clipping to the destination.
 */
[[nodiscard]] std::uint32_t CompositeMaskedPixel(
    std::uint32_t destination,
    std::uint32_t source,
    unsigned      mask,
    BlendOperator operation) noexcept;

}

#endif
